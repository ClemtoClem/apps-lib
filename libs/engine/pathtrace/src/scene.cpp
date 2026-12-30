#include "pathtrace/pathtrace.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pathtrace {

namespace {

constexpr uint32_t kLeafSize = 4;
constexpr int kBins = 12;

float SrgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

float HalfArea(const FVector3 &e) { return e.x * e.y + e.y * e.z + e.z * e.x; }

float Luminance(const FVector3 &c) { return c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f; }

/// Lecture bilinéaire d'une image répétée.
template <typename T> T Bilinear(const std::vector<T> &texels, uint32_t width, uint32_t height, FVector2 uv) noexcept {
	const float x = (uv.x - std::floor(uv.x)) * float(width) - 0.5f, y = (uv.y - std::floor(uv.y)) * float(height) - 0.5f;
	const float fx = std::floor(x), fy = std::floor(y);
	if (!std::isfinite(fx) || !std::isfinite(fy))
		return texels[0];
	const auto wrap = [](int i, uint32_t n) { return uint32_t((i % int(n) + int(n)) % int(n)); };
	const uint32_t x0 = wrap(int(fx), width), x1 = wrap(int(fx) + 1, width), y0 = wrap(int(fy), height), y1 = wrap(int(fy) + 1, height);
	const float tx = x - fx, ty = y - fy;
	const auto at = [&](uint32_t px, uint32_t py) -> const T & { return texels[size_t(py) * width + px]; };
	return (at(x0, y0) * (1.f - tx) + at(x1, y0) * tx) * (1.f - ty) + (at(x0, y1) * (1.f - tx) + at(x1, y1) * tx) * ty;
}

} // namespace

// ── Texture ───────────────────────────────────────────────────────────────────

Texture Texture::FromRgba(std::span<const uint8_t> rgba, uint32_t width, uint32_t height, bool srgb) {
	Texture t;
	if (width == 0 || height == 0 || rgba.size() < size_t(width) * height * 4)
		return t;
	t.width = width;
	t.height = height;
	t.texels.resize(size_t(width) * height);
	t.heights.resize(t.texels.size());
	for (size_t i = 0; i < t.texels.size(); ++i) {
		t.heights[i] = float(rgba[i * 4 + 3]) / 255.f;
		for (int c = 0; c < 3; ++c) {
			const float v = float(rgba[i * 4 + size_t(c)]) / 255.f;
			t.texels[i][c] = srgb ? SrgbToLinear(v) : v;
		}
	}
	return t;
}

FVector3 Texture::Sample(FVector2 uv) const noexcept { return texels.empty() ? FVector3(1.f) : Bilinear(texels, width, height, uv); }

float Texture::Height(FVector2 uv) const noexcept { return heights.empty() ? 0.f : Bilinear(heights, width, height, uv); }

// ── Ciel et caméra ────────────────────────────────────────────────────────────

FVector3 Sky::Color(const FVector3 &d) const noexcept {
	const float t = d.y;
	const auto mix = [](const FVector3 &a, const FVector3 &b, float k) { return a * (1.f - k) + b * k; };
	const FVector3 c = t > 0.f ? mix(horizon, zenith, std::pow(std::min(t, 1.f), 0.55f)) : mix(horizon, ground, std::pow(std::min(-t * 4.f, 1.f), 0.6f));
	return c * intensity;
}

math::FRay Camera::Ray(float u, float v, float aspect, FVector2 lens) const noexcept {
	const FVector3 forward = (target - position).Normalized();
	FVector3 right = forward.Cross(up).Normalized();
	if (right.LengthSq() < 0.5f) // regard parallèle à `up`
		right = forward.Cross(std::fabs(forward.y) < 0.9f ? FVector3{0.f, 1.f, 0.f} : FVector3{1.f, 0.f, 0.f}).Normalized();
	const FVector3 above = right.Cross(forward);
	const float sx = u * 2.f - 1.f, sy = 1.f - v * 2.f;
	if (orthographic) {
		const float h = orthoHeight * 0.5f;
		// Reculé : comme en temps réel, rien n'est coupé devant une caméra parallèle.
		return {position + right * (sx * h * aspect) + above * (sy * h) - forward * 1000.f, forward};
	}
	const float h = std::tan(fovY * 0.5f);
	const FVector3 dir = forward + right * (sx * h * aspect) + above * (sy * h);
	if (aperture <= 0.f)
		return {position, dir.Normalized()};
	const float focus = focusDistance > 0.f ? focusDistance : (target - position).Length();
	const FVector3 sharp = position + dir * focus, origin = position + right * (lens.x * aperture) + above * (lens.y * aperture);
	return {origin, (sharp - origin).Normalized()};
}

