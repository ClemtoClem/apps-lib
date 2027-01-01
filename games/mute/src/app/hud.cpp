// Définitions de mute/app/hud.hpp
#include "mute/app/hud.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>
#include <ui/icons.hpp>

#include "mute/app/style.hpp"
#include "tool_icons.hpp"

namespace mute {

namespace {

using MI = ui::icons::MaterialIcons;
using ui::WidgetBuilder;

constexpr float kCaptionSeconds = 3.2f, kMessageSeconds = 3.5f;
constexpr float kFaintDb = 27.f; ///< en deçà, un bruit ne mérite pas de sous-titre
constexpr float kGaugeDb = 90.f; ///< pleine échelle de la jauge de bruit

std::string T(std::string_view key) { return std::string(i18n::Tr(key)); }
std::string ItemName(ItemKind kind) { return T(ItemDef(kind).nameKey); }
std::string PropName(PropKind kind) { return T((std::string("mute.prop.") + PropDef(kind).id).c_str()); }
std::string EffectText(std::string_view what, SystemEffect effect) { return T(std::string("mute.") + std::string(what) + "." + EffectName(effect)); }
/// Réparations qu'un outil peut encore faire.
std::string UsesText(const ToolView &tool) { return tool.uses > 0 ? i18n::Fmt("mute.hud.tool.uses", tool.uses) : T("mute.hud.tool.worn"); }
std::string MonsterKey(std::string_view what, Species species) { return std::string("mute.sub.") + std::string(what) + "." + SpeciesDef(species).id; }

WidgetBuilder Icon(MI icon, float size = 16.f) { return ui::ImageView(ui::icons::Codepoint(icon)).Width(size).Height(size).Shrink(0.f); }
WidgetBuilder Small(std::string_view key) { return ui::Text(key).Class("dim").FontSize(12.f); }
WidgetBuilder Pinned(WidgetBuilder w, ui::Anchor anchor) { return std::move(w.Position(ui::Position::Absolute).Anchor(anchor)); }

/// Touche du clavier suivie de son effet.
WidgetBuilder Hint(std::string_view key, std::function<std::string()> text) {
	const auto shown = [text] { return !text().empty(); };
	return ui::Row().Gap(7.f).AlignItems(ui::Align::Center).BindShown(shown).Children({
		ui::Row().Class("key").Padding(math::Sides{6.f, 1.f, 6.f, 1.f}).Child(ui::Text(key).FontSize(12.f)), ui::Text("").FontSize(13.f).BindText(std::move(text)),
	});
}

/// Barre fine de 0 à 1, colorée selon `danger`.
WidgetBuilder Meter(std::function<float()> value, std::function<sdl3::Color()> color, float width, float height = 5.f) {
	return ui::Custom([value = std::move(value), color = std::move(color)](sdl3::Canvas &c, const sdl3::FRect &r) {
		c.FillRect(r, sdl3::WithAlpha(style::kText, 38));
		c.FillRect({r.x, r.y, r.w * std::clamp(value(), 0.f, 1.f), r.h}, color());
	}).Width(width).Height(height);
}

/// Ce qu'on manœuvre même les mains prises.
bool UsableLaden(Aim::Kind kind) { return kind == Aim::Kind::Door || kind == Aim::Kind::Container || kind == Aim::Kind::Cart || kind == Aim::Kind::Button || kind == Aim::Kind::Lift || kind == Aim::Kind::FireAlarm; }

void Arc(sdl3::Canvas &c, float x, float y, float radius, float from, float to, sdl3::Color color, float thickness) {
	const int n = std::max(3, int(std::abs(to - from) * 10.f));
	std::vector<float> xy;
	for (int i = 0; i <= n; ++i) {
		const float a = from + (to - from) * float(i) / float(n); // 0 : devant, sens horaire
		xy.push_back(x + std::sin(a) * radius);
		xy.push_back(y - std::cos(a) * radius);
	}
	c.Polyline(xy.data(), xy.size() / 2, color, thickness);
}

} // namespace

void Hud::Reset() { *this = Hud{}; }

void Hud::Say(std::string text, bool bad) {
	m_message = std::move(text);
	m_messageLeft = kMessageSeconds;
	m_messageBad = bad;
}

void Hud::Caption(std::string text, const FVector3 &from, float seconds) {
	const FVector3 to = from - m_ear;
	Subtitle s;
	s.here = std::hypot(to.x, to.z) < 1.2f;
	s.angle = std::atan2(to.Dot(RightXZ(m_yaw)), to.Dot(ForwardXZ(m_yaw)));
	s.left = seconds;
	s.text = std::move(text);
	// Le même bruit répété met à jour sa ligne au lieu d'en ajouter une.
	for (Subtitle &old : m_subtitles)
		if (old.text == s.text) {
			old = s;
			return;
		}
	m_subtitles.push_back(std::move(s));
	if (m_subtitles.size() > kSubtitles)
		m_subtitles.pop_front();
}

void Hud::Hear(const SimEvent &e, const MissionSimulation &sim, uint16_t self) {
	using Type = SimEvent::Type;
	const bool mine = e.player != 0 && e.player == self;
	const auto name = [&] {
		const auto p = sim.Player(e.player);
		return p ? p->name : std::string("?");
	};
	switch (e.type) {
	case Type::QuotaReached: Say(T("mute.say.quota")); return;
	case Type::Downed:
		if (!mine)
			Say(i18n::Fmt("mute.say.downed", name()), true);
		return;
	case Type::Revived: Say(mine ? T("mute.say.revived.me") : i18n::Fmt("mute.say.revived", name())); return;
	case Type::CartFull:
		if (mine)
			Say(T(e.detail != 0 ? "mute.say.cart.heavy" : "mute.say.cart.room"), true);
		return;
	case Type::PropRefused:
		if (mine)
			Say(T(e.detail != 0 ? "mute.say.prop.room" : "mute.say.prop.busy"), true);
		return;
	case Type::DoorStuck:
		if (mine)
			Say(i18n::Fmt("mute.say.door.stuck", PropName(PropKind(e.kind))), true);
		break;
	case Type::DoorLocked:
		if (mine && e.detail == 0)
			Say(T("mute.say.door.locked"), true);
		break;
	case Type::ToolLost:
		if (mine)
			Say(i18n::Fmt("mute.say.tool.lost", ItemName(e.Item())), true);
		break;
	case Type::ToolGiven: {
		const auto to = sim.Player(e.subject);
		if (mine)
			Say(i18n::Fmt("mute.say.tool.given", ItemName(e.Item()), to ? to->name : std::string("?")));
		else if (e.subject == self)
			Say(i18n::Fmt("mute.say.tool.received", name(), ItemName(e.Item())));
		return;
	}
	case Type::ToolPacked:
		if (mine)
			Say(i18n::Fmt(e.value > 0.5f ? "mute.say.tool.packed" : "mute.say.tool.taken", ItemName(e.Item())));
		break;
	case Type::ToolRefused:
		if (mine) {
			static constexpr std::array<const char *, 5> kWhy = {"mute.say.tool.full", "mute.say.tool.box_full", "mute.say.tool.box_empty", "mute.say.tool.partner_full", "mute.say.tool.none"};
			Say(T(kWhy[std::min<size_t>(e.detail, kWhy.size() - 1)]), true);
		}
		return;
	case Type::ToolWorn:
		if (mine)
			Say(i18n::Fmt("mute.say.tool.worn", ItemName(e.Item())), true);
		return;
	case Type::ToolStored:
		if (mine)
			Say(i18n::Fmt("mute.say.tool.stored", ItemName(e.Item())));
		return;
	case Type::RotationRefused:
		if (mine)
			Say(T("mute.say.rotation.refused"), true);
		return;
	case Type::BookTorn:
		if (mine)
			Say(T("mute.say.book.torn"));
		return;
	case Type::BookRuined:
		if (mine)
			Say(i18n::Fmt("mute.say.book.ruined", ItemName(e.Item())), true);
		return;
	case Type::TelevisionPower:
		if (mine)
			Say(T(e.detail != 0 ? "mute.say.tv.on" : "mute.say.tv.off"));
		return;
	case Type::WheelchairRefused:
		if (mine)
			Say(T(e.detail != 0 ? "mute.say.wheelchair.heavy" : "mute.say.wheelchair.shape"), true);
		return;
	case Type::WheelchairTipped: Say(T("mute.say.wheelchair.tipped"), true); return;
	case Type::FireAlarm: Say(T("mute.say.fire_alarm"), true); return;
	case Type::FireAlarmEnd: Say(T("mute.say.fire_alarm.end")); return;
	case Type::PhoneCall:
		if (mine)
			Say(T("mute.say.phone.call"));
		return;
	case Type::PhoneAnswer:
		if (mine)
			Say(T("mute.say.phone.answer"));
		return;
	case Type::PhoneBusy:
		if (mine)
			Say(T("mute.say.phone.busy"), true);
		return;
	case Type::PhoneRing:
		if (!mine && !m_captions)
			return;
		Say(T("mute.say.phone.ring"));
		return;
	case Type::WheelchairLoad:
		if (mine)
			Say(i18n::Fmt("mute.say.wheelchair.load", ItemName(e.Item())));
		return;
	case Type::RepairRefused:
		if (mine)
			Say(e.detail == 1 ? T("mute.say.repair.power") : i18n::Fmt(e.detail == 0 ? "mute.say.repair.missing" : "mute.say.repair.hand", ItemName(ItemKind(e.surface))), true);
		return;
	case Type::Repaired: Say(EffectText("say.effect", SystemEffect(e.detail))); return;
	case Type::WaterDrained: Say(T("mute.say.drained")); return;
	case Type::LiftDead:
		if (mine)
			Say(T("mute.say.lift.dead"), true);
		return;
	case Type::PlatformStart:
	case Type::ExtractionPoint: Say(i18n::Fmt("mute.say.platform", e.subject, style::Number(uint32_t(e.value)))); return;
	case Type::RoundComplete: Say(i18n::Fmt("mute.say.round", int(e.detail), style::Number(uint32_t(e.value)))); return;
	case Type::RadarFound: Say(T("mute.say.radar")); return;
	case Type::PlatformEmpty:
		if (mine)
			Say(T("mute.say.platform.empty"), true);
		return;
	case Type::Extract: return; // la plateforme a annoncé le total
	default: break;
	}
	if (!m_captions)
		return;
	// Un sous-titre ne dit que ce que l'oreille entendrait : distance et murs l'effacent.
	const float distance = std::max(1.f, e.position.Distance(m_ear));
	const float heard = e.intensity - 20.f * std::log10(distance) - 14.f * sim.Field().QueryOcclusion(e.position, m_ear).BlockedFraction();
	if (heard < kFaintDb)
		return;
	const auto say = [&](std::string text) { Caption(std::move(text), e.position, kCaptionSeconds); };
	switch (e.type) {
	case Type::Growl: say(T(MonsterKey("growl", e.Monster()))); break;
	case Type::Alert: say(T(mine ? "mute.sub.alert.me" : "mute.sub.alert")); break;
	case Type::Scream: say(T("mute.sub.scream")); break;
	case Type::Footstep:
		if (e.player == 0)
			say(T(MonsterKey("pace", e.Monster())));
		break;
	case Type::Impact:
		if (e.intensity >= kAlarmThresholdDb)
			say(i18n::Fmt("mute.sub.impact", ItemName(e.Item())));
		break;
	case Type::Place:
	case Type::Slide:
	case Type::ContainerOpen:
	case Type::ContainerClose:
		if (mine && e.intensity < kAlarmThresholdDb)
			break; // ses propres gestes ne s'annoncent que s'ils risquent de trahir
		say(e.type == Type::Place ? i18n::Fmt("mute.sub.place", ItemName(e.Item())) : e.type == Type::Slide ? i18n::Fmt("mute.sub.slide", ItemName(e.Item())) : T(e.type == Type::ContainerOpen ? "mute.sub.container.open" : "mute.sub.container.close"));
		break;
	case Type::PropSlide:
	case Type::PropKnock:
		if (mine && e.intensity < kAlarmThresholdDb)
			break;
		say(i18n::Fmt(e.type == Type::PropSlide ? "mute.sub.haul" : "mute.sub.impact", PropName(PropKind(e.kind))));
		break;
	case Type::DoorStuck:
		if (e.player == 0)
			say(T("mute.sub.batter"));
		break;
	case Type::Crack: say(i18n::Fmt("mute.sub.crack", ItemName(e.Item()))); break;
	case Type::Break: say(i18n::Fmt("mute.sub.break", ItemName(e.Item()))); break;
	case Type::DoorOpen:
	case Type::DoorClose: say(T("mute.sub.door")); break;
	case Type::DoorSlam: say(T("mute.sub.slam")); break;
	case Type::RubbleHit:
	case Type::RubbleCleared: say(T("mute.sub.rubble")); break;
	case Type::Arrival: say(T("mute.sub.arrival")); break;
	case Type::FleshBurst: say(T("mute.sub.flesh_burst")); break;
	case Type::DoorLocked: say(T(e.detail != 0 ? "mute.sub.unlock" : "mute.sub.latch")); break;
	case Type::ToolLost: say(i18n::Fmt("mute.sub.tool", ItemName(e.Item()))); break;
	case Type::RepairTick:
		if (!mine)
			say(T("mute.sub.repair"));
		break;
	case Type::LiftMove: say(T("mute.sub.lift")); break;
	case Type::RotationStep: say(i18n::Fmt("mute.sub.rattle", ItemName(e.Item()))); break;
	case Type::BookTorn: say(T("mute.sub.book.torn")); break;
	case Type::BookRuined: say(i18n::Fmt("mute.sub.crack", ItemName(e.Item()))); break;
	case Type::PhoneTone: say(T("mute.sub.phone.tone")); break;
	case Type::PhoneHangup: say(T("mute.sub.phone.hangup")); break;
	case Type::TelevisionPower: say(T(e.detail != 0 ? "mute.sub.tv.on" : "mute.sub.tv.off")); break;
	case Type::ChestOpen:
	case Type::ChestClose: say(T(e.type == Type::ChestOpen ? "mute.sub.chest.open" : "mute.sub.chest.close")); break;
	case Type::WheelchairLoad: say(i18n::Fmt("mute.sub.place", ItemName(e.Item()))); break;
	case Type::WheelchairTipped: say(T("mute.sub.wheelchair.tipped")); break;
	default: break;
	}
}

void Hud::Update(const MissionSimulation &sim, uint16_t self, const Settings &settings, const MicState &mic, float dt) {
	m_state = sim.Hud(self);
	m_controls = settings.controls;
	if (m_facing) {
		m_state.threatAngle = WrapAngle(m_state.threatAngle + kPi);
		m_state.extractionAngle = WrapAngle(m_state.extractionAngle + kPi);
	}
	m_mic = mic;
	m_time += dt;
	m_indicators = settings.accessibilityNoise;
	m_captions = settings.subtitles;
	const std::vector<PlayerView> players = sim.Players();
	m_squad.clear();
	m_mateName.clear();
	for (const PlayerView &p : players)
		if (p.id == self) {
			m_yaw = WrapAngle(p.yaw + (m_facing ? kPi : 0.f));
			m_ear = p.feet + FVector3{0.f, p.eyeHeight, 0.f};
		}
	for (const PlayerView &p : players) {
		if (p.id == self)
			continue;
		m_squad.push_back({p.id, p.name, p.feet.Distance(m_ear - FVector3{0.f, 1.f, 0.f}), p.health, p.downed, p.speaking, p.radio});
		if (m_state.carriedMate != 0 ? m_state.carriedMate == p.id : (m_state.aim.kind == Aim::Kind::Teammate || m_state.aim.kind == Aim::Kind::Partner) && m_state.aim.id == p.id)
			m_mateName = p.name;
	}
	m_locked = false;
	if (m_state.aim.kind == Aim::Kind::Door) {
		for (const DoorView &d : sim.Doors())
			if (d.id == m_state.aim.id)
				m_locked = d.open > 0.02f && d.open < 0.98f;
	} else if (m_state.aim.kind == Aim::Kind::Container) {
		m_locked = m_state.aimMoving;
	}

	const auto follow = [dt](float &v, float target, float rate) { v += (target - v) * (1.f - std::exp(-rate * dt)); };
	follow(m_noise, m_state.ownNoiseDb, m_state.ownNoiseDb > m_noise ? 30.f : 6.f);
	follow(m_ambient, m_state.ambientDb, 5.f);
	const float threat = m_state.threat ? std::clamp((m_state.threatDb - 24.f) / 36.f, 0.15f, 1.f) : 0.f;
	follow(m_threat, threat, threat > m_threat ? 12.f : 1.6f);
	if (m_state.threat)
		m_threatAngle = m_threat < 0.2f ? m_state.threatAngle : m_threatAngle + WrapAngle(m_state.threatAngle - m_threatAngle) * (1.f - std::exp(-9.f * dt));
	if (m_state.health < m_lastHealth - 1.f)
		m_pain = 1.f;
	m_lastHealth = m_state.health;
	m_pain = std::max(0.f, m_pain - dt * 0.8f);
	m_messageLeft = std::max(0.f, m_messageLeft - dt);
	for (Subtitle &s : m_subtitles)
		s.left -= dt;
	std::erase_if(m_subtitles, [](const Subtitle &s) { return s.left <= 0.f; });
}

// ── Dessins ──────────────────────────────────────────────────────────────────

void Hud::DrawCentre(sdl3::Canvas &c, const sdl3::FRect &r) const {
	const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f;
	// Coup reçu, puis santé basse : le rouge vient des bords.
	const float low = m_state.downed ? 0.f : std::clamp((35.f - m_state.health) / 35.f, 0.f, 1.f) * (0.55f + 0.2f * std::sin(m_time * 4.f));
	if (const float red = std::max(m_pain, low); red > 0.01f) {
		const sdl3::Color on = sdl3::WithAlpha(style::kRust, uint8_t(red * 150.f)), off = sdl3::WithAlpha(style::kRust, 0);
		const float w = r.w * 0.16f, h = r.h * 0.2f;
		c.FillGradientH({r.x, r.y, w, r.h}, on, off);
		c.FillGradientH({r.x + r.w - w, r.y, w, r.h}, off, on);
		c.FillGradientV({r.x, r.y, r.w, h}, on, off);
		c.FillGradientV({r.x, r.y + r.h - h, r.w, h}, off, on);
	}
	if (m_state.downed)
		return;
	if (m_state.inside && !m_facing) { // il regarde par les fentes de la porte
		constexpr int kSlats = 6;
		const float pitch = r.h / float(kSlats);
		for (int i = 0; i <= kSlats; ++i) {
			const float bar = pitch * 0.26f, top = r.y + float(i) * pitch - bar * 0.5f;
			c.FillRect({r.x, top, r.w, bar}, sdl3::WithAlpha(style::kInk, 242));
			c.FillGradientV({r.x, top + bar, r.w, pitch * 0.12f}, sdl3::WithAlpha(style::kInk, 242), sdl3::WithAlpha(style::kInk, 0));
			c.FillGradientV({r.x, top - pitch * 0.12f, r.w, pitch * 0.12f}, sdl3::WithAlpha(style::kInk, 0), sdl3::WithAlpha(style::kInk, 242));
		}
		c.FillGradientH({r.x, r.y, r.w * 0.22f, r.h}, sdl3::WithAlpha(style::kInk, 235), sdl3::WithAlpha(style::kInk, 0));
		c.FillGradientH({r.x + r.w * 0.78f, r.y, r.w * 0.22f, r.h}, sdl3::WithAlpha(style::kInk, 0), sdl3::WithAlpha(style::kInk, 235));
	}
	// Alerte acoustique : un arc du côté d'où vient la créature, d'autant plus large qu'elle est proche.
	if (m_threat > 0.05f) {
		const float radius = std::min(r.w, r.h) * 0.3f, half = 0.12f + 0.32f * m_threat;
		const float strength = m_indicators ? 0.35f + 0.65f * m_threat : 0.3f * m_threat;
		const sdl3::Color color = sdl3::WithAlpha(style::Gauge(m_threat), uint8_t(strength * 235.f));
		Arc(c, x, y, radius, m_threatAngle - half, m_threatAngle + half, color, m_indicators ? 5.f : 2.f);
		if (m_indicators)
			Arc(c, x, y, radius + 9.f, m_threatAngle - half * 0.55f, m_threatAngle + half * 0.55f, sdl3::WithAlpha(color, uint8_t(strength * 130.f)), 3.f);
	}
	if (m_facing)
		return;
	// Réticule : un point, un anneau quand la commande ferait quelque chose, un arc pendant l'effort.
	const bool usable = m_state.aim.kind != Aim::Kind::None && m_state.aim.kind != Aim::Kind::Prop && (!Laden() || UsableLaden(m_state.aim.kind));
	c.FillCircle(x, y, usable ? 2.5f : 1.6f, sdl3::WithAlpha(style::kText, usable ? 255 : 150));
	if (usable)
		Arc(c, x, y, 11.f, 0.f, 2.f * kPi, sdl3::WithAlpha(m_state.aim.kind == Aim::Kind::Teammate ? style::kRust : style::kText, 150), 1.5f);
	if (m_state.action > 0.f && m_state.action < 1.f)
		Arc(c, x, y, 17.f, 0.f, 2.f * kPi * m_state.action, style::kAccent, 3.5f);
}

void Hud::DrawCompass(sdl3::Canvas &c, const sdl3::FRect &r) const {
	const float x = r.x + r.w * 0.5f, span = 1.35f; // demi-angle affiché (rad)
	const auto at = [&](float angle) { return x + angle / span * r.w * 0.5f; };
	const auto fade = [&](float angle) { return uint8_t(220.f * std::clamp((span - std::abs(angle)) * 2.5f, 0.f, 1.f)); };
	const float line = r.y + r.h - 9.f;
	c.FillGradientH({r.x, line, r.w * 0.5f, 1.f}, sdl3::WithAlpha(style::kText, 0), sdl3::WithAlpha(style::kText, 110));
	c.FillGradientH({x, line, r.w * 0.5f, 1.f}, sdl3::WithAlpha(style::kText, 110), sdl3::WithAlpha(style::kText, 0));
	for (int i = 0; i < 24; ++i) {
		const float angle = WrapAngle(m_yaw - float(i) * kPi / 12.f);
		if (std::abs(angle) < span)
			c.FillRect({at(angle), line - (i % 6 == 0 ? 8.f : 4.f), 1.f, i % 6 == 0 ? 8.f : 4.f}, sdl3::WithAlpha(style::kText, uint8_t(fade(angle) / 2)));
	}
	if (m_state.inExtraction)
		return;
	// Le camion : un losange sur la réglette, retenu au bord quand il est derrière.
	const float to = std::clamp(m_state.extractionAngle, -span, span), px = at(to), py = line - 3.f;
	const bool behind = std::abs(m_state.extractionAngle) > span;
	const float s = behind ? 4.f : 6.f;
	const float diamond[] = {px, py - s, px + s, py, px, py + s, px - s, py};
	c.FillPolygon(diamond, 4, sdl3::WithAlpha(style::kAmber, behind ? 150 : 255));
}

void Hud::DrawNoise(sdl3::Canvas &c, const sdl3::FRect &r) const {
	constexpr int kCells = 30;
	const float w = r.w / float(kCells);
	for (int i = 0; i < kCells; ++i) {
		const float db = (float(i) + 0.5f) / float(kCells) * kGaugeDb;
		const sdl3::Color tone = style::Gauge((db - 38.f) / (kAlarmThresholdDb + 8.f - 38.f));
		c.FillRect({r.x + float(i) * w, r.y, w - 2.f, r.h}, db <= m_noise ? tone : db <= m_ambient ? sdl3::WithAlpha(style::kDim, 120) : sdl3::WithAlpha(style::kText, 26));
	}
	c.FillRect({r.x + r.w * kAlarmThresholdDb / kGaugeDb - 1.f, r.y - 4.f, 2.f, r.h + 8.f}, m_state.noiseWarning ? style::kRust : style::kAmber);
}

// ── Textes ───────────────────────────────────────────────────────────────────

std::string Hud::AimName() const {
	switch (m_state.aim.kind) {
	case Aim::Kind::Item: return IsTool(m_state.aimKind) ? ItemName(m_state.aimKind) : i18n::Fmt("mute.hud.item", ItemName(m_state.aimKind), style::Number(m_state.aimValue));
	case Aim::Kind::Door: return T("mute.hud.door");
	case Aim::Kind::Container: return m_state.aimDrawer ? T("mute.hud.drawer") : PropName(m_state.aimProp);
	case Aim::Kind::Nook:
	case Aim::Kind::Prop: return PropName(m_state.aimProp);
	case Aim::Kind::Rubble: return T("mute.hud.rubble");
	case Aim::Kind::Teammate:
	case Aim::Kind::Partner: return m_mateName;
	case Aim::Kind::Cart: return T("mute.hud.cart");
	case Aim::Kind::System: return T(std::string("mute.system.") + SystemDef(m_state.aimSystem).id);
	case Aim::Kind::Lift: return T("mute.hud.lift");
	case Aim::Kind::Button: return T("mute.hud.platform");
	case Aim::Kind::FireAlarm: return T("mute.hud.fire_alarm");
	case Aim::Kind::None: break;
	}
	return {};
}

std::string Hud::AimHint() const {
	if (m_state.aimWheelchair) {
		if (m_state.heldItem != 0)
			return T("mute.hud.wheelchair.place");
		if (m_state.wheelchairCargo != 0)
			return T("mute.hud.wheelchair.take");
	}
	if (m_state.aim.kind == Aim::Kind::Item && m_state.aimKind == ItemKind::BookDamaged)
		return T("mute.hud.book.tear");
	if (m_state.aim.kind == Aim::Kind::Item && m_state.aimKind == ItemKind::ToolChest)
		return T("mute.hud.chest.open");
	if (m_state.aim.kind == Aim::Kind::Container && m_state.aimCabinet && m_state.aimInterior && m_state.heldItem == 0 && m_state.hand.id != 0)
		return i18n::Fmt("mute.hud.cabinet.store", ItemName(m_state.hand.kind));
	switch (m_state.aim.kind) {
	case Aim::Kind::Item: return T("mute.hud.take");
	case Aim::Kind::Cart: return T(m_state.heldItem != 0 ? "mute.hud.cart.load" : m_state.carriedMate != 0 ? "mute.hud.cart.mate" : m_state.aim.id == kCartHandle ? "mute.hud.cart.push" : "mute.hud.cart.ride");
	case Aim::Kind::Nook: return T("mute.hud.nook");
	case Aim::Kind::Prop: return {};
	case Aim::Kind::Door: return m_locked || m_state.doorBlocker >= 0 || m_state.aimLocked ? std::string{} : T(m_state.aimDoorOpen ? "mute.hud.close" : "mute.hud.open");
	case Aim::Kind::Container:
		if (m_state.aimCabinet && m_state.aimInterior)
			return {};
		return m_locked ? std::string{} : T(m_state.aimStow ? "mute.hud.stow" : m_state.aimDoorOpen ? "mute.hud.close" : "mute.hud.open");
	case Aim::Kind::Rubble: return T("mute.hud.dig");
	case Aim::Kind::Teammate: return T("mute.hud.revive");
	case Aim::Kind::System: return AimFault().empty() ? T("mute.hud.mend") : std::string{};
	case Aim::Kind::Lift: return m_state.aimLocked || m_state.liftMoving ? std::string{} : T(m_state.aim.id == 0 ? "mute.hud.lift.ride" : "mute.hud.lift.call");
	case Aim::Kind::Button: return m_state.platformBusy || m_state.pendingCount == 0 ? std::string{} : T("mute.hud.platform.run");
	case Aim::Kind::FireAlarm: return m_state.fireAlarm ? std::string{} : T("mute.hud.fire_alarm.trigger");
	case Aim::Kind::Partner: return m_state.hand.id != 0 ? i18n::Fmt("mute.hud.give", ItemName(m_state.hand.kind)) : std::string{};
	case Aim::Kind::None: break;
	}
	return {};
}

std::string Hud::Where() const {
	const std::string room = T(std::string("mute.room.") + RoomName(m_state.whereRoom));
	const int up = m_state.whereStoreys;
	return up == 0 ? i18n::Fmt("mute.hud.where.here", room) : i18n::Fmt(up > 0 ? "mute.hud.where.up" : "mute.hud.where.down", room, std::abs(up));
}

std::string Hud::AimFault() const {
	using Reach = HudState::Reach;
	const HudState &h = m_state;
	if (h.aimWheelchair && h.heldItem != 0 && !h.wheelchairAccepts) {
		if (h.wheelchairCargo != 0)
			return T("mute.hud.wheelchair.busy");
		if (h.heldKg > kWheelchairMaxKg)
			return i18n::Fmt("mute.hud.wheelchair.heavy", int(kWheelchairMaxKg));
		return T("mute.hud.wheelchair.shape");
	}
	switch (h.aim.kind) {
	case Aim::Kind::Door:
		if (h.aimLocked)
			return i18n::Fmt("mute.hud.door.locked", Where());
		return h.doorBlocker >= 0 ? i18n::Fmt("mute.hud.door.stuck", PropName(PropKind(h.doorBlocker))) : std::string{};
	case Aim::Kind::Lift: return h.aimLocked ? i18n::Fmt("mute.hud.lift.dead", Where()) : h.liftMoving ? T("mute.hud.lift.moving") : std::string{};
	case Aim::Kind::Button: return h.platformBusy ? T("mute.hud.platform.busy") : h.pendingCount == 0 ? T("mute.hud.platform.empty") : std::string{};
	case Aim::Kind::System:
		if (!h.aimPowered)
			return i18n::Fmt("mute.hud.mend.power", Where());
		if (std::ranges::contains(h.aimReady, Reach::Missing))
			return T("mute.hud.mend.missing");
		if (!std::ranges::contains(h.aimReady, Reach::Hand)) // l'un des deux doit être l'outil choisi
			for (size_t i = 0; i < kToolSlots; ++i)
				if (h.tools[i].id != 0 && h.tools[i].uses > 0 && std::ranges::contains(h.aimTools, h.tools[i].kind))
					return i18n::Fmt("mute.hud.mend.hand", i + 1, ItemName(h.tools[i].kind));
		return std::ranges::contains(h.aimReady, Reach::Hand) ? std::string{} : T("mute.hud.mend.partner");
	default: return {};
	}
}

std::string Hud::BoxHint() const {
	const HudState &h = m_state;
	if (h.boxTools < 0)
		return {};
	const ItemKind kind = h.aim.kind == Aim::Kind::Item && h.boxTools >= 0 ? h.aimKind : h.heldKind;
	const int slots = int(BoxSlots(kind));
	if (const ToolView &tool = h.hand; tool.id != 0)
		return h.boxTools < slots ? i18n::Fmt("mute.hud.box.pack", ItemName(tool.kind)) : std::string{};
	return h.boxTools > 0 ? T("mute.hud.box.take") : std::string{};
}

bool Hud::Laden() const noexcept { return m_state.heldItem != 0 || m_state.carriedMate != 0 || m_state.pushing || m_state.riding || m_state.hauling || m_state.inside; }

std::string Hud::CartWeight() const { return i18n::Fmt("mute.hud.cart.weight", int(std::lround(m_state.cart.weight)), int(std::lround(m_state.cart.limit))); }

// ── Mise en page ─────────────────────────────────────────────────────────────

uint64_t Hud::Key() const {
	ui::Signature k;
	k.Add(i18n::I18n().Version()).Add(m_state.valid).Add(m_squad.size()).Add(int(m_state.mode));
	for (const Mate &m : m_squad)
		k.Add(m.id).Add(m.name);
	return k.value;
}

/// Poids du chargement : rouge quand le chariot n'accepte plus rien.
WidgetBuilder Hud::CartLine(bool detailed) const {
	const auto seen = [this] { return m_state.pushing || m_state.riding || (m_state.aim.kind == Aim::Kind::Cart && m_state.aim.id == kCartBed); }; // derrière lui, son écran suffit
	const auto full = [this] { return m_state.cart.full; };
	return ui::Row().Gap(9.f).AlignItems(ui::Align::Center).BindShown(seen).Children({
		Meter([this] { return m_state.cart.weight / std::max(1.f, m_state.cart.limit); }, [full] { return full() ? style::kRust : style::kAccent; }, 90.f, 4.f),
		ui::Text("").FontSize(12.f).BindText([this] { return CartWeight(); }).BindShown([full] { return !full(); }),
		ui::Text("").Class("rust").FontSize(12.f).BindText([this] { return CartWeight(); }).BindShown(full),
		ui::Text("").Class("dim").FontSize(12.f).BindText([this] { return i18n::Fmt("mute.hud.cart.items", m_state.cart.count, style::Number(m_state.cart.value)); }).BindShown([this, detailed] { return detailed && m_state.cart.count > 0; }),
	});
}

/// Les deux outils qu'attend l'installation visée, où ils sont, et l'avancement du travail.
WidgetBuilder Hud::RepairSheet() const {
	using Reach = HudState::Reach;
	const HudState &h = m_state;
	const auto seen = [&h] { return h.aim.kind == Aim::Kind::System; };
	WidgetBuilder sheet = ui::Column().Id("repair").Gap(6.f).AlignItems(ui::Align::Center).BindShown(seen);
	sheet.Child(ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return EffectText("effect", h.aimEffect); }));
	WidgetBuilder pair = ui::Row().Gap(22.f);
	for (size_t i = 0; i < 2; ++i) {
		const auto missing = [&h, i] { return h.aimReady[i] == Reach::Missing; };
		const auto place = [&h, i] {
			static constexpr std::array<const char *, 4> kWhere = {"mute.hud.mend.none", "mute.hud.mend.pocket", "mute.hud.mend.near", "mute.hud.mend.held"};
			return T(kWhere[size_t(h.aimReady[i])]);
		};
		pair.Child(ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
			ui::Custom([&h, i, missing](sdl3::Canvas &c, const sdl3::FRect &r) { DrawToolIcon(c, r, h.aimTools[i], missing() ? style::kRust : h.aimReady[i] == Reach::Hand ? style::kAccent : style::kText); }).Width(24.f).Height(24.f),
			ui::Column().Gap(1.f).Children({
				ui::Text("").FontSize(13.f).BindText([&h, i] { return ItemName(h.aimTools[i]); }),
				ui::Text("").Class("rust").FontSize(11.f).BindText(place).BindShown(missing),
				ui::Text("").Class("accent").FontSize(11.f).BindText(place).BindShown([missing] { return !missing(); }),
			}),
		}));
	}
	sheet.Child(std::move(pair));
	sheet.Child(Meter([&h] { return h.action; }, [] { return style::kAccent; }, 260.f, 6.f).BindShown([&h] { return h.action > 0.f; }));
	return sheet;
}

