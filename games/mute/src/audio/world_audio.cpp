// Définitions de mute/audio/world_audio.hpp
#include "mute/audio/world_audio.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mute {

namespace {

constexpr float kLoopEvery = 0.1f; ///< les sons continus se replacent dix fois par seconde
constexpr size_t kMaxLoops = 14;

constexpr size_t kMaxDrips = 2;

/// Volume d'un son d'après son niveau à 1 m : l'écart réel (60 dB entre un pas feutré et un
/// hurlement) est resserré pour rester audible dans un casque, et plafonné pour ne pas l'agresser.
float Loudness(float db) { return std::clamp(std::pow(10.f, (db - 74.f) / 44.f), 0.03f, 1.1f); }
/// Éclaboussures et gouttes sont faites de bruit : à crête égale, elles sonnent bien plus fort.
float Trim(FloorKind floor) { return floor == FloorKind::Water ? 0.5f : 1.f; }
/// Distance à laquelle il s'éteint : 18 m pour un pas, toute la carte pour un cri.
float Reach(float db) { return std::clamp(12.f + (db - 40.f) * 1.25f, 10.f, 95.f); }

float Softness(const Room &room) {
	float soft = room.steps == FloorKind::Carpet ? 0.6f : room.steps == FloorKind::Wood ? 0.35f : 0.12f;
	if (room.kind == RoomKind::Clothing || room.kind == RoomKind::Living || room.kind == RoomKind::Bedroom || room.kind == RoomKind::Archive)
		soft += 0.25f;
	return room.wear == Wear::Burnt ? soft * 0.7f : soft;
}

} // namespace

void WorldAudio::Reset() {
	m_loops.clear();
	m_loopTimer = 0.f;
	m_farTimer = 15.f;
	m_tension = m_chase = 0.f;
	m_engine.SetLoops({});
	m_engine.SetThreat(0.f, false);
}

float WorldAudio::Occlusion(const MissionSimulation &sim, const FVector3 &from) const {
	// Les couloirs et les cages d'escalier laissent passer plus qu'un mur plein : on plafonne.
	float o = 0.72f * sim.Field().QueryOcclusion(from, m_ears.position).BlockedFraction();
	if (std::abs(from.y - m_ears.position.y) > 2.6f)
		o = std::min(0.85f, o + 0.13f);
	return o;
}