// ── Scène ─────────────────────────────────────────────────────────────────────

int Scene::AddTexture(Texture texture) {
	m_textures.push_back(std::move(texture));
	return int(m_textures.size() - 1);
}

int Scene::AddMaterial(const Material &material) {
	m_materials.push_back(material);
	if (m_materials.back().texture >= int(m_textures.size()))
		m_materials.back().texture = -1;
	return int(m_materials.size() - 1);
}

void Scene::AddMesh(const Mesh &mesh, const math::FMatrix4 &transform) {
	m_built = false;
	// Normales : transposée de l'inverse, soit les produits vectoriels des colonnes.
	const FVector3 c0 = transform.TransformDirection({1.f, 0.f, 0.f}), c1 = transform.TransformDirection({0.f, 1.f, 0.f}), c2 = transform.TransformDirection({0.f, 0.f, 1.f});
	const float side = c0.Cross(c1).Dot(c2) < 0.f ? -1.f : 1.f; // miroir : le sens des normales est conservé
	const FVector3 n0 = c1.Cross(c2) * side, n1 = c2.Cross(c0) * side, n2 = c0.Cross(c1) * side;
	const size_t count = mesh.positions.size();
	const bool hasNormals = mesh.normals.size() == count, hasUvs = mesh.uvs.size() == count;
	m_triangles.reserve(m_triangles.size() + mesh.indices.size() / 3);
	for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
		const uint32_t id[3] = {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
		if (id[0] >= count || id[1] >= count || id[2] >= count)
			continue;
		Triangle t;
		t.a = transform.TransformPoint(mesh.positions[id[0]]);
		t.e1 = transform.TransformPoint(mesh.positions[id[1]]) - t.a;
		t.e2 = transform.TransformPoint(mesh.positions[id[2]]) - t.a;
		const FVector3 geometric = t.e1.Cross(t.e2);
		if (!(geometric.LengthSq() > 1e-24f)) // dégénéré ou non fini
			continue;
		for (int k = 0; k < 3; ++k) {
			FVector3 n{};
			if (hasNormals) {
				const FVector3 &src = mesh.normals[id[k]];
				n = (n0 * src.x + n1 * src.y + n2 * src.z).Normalized();
			}
			t.n[k] = n.LengthSq() > 0.5f ? n : geometric.Normalized() * side;
			t.uv[k] = hasUvs ? mesh.uvs[id[k]] : FVector2{};
		}
		const FVector2 d1 = t.uv[1] - t.uv[0], d2 = t.uv[2] - t.uv[0];
		if (const float det = d1.Cross(d2); std::fabs(det) > 1e-12f) {
			t.dpdu = (t.e1 * d2.y - t.e2 * d1.y) / det;
			t.dpdv = (t.e2 * d1.x - t.e1 * d2.x) / det;
		}
		t.material = mesh.material;
		m_triangles.push_back(t);
	}
}