/// Outil en main séparé des quatre emplacements : les touches 1 à 4 échangent main et emplacement.
WidgetBuilder Hud::ToolBar() const {
	const HudState &h = m_state;
	WidgetBuilder slots = ui::Row().Gap(6.f);
	for (size_t i = 0; i < kToolSlots; ++i)
		slots.Child(ui::Custom([&h, i](sdl3::Canvas &c, const sdl3::FRect &r) {
			const ToolView &tool = h.tools[i];
			c.FillRect(r, sdl3::WithAlpha(style::kText, 14));
			if (tool.id == 0)
				return;
			const sdl3::Color color = tool.uses <= 0 ? style::kRust : style::kText;
			DrawToolIcon(c, {r.x + 13.f, r.y + 9.f, 24.f, 24.f}, tool.kind, color);
			for (int k = 0, most = ToolUses(tool.kind); k < most; ++k)
				c.FillRect({r.x + r.w * 0.5f + (float(k) - float(most) * 0.5f) * 7.f + 1.f, r.y + r.h - 9.f, 5.f, 3.f}, k < tool.uses ? color : sdl3::WithAlpha(style::kText, 40));
		}).Width(48.5f).Height(46.f));
	WidgetBuilder numbers = ui::Row().Gap(6.f);
	for (size_t i = 0; i < kToolSlots; ++i)
		numbers.Child(ui::Text(std::to_string(i + 1)).Class("dim").FontSize(10.f).TextAlign(ui::TextAlign::Center).Width(48.5f));
	const auto hand = [&h]() -> const ToolView & { return h.hand; };
	return ui::Column().Id("tools").Class("hud").Width(236.f).Padding(12.f).Gap(5.f).BindShown([&h] { return !h.downed; }).Children({
		ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
			ui::Custom([hand](sdl3::Canvas &c, const sdl3::FRect &r) {
				const ToolView &tool = hand();
				if (tool.id != 0)
					DrawToolIcon(c, r, tool.kind, tool.uses <= 0 ? style::kRust : style::kText);
				else {
					c.StrokeRect({r.x + 3.f, r.y + 3.f, r.w - 6.f, r.h - 6.f}, sdl3::WithAlpha(style::kText, 55));
					c.FillRect({r.x + 8.f, r.y + r.h * 0.5f - 1.f, r.w - 16.f, 2.f}, sdl3::WithAlpha(style::kText, 45));
				}
			}).Width(24.f).Height(24.f),
			ui::Text("").FontSize(13.f).Ellipsis().Grow().MinWidth(0.f).BindText([hand] { return hand().id != 0 ? ItemName(hand().kind) : T("mute.hud.hand.empty"); }),
			ui::Text("").Class("dim").FontSize(11.f).BindText([hand] { return hand().id != 0 ? UsesText(hand()) : std::string{}; }),
			Hint(KeyOf(GameAction::LetGo), [hand] { return hand().id != 0 ? T("mute.hud.let") : std::string{}; }),
		}),
		std::move(slots), std::move(numbers),
	});
}

