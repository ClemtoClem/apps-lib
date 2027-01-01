// Plateforme du camion : un bouton la met en route, elle enlève ce qui se trouve dessus et rien d'autre.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kEvery = 0.16f;		  ///< entre deux objets enlevés (s)
constexpr float kEnding = 1.2f;		  ///< retour au repos (s)
constexpr float kCartMargin = 0.35f;  ///< le chariot compte s'il est garé dessus, même un peu de travers
constexpr float kPlatformDb = 58.f;

} // namespace

std::vector<uint16_t> MissionSimulation::Impl::OnPlatform(size_t point) const {
	std::vector<uint16_t> out;
	if (point >= level.ExtractionPointCount())
		return out;
	const bool parked = point == 0 && level.InExtraction(cart.position, kCartMargin) && cart.speed < 0.9f; // ses passagers, eux, restent à bord
	Each<ItemC>(items, [&](uint16_t id, const TransformC &t, const physics::Body &, const ItemC &ic) {
		if (ItemDef(ic.kind).baseValue == 0 || ic.integrity <= 0.f)
			return;
		const bool lying = ic.state == net::kItemWorld && ic.carriers.empty() && ic.riding < 0 && level.InExtractionAt(t.position, point);
		if (lying || (ic.state == net::kItemStored && parked))
			out.push_back(id);
	});
	return out;
}

bool MissionSimulation::Impl::RunPlatform(uint16_t playerId, size_t point) {
	if (!Active() || point >= level.ExtractionPointCount())
		return false;
	PlatformState &state = point == 0 ? platform : extraPlatforms[point - 1];
	if (state.clock >= 0.f)
		return false;
	const std::vector<uint16_t> load = OnPlatform(point);
	const FVector3 center = level.ExtractionCenter(point), console = level.ExtractionConsole(point);
	const FVector3 at = console + FVector3{0.f, 1.05f, 0.f};
	if (load.empty()) {
		MakeNoise(audio::NoiseSourceKind::Other, at, 44.f, 0.3f, 4000.f, playerId);
		Emit(SimEvent::Type::PlatformEmpty, at, 44.f).player = playerId;
		return false;
	}
	state = {0.f, kPlatformRun, 0.f, playerId};
	// Les paliers de campagne rendent les extractions plus bruyantes ; un point secondaire non sûr
	// réveille tout le voisinage.
	const float db = kPlatformDb + std::min(18.f, 2.f * float(setup.campaignLevel)) + (point > 0 && !level.extraExtractions[point - 1].safe ? 5.f : 0.f);
	MakeNoise(audio::NoiseSourceKind::Machine, center + FVector3{0.f, 0.4f, 0.f}, db, kPlatformRun + kEvery * float(load.size()) + kEnding * 0.5f, 2600.f, playerId);
	SimEvent &ev = Emit(point == 0 ? SimEvent::Type::PlatformStart : SimEvent::Type::ExtractionPoint, center + FVector3{0.f, 0.1f, 0.f}, db);
	ev.player = playerId;
	ev.subject = uint16_t(load.size());
	ev.kind = uint8_t(std::min<size_t>(point, 255));
	float value = 0.f;
	for (const uint16_t id : load) {
		const ItemC &ic = *Of<ItemC>(items, id);
		value += float(CurrentValue(ItemDef(ic.kind), ic.integrity));
	}
	ev.value = value;
	return true;
}

void MissionSimulation::Impl::UpdateOnePlatform(PlatformState &state, size_t point, float dt) {
	if (state.clock < 0.f)
		return;
	state.clock += dt;
	if (state.ending > 0.f) {
		if ((state.ending -= dt) <= 0.f)
			state = {};
		return;
	}
	if ((state.next -= dt) > 0.f)
		return;
	state.next = kEvery;
	const std::vector<uint16_t> load = OnPlatform(point); // ce qui y est encore : on peut se raviser
	if (load.empty()) {
		state.ending = kEnding;
		return;
	}
	if (Of<ItemC>(items, load.front())->state == net::kItemStored)
		Unload(load.front());
	Extract(load.front());
}

void MissionSimulation::Impl::UpdatePlatform(float dt) {
	UpdateOnePlatform(platform, 0, dt);
	for (size_t i = 0; i < extraPlatforms.size(); ++i)
		UpdateOnePlatform(extraPlatforms[i], i + 1, dt);
}

PlatformView MissionSimulation::Platform() const { return ExtractionPoint(0); }

PlatformView MissionSimulation::ExtractionPoint(size_t index) const {
	const Impl &im = *m_impl;
	if (index >= im.level.ExtractionPointCount())
		return {};
	const PlatformState &state = index == 0 ? im.platform : im.extraPlatforms[index - 1];
	PlatformView v{im.level.ExtractionCenter(index), im.level.ExtractionHalf(index), im.level.ExtractionConsole(index), state.clock, state.clock >= 0.f, 0, 0};
	for (const uint16_t id : im.OnPlatform(index)) {
		const ItemC &ic = *im.Of<ItemC>(im.items, id);
		++v.count;
		v.value += CurrentValue(ItemDef(ic.kind), ic.integrity);
	}
	return v;
}

size_t MissionSimulation::ExtractionPointCount() const noexcept { return m_impl->level.ExtractionPointCount(); }
bool MissionSimulation::StartPlatform(uint16_t playerId, size_t point) { return m_impl->RunPlatform(playerId, point); }

} // namespace mute