void Scene::Build() {
	if (m_materials.empty())
		m_materials.push_back({});
	for (Triangle &t : m_triangles)
		if (t.material < 0 || t.material >= int(m_materials.size()))
			t.material = 0;
	m_nodes.clear();
	m_emitters.clear();
	m_emitterCdf.clear();
	m_emitterChance.clear();
	m_bounds = {};
	m_built = true;
	if (m_triangles.empty())
		return;

	struct Item {
		FVector3 min, max, center;
	};
	std::vector<Item> items(m_triangles.size());
	std::vector<uint32_t> order(m_triangles.size());
	for (size_t i = 0; i < m_triangles.size(); ++i) {
		const Triangle &t = m_triangles[i];
		const FVector3 b = t.a + t.e1, c = t.a + t.e2;
		items[i] = {math::Min(t.a, math::Min(b, c)), math::Max(t.a, math::Max(b, c)), {}};
		items[i].center = (items[i].min + items[i].max) * 0.5f;
		order[i] = uint32_t(i);
	}
	constexpr float kInf = std::numeric_limits<float>::infinity();
	m_nodes.reserve(m_triangles.size());
	struct Task {
		uint32_t node, first, count, depth;
	};
	m_nodes.push_back({});
	std::vector<Task> stack{{0, 0, uint32_t(order.size()), 0}};
	while (!stack.empty()) {
		const Task task = stack.back();
		stack.pop_back();
		FVector3 lo(kInf), hi(-kInf), cLo(kInf), cHi(-kInf);
		for (uint32_t i = task.first; i < task.first + task.count; ++i) {
			const Item &it = items[order[i]];
			lo = math::Min(lo, it.min);
			hi = math::Max(hi, it.max);
			cLo = math::Min(cLo, it.center);
			cHi = math::Max(cHi, it.center);
		}
		m_nodes[task.node] = {lo, hi, task.first, task.count};
		// Au-delà de 60 niveaux la pile de parcours déborderait : la feuille reste grande.
		if (task.count <= kLeafSize || task.depth >= 60)
			continue;
		// Heuristique de surface sur 12 tranches, meilleur des trois axes.
		int bestAxis = -1, bestSplit = 0;
		float bestCost = float(task.count) * HalfArea(hi - lo);
		for (int axis = 0; axis < 3; ++axis) {
			const float extent = cHi[axis] - cLo[axis];
			if (!(extent > 1e-9f))
				continue;
			struct Bin {
				FVector3 min{kInf, kInf, kInf}, max{-kInf, -kInf, -kInf};
				uint32_t count = 0;
			} bins[kBins];
			for (uint32_t i = task.first; i < task.first + task.count; ++i) {
				const Item &it = items[order[i]];
				Bin &bin = bins[std::min(kBins - 1, int((it.center[axis] - cLo[axis]) / extent * float(kBins)))];
				bin.min = math::Min(bin.min, it.min);
				bin.max = math::Max(bin.max, it.max);
				++bin.count;
			}
			float right[kBins] = {};
			FVector3 a(kInf), b(-kInf);
			uint32_t n = 0;
			for (int i = kBins - 1; i > 0; --i) {
				a = math::Min(a, bins[i].min);
				b = math::Max(b, bins[i].max);
				n += bins[i].count;
				right[i] = n ? HalfArea(b - a) * float(n) : 0.f;
			}
			a = FVector3(kInf);
			b = FVector3(-kInf);
			n = 0;
			for (int i = 0; i + 1 < kBins; ++i) {
				a = math::Min(a, bins[i].min);
				b = math::Max(b, bins[i].max);
				n += bins[i].count;
				if (n == 0 || n == task.count)
					continue;
				if (const float cost = HalfArea(b - a) * float(n) + right[i + 1]; cost < bestCost) {
					bestCost = cost;
					bestAxis = axis;
					bestSplit = i;
				}
			}
		}
		uint32_t mid = 0;
		if (bestAxis >= 0) {
			const float extent = cHi[bestAxis] - cLo[bestAxis];
			const auto it = std::partition(order.begin() + task.first, order.begin() + task.first + task.count, [&](uint32_t i) {
				return std::min(kBins - 1, int((items[i].center[bestAxis] - cLo[bestAxis]) / extent * float(kBins))) <= bestSplit;
			});
			mid = uint32_t(it - order.begin());
		} else if (task.count > 32) { // triangles superposés : coupe par moitié, faute de mieux
			mid = task.first + task.count / 2;
		} else {
			continue;
		}
		const uint32_t child = uint32_t(m_nodes.size());
		m_nodes.push_back({});
		m_nodes.push_back({});
		m_nodes[task.node].first = child;
		m_nodes[task.node].count = 0;
		stack.push_back({child, task.first, mid - task.first, task.depth + 1});
		stack.push_back({child + 1, mid, task.first + task.count - mid, task.depth + 1});
	}
	std::vector<Triangle> sorted;
	sorted.reserve(order.size());
	for (const uint32_t i : order)
		sorted.push_back(m_triangles[i]);
	m_triangles = std::move(sorted);
	m_bounds = {m_nodes[0].min, m_nodes[0].max};

	// Triangles émissifs, tirés en proportion de leur puissance.
	m_emitterOf.assign(m_triangles.size(), -1);
	float total = 0.f;
	for (size_t i = 0; i < m_triangles.size(); ++i) {
		const Triangle &t = m_triangles[i];
		const Material &m = m_materials[size_t(t.material)];
		const float power = m.unlit || m.opacity < 1.f ? 0.f : Luminance(m.emissive) * t.e1.Cross(t.e2).Length() * 0.5f;
		if (!(power > 0.f))
			continue;
		m_emitterOf[i] = int32_t(m_emitters.size());
		m_emitters.push_back(uint32_t(i));
		m_emitterChance.push_back(power);
		m_emitterCdf.push_back(total += power);
	}
	for (float &p : m_emitterChance)
		p /= total;
	for (float &p : m_emitterCdf)
		p /= total;
}

