#include "pathtrace/pathtrace.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pathtrace {

namespace {

constexpr float kPi = math::PI;
constexpr float kInfinity = std::numeric_limits<float>::infinity();

/// PCG32 : une suite indépendante par (pixel, passe).
struct Random {
	uint64_t state;
	explicit Random(uint64_t seed) noexcept {
		seed = (seed ^ (seed >> 30)) * 0xbf58476d1ce4e5b9ull; // SplitMix64 : graines voisines décorrélées
		seed = (seed ^ (seed >> 27)) * 0x94d049bb133111ebull;
		state = seed ^ (seed >> 31);
	}
	float Next() noexcept {
		const uint64_t old = state;
		state = old * 6364136223846793005ull + 1442695040888963407ull;
		const uint32_t x = uint32_t(((old >> 18) ^ old) >> 27), rot = uint32_t(old >> 59);
		return float(((x >> rot) | (x << ((32 - rot) & 31))) >> 8) * 0x1p-24f;
	}
};

float Luminance(const FVector3 &c) { return c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f; }
float MaxOf(const FVector3 &c) { return std::max({c.x, c.y, c.z}); }
bool IsFinite(const FVector3 &c) { return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z); }

/// Repère orthonormé autour de `n` (Duff et al., sans branche).
struct Frame {
	FVector3 t, b, n;
	explicit Frame(const FVector3 &normal) noexcept : n(normal) {
		const float s = std::copysign(1.f, n.z), a = -1.f / (s + n.z), c = n.x * n.y * a;
		t = {1.f + s * n.x * n.x * a, s * c, -s * n.x};
		b = {c, s + n.y * n.y * a, -n.y};
	}
	[[nodiscard]] FVector3 ToWorld(const FVector3 &v) const noexcept { return t * v.x + b * v.y + n * v.z; }
	[[nodiscard]] FVector3 ToLocal(const FVector3 &v) const noexcept { return {v.Dot(t), v.Dot(b), v.Dot(n)}; }
};

/// Surface au point touché, prête à éclairer. Directions dans le repère local (z : normale).
struct Surface {
	FVector3 albedo, f0;
	float metallic = 0.f, alpha = 0.25f, opacity = 1.f;

	[[nodiscard]] FVector3 Fresnel(float c) const noexcept {
		const float k = std::pow(std::clamp(1.f - c, 0.f, 1.f), 5.f);
		return f0 + (FVector3(1.f) - f0) * k;
	}
	/// Λ de Smith pour GGX.
	[[nodiscard]] float Lambda(float cosine) const noexcept {
		const float c2 = cosine * cosine;
		return 0.5f * (std::sqrt(1.f + alpha * alpha * std::max(0.f, 1.f - c2) / std::max(c2, 1e-8f)) - 1.f);
	}
	[[nodiscard]] float Distribution(const FVector3 &h) const noexcept {
		const float a2 = alpha * alpha;
		// sin² calculé depuis x et y : exact près de la normale, où 1 − z² perd ses chiffres.
		const float d = (h.x * h.x + h.y * h.y) + h.z * h.z * a2;
		return a2 / (kPi * d * d);
	}
	/// Chance de tirer le reflet plutôt que le diffus.
	[[nodiscard]] float SpecularChance(float nv) const noexcept {
		const float s = Luminance(Fresnel(nv)), d = Luminance(albedo) * (1.f - metallic) * opacity * (1.f - s);
		return std::clamp(s / std::max(s + d, 1e-6f), 0.1f, metallic >= 1.f ? 1.f : 0.9f);
	}
	/// BRDF × cosinus, et densité de `Sample` pour cette direction.
	[[nodiscard]] FVector3 Evaluate(const FVector3 &v, const FVector3 &l, float &pdf) const noexcept {
		pdf = 0.f;
		if (l.z <= 0.f || v.z <= 0.f)
			return {};
		const FVector3 h = (v + l).Normalized();
		const float vh = std::max(v.Dot(h), 0.f), d = Distribution(h), lv = Lambda(v.z), ll = Lambda(l.z);
		const FVector3 f = Fresnel(vh);
		const float chance = SpecularChance(v.z);
		pdf = chance * d / ((1.f + lv) * 4.f * v.z) + (1.f - chance) * l.z / kPi;
		const FVector3 diffuse = (FVector3(1.f) - f) * albedo * ((1.f - metallic) * opacity * l.z / kPi);
		return diffuse + f * (d / ((1.f + lv + ll) * 4.f * v.z));
	}
	[[nodiscard]] FVector3 Sample(const FVector3 &v, Random &rng) const noexcept {
		const float choose = rng.Next(), u1 = rng.Next(), phi = 2.f * kPi * rng.Next();
		if (choose >= SpecularChance(v.z)) { // cosinus
			const float r = std::sqrt(u1);
			return {r * std::cos(phi), r * std::sin(phi), std::sqrt(std::max(0.f, 1.f - u1))};
		}
		// Normales visibles de GGX (Dupuy et Benyoub, calotte sphérique).
		const FVector3 wv = FVector3{v.x * alpha, v.y * alpha, v.z}.Normalized();
		const float z = (1.f - u1) * (1.f + wv.z) - wv.z, s = std::sqrt(std::clamp(1.f - z * z, 0.f, 1.f));
		const FVector3 c = FVector3{s * std::cos(phi), s * std::sin(phi), z} + wv;
		const FVector3 h = FVector3{c.x * alpha, c.y * alpha, std::max(c.z, 1e-7f)}.Normalized();
		return h * (2.f * v.Dot(h)) - v;
	}
};

} // namespace