void WorldAudio::Hear(const SimEvent &e, const MissionSimulation &sim, uint16_t self) {
	using Type = SimEvent::Type;
	PlayOptions o;
	o.volume = Loudness(e.intensity);
	o.reach = Reach(e.intensity);
	o.occlusion = Occlusion(sim, e.position);
	const auto play = [&](SoundId id, float volume = 1.f, float pitch = 1.f, float lowPass = 0.f) {
		PlayOptions now = o;
		now.volume *= volume;
		now.pitch = pitch;
		if (lowPass > 0.f)
			now.lowPassHz = std::min(now.lowPassHz, lowPass);
		m_engine.Play(id, e.position, now);
	};
	const bool mine = e.player != 0 && e.player == self;
	switch (e.type) {
	case Type::Footstep:
		if (e.player == 0) {
			play(PaceSound(e.Monster()), 1.25f);
			if (e.Floor() == FloorKind::Water && !SpeciesDef(e.Monster()).flies)
				play(StepSound(FloorKind::Water), 0.7f * Trim(FloorKind::Water), 0.8f);
			break;
		}
		play(StepSound(e.Floor()), Trim(e.Floor()));
		break;
	case Type::Land: play(StepSound(e.Floor()), 1.2f * Trim(e.Floor()), 0.82f); break;
	case Type::Impact: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), false);
		play(spec.id, spec.gain, spec.pitch, spec.lowPassHz);
		break;
	}
	case Type::Place: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), false);
		play(spec.id, spec.gain * 0.7f, spec.pitch * 0.92f, spec.lowPassHz);
		break;
	}
	case Type::Slide: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), true);
		play(spec.id, spec.gain, spec.pitch, spec.lowPassHz);
		break;
	}
	case Type::Crack: play(SoundId::Crack, 1.1f); break;
	case Type::Break: play(BreakSound(e.Material()), 1.2f); break;
	case Type::Grab: play(SoundId::Grab, mine ? 1.2f : 0.8f); break;
	case Type::Drop: play(SoundId::Drop, mine ? 1.2f : 0.8f); break;
	case Type::Extract: play(SoundId::Extract, 0.6f, m_dice.Range(0.94f, 1.12f)); break; // ils se suivent de près
	case Type::QuotaReached:
		o.reach = 120.f;
		o.reverb = 0.4f;
		play(SoundId::Alarm, 0.7f);
		m_engine.PlayStinger(Stinger::Quota);
		break;
	case Type::DoorOpen:
	case Type::DoorClose: {
		const bool quiet = e.value > 0.5f;
		play(e.Material() == SurfaceMaterial::Metal ? SoundId::DoorCreakSteel : SoundId::DoorCreakWood, quiet ? 0.9f : 1.2f, quiet ? 0.72f : 1.1f);
		if (e.type == Type::DoorClose)
			play(SoundId::DoorClose, 0.9f);
		break;
	}
	case Type::DoorSlam: play(SoundId::DoorSlam, 1.1f); break;
	case Type::ContainerOpen:
	case Type::ContainerClose: {
		const bool quiet = e.value == 1.f, slam = e.value == 2.f;
		play(FurnitureSound(PropKind(e.kind), e.type == Type::ContainerOpen), 1.f, quiet ? 0.8f : slam ? 1.15f : 1.f, quiet ? 3500.f : 0.f);
		break;
	}
	case Type::PropSlide: { // même matière qu'un objet, en plus grave : la masse
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), true);
		play(spec.id, spec.gain * 1.1f, spec.pitch * 0.72f, spec.lowPassHz * 0.8f);
		break;
	}
	case Type::PropKnock: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), false);
		play(spec.id, spec.gain * 1.1f, spec.pitch * 0.62f, spec.lowPassHz * 0.7f);
		break;
	}
	case Type::PropRefused:
		if (mine)
			m_engine.Play(SoundId::UiDeny, m_ears.position, {.volume = 0.25f});
		break;
	case Type::DoorStuck:
		if (e.player == 0)
			play(SoundId::DoorSlam, 1.f, 0.78f, 3200.f); // des coups de l'autre côté
		else
			play(ImpactSound(e.Material()), 0.9f, 0.7f, 1800.f);
		break;
	case Type::DoorLocked: play(SoundId::Bolt, 1.f, e.detail != 0 ? 1.f : 1.3f); break;
	case Type::ToolLost: play(SoundId::Grab, 0.8f, 0.8f); break; // sa chute s'entend d'elle-même
	case Type::ToolGiven: play(SoundId::Grab, 1.f); break;
	case Type::ToolPacked: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), false);
		play(spec.id, spec.gain * 0.8f, spec.pitch * 1.1f, spec.lowPassHz);
		break;
	}
	case Type::ToolStored: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), false);
		play(spec.id, spec.gain * 0.75f, spec.pitch * 1.12f, spec.lowPassHz);
		break;
	}
	case Type::RotationStep: play(SoundId::Rattle, 0.9f, 0.92f + 0.06f * std::min(3.f, e.Material() == SurfaceMaterial::Metal ? 1.5f : 0.f)); break;
	case Type::RotationRefused:
		if (mine)
			m_engine.Play(SoundId::UiDeny, m_ears.position, {.volume = 0.25f});
		break;
	case Type::BookTorn: play(SoundId::BreakPaper, 0.8f); break;
	case Type::BookRuined: play(SoundId::ImpactPaper, 0.9f); break;
	case Type::PhoneTone: play(SoundId::PhoneTone, 0.8f); break;
	case Type::PhoneHangup: play(SoundId::PhoneHangup, 0.8f); break;
	case Type::PhoneCall: play(SoundId::PhoneTone, 0.7f); break;
	case Type::PhoneRing: play(SoundId::PhoneRing, 0.8f); break;
	case Type::PhoneAnswer: play(SoundId::PhoneTone, 0.9f, 1.1f); break;
	case Type::PhoneBusy: play(SoundId::PhoneHangup, 0.7f, 0.85f); break;
	case Type::FireAlarm: play(SoundId::Alarm, 1.1f, 0.92f); break;
	case Type::FireAlarmEnd: play(SoundId::PhoneHangup, 0.6f, 0.8f); break;
	case Type::TelevisionPower: play(SoundId::LampClick, 1.1f, e.detail != 0 ? 1.f : 0.8f); break;
	case Type::ChestOpen: play(SoundId::DrawerOpenMetal, 0.75f, 1.08f); break;
	case Type::ChestClose: play(SoundId::DrawerShutMetal, 0.75f, 1.08f); break;
	case Type::WheelchairLoad: {
		const ContactSoundSpec spec = ContactSound(e.Material(), e.ContactSurface(), false);
		play(spec.id, spec.gain * 0.8f, spec.pitch * 0.9f, spec.lowPassHz);
		break;
	}
	case Type::WheelchairRefused:
		if (mine)
			m_engine.Play(SoundId::UiDeny, m_ears.position, {.volume = 0.25f});
		break;
	case Type::WheelchairTipped:
		play(SoundId::Hit, 1.2f, 0.8f);
		play(SoundId::Rattle, 1.f, 0.8f);
		break;
	case Type::ToolRefused:
	case Type::RepairRefused:
	case Type::LiftDead:
	case Type::PlatformEmpty:
		if (mine)
			m_engine.Play(SoundId::UiDeny, m_ears.position, {.volume = 0.25f});
		break;
	case Type::ToolWorn: play(SoundId::Crack, 0.7f, 0.8f); break;
	case Type::RepairTick: play(SoundId(uint8_t(SoundId::RepairHydraulic) + std::min<uint8_t>(e.kind, 2)), 1.f); break;
	case Type::Repaired: play(SoundId::PowerUp, 1.2f); break;
	case Type::LiftMove: play(SoundId::LiftGate, 1.f); break;
	case Type::WaterDrained: play(SoundId::FarGroan, 0.8f, 1.2f); break;
	case Type::PlatformStart: play(SoundId::PlatformStart, 1.1f); break;
	case Type::ExtractionPoint: play(SoundId::PlatformStart, 1.05f, 1.08f); break;
	case Type::RoundComplete: play(SoundId::Extract, 1.f, 1.12f); break;
	case Type::RadarFound: play(SoundId::RadioOn, 1.2f, 1.25f); play(SoundId::PhoneTone, 0.8f, 1.3f); break;
	case Type::Count: break;
	case Type::RubbleHit: play(SoundId::RubbleHit); break;
	case Type::RubbleCleared: play(SoundId::RubbleFall, 1.1f); break;
	case Type::Growl:
		o.reverb = 0.35f;
		play(GrowlSound(e.Monster()), 1.1f);
		break;
	case Type::Alert:
		o.reverb = 0.35f;
		play(AlertSound(e.Monster()), 1.1f);
		if (mine)
			m_engine.PlayStinger(Stinger::Spotted);
		break;
	case Type::Scream: // résonne dans tout l'étage
		o.reverb = 0.6f;
		o.reference = 4.f;
		o.occlusion *= 0.7f;
		play(SoundId::Scream);
		break;
	case Type::Swing: play(SoundId::Swing, 1.2f); break;
	case Type::FleshBurst:
		o.reverb = 0.5f;
		play(SoundId::FleshBurst, 1.35f, e.kind == uint8_t(Species::FleshHead) ? 1.12f : 0.88f);
		break;
	case Type::Hit: play(SoundId::Hit, mine ? 1.4f : 1.f); break;
	case Type::Downed: play(SoundId::Downed, 1.1f); break;
	case Type::Revived: play(SoundId::Revived, 1.6f); break;
	case Type::Lamp: play(SoundId::LampClick, mine ? 2.2f : 1.4f); break;
	case Type::Arrival: play(SoundId::FarBang, 1.2f); break; // une porte de service, quelque part
	case Type::CartFull: play(SoundId::UiDeny, 1.6f); break;
	case Type::MissionEnd: break;
	}
}