template <typename OnHit> void Scene::Traverse(const math::FRay &ray, float tMin, float &tMax, OnHit &&onHit) const noexcept {
	if (m_nodes.empty())
		return;
	const auto inverse = [](float d) { return 1.f / (std::fabs(d) > 1e-20f ? d : std::copysign(1e-20f, d)); };
	const FVector3 inv{inverse(ray.dir.x), inverse(ray.dir.y), inverse(ray.dir.z)};
	const auto enter = [&](const Node &n) {
		const FVector3 a = (n.min - ray.origin) * inv, b = (n.max - ray.origin) * inv;
		const float near = std::max({std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), tMin});
		// Marge d'un arrondi : un triangle posé dans le plan de sa boîte n'est jamais manqué.
		const float far = std::min({std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}) * 1.0000004f;
		return near <= std::min(far, tMax) ? near : std::numeric_limits<float>::infinity();
	};
	uint32_t stack[64];
	int top = 0;
	uint32_t current = 0;
	if (std::isinf(enter(m_nodes[0])))
		return;
	for (;;) {
		const Node &node = m_nodes[current];
		if (node.count > 0) {
			for (uint32_t i = node.first; i < node.first + node.count; ++i) { // Möller–Trumbore
				const Triangle &t = m_triangles[i];
				const FVector3 p = ray.dir.Cross(t.e2);
				const float det = t.e1.Dot(p);
				if (std::fabs(det) < 1e-20f)
					continue;
				const float invDet = 1.f / det;
				const FVector3 s = ray.origin - t.a;
				const float u = s.Dot(p) * invDet;
				if (u < 0.f || u > 1.f)
					continue;
				const FVector3 q = s.Cross(t.e1);
				const float v = ray.dir.Dot(q) * invDet;
				if (v < 0.f || u + v > 1.f)
					continue;
				const float d = t.e2.Dot(q) * invDet;
				if (d > tMin && d < tMax && !onHit(Hit{d, i, u, v}))
					return;
			}
		} else {
			uint32_t first = node.first, second = node.first + 1;
			float a = enter(m_nodes[first]), b = enter(m_nodes[second]);
			if (b < a) {
				std::swap(a, b);
				std::swap(first, second);
			}
			if (!std::isinf(a)) {
				if (!std::isinf(b))
					stack[top++] = second;
				current = first;
				continue;
			}
		}
		// Les nœuds empilés sont retestés : `tMax` a pu diminuer.
		do {
			if (top == 0)
				return;
			current = stack[--top];
		} while (std::isinf(enter(m_nodes[current])));
	}
}

bool Scene::Intersect(const math::FRay &ray, float tMin, float tMax, Hit &hit) const noexcept {
	bool found = false;
	Traverse(ray, tMin, tMax, [&](const Hit &h) {
		hit = h;
		tMax = h.t;
		found = true;
		return true;
	});
	return found;
}

FVector3 Scene::Transmittance(const math::FRay &ray, float tMin, float tMax) const noexcept {
	FVector3 through(1.f);
	Traverse(ray, tMin, tMax, [&](const Hit &h) {
		const Material &m = m_materials[size_t(m_triangles[h.triangle].material)];
		if (m.opacity >= 1.f) {
			through = {};
			return false;
		}
		through *= m.color * (1.f - m.opacity);
		return true;
	});
	return through;
}

} // namespace pathtrace