/// Un chemin complet par appel. Accède aux données internes de la scène.
struct Tracer {
	const Scene &scene;
	const Settings &settings;

	/// Point décollé de la surface, du côté de `side` : évite de retoucher le même triangle.
	[[nodiscard]] static FVector3 Offset(const FVector3 &p, const FVector3 &normal, const FVector3 &side) noexcept {
		const float scale = 1e-4f * std::max(1.f, std::max({std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)}) * 0.1f);
		return p + normal * (side.Dot(normal) >= 0.f ? scale : -scale);
	}

	[[nodiscard]] FVector3 Direct(const FVector3 &p, const FVector3 &geometric, const Frame &frame, const FVector3 &v, const Surface &surface, bool allLamps, Random &rng) const {
		FVector3 sum{};
		// Éclairement `light` venu de `dir` (unitaire), source à `distance`.
		const auto add = [&](const FVector3 &dir, float distance, const FVector3 &light, float lightPdf) {
			const FVector3 l = frame.ToLocal(dir);
			if (l.z <= 0.f || dir.Dot(geometric) <= 0.f || MaxOf(light) <= 0.f)
				return;
			float pdf = 0.f;
			FVector3 value = surface.Evaluate(v, l, pdf) * light;
			if (lightPdf > 0.f) // source étendue, aussi atteinte par les rebonds : heuristique de puissance
				value *= lightPdf * lightPdf / (lightPdf * lightPdf + pdf * pdf);
			if (MaxOf(value) > 0.f)
				sum += value * scene.Transmittance({Offset(p, geometric, dir), dir}, 0.f, distance);
		};
		const Sky &sky = scene.sky;
		if (sky.sunIntensity > 0.f) {
			const Frame sun((-sky.sunDirection).Normalized());
			const float r = std::sqrt(rng.Next()) * std::tan(sky.sunAngle * 0.5f), phi = 2.f * kPi * rng.Next();
			add(sun.ToWorld(FVector3{r * std::cos(phi), r * std::sin(phi), 1.f}).Normalized(), kInfinity, sky.sunColor * sky.sunIntensity, 0.f);
		}
		if (const size_t lamps = scene.m_lamps.size(); lamps > 0) {
			const auto lamp = [&](const Lamp &light, float weight) {
				const FVector3 to = light.position - p;
				const float distance = to.Length();
				if (distance >= light.range || distance < 1e-5f)
					return;
				const FVector3 dir = to / distance;
				float cone = 1.f;
				if (light.cosOuter > -1.f) {
					const float k = std::clamp((-dir.Dot(light.direction.Normalized()) - light.cosOuter) / std::max(light.cosInner - light.cosOuter, 1e-4f), 0.f, 1.f);
					cone = k * k * (3.f - 2.f * k);
				}
				const float fall = std::clamp(1.f - std::pow(distance / light.range, 4.f), 0.f, 1.f);
				add(dir, distance - light.radius, light.color * (weight * cone * fall * fall / (distance * distance + 1.f)), 0.f);
			};
			if (allLamps)
				for (const Lamp &l : scene.m_lamps)
					lamp(l, 1.f);
			else
				lamp(scene.m_lamps[std::min(lamps - 1, size_t(rng.Next() * float(lamps)))], float(lamps));
		}
		if (!scene.m_emitters.empty()) {
			const auto it = std::ranges::upper_bound(scene.m_emitterCdf, rng.Next());
			const size_t k = std::min(size_t(it - scene.m_emitterCdf.begin()), scene.m_emitters.size() - 1);
			const Scene::Triangle &t = scene.m_triangles[scene.m_emitters[k]];
			const float s = std::sqrt(rng.Next()), b1 = 1.f - s, b2 = rng.Next() * s;
			const FVector3 to = t.a + t.e1 * b1 + t.e2 * b2 - p;
			const float d2 = to.LengthSq(), distance = std::sqrt(d2);
			if (distance > 1e-4f) {
				const FVector3 dir = to / distance, area = t.e1.Cross(t.e2);
				const float facing = std::fabs(dir.Dot(area)) * 0.5f; // cosinus × aire
				if (facing > 1e-12f) {
					const float pdf = scene.m_emitterChance[k] * d2 / facing;
					add(dir, distance * 0.9999f - 1e-4f, Emission(t, b1, b2) / pdf, pdf);
				}
			}
		}
		return sum;
	}

	[[nodiscard]] FVector3 Emission(const Scene::Triangle &t, float b1, float b2) const noexcept {
		const Material &m = scene.m_materials[size_t(t.material)];
		if (m.texture < 0)
			return m.emissive;
		const FVector2 uv = t.uv[0] * (1.f - b1 - b2) + t.uv[1] * b1 + t.uv[2] * b2;
		return m.emissive * scene.m_textures[size_t(m.texture)].Sample(uv * m.uvScale);
	}

	/// Lumière reçue le long de `ray` ; `covered` : le premier rayon a touché de la matière.
	[[nodiscard]] FVector3 Radiance(math::FRay ray, Random &rng, bool &covered) const {
		FVector3 sum{}, throughput(1.f), lastPoint = ray.origin;
		float lastPdf = 0.f; // densité du dernier rebond ; 0 : rayon de caméra
		int bounce = 0;
		float fogDistance = -1.f;
		covered = false;
		const auto gather = [&](FVector3 value) {
			if (!IsFinite(value))
				return;
			if (bounce > 0 && settings.clampIndirect > 0.f)
				if (const float peak = MaxOf(value); peak > settings.clampIndirect)
					value *= settings.clampIndirect / peak;
			sum += value;
		};
		// Les traversées de verre ne comptent pas comme rebonds, mais restent bornées.
		for (int step = 0; step < settings.maxBounces + 33; ++step) {
			Hit hit;
			if (!scene.Intersect(ray, 0.f, kInfinity, hit)) {
				gather(throughput * (bounce == 0 && !settings.showSky ? settings.background : scene.sky.Color(ray.dir)));
				break;
			}
			const Scene::Triangle &t = scene.m_triangles[hit.triangle];
			const Material &m = scene.m_materials[size_t(t.material)];
			const float b0 = 1.f - hit.b1 - hit.b2;
			const FVector3 p = t.a + t.e1 * hit.b1 + t.e2 * hit.b2; // plus précis que `ray.At`
			const FVector2 uv = (t.uv[0] * b0 + t.uv[1] * hit.b1 + t.uv[2] * hit.b2) * m.uvScale;
			const Texture *texture = m.texture >= 0 ? &scene.m_textures[size_t(m.texture)] : nullptr;
			const FVector3 texel = texture ? texture->Sample(uv) : FVector3(1.f);
			const FVector3 albedo = math::Min(m.color * texel, FVector3(1.f));
			if (fogDistance < 0.f)
				fogDistance = (p - ray.origin).Length();
			if (m.unlit) { // même courbe que le rendu temps réel
				gather(throughput * FVector3{std::pow(albedo.x, 1.f / 2.2f), std::pow(albedo.y, 1.f / 2.2f), std::pow(albedo.z, 1.f / 2.2f)});
				covered = true;
				break;
			}
			if (MaxOf(m.emissive) > 0.f) {
				float weight = 1.f;
				if (const int32_t k = scene.m_emitterOf[hit.triangle]; k >= 0 && lastPdf > 0.f) {
					const float facing = std::fabs(ray.dir.Dot(t.e1.Cross(t.e2))) * 0.5f;
					const float pdf = facing > 1e-12f ? scene.m_emitterChance[size_t(k)] * (p - lastPoint).LengthSq() / facing : 0.f;
					weight = lastPdf * lastPdf / (lastPdf * lastPdf + pdf * pdf);
				}
				gather(throughput * Emission(t, hit.b1, hit.b2) * weight);
			}
			FVector3 geometric = t.e1.Cross(t.e2).Normalized();
			if (geometric.Dot(ray.dir) > 0.f)
				geometric = -geometric;
			FVector3 normal = (t.n[0] * b0 + t.n[1] * hit.b1 + t.n[2] * hit.b2).Normalized();
			if (normal.Dot(geometric) < 0.f)
				normal = -normal;
			if (m.bump != 0.f && texture && t.dpdu.LengthSq() > 0.f)
				normal = Bump(*texture, uv, m, t, normal);
			const FVector3 view = -ray.dir;
			if (normal.LengthSq() < 0.5f || normal.Dot(view) < 1e-3f) // normale lissée tournée vers l'arrière
				normal = geometric;
			const Frame frame(normal);
			const FVector3 v = frame.ToLocal(view);
			if (v.z <= 0.f) { // vue rasante, à la précision près
				covered = true;
				break;
			}
			const float rough = std::clamp(m.roughness, 0.03f, 1.f);
			const Surface surface{albedo, FVector3(0.04f) * (1.f - m.metallic) + albedo * m.metallic, m.metallic, rough * rough, m.opacity};
			if (m.opacity < 1.f) { // verre mince : tout droit, sinon reflet ou teinte
				const float pass = (1.f - m.opacity) * (1.f - Luminance(surface.Fresnel(v.z)));
				if (rng.Next() < pass) {
					throughput *= m.color;
					ray.origin = Offset(p, geometric, ray.dir);
					continue; // `lastPdf` et `lastPoint` inchangés : même direction depuis le même point
				}
				throughput /= 1.f - pass;
			}
			covered = true;
			gather(throughput * Direct(p, geometric, frame, v, surface, bounce == 0, rng));
			if (bounce >= settings.maxBounces)
				break;
			const FVector3 l = surface.Sample(v, rng);
			float pdf = 0.f;
			const FVector3 value = surface.Evaluate(v, l, pdf);
			const FVector3 dir = frame.ToWorld(l);
			if (!(pdf > 0.f) || dir.Dot(geometric) <= 0.f)
				break;
			throughput *= value / pdf;
			if (++bounce > 2) { // roulette russe
				const float keep = std::clamp(MaxOf(throughput), 0.05f, 0.95f);
				if (rng.Next() >= keep)
					break;
				throughput /= keep;
			}
			if (!IsFinite(throughput) || MaxOf(throughput) <= 0.f)
				break;
			lastPdf = pdf;
			lastPoint = p;
			ray = {Offset(p, geometric, dir), dir.Normalized()};
		}
		if (scene.sky.fogDensity > 0.f && covered) {
			const float k = std::exp(-scene.sky.fogDensity * fogDistance);
			sum = sum * k + scene.sky.fogColor * (1.f - k);
		}
		return sum;
	}

	/// Normale inclinée par la hauteur lue dans l'alpha de la texture (différences centrées).
	[[nodiscard]] static FVector3 Bump(const Texture &texture, FVector2 uv, const Material &m, const Scene::Triangle &t, const FVector3 &n) noexcept {
		const auto height = [&](FVector2 at) { return texture.Height(at) * m.bump; };
		const float du = 1.f / float(texture.width), dv = 1.f / float(texture.height);
		// Dérivées de la position selon la texture répétée.
		const FVector3 pu = t.dpdu / (std::fabs(m.uvScale.x) > 1e-9f ? m.uvScale.x : 1e-9f), pv = t.dpdv / (std::fabs(m.uvScale.y) > 1e-9f ? m.uvScale.y : 1e-9f);
		const float hu = (height(uv + FVector2{du, 0.f}) - height(uv - FVector2{du, 0.f})) / (2.f * du);
		const float hv = (height(uv + FVector2{0.f, dv}) - height(uv - FVector2{0.f, dv})) / (2.f * dv);
		const FVector3 r1 = pv.Cross(n), r2 = n.Cross(pu);
		const float det = pu.Dot(r1);
		const FVector3 bent = n * std::fabs(det) - (r1 * hu + r2 * hv) * std::copysign(1.f, det);
		return bent.LengthSq() > 1e-24f ? bent.Normalized() : n;
	}
};

