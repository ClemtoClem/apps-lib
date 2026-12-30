// Trajet en camion : `WorldView::RenderCabin`.
#include <algorithm>
#include <cmath>

#include "mute/render/world_view.hpp"

namespace mute {

namespace {

using math::FMatrix4;
using math::FVector3;
using math::FVector4;

constexpr float kCruise = 17.f;		///< vitesse de croisière (m/s)
constexpr float kPostGap = 34.f;	///< écart entre deux réverbères (m)
constexpr float kPostSide = 5.4f;
const FVector4 kWhite{1.f, 1.f, 1.f, 1.f};

/// Place d'un passager : pieds et lacet. Les robots se font face, les premiers au milieu des bancs.
struct Seat {
	FVector3 feet;
	float yaw;
};
Seat SeatOf(size_t index) {
	const float side = index % 2 == 0 ? 1.f : -1.f;
	static constexpr std::array<float, 4> kRows = {0.23f, -0.49f, 0.95f, -1.21f};
	return {{side * 0.8f, 0.f, kRows[std::min<size_t>(index / 2, kRows.size() - 1)]}, side * kPi * 0.5f};
}

float Hash(int n) {
	const float s = std::sin(float(n) * 127.1f) * 43758.547f;
	return s - std::floor(s);
}
/// Bruit doux de valeur moyenne nulle.
float Wander(float t) {
	const float k = std::floor(t), f = t - k, u = f * f * (3.f - 2.f * f);
	return (Hash(int(k)) * (1.f - u) + Hash(int(k) + 1) * u) - 0.5f;
}

} // namespace

void WorldView::RenderCabin(sdl3::GpuCommandBuffer &cmd, sdl3::RenderTarget3D &target, const std::vector<uint16_t> &squad, uint16_t self, sdl3::FPoint look, float progress, const ViewSettings &settings, float dt) {
	m_time += dt;
	const float pace = std::clamp((1.f - progress) * 8.f, 0.f, 1.f); // il ralentit en arrivant
	m_road += kCruise * pace * dt;
	const float rough = 0.25f + 0.75f * pace, sway = 0.05f * Wander(m_time * 0.9f) * rough;
	const FVector3 bump{0.012f * Wander(m_time * 6.f) * rough, 0.022f * Wander(m_time * 8.3f + 50.f) * rough, 0.f};

	// Caméra : à sa place, tournée vers l'avant et les autres.
	size_t mine = 0;
	for (size_t i = 0; i < squad.size(); ++i)
		if (squad[i] == self)
			mine = i;
	const Seat seat = squad.size() < 2 ? Seat{{-0.78f, 0.f, -1.3f}, 0.f} : SeatOf(mine);
	const float side = seat.feet.x > 0.f ? 1.f : -1.f;
	sdl3::Camera3D camera;
	camera.position = seat.feet + FVector3{-side * 0.12f, 1.24f, 0.f} + bump;
	// À plusieurs, il regarde ses équipiers sans perdre de vue le pare-brise.
	float aim = 0.33f;
	if (squad.size() >= 2) {
		aim = 0.f;
		for (size_t i = 0; i < squad.size(); ++i)
			if (i != mine) {
				const FVector3 to = SeatOf(i).feet - seat.feet;
				aim += std::atan2(-side * to.x, to.z) / float(squad.size() - 1);
			}
		aim = std::clamp(aim - 0.3f, 0.5f, 1.35f);
	}
	const float turn = aim - 0.6f * look.x * side, tilt = -0.09f - 0.3f * look.y;
	camera.target = camera.position + FVector3{-side * std::sin(turn) * std::cos(tilt), std::sin(tilt), std::cos(turn) * std::cos(tilt)};
	camera.fovY = 1.12f;
	camera.zNear = 0.05f;
	camera.zFar = 140.f;

	if (const Model *cabin = m_models.Find("Vehicle_cabin"))
		for (const ModelPart &part : cabin->parts) {
			FMatrix4 at = FMatrix4::Translation(part.pivot + bump * 0.4f);
			if (!part.name.empty()) { // sangles et lampe : pendules
				const float phase = part.pivot.z * 1.7f;
				at = at * FMatrix4::Rotation({0.f, 0.f, 1.f}, 0.34f * Wander(m_time * 1.5f + phase) * rough) * FMatrix4::Rotation({1.f, 0.f, 0.f}, 0.3f * Wander(m_time * 1.9f + phase + 30.f) * rough);
			}
			for (const ModelMesh &mesh : part.meshes)
				Add(mesh, at, kWhite, true);
		}
	if (const Model *robot = m_models.Find("Robot"))
		for (size_t i = 0; i < squad.size(); ++i) {
			if (squad[i] == self)
				continue;
			const uint32_t rgb = PlayerColor(squad[i]);
			const auto channel = [&](int shift) { return 1.5f * std::pow(float((rgb >> shift) & 255u) / 255.f, 2.2f); };
			const FVector4 tint{channel(16), channel(8), channel(0), 1.f};
			const Seat s = SeatOf(i);
			Rigs::DrawSeated(*robot, squad[i], s.feet + bump * 0.6f, s.yaw, m_time, sway * 1.4f, [&](const ModelMesh &mesh, const FMatrix4 &world) { Add(mesh, world, mesh.accent ? tint : kWhite, true); });
		}
	Flush();

	// Dehors : la route, ses réverbères, des façades mortes.
	std::vector<sdl3::MeshInstance> asphalt, marks, posts, bulbs, blocks;
	const auto put = [](std::vector<sdl3::MeshInstance> &to, const FVector3 &center, const FVector3 &size, float k = 1.f) {
		to.push_back({FMatrix4::Translation(center) * FMatrix4::Scale(size), {k, k, k, 1.f}});
	};
	put(asphalt, {0.f, -0.95f, 30.f}, {13.f, 0.1f, 170.f});
	const float dash = std::fmod(m_road, 7.f);
	for (int i = -5; i < 14; ++i)
		put(marks, {-1.9f, -0.89f, float(i) * 7.f - dash}, {0.14f, 0.012f, 2.6f});
	const int first = int(std::floor(m_road / kPostGap));
	m_lighting.points.clear();
	m_lighting.spots.clear();
	for (int i = first - 1; i < first + 4; ++i) {
		const float z = float(i) * kPostGap - m_road, x = i % 2 == 0 ? kPostSide : -kPostSide;
		const bool lit = Hash(i * 7 + 3) > 0.28f; // beaucoup sont morts
		put(posts, {x, 2.2f, z}, {0.13f, 6.2f, 0.13f}, 0.6f);
		put(posts, {x * 0.86f, 5.25f, z}, {1.6f, 0.09f, 0.1f}, 0.6f);
		if (!lit)
			continue;
		put(bulbs, {x * 0.74f, 5.18f, z}, {0.5f, 0.07f, 0.2f});
		// Les deux plus proches projettent les montants de la caisse sur les passagers.
		if (m_lighting.spots.size() < 2 && z > -16.f && z < 26.f) {
			sdl3::SpotLight s;
			s.position = {x * 0.74f, 5.05f, z};
			s.direction = (FVector3{0.f, 0.9f, 0.4f} - s.position).Normalized();
			s.color = {1.f, 0.66f, 0.34f};
			s.intensity = 260.f;
			s.range = 34.f;
			s.angle = 0.75f;
			s.penumbra = 0.4f;
			s.castShadow = true;
			m_lighting.spots.push_back(s);
		}
	}
	const int block = int(std::floor(m_road / 11.f));
	for (int i = block - 2; i < block + 11; ++i)
		for (const float x : {-1.f, 1.f}) {
			const int n = i * 2 + (x > 0.f ? 1 : 0);
			if (Hash(n) < 0.3f)
				continue;
			const float h = 4.f + 13.f * Hash(n * 3 + 1), w = 6.f + 5.f * Hash(n * 5 + 2);
			put(blocks, {x * (9.5f + 5.f * Hash(n * 7) + w * 0.5f), h * 0.5f - 1.f, float(i) * 11.f - m_road}, {w, h, 7.f + 4.f * Hash(n * 9)}, 0.5f + 0.5f * Hash(n * 11));
		}
	const auto draw = [&](const std::vector<sdl3::MeshInstance> &list, const sdl3::Material &material) {
		if (!list.empty())
			m_renderer->DrawInstances(m_cube, material, list);
	};
	draw(asphalt, sdl3::Material::Pbr({0.035f, 0.036f, 0.038f}, 0.f, 0.55f));
	draw(marks, sdl3::Material::Pbr({0.42f, 0.41f, 0.36f}, 0.f, 0.8f));
	draw(posts, sdl3::Material::Pbr({0.12f, 0.12f, 0.12f}, 0.4f, 0.7f));
	draw(blocks, sdl3::Material::Pbr({0.06f, 0.062f, 0.066f}, 0.f, 0.95f));
	sdl3::Material bulb = sdl3::Material::Pbr({1.f, 0.7f, 0.4f}, 0.f, 0.5f);
	bulb.emissive = {5.f, 3.1f, 1.5f};
	bulb.castShadow = false;
	draw(bulbs, bulb);

	// Phares, lampe de la caisse, lueur de l'écran et du tableau de bord.
	sdl3::SpotLight beam;
	beam.position = {0.f, 0.1f, 4.6f};
	beam.direction = FVector3{0.f, -0.07f, 1.f}.Normalized();
	beam.color = {1.f, 0.93f, 0.8f};
	beam.intensity = 420.f;
	beam.range = 48.f;
	beam.angle = 0.55f;
	beam.penumbra = 0.8f;
	beam.castShadow = false;
	m_lighting.spots.push_back(beam);
	const auto glow = [&](const FVector3 &at, const FVector3 &color, float intensity, float range) {
		sdl3::PointLight p;
		p.position = at;
		p.color = color;
		p.intensity = intensity;
		p.range = range;
		p.box = {{-1.17f, -0.1f, -2.6f}, {1.17f, 2.2f, 4.2f}};
		m_lighting.points.push_back(p);
	};
	const float swing = 0.34f * Wander(m_time * 1.5f - 0.68f) * rough, dip = Wander(m_time * 9.f) > 0.44f ? 0.35f : 1.f; // faux contact
	glow({0.15f * std::sin(swing), 1.86f, -0.4f}, {1.f, 0.62f, 0.28f}, 2.1f * dip, 5.f);
	glow({0.95f, 1.42f, 1.05f}, {0.3f, 0.85f, 0.78f}, 0.55f, 2.6f);
	glow({0.2f, 1.2f, 3.5f}, {1.f, 0.55f, 0.25f}, 0.3f, 1.8f);

	const float bright = std::clamp(settings.brightness, 0.5f, 2.f);
	sdl3::Environment &env = m_lighting.environment;
	env.zenith = {0.020f, 0.026f, 0.036f};
	env.horizon = {0.030f, 0.034f, 0.040f};
	env.ground = {0.010f, 0.010f, 0.010f};
	env.intensity = 0.45f * bright;
	env.drawSky = false;
	env.background = {0.0035f, 0.0045f, 0.006f};
	env.fogColor = {0.006f, 0.0075f, 0.0095f};
	env.fogDensity = 0.022f;
	m_lighting.sun.intensity = 0.f;
	m_lighting.sun.castShadow = false;
	m_lighting.exposure = 1.25f * bright;
	m_lighting.time = m_time;
	m_lighting.post.bloomStrength = settings.quality > 0 ? 0.35f : 0.f;
	m_lighting.post.bloomThreshold = 1.1f;
	m_lighting.post.raysStrength = 0.f;
	m_lighting.post.saturation = 0.85f;
	m_lighting.post.vignette = 0.55f;
	m_lighting.post.fxaa = settings.quality < 2;
	m_lighting.post.taa.enabled = settings.quality >= 2;
	m_lighting.post.ambient = {settings.quality > 0 ? 0.9f : 0.f, 0.45f};
	m_renderer->Render(cmd, target, camera, m_lighting);
}

} // namespace mute