void WorldAudio::RefreshLoops(const MissionSimulation &sim, uint16_t self) {
	const LevelData &level = sim.Level();
	const FVector3 ear = m_ears.position;
	m_loops.clear();
	std::vector<std::pair<float, LoopSource>> near;
	const auto offer = [&](uint32_t key, SoundId id, const FVector3 &at, float volume, float reach, float pitch = 1.f, float lowPass = 20000.f) {
		const float d = at.Distance(ear);
		if (d < reach)
			near.push_back({d / reach / volume, {key, id, at, {.volume = volume, .pitch = pitch, .reverb = 0.12f, .reference = 1.f, .reach = reach, .lowPassHz = lowPass}}});
	};
	for (size_t i = 0; i < level.machines.size(); ++i) {
		const MachineSpawn &m = level.machines[i];
		if (!m.alarm)
			offer(0x1000u + uint32_t(i), SoundId::Machine, m.position, Loudness(m.levelDb) * 0.5f, Reach(m.levelDb) * 0.7f, 0.9f + 0.05f * float(i % 5), m.lowPassHz);
	}
	for (const SystemView &s : sim.Systems()) // la pompe réparée tourne désormais
		if (s.repaired && s.system->effect == SystemEffect::DrainWater)
			offer(0x1800u + s.index, SoundId::Machine, level.props[size_t(s.system->prop)].position + FVector3{0.f, 0.6f, 0.f}, 0.22f, 18.f, 0.82f, 1800.f);
	if (const auto lift = sim.Lift(); lift && lift->moving)
		offer(0x1900u, SoundId::Machine, lift->platform + FVector3{0.f, 2.2f, 0.f}, 0.26f, 22.f, 1.3f, 2400.f);
	if (const PlatformView deck = sim.Platform(); deck.running)
		offer(0x1901u, SoundId::PlatformBeam, deck.center + FVector3{0.f, 0.5f, 0.f}, 0.3f, 20.f);
	for (size_t i = 0; i < level.lights.size(); ++i)
		if (level.lights[i].on && !level.lights[i].sign) // le ballast d'un néon fatigué grésille
			offer(0x2000u + uint32_t(i), SoundId::Hum, level.lights[i].position, 0.05f + 0.12f * level.lights[i].flicker, 8.f, 1.f, 6000.f);
	// L'eau goutte dans les salles inondées ; un étage entier sous l'eau n'en fait pas une averse.
	std::vector<std::pair<float, size_t>> pools;
	for (size_t i = 0; i < level.rooms.size(); ++i)
		if (level.rooms[i].wear == Wear::Flooded)
			pools.emplace_back(level.rooms[i].box.Center().Distance(ear), i);
	std::ranges::sort(pools);
	for (size_t i = 0; i < std::min(pools.size(), kMaxDrips); ++i) {
		const math::FAABB &b = level.rooms[pools[i].second].box;
		offer(0x4000u + uint32_t(pools[i].second), SoundId::Drip, {(b.min.x + b.max.x) * 0.5f, b.min.y + 0.1f, (b.min.z + b.max.z) * 0.5f}, 0.16f, 14.f);
	}
	// Téléviseurs et boîtiers allumés : un bourdonnement électrique de près.
	for (const ItemView &item : sim.Items())
		if (item.plugged && item.powered && (item.kind == ItemKind::Television || item.kind == ItemKind::TVBox))
			offer(0x3000u + item.id, SoundId::Hum, item.center, item.kind == ItemKind::Television ? 0.22f : 0.14f, 12.f, item.kind == ItemKind::Television ? 0.9f : 1.25f, 4200.f);
	for (const MonsterView &m : sim.Monsters()) {
		const SpeciesDefinition &def = SpeciesDef(m.species);
		const bool hunting = m.state == AIState::Chase || m.state == AIState::Attack;
		offer(0x8000u + m.id, BreathSound(m.species), m.visualFeet + FVector3{0.f, def.half.y * 1.6f, 0.f}, hunting ? 0.7f : 0.45f, hunting ? 20.f : 14.f, hunting ? 1.25f : 1.f);
	}
	if (const FireAlarmView alarm = sim.FireAlarm(); alarm.active) {
		const float vol = std::max(0.04f, alarm.volume);
		offer(0x1100u, SoundId::FireAlarm, alarm.position, std::max(0.02f, vol), 120.f, std::max(0.55f, 1.f - 0.32f * alarm.distortion), std::max(700.f, 20000.f - 15000.f * alarm.distortion));
		if (alarm.sprinklers)
			offer(0x1101u, SoundId::Sprinkler, alarm.position, 0.55f, 55.f, 1.f, 7200.f);
	}
	for (const PhoneBoothView &phone : sim.PhoneBooths())
		if (phone.state == PhoneState::Ringing)
			offer(0x1200u + phone.prop, SoundId::PhoneRing, phone.position + FVector3{0.f, 1.4f, 0.f}, 0.9f, 60.f, 1.f, 9000.f);
	const size_t keep = std::min(near.size(), kMaxLoops);
	std::ranges::partial_sort(near, near.begin() + std::ptrdiff_t(keep), {}, [](const auto &e) { return e.first; });
	for (size_t i = 0; i < keep; ++i) {
		near[i].second.options.occlusion = Occlusion(sim, near[i].second.position);
		m_loops.push_back(near[i].second);
	}
	m_engine.SetLoops(m_loops);
	PlaceVoices(sim, self);
}

