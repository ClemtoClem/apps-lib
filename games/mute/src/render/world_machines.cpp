// Définitions de mute/render/world_view.hpp : installations, monte-charge, eau du sous-sol, plateforme
#include <algorithm>
#include <array>
#include <cmath>

#include "mute/core/props.hpp"
#include "mute/render/world_view.hpp"

namespace mute {

namespace {

using math::FMatrix4;
using math::FVector4;

constexpr uint32_t kRed = 0xff3a28, kAmber = 0xffae3a, kGreen = 0x36d07a, kBeam = 0x7fd8e8;
constexpr float kGhostLife = 1.f; ///< montée d'un objet enlevé (s)
constexpr FVector4 kWhite{1.f, 1.f, 1.f, 1.f};

FMatrix4 Yaw(float angle) { return FMatrix4::Rotation({0.f, 1.f, 0.f}, angle); }

/// Chiffres d'un afficheur : sept rangées de cinq points, de haut en bas.
std::array<uint8_t, 7> Glyph(char c) {
	switch (c) {
	case '0': return {14, 17, 19, 21, 25, 17, 14};
	case '1': return {4, 12, 4, 4, 4, 4, 14};
	case '2': return {14, 17, 1, 2, 4, 8, 31};
	case '3': return {31, 2, 4, 2, 1, 17, 14};
	case '4': return {2, 6, 10, 18, 31, 2, 2};
	case '5': return {31, 16, 30, 1, 1, 17, 14};
	case '6': return {6, 8, 16, 30, 17, 17, 14};
	case '7': return {31, 1, 2, 4, 8, 8, 8};
	case '8': return {14, 17, 17, 14, 17, 17, 14};
	case '9': return {14, 17, 17, 15, 1, 2, 12};
	case '/': return {1, 1, 2, 4, 8, 16, 16};
	case '$': return {4, 15, 20, 14, 5, 30, 4};
	case 'k': return {16, 16, 18, 20, 24, 20, 18};
	case 'g': return {0, 0, 15, 17, 15, 1, 14};
	case 'x': return {0, 0, 17, 10, 4, 10, 17};
	default: return {};
	}
}

/// Lumière sans ombre, translucide sous 1.
sdl3::Material Light(uint32_t color, float strength, float opacity = 1.f) {
	sdl3::Material m = sdl3::Material::Emissive(sdl3::Srgb(color), strength);
	m.opacity = opacity;
	m.castShadow = m.receiveShadow = false;
	return m;
}

} // namespace

std::string WorldView::Money(uint32_t value) {
	std::string out = std::to_string(value);
	for (size_t i = out.size(); i > 3; i -= 3)
		out.insert(i - 3, " ");
	return out + " $";
}

void WorldView::DrawText(const FMatrix4 &screen, const std::string &text, float y, float most, float width, uint32_t color) {
	const float pitch = std::min(most, width / float(text.size() * 6 - 1));
	std::vector<sdl3::MeshInstance> dots;
	for (size_t i = 0; i < text.size(); ++i) {
		const auto rows = Glyph(text[i]);
		for (int row = 0; row < 7; ++row)
			for (int col = 0; col < 5; ++col)
				if ((rows[size_t(row)] >> (4 - col)) & 1) {
					const float across = (float(i * 6 + size_t(col)) - float(text.size() * 6 - 2) * 0.5f) * pitch;
					dots.push_back({screen * FMatrix4::Translation({-across, y + (3.f - float(row)) * pitch, -0.001f}) * FMatrix4::Scale({pitch * 0.82f, pitch * 0.82f, 0.002f}), kWhite});
				}
	}
	if (!dots.empty())
		m_renderer->DrawInstances(m_cube, Light(color, 1.7f), dots);
}

void WorldView::Lamp(const math::FVector3 &at, float radius, uint32_t color, float strength) {
	const std::array<sdl3::MeshInstance, 1> one{{{FMatrix4::Translation(at) * FMatrix4::Scale(math::FVector3{2.f, 2.f, 2.f} * radius), kWhite}}};
	m_renderer->DrawInstances(m_ball, Light(color, strength), one);
}

void WorldView::DrawMachines(const MissionSimulation &sim, float dt) {
	const LevelData &level = sim.Level();
	const std::vector<SystemView> systems = sim.Systems();
	const bool blink = std::fmod(m_time, 1.1f) < 0.55f;
	for (const SystemView &s : systems) { // voyant posé sur la machine : rouge en panne, orange sans courant, vert réparée
		const PropSpawn &prop = level.props[size_t(s.system->prop)];
		const math::FVector3 size = PropDef(prop.kind).size, at = prop.Point({size.x * 0.5f - 0.12f, size.y + 0.03f, size.z * 0.5f - 0.1f});
		const uint32_t color = s.repaired ? kGreen : s.powered ? kRed : kAmber;
		Lamp(at, 0.035f, color, s.repaired || s.busy ? 2.6f : blink ? 3.4f : 0.15f);
	}
	if (const FireAlarmView alarm = sim.FireAlarm(); level.trapButton) {
		const float pulse = alarm.active ? (std::fmod(m_time, 0.72f) < 0.36f ? 1.f : 0.16f) : 0.45f;
		Lamp(level.trapButton->position + math::FVector3{0.f, 0.02f, 0.f}, 0.022f, alarm.active ? 0xff3020 : 0x7a2820, alarm.active ? 3.4f * pulse : 1.15f);
	}
	if (const Model *reader = m_models.Find("Lock_reader"))
		for (const Door &d : level.doors) {
			const auto by = std::ranges::find_if(systems, [&](const SystemView &s) { return s.system->id == d.lock; });
			if (d.lock == 0 || by == systems.end())
				continue;
			for (const float side : {-1.f, 1.f}) { // un lecteur sur chaque face du mur
				const FMatrix4 at = FMatrix4::Translation(d.center) * Yaw((d.alongX ? 0.f : kPi * 0.5f) + (side > 0.f ? kPi : 0.f)) * FMatrix4::Translation({d.width * 0.5f + 0.24f, 1.25f, -0.1f});
				AddModel(*reader, at, true);
				Lamp(at.TransformPoint({0.f, 0.045f, -0.05f}), 0.014f, by->repaired ? kGreen : kRed, 3.f);
			}
		}
	if (const auto water = sim.WaterLevel())
		for (const Sheet &sheet : m_sheets)
			if (*water > sheet.box.min.y + 0.02f && *water < sheet.box.max.y)
				m_renderer->Draw(sheet.mesh, FMatrix4::Translation({0.f, *water, 0.f}), Water(0.86f));
	if (const auto lift = sim.Lift())
		DrawLift(*lift);
	if (sim.MissionActive())
		for (size_t i = 0; i < sim.ExtractionPointCount(); ++i)
			DrawPlatform(sim.ExtractionPoint(i), dt, i == 0);
}

void WorldView::DrawLift(const LiftView &lift) {
	const Elevator &e = *lift.shaft;
	if (const Model *cabin = m_models.Find("Lift_cabin"))
		AddModel(*cabin, FMatrix4::Translation(lift.platform) * FMatrix4::Scale({e.half.x / 1.65f, 1.f, e.half.z / 1.4f}), lift.powered);
	if (const Model *gate = m_models.Find("Lift_gate"))
		for (size_t i = 0; i < 2; ++i)
			AddModel(*gate, FMatrix4::Translation(e.gate + math::FVector3{-e.gateWidth * 0.5f, i == 1 ? -e.drop : 0.f, 0.04f}) * FMatrix4::Scale({e.gateWidth * (1.f - 0.86f * lift.gates[i]), e.gateHeight, 1.f}), false);
	const Model *panel = m_models.Find("Lift_panel");
	const uint32_t color = !lift.powered ? kRed : lift.moving ? kAmber : kGreen;
	const float strength = lift.moving && std::fmod(m_time, 0.6f) < 0.3f ? 0.3f : 2.8f;
	for (int i = 0; i < 3 && panel; ++i) {
		const FMatrix4 at = FMatrix4::Translation(e.Panel(i, lift.platform.y) + (i == 0 ? math::FVector3{0.1f, 0.f, 0.f} : math::FVector3{0.f, 0.f, 0.06f})) * Yaw(i == 0 ? kPi * 0.5f : 0.f);
		AddModel(*panel, at, true);
		Lamp(at.TransformPoint({0.f, 0.075f, -0.078f}), 0.017f, color, strength);
	}
}

void WorldView::DrawPlatform(const PlatformView &p, float dt, bool ghosts) {
	const Model *tile = m_models.Find("Platform_tile"), *edge = m_models.Find("Platform_edge"), *beacon = m_models.Find("Platform_beacon"), *console = m_models.Find("Console");
	if (!tile || !edge || !beacon || !console)
		return;
	const FMatrix4 at = FMatrix4::Translation(p.center);
	const math::FVector3 h = p.half;
	const int nx = std::max(1, int(std::lround(2.f * h.x))), nz = std::max(1, int(std::lround(2.f * h.z)));
	const float sx = 2.f * h.x / float(nx), sz = 2.f * h.z / float(nz);
	for (int i = 0; i < nx; ++i)
		for (int j = 0; j < nz; ++j)
			AddModel(*tile, at * FMatrix4::Translation({-h.x + (float(i) + 0.5f) * sx, 0.f, -h.z + (float(j) + 0.5f) * sz}) * FMatrix4::Scale({sx, 1.f, sz}), true);
	for (const float side : {-1.f, 1.f}) {
		for (int i = 0; i < nx; ++i)
			AddModel(*edge, at * FMatrix4::Translation({-h.x + (float(i) + 0.5f) * sx, 0.f, side * h.z}) * FMatrix4::Scale({sx, 1.f, 1.f}), true);
		for (int j = 0; j < nz; ++j)
			AddModel(*edge, at * FMatrix4::Translation({side * h.x, 0.f, -h.z + (float(j) + 0.5f) * sz}) * Yaw(kPi * 0.5f) * FMatrix4::Scale({sz, 1.f, 1.f}), true);
	}
	// Les feux de coin battent pendant la récupération ; au repos ils luisent s'il y a de quoi vendre.
	const float beat = 0.5f + 0.5f * std::sin(m_time * 9.f), idle = p.count > 0 ? 0.35f + 0.25f * std::sin(m_time * 2.2f) : 0.08f;
	for (const float x : {-1.f, 1.f})
		for (const float z : {-1.f, 1.f})
			AddModel(*beacon, at * FMatrix4::Translation({x * (h.x + 0.02f), 0.f, z * (h.z + 0.02f)}), true, p.running ? 0.3f + 1.2f * beat : idle);

	const math::FVector3 out = p.console - p.center;
	const FMatrix4 stand = FMatrix4::Translation(p.console) * Yaw(std::abs(out.x) - h.x > std::abs(out.z) - h.z ? kPi * 0.5f : 0.f);
	AddModel(*console, stand, true, p.running ? 0.3f + 1.2f * beat : p.count > 0 ? 0.8f + 0.5f * std::sin(m_time * 4.f) : 0.1f);
	const uint32_t ink = p.running ? kBeam : p.count > 0 ? 0x7fe0a0 : 0x8a7a50;
	for (const float turn : {0.f, kPi}) {
		const FMatrix4 screen = stand * Yaw(turn) * FMatrix4::Translation({0.f, 1.24f, -0.0485f});
		DrawText(screen, Money(p.value), 0.045f, 0.011f, 0.38f, ink);
		DrawText(screen, "x " + std::to_string(p.count), -0.06f, 0.0085f, 0.38f, ink);
	}

	if (p.running) {
		// Un rideau de lumière balaie la charge, puis un halo la cerne tant qu'elle s'en va.
		constexpr float kTall = 1.5f;
		const float sweep = std::clamp(p.clock / 1.1f, 0.f, 1.f), z = -h.z + 2.f * h.z * sweep;
		std::vector<sdl3::MeshInstance> bars, veils;
		if (sweep < 1.f) {
			bars.push_back({at * FMatrix4::Translation({0.f, 0.02f, z}) * FMatrix4::Scale({2.f * h.x, 0.02f, 0.03f}), kWhite});
			veils.push_back({at * FMatrix4::Translation({0.f, kTall * 0.5f, z}) * FMatrix4::Scale({2.f * h.x, kTall, 0.012f}), kWhite});
		} else {
			const float tall = kTall * (0.35f + 0.25f * beat);
			for (const float side : {-1.f, 1.f}) {
				bars.push_back({at * FMatrix4::Translation({0.f, 0.02f, side * (h.z - 0.09f)}) * FMatrix4::Scale({2.f * h.x - 0.2f, 0.012f, 0.02f}), kWhite});
				bars.push_back({at * FMatrix4::Translation({side * (h.x - 0.09f), 0.02f, 0.f}) * FMatrix4::Scale({0.02f, 0.012f, 2.f * h.z - 0.2f}), kWhite});
				veils.push_back({at * FMatrix4::Translation({0.f, tall * 0.5f, side * (h.z - 0.09f)}) * FMatrix4::Scale({2.f * h.x - 0.2f, tall, 0.01f}), kWhite});
				veils.push_back({at * FMatrix4::Translation({side * (h.x - 0.09f), tall * 0.5f, 0.f}) * FMatrix4::Scale({0.01f, tall, 2.f * h.z - 0.2f}), kWhite});
			}
		}
		m_renderer->DrawInstances(m_cube, Light(kBeam, 2.4f), bars);
		m_renderer->DrawInstances(m_cube, Light(kBeam, 0.5f, 0.12f), veils);
	}
	if (!ghosts)
		return;
	std::vector<sdl3::MeshInstance> beams;
	for (Ghost &g : m_ghosts) {
		g.age += dt;
		const float t = std::min(1.f, g.age / kGhostLife), k = 1.f - t * t, up = 2.2f * t * t;
		if (const Model *model = m_models.Find(std::string("Loot_") + ItemDef(g.kind).id))
			AddModel(*model, FMatrix4::Translation(g.position + math::FVector3{0.f, up - ItemDef(g.kind).half.y, 0.f}) * Yaw(t * 5.f) * FMatrix4::Scale(math::FVector3{1.f, 1.f, 1.f} * std::max(0.05f, k)), true);
		beams.push_back({FMatrix4::Translation(g.position + math::FVector3{0.f, 1.1f, 0.f}) * FMatrix4::Scale({0.05f * k + 0.004f, 2.6f, 0.05f * k + 0.004f}), kWhite});
	}
	std::erase_if(m_ghosts, [](const Ghost &g) { return g.age >= kGhostLife; });
	if (!beams.empty())
		m_renderer->DrawInstances(m_cube, Light(kBeam, 1.2f, 0.3f), beams);
}

void WorldView::DrawOwnTool(const MissionSimulation &sim, uint16_t self, const sdl3::Camera3D &camera) {
	const auto me = sim.Player(self);
	if (!me || me->downed || me->heldItem != 0 || me->pushing || me->carriedMate != 0 || me->hauling >= 0 || me->nook >= 0 || me->hand.id == 0)
		return;
	const Model *model = m_models.Find(std::string("Loot_") + ItemDef(me->hand.kind).id);
	if (!model)
		return;
	const Aim aim = sim.AimOf(self);
	bool working = false;
	if (aim.kind == Aim::Kind::System)
		working = sim.Systems()[aim.id].busy;
	const float walk = std::min(1.f, math::FVector3{me->velocity.x, 0.f, me->velocity.z}.Length() / 4.f);
	const float bob = 0.012f * walk * std::sin(m_time * 9.f) + (working ? 0.018f * std::sin(m_time * 13.f) : 0.f), twist = working ? 0.35f * std::sin(m_time * 6.5f) : 0.f;
	const FMatrix4 eye = FMatrix4::Translation(camera.position) * Yaw(me->yaw) * FMatrix4::Rotation({1.f, 0.f, 0.f}, me->pitch);
	AddModel(*model, eye * FMatrix4::Translation({0.25f, -0.25f + bob, -0.5f + (working ? -0.1f : 0.f)}) * FMatrix4::Rotation({1.f, 0.f, 0.f}, 0.5f) * Yaw(kPi * 0.5f + 0.2f) * FMatrix4::Rotation({1.f, 0.f, 0.f}, twist), true, 0.6f);
}

void WorldView::LightMachines(const MissionSimulation &sim) {
	const auto add = [&](const math::FVector3 &at, uint32_t color, float intensity, float range, const math::FAABB &box) {
		if (m_lighting.points.size() >= sdl3::kMaxPointLights)
			return;
		sdl3::PointLight p;
		p.position = at;
		p.color = sdl3::Srgb(color);
		p.intensity = intensity;
		p.range = range;
		p.box = box;
		m_lighting.points.push_back(p);
	};
	if (const auto lift = sim.Lift(); lift && lift->powered) { // elle éclaire la cabine et le seuil, pas les pièces voisines
		const math::FVector3 h = lift->shaft->half + math::FVector3{0.1f, 0.f, 0.1f};
		add(lift->platform + math::FVector3{0.f, 2.1f, 0.f}, 0xdfe9f0, 3.f, 4.5f, {lift->platform - math::FVector3{h.x, 0.5f, h.z + 2.f}, lift->platform + math::FVector3{h.x, 3.5f, h.z}});
	}
	for (size_t i = 0; i < sim.ExtractionPointCount(); ++i) {
		const PlatformView p = sim.ExtractionPoint(i);
		if (p.running)
			add(p.center + math::FVector3{0.f, 1.f, 0.f}, kBeam, 2.2f + std::sin(m_time * 9.f), 5.f, {p.center - math::FVector3{6.f, 1.f, 6.f}, p.center + math::FVector3{6.f, 5.f, 6.f}});
	}
}

} // namespace mute