// ── Image ─────────────────────────────────────────────────────────────────────

void Film::Reset(uint32_t width, uint32_t height) {
	m_width = width;
	m_height = height;
	m_samples = 0;
	m_sum.assign(size_t(width) * height, {});
}

FVector3 Film::Pixel(uint32_t x, uint32_t y) const noexcept {
	if (x >= m_width || y >= m_height || m_samples == 0)
		return {};
	return m_sum[size_t(y) * m_width + x].Xyz() / float(m_samples);
}

float Film::Coverage(uint32_t x, uint32_t y) const noexcept {
	if (x >= m_width || y >= m_height || m_samples == 0)
		return 0.f;
	return m_sum[size_t(y) * m_width + x].w / float(m_samples);
}

std::vector<uint8_t> Film::Resolve(float exposure, float saturation, bool transparent) const {
	std::vector<uint8_t> out(m_sum.size() * 4);
	const float scale = m_samples ? exposure / float(m_samples) : 0.f;
	for (size_t i = 0; i < m_sum.size(); ++i) {
		FVector3 c = math::Max(m_sum[i].Xyz(), FVector3{}) * scale;
		const float coverage = m_samples ? std::clamp(m_sum[i].w / float(m_samples), 0.f, 1.f) : 0.f;
		if (transparent && coverage > 0.f)
			c /= coverage; // alpha non prémultiplié (PNG) ; fond supposé noir : voir `Settings::background`
		for (int k = 0; k < 3; ++k) // ACES (Narkowicz), comme post.frag
			c[k] = std::clamp((c[k] * (2.51f * c[k] + 0.03f)) / (c[k] * (2.43f * c[k] + 0.59f) + 0.14f), 0.f, 1.f);
		const float l = c.x * 0.299f + c.y * 0.587f + c.z * 0.114f;
		for (int k = 0; k < 3; ++k) {
			const float v = std::pow(std::clamp(l + (c[k] - l) * saturation, 0.f, 1.f), 1.f / 2.2f);
			out[i * 4 + size_t(k)] = uint8_t(v * 255.f + 0.5f);
		}
		out[i * 4 + 3] = transparent ? uint8_t(coverage * 255.f + 0.5f) : 255;
	}
	return out;
}

