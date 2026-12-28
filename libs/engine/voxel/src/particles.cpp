#include "voxel/particles.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "voxel/orientation.hpp"

namespace voxel {

namespace {

void Vertex(std::vector<DetailVertex> &out, const math::FVector3 &p, float u, float v, uint16_t layer, int face, uint8_t light) {
	out.push_back({p.x, p.y, p.z, u, v, layer, uint16_t(face | (light << 8))});
}

int DominantFace(const math::FVector3 &n) {
	const float x = std::fabs(n.x), y = std::fabs(n.y), z = std::fabs(n.z);
	if (y >= x && y >= z)
		return n.y > 0 ? 2 : 3;
	return x >= z ? (n.x > 0 ? 0 : 1) : (n.z > 0 ? 4 : 5);
}

struct Turn {
	float c, s;
	math::FVector3 center;
	float scale;
	Turn(const math::FVector3 &ctr, float k, float yaw) : c(std::cos(yaw)), s(std::sin(yaw)), center(ctr), scale(k) {}
	[[nodiscard]] math::FVector3 Dir(const math::FVector3 &v) const { return {v.x * c + v.z * s, v.y, v.z * c - v.x * s}; }
	[[nodiscard]] math::FVector3 At(const math::FVector3 &v) const { return center + Dir(v) * scale; }
};

template <typename T>
void Box(std::vector<DetailVertex> &out, const BlockBox &b, const std::array<uint16_t, 6> &layers, uint8_t light, const T &t) {
	const float x0 = b[0], y0 = b[1], z0 = b[2], x1 = b[3], y1 = b[4], z1 = b[5];
	const math::FVector3 q[6][4] = {
		{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}, {{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}},
		{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}, {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}},
		{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}, {{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}},
	};
	static constexpr math::FVector3 kN[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
	for (int f = 0; f < 6; ++f) {
		const int face = DominantFace(t.Dir(kN[f]));
		for (const math::FVector3 &p : q[f]) {
			const float s = f < 2 ? p.z : p.x, v = (f == 2 || f == 3) ? p.z : p.y;
			Vertex(out, t.At(p), s + 0.5f + b[6], 0.5f - v + b[7], layers[size_t(f)], face, light);
		}
	}
}

} // namespace

void ParticleSystem::Add(const Particle &p) {
	if (m_particles.size() >= kMax)
		m_particles.erase(m_particles.begin(), m_particles.begin() + 64); // les plus anciennes
	m_particles.push_back(p);
}

void ParticleSystem::Burst(const math::FVector3 &min, const math::FVector3 &max, std::span<const uint16_t> layers, int count, float speed,
						   float size, float life, uint8_t light, uint8_t sky) {
	if (layers.empty())
		return;
	const math::FVector3 center = (min + max) * 0.5f;
	for (int i = 0; i < std::clamp(count, 0, 512); ++i) {
		Particle p;
		p.position = {math::Lerp(min.x, max.x, m_rng.NextFloat()), math::Lerp(min.y, max.y, m_rng.NextFloat()),
					  math::Lerp(min.z, max.z, m_rng.NextFloat())};
		const math::FVector3 d = p.position - center;
		p.velocity = math::FVector3{d.x * 2.2f, d.y * 1.4f + 0.9f, d.z * 2.2f} * (speed * (0.6f + 0.8f * m_rng.NextFloat()));
		p.size = size * (0.6f + 0.8f * m_rng.NextFloat());
		p.life = life * (0.6f + 0.8f * m_rng.NextFloat());
		p.layer = layers[size_t(m_rng.NextFloat() * 0.999f * float(layers.size()))];
		p.uvSize = 0.25f;
		p.uv = {std::floor(m_rng.NextFloat() * 3.999f) * 0.25f, std::floor(m_rng.NextFloat() * 3.999f) * 0.25f};
		p.light = light;
		p.sky = sky;
		Add(p);
	}
}

void ParticleSystem::Update(float dt, const SolidFn &solid) {
	const float step = std::min(dt, 0.05f);
	for (Particle &p : m_particles) {
		p.age += step;
		p.velocity.y -= p.gravity * step;
		if (p.sway > 0.f && std::fabs(p.velocity.y) > 0.05f) { // posée au sol, elle ne bouge plus
			const float phase = p.age * 2.6f + p.life * 40.f;
			p.velocity.x += std::cos(phase) * p.sway * step;
			p.velocity.z += std::sin(phase * 0.8f) * p.sway * step;
		}
		p.velocity = p.velocity * std::max(0.f, 1.f - p.drag * step);
		if (!p.collide || !solid) {
			p.position += p.velocity * step;
			continue;
		}
		auto blocked = [&](const math::FVector3 &q) { return solid(math::FastFloor(q.x), math::FastFloor(q.y), math::FastFloor(q.z)); };
		// Axe par axe : glisse le long des murs, rebondit au sol.
		for (int axis = 0; axis < 3; ++axis) {
			math::FVector3 q = p.position;
			float &c = axis == 0 ? q.x : axis == 1 ? q.y : q.z;
			float &v = axis == 0 ? p.velocity.x : axis == 1 ? p.velocity.y : p.velocity.z;
			c += v * step;
			if (blocked(q)) {
				v = axis == 1 ? -v * p.bounce : 0.f;
				if (axis == 1) {
					p.velocity.x *= 0.6f;
					p.velocity.z *= 0.6f;
				}
			} else {
				p.position = q;
			}
		}
	}
	std::erase_if(m_particles, [](const Particle &p) { return p.age >= p.life; });
}

void ParticleSystem::BuildMesh(const math::FVector3 &right, const math::FVector3 &up, std::vector<DetailVertex> &out) const {
	for (const Particle &p : m_particles) {
		// Rétrécit sur le dernier tiers de sa vie.
		const float k = std::clamp((1.f - p.age / p.life) * 3.f, 0.f, 1.f) * p.size * 0.5f;
		const math::FVector3 r = right * k, u = up * k;
		const float u0 = p.uv.x, v0 = p.uv.y, u1 = u0 + p.uvSize, v1 = v0 + p.uvSize;
		Vertex(out, p.position - r - u, u0, v1, p.layer, 2, uint8_t(p.light | (p.sky << 4)));
		Vertex(out, p.position + r - u, u1, v1, p.layer, 2, uint8_t(p.light | (p.sky << 4)));
		Vertex(out, p.position + r + u, u1, v0, p.layer, 2, uint8_t(p.light | (p.sky << 4)));
		Vertex(out, p.position - r + u, u0, v0, p.layer, 2, uint8_t(p.light | (p.sky << 4)));
	}
}

void AppendBlockModel(const MeshContext &ctx, BlockId block, const math::FVector3 &center, float scale, float yaw, std::vector<DetailVertex> &out, uint8_t sky) {
	if (block >= ctx.visible.size() || !ctx.visible[block])
		return;
	const Turn t(center, scale, yaw);
	const std::array<uint16_t, 6> &layers = ctx.layers[block];
	const auto light = uint8_t(ctx.light[block] | (sky << 4));
	if (ctx.cross[block]) {
		AppendFlat(layers[0], center, scale, yaw, out, sky);
		return;
	}
	for (const BlockBox &b : ctx.boxes[block])
		Box(out, b, layers, light, t);
	for (const BlockTriangle &tri : ctx.meshes[block]) {
		math::FVector3 p[3];
		for (size_t k = 0; k < 3; ++k)
			p[k] = {tri.position[k * 3], tri.position[k * 3 + 1], tri.position[k * 3 + 2]};
		const int face = DominantFace(t.Dir((p[1] - p[0]).Cross(p[2] - p[0])));
		for (size_t k = 0; k < 4; ++k) {
			const size_t i = std::min<size_t>(k, 2);
			Vertex(out, t.At(p[i]), tri.uv[i * 2], tri.uv[i * 2 + 1], layers[tri.slot], face, light);
		}
	}
	if (ctx.boxes[block].empty() && ctx.meshes[block].empty())
		Box(out, {-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.f, 0.f}, layers, light, t);
}

void AppendSwingingBlock(const MeshContext &ctx, BlockId block, const math::FVector3 &rootCenter, const math::FVector3 &offset, uint8_t orient,
						 std::span<const BlockSwing> swings, float k, std::vector<DetailVertex> &out, uint8_t sky) {
	if (block >= ctx.visible.size() || !ctx.visible[block])
		return;
	const auto light = uint8_t(ctx.light[block] | (sky << 4));
	for (const BlockSwing &swing : swings) {
		struct Pose {
			const math::FVector3 &root, &offset;
			uint8_t orient;
			const BlockSwing &swing;
			float k;
			[[nodiscard]] math::FVector3 At(const math::FVector3 &v) const { return root + RotateOrient(swing.Turn(v + offset, k), orient); }
			[[nodiscard]] math::FVector3 Dir(const math::FVector3 &v) const { return At(v) - At({}); }
		};
		const Pose pose{rootCenter, offset, orient, swing, k};
		for (const BlockBox &b : swing.box.empty() ? ctx.boxes[block] : swing.box)
			Box(out, b, ctx.layers[block], light, pose);
	}
}

void AppendFlat(uint16_t layer, const math::FVector3 &center, float scale, float yaw, std::vector<DetailVertex> &out, uint8_t sky) {
	const Turn t(center, scale, yaw);
	Vertex(out, t.At({-0.5f, -0.5f, 0}), 0, 1, layer, 2, uint8_t(sky << 4));
	Vertex(out, t.At({0.5f, -0.5f, 0}), 1, 1, layer, 2, uint8_t(sky << 4));
	Vertex(out, t.At({0.5f, 0.5f, 0}), 1, 0, layer, 2, uint8_t(sky << 4));
	Vertex(out, t.At({-0.5f, 0.5f, 0}), 0, 0, layer, 2, uint8_t(sky << 4));
}

void AppendShell(uint16_t layer, const math::FVector3 &min, const math::FVector3 &max, float grow, std::vector<DetailVertex> &out, uint8_t sky) {
	const math::FVector3 c = (min + max) * 0.5f, h = (max - min) * 0.5f + math::FVector3(grow);
	const Turn t(c, 1.f, 0.f);
	std::array<uint16_t, 6> layers;
	layers.fill(layer);
	Box(out, {-h.x, -h.y, -h.z, h.x, h.y, h.z, 0.f, 0.f}, layers, uint8_t(sky << 4), t);
}

} // namespace voxel