std::string Hud::KeyOf(GameAction action) const {
	const ActionBinding &b = m_controls.actions[size_t(action)];
	for (const KeyChord &key : b.keys)
		if (!key.Empty())
			return KeyChordLabel(key, m_controls.layout);
	for (const PadElement element : b.pad)
		if (IsPadElement(element))
			return PadElementLabel(element);
	return PadElementLabel(PadElement::Invalid);
}

WidgetBuilder Hud::Build() {
	WidgetBuilder root = ui::Box().PassThrough();
	if (!m_state.valid)
		return root;
	const HudState &h = m_state;
	const auto mission = [this]() -> const net::MissionState & { return m_state.mission; };
	const auto up = [this] { return !m_state.downed; };
	const auto leaving = [this] { return m_state.mission.phase == net::kPhaseExtraction; };
	const auto whole = [](WidgetBuilder w) { return std::move(w.Position(ui::Position::Absolute).Left(0.f).Top(0.f).Width(ui::Length::Pct(100.f)).Height(ui::Length::Pct(100.f))); };

	root.Child(whole(ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &r) { DrawCentre(c, r); }).Id("centre")));

	// Quota et temps.
	root.Child(Pinned(ui::Column().Id("quota").Class("hud").Width(250.f).Padding(12.f).Gap(6.f).Top(18.f).Left(18.f), ui::Anchor::TopLeft).Children({
		ui::Row().AlignItems(ui::Align::End).Children({Small("mute.hud.quota"), ui::Spacer(), ui::Text("").FontSize(13.f).BindText([mission] { return style::Clock(mission().timeLimitSeconds - mission().elapsedSeconds); })}),
		ui::Text("").FontSize(19.f).BindText([mission] { return style::Number(mission().collected) + " / " + style::Number(mission().quota); }),
		Meter([mission] { return mission().quota > 0 ? float(mission().collected) / float(mission().quota) : 0.f; }, [mission] { return mission().collected >= mission().quota ? style::kAccent : style::kAmber; }, 226.f),
		ui::Text("").Class("dim").FontSize(12.f).BindText([mission] { return i18n::Fmt("mute.hud.round", int(mission().round), int(mission().rounds)); }).BindShown([mission] { return mission().rounds > 1; }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([mission] { return i18n::Fmt("mute.hud.objective", mission().extractedItems, mission().roundTarget > 0 ? mission().roundTarget : mission().requiredObjects, style::Number(mission().requiredObjects)); }).BindShown([mission] { return mission().totalObjects > 0; }),
		Meter([mission] { const float goal = mission().roundTarget > 0 ? float(mission().roundTarget) : float(mission().requiredObjects); return goal > 0.f ? float(mission().extractedItems) / goal : 0.f; }, [mission] { return mission().extractedItems >= (mission().roundTarget > 0 ? mission().roundTarget : mission().requiredObjects) ? style::kAccent : style::kAmber; }, 226.f, 4.f),
		ui::Text("").Class("amber").FontSize(12.f).BindText([&h] { return h.radar ? i18n::Fmt("mute.hud.radar.ping", int(std::lround(h.radarDistance))) : T("mute.hud.radar.pending"); }).BindShown([&h] { return h.mission.radar || h.mission.explored >= 40; }),
		ui::Text("").Class("dim").FontSize(11.f).BindText([mission] { return T(std::string("mute.lunar.") + LunarPhaseName(mission().lunarPhase)); }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([mission] { return i18n::Fmt("mute.hud.tally", mission().extractedItems, mission().brokenItems); }),
		ui::Text("").Class("amber").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.pending", h.pendingCount, style::Number(h.pendingValue)); }).BindShown([&h] { return h.pendingCount > 0; }),
	}));

	// Camion : cap, distance, étage.
	root.Child(Pinned(ui::Column().Id("compass").Width(380.f).Top(14.f).AlignItems(ui::Align::Center).Gap(2.f), ui::Anchor::Top).Children({
		ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &r) { DrawCompass(c, r); }).Width(380.f).Height(24.f),
		ui::Text("").FontSize(13.f).TextAlign(ui::TextAlign::Center).Width(380.f).BindText([&h] {
			if (h.inExtraction)
				return T("mute.hud.truck.here");
			const std::string far = i18n::Fmt("mute.hud.truck", int(std::lround(h.extractionDistance)));
			if (h.extractionStoreys == 0)
				return far;
			return far + " · " + i18n::Fmt(h.extractionStoreys > 0 ? "mute.hud.down" : "mute.hud.up", std::abs(h.extractionStoreys));
		}),
		ui::Column().Class("alarm").Padding(math::Sides{16.f, 7.f, 16.f, 9.f}).Gap(6.f).Margin(math::Sides{0.f, 8.f, 0.f, 0.f}).AlignItems(ui::Align::Center).BindShown(leaving).Children({
			ui::Text("").FontSize(14.f).BindText([&h] { return T(h.inExtraction ? "mute.hud.leaving.wait" : "mute.hud.leaving"); }),
			Meter([mission] { return mission().evacuation; }, [] { return style::kText; }, 260.f, 4.f),
		}),
		ui::Column().Class("alarm").Padding(math::Sides{12.f, 6.f, 12.f, 8.f}).Gap(4.f).Margin(math::Sides{0.f, 6.f, 0.f, 0.f}).AlignItems(ui::Align::Center).BindShown([&h] { return h.fireAlarm; }).Children({
			ui::Text("").FontSize(13.f).BindText([&h] { return i18n::Fmt("mute.hud.fire_alarm.banner", style::Clock(h.fireAlarmRemaining)); }),
			ui::Text("").Class("dim").FontSize(11.f).BindText([&h] { return T(h.sprinklers ? "mute.hud.fire_alarm.sprinklers" : "mute.hud.fire_alarm.silent"); }),
		}),
	}));

	// Escouade.
	if (!m_squad.empty()) {
		WidgetBuilder squad = Pinned(ui::Column().Id("squad").Class("hud").Width(236.f).Padding(10.f).Gap(7.f).Top(18.f).Right(18.f), ui::Anchor::TopRight);
		for (size_t i = 0; i < m_squad.size(); ++i) {
			const auto mate = [this, i]() -> const Mate & {
				static const Mate none;
				return i < m_squad.size() ? m_squad[i] : none;
			};
			squad.Child(ui::Row().Gap(8.f).Height(20.f).AlignItems(ui::Align::Center).Children({
				Icon(MI::MIC).Class("accent").BindShown([mate] { return mate().speaking && !mate().radio; }), Icon(MI::RADIO).Class("amber").BindShown([mate] { return mate().speaking && mate().radio; }),
				Icon(MI::HEART_BROKEN).Class("rust").BindShown([mate] { return mate().downed && !mate().speaking; }), Icon(MI::PERSON).Class("dim").BindShown([mate] { return !mate().downed && !mate().speaking; }),
				ui::Text(m_squad[i].name).FontSize(13.f).Ellipsis().Grow().MinWidth(0.f),
				ui::Text("").Class("rust").FontSize(12.f).BindText([] { return T("mute.hud.down.short"); }).BindShown([mate] { return mate().downed; }),
				ui::Text("").Class("dim").FontSize(12.f).BindText([mate] { return std::format("{} m", int(std::lround(mate().distance))); }),
			}));
		}
		root.Child(std::move(squad));
	}

	// Objet visé, sous le réticule : une plaque, lisible aussi sur un objet éclairé.
	WidgetBuilder aim = ui::Column().Class("hud").Padding(math::Sides{14.f, 8.f, 14.f, 9.f}).AlignItems(ui::Align::Center).Gap(6.f).Children({
		ui::Text("").FontSize(15.f).BindText([this] { return AimName(); }),
		RepairSheet(),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.pending", h.pendingCount, style::Number(h.pendingValue)); }).BindShown([&h] { return h.aim.kind == Aim::Kind::Button && h.pendingCount > 0; }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return UsesText({1, h.aimKind, h.aimIntegrity, int(std::ceil(h.aimIntegrity * 0.01f * float(ToolUses(h.aimKind)) - 0.01f))}); }).BindShown([&h] { return h.aim.kind == Aim::Kind::Item && IsTool(h.aimKind); }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.box", h.boxTools, int(BoxSlots(h.aim.kind == Aim::Kind::Item ? h.aimKind : h.heldKind))); }).BindShown([&h] { return h.aim.kind == Aim::Kind::Item && h.boxTools >= 0; }),
		ui::Row().Gap(9.f).AlignItems(ui::Align::Center).BindShown([&h] { return h.aim.kind == Aim::Kind::Item && !IsTool(h.aimKind); }).Children({
			Meter([&h] { return h.aimIntegrity / 100.f; }, [&h] { return style::Gauge(1.f - h.aimIntegrity / 100.f); }, 90.f, 4.f), ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return T(IntegrityLabel(h.aimIntegrity)); }),
			ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return std::format("{:.3g} kg", double(h.aimKg)); }),
		}),
		ui::Text("").Class("amber").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.needs", h.aimNeeds); }).BindShown([&h] { return h.aim.kind == Aim::Kind::Item && h.aimNeeds > 1; }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return T(h.aimTelevisionPlugged ? "mute.hud.tv.plugged" : "mute.hud.tv.unplugged"); }).BindShown([&h] { return h.aim.kind == Aim::Kind::Item && (h.aimKind == ItemKind::Television || h.aimKind == ItemKind::TVBox || h.aimKind == ItemKind::DVDPlayer); }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return T(h.aimPhoneOffHook ? "mute.hud.phone.offhook" : "mute.hud.phone.onhook"); }).BindShown([&h] { return h.aim.kind == Aim::Kind::Item && h.aimKind == ItemKind::CordedPhone; }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.wheelchair.state", int(std::lround(h.wheelchairLoadKg)), int(kWheelchairMaxKg)); }).BindShown([&h] { return h.aimWheelchair; }),
		Meter([&h] { return h.tearProgress; }, [] { return style::kAccent; }, 180.f, 5.f).BindShown([&h] { return h.tearProgress > 0.f; }),
		ui::Text("").Class("amber").FontSize(12.f).BindText([&h] { return T(h.wheelchairAccepts ? "mute.hud.wheelchair.ok" : "mute.hud.wheelchair.shape"); }).BindShown([&h] { return h.aimWheelchair && h.heldItem != 0 && !h.wheelchairAccepts; }),
		CartLine(true),
		ui::Text("").Class("rust").FontSize(12.f).WordWrap().TextAlign(ui::TextAlign::Center).Width(370.f).BindText([this] { return AimFault(); }).BindShown([this] { return !AimFault().empty(); }),
		ui::Row().Gap(18.f).Children({Hint(KeyOf(GameAction::Interact), [this] { return AimHint(); }), Hint(KeyOf(GameAction::Grab), [this, &h] { return h.boxTools >= 0 ? BoxHint() : !h.aimMovable ? std::string{} : h.aim.kind == Aim::Kind::Item ? i18n::Fmt("mute.hud.move.this", PropName(h.movable)) : T("mute.hud.move"); })}),
	});
	root.Child(Pinned(ui::Column().Id("aim").Width(420.f).Top(ui::Length::Pct(58.f)).AlignItems(ui::Align::Center), ui::Anchor::Top)
				   .BindShown([this] { return !m_state.downed && !Laden() && m_state.aim.kind != Aim::Kind::None; })
				   .Child(std::move(aim)));
	root.Child(Pinned(Hint(KeyOf(GameAction::Interact), [this] { return Laden() && UsableLaden(m_state.aim.kind) ? AimHint() : std::string{}; }).Top(ui::Length::Pct(56.f)), ui::Anchor::Top));

	// Objet porté.
	root.Child(Pinned(ui::Column().Id("held").Class("hud").Width(330.f).Padding(12.f).Gap(7.f).Bottom(18.f), ui::Anchor::Bottom).BindShown([this] { return !m_state.downed && m_state.heldItem != 0; }).Children({
		ui::Row().AlignItems(ui::Align::End).Children({ui::Text("").FontSize(16.f).BindText([&h] { return ItemName(h.heldKind); }), ui::Spacer(), ui::Text("").FontSize(16.f).BindText([&h] { return style::Number(h.heldValue); })}),
		ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
			Meter([&h] { return h.heldIntegrity / 100.f; }, [&h] { return style::Gauge(1.f - h.heldIntegrity / 100.f); }, 200.f), ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return T(IntegrityLabel(h.heldIntegrity)); }),
		}),
		ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
			ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return std::format("{:.3g} kg", double(h.heldKg)); }),
			ui::Text("").Class("amber").FontSize(12.f).BindText([&h] { return i18n::Fmt(h.heldHands < h.heldNeeds ? "mute.hud.hands.wait" : "mute.hud.hands", h.heldHands, h.heldNeeds); }).BindShown([&h] { return h.heldNeeds > 1; }),
		}),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.box", h.boxTools, int(BoxSlots(h.aim.kind == Aim::Kind::Item ? h.aimKind : h.heldKind))); }).BindShown([&h] { return h.boxTools >= 0; }),
		Hint(KeyOf(GameAction::Grab), [this] { return BoxHint(); }),
		ui::Row().Gap(18.f).Children({Hint(KeyOf(GameAction::Interact), [&h] { return UsableLaden(h.aim.kind) ? std::string{} : T(h.heldHands < h.heldNeeds ? "mute.hud.let" : "mute.hud.put"); }), Hint(KeyOf(GameAction::Throw), [&h] { return h.heldNeeds > 1 ? std::string{} : T("mute.hud.throw"); })}),
	}));

	// Chariot en main.
	root.Child(Pinned(ui::Row().Id("cart").Class("hud").Padding(12.f).Gap(16.f).AlignItems(ui::Align::Center).Bottom(18.f), ui::Anchor::Bottom).BindShown([this] { return !m_state.downed && (m_state.pushing || m_state.riding); }).Children({
		CartLine(false),
		Hint(KeyOf(GameAction::Interact), [&h] { return T(h.riding ? "mute.hud.cart.leave" : "mute.hud.let"); }),
	}));

	// Meuble traîné.
	root.Child(Pinned(ui::Column().Id("haul").Class("hud").Width(330.f).Padding(12.f).Gap(7.f).Bottom(18.f), ui::Anchor::Bottom).BindShown([this] { return !m_state.downed && m_state.hauling; }).Children({
		ui::Row().AlignItems(ui::Align::End).Children({ui::Text("").FontSize(16.f).BindText([&h] { return PropName(h.hauled); }), ui::Spacer(), ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return std::format("{} kg", int(std::lround(h.hauledKg))); })}),
		ui::Row().Gap(18.f).Children({Hint(KeyOf(GameAction::Grab), [] { return T("mute.hud.let"); }), Hint(KeyOf(GameAction::Throw), [] { return T("mute.hud.turn"); })}),
	}));

	// Caché dans un meuble.
	root.Child(Pinned(ui::Column().Id("nook").Class("hud").Padding(12.f).Gap(7.f).AlignItems(ui::Align::Center).Bottom(18.f), ui::Anchor::Bottom).BindShown([this] { return !m_state.downed && m_state.inside && !m_state.inPhoneBooth; }).Children({
		ui::Text("").FontSize(15.f).BindText([&h] { return i18n::Fmt(h.hidden ? "mute.hud.nook.in" : h.lamp ? "mute.hud.nook.lamp" : "mute.hud.nook.seen", PropName(h.shelter)); }),
		Hint(KeyOf(GameAction::Interact), [] { return T("mute.hud.nook.out"); }),
	}));

	// Cabine téléphonique : appel, sonnerie, conversation.
	root.Child(Pinned(ui::Column().Id("phone").Class("hud").Width(330.f).Padding(12.f).Gap(5.f).AlignItems(ui::Align::Center).Bottom(18.f), ui::Anchor::Bottom).BindShown([this] { return !m_state.downed && m_state.inPhoneBooth; }).Children({
		ui::Text("").FontSize(15.f).BindText([&h] {
			switch (h.phoneState) {
			case PhoneState::Calling: return T("mute.hud.phone.calling");
			case PhoneState::Ringing: return T("mute.hud.phone.ringing");
			case PhoneState::Connected: return T("mute.hud.phone.connected");
			default: return T("mute.hud.phone.idle");
			}
		}),
		Hint(KeyOf(GameAction::Grab), [&h] {
			if (h.phoneState == PhoneState::Idle) return T("mute.hud.phone.call");
			if (h.phoneState == PhoneState::Ringing) return T("mute.hud.phone.answer");
			return T("mute.hud.phone.hangup");
		}),
		Hint(KeyOf(GameAction::Interact), [] { return T("mute.hud.phone.leave"); }),
	}));

	// Coéquipier transporté.
	root.Child(Pinned(ui::Column().Id("mate").Class("hud").Width(330.f).Padding(12.f).Gap(7.f).Bottom(18.f), ui::Anchor::Bottom).BindShown([this] { return !m_state.downed && m_state.carriedMate != 0; }).Children({
		ui::Text("").FontSize(16.f).BindText([this] { return i18n::Fmt("mute.hud.mate", m_mateName); }),
		ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return T(h.repair > 0.f ? "mute.hud.repair" : "mute.hud.mate.bring"); }),
		Meter([&h] { return h.repair; }, [] { return style::kAccent; }, 306.f, 4.f).BindShown([&h] { return h.repair > 0.f; }),
		Hint(KeyOf(GameAction::Interact), [&h] { return h.aim.kind == Aim::Kind::Cart ? std::string{} : T("mute.hud.put"); }),
	}));

	// Bruit et micro.
	root.Child(Pinned(ui::Column().Id("noise").Class("hud").Width(290.f).Padding(12.f).Gap(9.f).Bottom(18.f).Left(18.f), ui::Anchor::BottomLeft).Children({
		ui::Row().AlignItems(ui::Align::Center).Gap(8.f).Children({
			Small("mute.hud.noise"), ui::Text("").FontSize(12.f).BindText([this] { return m_noise < 1.f ? std::string("–") : std::format("{} dB", int(std::lround(m_noise))); }), ui::Spacer(),
			ui::Text("").Class("rust").FontSize(12.f).BindText([] { return T("mute.hud.heard"); }).BindShown([&h] { return h.noiseWarning; }),
		}),
		ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &r) { DrawNoise(c, r); }).Height(12.f),
		ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
			Icon(MI::MIC).Class("accent").BindShown([this] { return m_mic.talking && !m_mic.radio; }), Icon(MI::RADIO).Class("amber").BindShown([this] { return m_mic.talking && m_mic.radio; }),
			Icon(MI::MIC).Class("dim").BindShown([this] { return m_mic.open && !m_mic.talking; }), Icon(MI::MIC_OFF).Class("dim").BindShown([this] { return !m_mic.open; }),
			ui::Text("").Class("dim").FontSize(12.f).BindText([this] {
				if (!m_mic.open)
					return T("mute.hud.mic.off");
				return m_mic.talking ? T(m_mic.radio ? "mute.hud.mic.radio" : "mute.hud.mic.live") : T("mute.hud.mic.idle");
			}),
			ui::Spacer(), Meter([this] { return m_mic.open ? (m_mic.db + 70.f) / 70.f : 0.f; }, [this] { return m_mic.talking ? style::kAccent : style::kDim; }, 80.f, 4.f),
		}),
	}));

	// Outils, puis machine : santé, énergie, posture.
	root.Child(Pinned(ui::Column().Gap(8.f).Bottom(18.f).Right(18.f), ui::Anchor::BottomRight).Child(ToolBar()).Child(ui::Column().Id("body").Class("hud").Width(236.f).Padding(12.f).Gap(8.f).Children({
		ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({Small("mute.hud.health").Width(66.f), Meter([&h] { return h.health / 100.f; }, [&h] { return style::Gauge(1.f - h.health / 100.f); }, 136.f)}),
		ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({Small("mute.hud.stamina").Width(66.f), Meter([&h] { return h.stamina / 100.f; }, [&h] { return h.stamina < 25.f ? style::kAmber : style::kText; }, 136.f)}),
		ui::Row().Gap(10.f).Height(18.f).AlignItems(ui::Align::Center).Children({
			Icon(MI::FLASHLIGHT_ON).Class("amber").BindShown([&h] { return h.lamp; }), Icon(MI::VISIBILITY_OFF).Class("accent").BindShown([&h] { return h.hidden; }),
			ui::Text("").FontSize(12.f).BindText([&h] { return h.hidden ? T("mute.hud.hidden") : h.crouching ? T("mute.hud.crouched") : std::string{}; }), ui::Spacer(),
			ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return h.mode == GameMode::Solo ? i18n::Fmt("mute.hud.spares", h.spares) : std::string{}; }),
		}),
	})));

	// Caisse à outils portative ouverte : liste des six emplacements, icône, nom et usure.
	{
		WidgetBuilder chest = Pinned(ui::Column().Id("chest").Class("hud").Width(320.f).Padding(12.f).Gap(5.f), ui::Anchor::Center)
								  .BindShown([&h] { return !h.downed && h.chestOpen; });
		chest.Child(ui::Row().AlignItems(ui::Align::Center).Children({
			ui::Text("").FontSize(15.f).BindText([&h] { return T("mute.hud.chest.title"); }),
			ui::Spacer(), ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.box", h.chestCount, int(kToolChestSlots)); }),
		}));
		for (size_t i = 0; i < kToolChestSlots; ++i) {
			const auto tool = [this, i]() -> const ToolView * { return i < kToolChestSlots && int(i) < m_state.chestCount ? &m_state.chestTools[i] : nullptr; };
			WidgetBuilder row = ui::Row().Height(30.f).Gap(8.f).AlignItems(ui::Align::Center).Padding(math::Sides{4.f, 1.f, 4.f, 1.f}).Cursor(sdl3::SystemCursor::POINTER)
									.BindShown([tool] { return tool() != nullptr; });
			row.Children({
				ui::Custom([tool](sdl3::Canvas &c, const sdl3::FRect &r) { if (const ToolView *t = tool()) DrawToolIcon(c, r, t->kind, t->uses <= 0 ? style::kRust : style::kText); }).Width(24.f).Height(24.f),
				ui::Text("").FontSize(13.f).Grow().BindText([tool] { return tool() ? ItemName(tool()->kind) : std::string{}; }),
				ui::Text("").Class("dim").FontSize(11.f).BindText([tool] { return tool() ? UsesText(*tool()) : std::string{}; }),
			});
			row.OnClick([this, tool] {
				if (const ToolView *t = tool(); t && onChestTake)
					onChestTake(m_state.chestBox, t->id);
			});
			row.OnMouseEvent([this](const ui::PointerEvent &ev) {
				if (ev.kind == ui::PointerEvent::Kind::Click && ev.button == sdl3::MouseButton::Right && onChestDeposit)
					onChestDeposit(m_state.chestBox);
			});
			chest.Child(std::move(row));
		}
		chest.Child(ui::Text("").Class("dim").FontSize(11.f).BindText([this] { return T("mute.hud.chest.hint"); }));
		root.Child(std::move(chest));
	}
	// Armoire à outils visée : quatre emplacements et leur contenu.
	{
		WidgetBuilder cabinet = Pinned(ui::Column().Id("cabinet").Class("hud").Width(292.f).Padding(12.f).Gap(5.f), ui::Anchor::Right)
									.BindShown([&h] { return !h.downed && h.aimCabinet && !h.chestOpen; });
		cabinet.Child(ui::Row().AlignItems(ui::Align::Center).Children({
			ui::Text("").FontSize(15.f).BindText([&h] { return T("mute.hud.cabinet.title"); }),
			ui::Spacer(), ui::Text("").Class("dim").FontSize(12.f).BindText([&h] { return i18n::Fmt("mute.hud.box", h.cabinetUsed, 4); }),
		}));
		for (size_t i = 0; i < 4; ++i) {
			const auto tool = [this, i]() -> const ToolView * { return i < 4 && m_state.cabinetTools[i].id != 0 ? &m_state.cabinetTools[i] : nullptr; };
			cabinet.Child(ui::Row().Height(30.f).Gap(8.f).AlignItems(ui::Align::Center).Padding(math::Sides{4.f, 1.f, 4.f, 1.f}).Children({
				ui::Custom([i, tool](sdl3::Canvas &c, const sdl3::FRect &r) {
					if (const ToolView *t = tool())
						DrawToolIcon(c, r, t->kind, t->uses <= 0 ? style::kRust : style::kText);
					else
						c.FillRect({r.x + 6.f, r.y + 6.f, r.w - 12.f, r.h - 12.f}, sdl3::WithAlpha(style::kText, 28));
				}).Width(24.f).Height(24.f),
				ui::Text("").FontSize(13.f).Grow().BindText([tool] { return tool() ? ItemName(tool()->kind) : T("mute.hud.cabinet.empty"); }),
				ui::Text("").Class("dim").FontSize(11.f).BindText([tool] { return tool() ? UsesText(*tool()) : std::string{}; }),
			}));
		}
		root.Child(std::move(cabinet));
	}

	// Sous-titres.
	WidgetBuilder captions = Pinned(ui::Column().Id("captions").Width(460.f).Bottom(136.f).Gap(4.f).AlignItems(ui::Align::Center), ui::Anchor::Bottom);
	for (size_t i = 0; i < kSubtitles; ++i) {
		const auto line = [this, i]() -> const Subtitle * { // en visant quelque chose, les deux derniers suffisent : ils ne couvrent pas l'invite
			const size_t most = m_state.aim.kind != Aim::Kind::None ? 2 : kSubtitles, first = m_subtitles.size() - std::min(m_subtitles.size(), most);
			return first + i < m_subtitles.size() ? &m_subtitles[first + i] : nullptr;
		};
		captions.Child(ui::Row().Class("hud").Padding(math::Sides{12.f, 4.f, 12.f, 4.f}).Gap(9.f).AlignItems(ui::Align::Center).BindShown([line] { return line() != nullptr; }).Children({
			ui::Custom([line](sdl3::Canvas &c, const sdl3::FRect &r) {
				const Subtitle *s = line();
				if (!s || s->here)
					return;
				const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f, sn = std::sin(s->angle), cs = std::cos(s->angle);
				const auto px = [&](float a, float b) { return x + a * cs + b * sn; };
				const auto py = [&](float a, float b) { return y + a * sn - b * cs; };
				c.FillTriangle(px(0.f, 7.f), py(0.f, 7.f), px(-5.f, -5.f), py(-5.f, -5.f), px(5.f, -5.f), py(5.f, -5.f), style::kAmber);
			}).Width(16.f).Height(16.f),
			ui::Text("").FontSize(14.f).BindText([line] { return line() ? line()->text : std::string{}; }),
		}));
	}
	root.Child(std::move(captions));

	// Message bref.
	root.Child(Pinned(ui::Row().Id("message").Class("hud").Padding(math::Sides{18.f, 8.f, 18.f, 8.f}).Top(ui::Length::Pct(24.f)), ui::Anchor::Top).BindShown([this, up] { return m_messageLeft > 0.f && up(); }).Children({
		ui::Text("").FontSize(16.f).BindText([this] { return m_message; }),
	}));

	// Hors service.
	root.Child(whole(ui::Column().Id("downed").Background({40, 8, 5, 120}).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Gap(12.f)).BindShown([this] { return m_state.downed; }).Children({
		ui::Text("mute.hud.offline").FontSize(38.f),
		ui::Text("").FontSize(15.f).BindText([&h] {
			if (h.reboot > 0.f)
				return i18n::Fmt("mute.hud.reboot", int(std::ceil(h.reboot)));
			if (h.repair > 0.f)
				return T("mute.hud.repair");
			return T(h.carried ? "mute.hud.carried" : h.standing > 0 ? "mute.hud.rescue" : "mute.hud.lost");
		}),
		Meter([&h] { return h.repair; }, [] { return style::kAccent; }, 260.f, 4.f).BindShown([&h] { return h.repair > 0.f; }),
	}));
	return root;
}

} // namespace mute