bool RenderPass(const Scene &scene, const Camera &camera, const Settings &settings, Film &film, jobs::ThreadPool &pool, const std::atomic<bool> *cancel) {
	if (!scene.Ready() || film.m_sum.empty())
		return false;
	const uint32_t width = film.m_width, height = film.m_height, sample = film.m_samples;
	const float aspect = float(width) / float(height);
	const Tracer tracer{scene, settings};
	std::vector<math::FVector4> pass(film.m_sum.size()); // passe annulée : l'image reste entière
	const auto stopped = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
	jobs::ParallelFor(pool, 0, height, 4, [&](size_t row) {
		if (stopped())
			return;
		for (uint32_t x = 0; x < width; ++x) {
			const size_t index = row * width + x;
			Random pixel((uint64_t(settings.seed) << 40) ^ (index * 0x9e3779b97f4a7c15ull));
			// Position dans le pixel : suite R2 décalée par pixel, bien répartie d'une passe à l'autre.
			const auto spread = [&](float step) {
				const double at = double(pixel.Next()) + double(sample) * double(step);
				return float(at - std::floor(at));
			};
			const float jx = spread(0.7548776662f), jy = spread(0.5698402910f);
			Random rng((uint64_t(settings.seed) << 40) ^ (index * 0x9e3779b97f4a7c15ull) ^ (uint64_t(sample + 1) * 0xd1342543de82ef95ull));
			FVector2 lens{};
			if (camera.aperture > 0.f) {
				const float r = std::sqrt(rng.Next()), phi = 2.f * kPi * rng.Next();
				lens = {r * std::cos(phi), r * std::sin(phi)};
			}
			bool covered = false;
			const FVector3 c = tracer.Radiance(camera.Ray((float(x) + jx) / float(width), (float(row) + jy) / float(height), aspect, lens), rng, covered);
			pass[index] = {c, covered ? 1.f : 0.f};
		}
	});
	if (stopped())
		return false;
	for (size_t i = 0; i < pass.size(); ++i)
		film.m_sum[i] = film.m_sum[i] + pass[i];
	++film.m_samples;
	return true;
}

} // namespace pathtrace