void WorldAudio::Ride(float progress, const audio::ListenerPose &ears, float dt) {
	m_ears = ears;
	m_engine.SetListener(ears);
	m_engine.SetRoom(12.f, 0.5f);
	const float pace = std::clamp((1.f - progress) * 8.f, 0.f, 1.f);
	PlayOptions o;
	o.volume = 0.32f + 0.24f * pace;
	o.pitch = 0.62f + 0.38f * pace;
	o.reference = 3.f;
	o.reverb = 0.1f;
	const LoopSource engine{1, SoundId::Engine, {0.f, 0.2f, 3.6f}, o};
	m_engine.SetLoops({&engine, 1});
	if ((m_farTimer -= dt * pace) <= 0.f) {
		m_farTimer = m_dice.Range(1.2f, 5.f);
		PlayOptions r;
		r.volume = m_dice.Range(0.12f, 0.4f);
		r.pitch = m_dice.Range(0.85f, 1.15f);
		r.reverb = 0.15f;
		m_engine.Play(SoundId::Rattle, {m_dice.Range(-1.f, 1.f), m_dice.Range(0.f, 2.f), m_dice.Range(-2.4f, 2.4f)}, r);
	}
}

void WorldAudio::PlaceVoices(const MissionSimulation &sim, uint16_t self) {
	for (const PlayerView &p : sim.Players())
		if (p.id != self) {
			const FVector3 mouth = p.visualFeet + FVector3{0.f, p.eyeHeight, 0.f};
			m_engine.SetVoiceSource(p.id, mouth, Occlusion(sim, mouth));
		}
}

