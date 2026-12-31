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

std::vector<uint16_t> MissionSimulation::Impl::OnPlatform() const {
	std::vector<uint16_t> out;
	const bool parked = level.InExtraction(cart.position, kCartMargin) && cart.speed < 0.9f; // ses passagers, eux, restent à bord
	Each<ItemC>(items, [&](uint16_t id, const TransformC &t, const physics::Body &, const ItemC &ic) {
		if (ItemDef(ic.kind).baseValue == 0 || ic.integrity <= 0.f)
			return;
		const bool lying = ic.state == net::kItemWorld && ic.carriers.empty() && ic.riding < 0 && level.InExtraction(t.position);
		if (lying || (ic.state == net::kItemStored && parked))
			out.push_back(id);
	});
	return out;
}

bool MissionSimulation::Impl::RunPlatform(uint16_t playerId) {
	if (!Active() || platform.clock >= 0.f)
		return false;
	const std::vector<uint16_t> load = OnPlatform();
	const FVector3 at = level.console + FVector3{0.f, 1.05f, 0.f};
	if (load.empty()) {
		MakeNoise(audio::NoiseSourceKind::Other, at, 44.f, 0.3f, 4000.f, playerId);
		Emit(SimEvent::Type::PlatformEmpty, at, 44.f).player = playerId;
		return false;
	}
	platform = {0.f, kPlatformRun, 0.f, playerId};
	MakeNoise(audio::NoiseSourceKind::Machine, level.extractionCenter + FVector3{0.f, 0.4f, 0.f}, kPlatformDb, kPlatformRun + kEvery * float(load.size()) + kEnding * 0.5f, 2600.f, playerId);
	SimEvent &ev = Emit(SimEvent::Type::PlatformStart, level.extractionCenter + FVector3{0.f, 0.1f, 0.f}, kPlatformDb);
	ev.player = playerId;
	ev.subject = uint16_t(load.size());
	float value = 0.f;
	for (const uint16_t id : load) {
		const ItemC &ic = *Of<ItemC>(items, id);
		value += float(CurrentValue(ItemDef(ic.kind), ic.integrity));
	}
	ev.value = value;
	return true;
}

void MissionSimulation::Impl::UpdatePlatform(float dt) {
	if (platform.clock < 0.f)
		return;
	platform.clock += dt;
	if (platform.ending > 0.f) {
		if ((platform.ending -= dt) <= 0.f)
			platform = {};
		return;
	}
	if ((platform.next -= dt) > 0.f)
		return;
	platform.next = kEvery;
	const std::vector<uint16_t> load = OnPlatform(); // ce qui y est encore : on peut se raviser
	if (load.empty()) {
		platform.ending = kEnding;
		return;
	}
	if (Of<ItemC>(items, load.front())->state == net::kItemStored)
		Unload(load.front());
	Extract(load.front());
}

PlatformView MissionSimulation::Platform() const {
	const Impl &im = *m_impl;
	PlatformView v{im.level.extractionCenter, im.level.extractionHalf, im.level.console, im.platform.clock, im.platform.clock >= 0.f, 0, 0};
	for (const uint16_t id : im.OnPlatform()) {
		const ItemC &ic = *im.Of<ItemC>(im.items, id);
		++v.count;
		v.value += CurrentValue(ItemDef(ic.kind), ic.integrity);
	}
	return v;
}

bool MissionSimulation::StartPlatform(uint16_t playerId) { return m_impl->RunPlatform(playerId); }

} // namespace mute