void WorldAudio::MeasureThreat(const MissionSimulation &sim, uint16_t self, float dt) {
	const auto me = sim.Player(self);
	float danger = 0.f;
	bool hunted = false;
	if (me && !me->downed && sim.MissionActive())
		for (const MonsterView &m : sim.Monsters()) {
			const float d = m.visualFeet.Distance(me->visualFeet);
			const bool after = m.target == self && (m.state == AIState::Chase || m.state == AIState::Attack || m.state == AIState::Scream);
			hunted = hunted || (after && d < 26.f);
			const float mood = after ? 1.f : m.state == AIState::Investigate || m.state == AIState::Search ? 0.85f : 0.45f + 0.5f * m.awareness;
			danger = std::max(danger, std::min(1.f, SpeciesDef(m.species).threat) * mood * std::clamp(1.25f - d / 16.f, 0.f, 1.f));
		}
	// La peur monte vite et retombe lentement.
	m_tension += (danger - m_tension) * (1.f - std::exp(-dt / (danger > m_tension ? 1.2f : 6.f)));
	m_chase = hunted ? 2.5f : std::max(0.f, m_chase - dt);
	m_engine.SetThreat(m_tension, m_chase > 0.f);
}

void WorldAudio::Update(const MissionSimulation &sim, uint16_t self, const audio::ListenerPose &ears, float dt) {
	m_ears = ears;
	m_engine.SetListener(ears);
	MeasureThreat(sim, self, dt);
	if ((m_loopTimer -= dt) <= 0.f) {
		m_loopTimer = kLoopEvery;
		const LevelData &level = sim.Level();
		if (const int room = level.RoomAt(ears.position); room >= 0) {
			const Room &r = level.rooms[size_t(room)];
			m_engine.SetRoom(r.Area() * (r.box.max.y - r.box.min.y), Softness(r));
		}
		RefreshLoops(sim, self);
	}
	// Le bâtiment travaille, loin de là, et jamais pendant une poursuite.
	if ((m_farTimer -= dt) <= 0.f) {
		m_farTimer = m_dice.Range(14.f, 38.f);
		if (!Chased()) {
			const float a = m_dice.Range(0.f, 2.f * kPi), r = m_dice.Range(14.f, 26.f);
			const SoundId id = SoundId(uint8_t(SoundId::FarGroan) + uint8_t(m_dice.Int(0, 2)));
			m_engine.Play(id, ears.position + FVector3{std::cos(a) * r, m_dice.Range(-1.f, 3.f), std::sin(a) * r}, {.volume = m_dice.Range(0.5f, 0.9f), .occlusion = 0.5f, .reverb = 1.f, .reference = 4.f, .reach = 60.f});
		}
	}
}

} // namespace mute
