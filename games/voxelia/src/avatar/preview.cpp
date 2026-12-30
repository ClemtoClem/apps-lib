#include "voxelia/avatar/preview.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>

#include <core/hash.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/render/canvas.hpp>

namespace voxelia::avatar {

using voxel::AvatarPart;

namespace {

constexpr float kDistance = 6.2f;  // caméra → centre visé, en blocs
constexpr int kMaxSamples = 1'500'000;
constexpr uint32_t kNothing = ~0u;

struct Rgb {
	float r = 0.f, g = 0.f, b = 0.f;
	Rgb operator*(float k) const { return {r * k, g * k, b * k}; }
	Rgb operator*(const Rgb &o) const { return {r * o.r, g * o.g, b * o.b}; }
	Rgb operator+(const Rgb &o) const { return {r + o.r, g + o.g, b + o.b}; }
};
Rgb Mix(const Rgb &a, const Rgb &b, float t) { return a * (1.f - t) + b * t; }

/// Ambiance du Studio : ciel, soleil et fond.
struct Theme {
	sdl3::Color top, bottom;
	Rgb ambient, sun, sky;
};
Theme ThemeFor(StudioLight l) {
	switch (l) {
	case StudioLight::Night: return {{12, 16, 34, 255}, {32, 24, 52, 255}, {0.42f, 0.46f, 0.68f}, {0.42f, 0.50f, 0.86f}, {0.30f, 0.30f, 0.62f}};
	case StudioLight::Neon: return {{16, 8, 28, 255}, {8, 18, 36, 255}, {0.52f, 0.42f, 0.66f}, {0.20f, 0.72f, 0.86f}, {1.00f, 0.28f, 0.74f}};
	case StudioLight::Biome: return {{70, 118, 158, 255}, {92, 104, 70, 255}, {0.76f, 0.77f, 0.72f}, {0.60f, 0.55f, 0.42f}, {0.52f, 0.72f, 0.92f}};
	default: return {{28, 36, 52, 255}, {16, 20, 30, 255}, {0.76f, 0.76f, 0.78f}, {0.56f, 0.54f, 0.50f}, {0.44f, 0.62f, 0.80f}};
	}
}

/// Repère du corps → repère de la caméra → pixels. La caméra regarde vers +Z de la vue.
struct View {
	float cx = 0.f, cy = 0.f, unit = 100.f, centerY = 0.f;
	float cyaw = 1.f, syaw = 0.f, cpitch = 1.f, spitch = 0.f;

	/// `x` est inversé : vu de face, le côté droit du personnage est à gauche.
	[[nodiscard]] FVector3 Turn(const FVector3 &p) const {
		const float z = -syaw * p.x + cyaw * p.z;
		return {-(cyaw * p.x + syaw * p.z), cpitch * p.y + spitch * z, -spitch * p.y + cpitch * z};
	}
	[[nodiscard]] FVector3 ToView(const FVector3 &p) const { return Turn({p.x, p.y - centerY, p.z}); }
	[[nodiscard]] FVector3 ToBody(const FVector3 &v) const {
		const float y = cpitch * v.y - spitch * v.z, z = spitch * v.y + cpitch * v.z, x = -v.x;
		return {cyaw * x - syaw * z, y + centerY, syaw * x + cyaw * z};
	}
	/// Faux derrière la caméra. `inverse` : 1/profondeur, interpolable à l'écran.
	bool Project(const FVector3 &v, float &x, float &y, float &inverse) const {
		const float depth = kDistance + v.z;
		if (depth < 0.2f)
			return false;
		inverse = 1.f / depth;
		x = cx + v.x * unit * kDistance * inverse;
		y = cy - v.y * unit * kDistance * inverse;
		return true;
	}
};

enum class Skin : uint8_t { Atlas, Ink, Grass, Dirt, Stone };

struct Tri {
	std::array<float, 3> x{}, y{}, iw{}, u{}, v{}; // u et v déjà divisés par la profondeur
	std::array<FVector3, 3> n;					   // repère de la vue
	std::array<float, 3> open{1.f, 1.f, 1.f}, up{}; // ombre ambiante ; hauteur de la normale dans le repère du corps
	uint8_t code = 0;
	Skin skin = Skin::Atlas;
	bool cutout = false; // image du skin : les texels transparents laissent voir dessous
	bool glass = false;
};

float Hash01(int x, int y, uint32_t seed) {
	uint32_t h = seed ^ uint32_t(x) * 374761393u ^ uint32_t(y) * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return float((h ^ (h >> 16)) & 0xFFFF) / 65535.f;
}

float Bayer(int px, int py) {
	const int x = px & 3, y = py & 3, v = x ^ y;
	return float(((v & 1) << 3) | ((y & 1) << 2) | (v & 2) | ((y & 2) >> 1)) / 16.f - 0.46875f;
}

voxel::AvatarPose MakePose(const PreviewSettings &st) {
	voxel::AvatarInput in;
	const float t = st.time;
	in.time = t;
	switch (st.pose) {
	case PreviewPose::Run:
		in.state = voxel::AvatarState::Walk;
		in.speed = 5.4f;
		in.walkPhase = t * 7.2f;
		break;
	case PreviewPose::Attack:
		in.swing = std::max(0.05f, std::fmod(t * 1.35f, 1.f));
		break;
	case PreviewPose::Sit: in.state = voxel::AvatarState::Sit; break;
	case PreviewPose::Wave:
		in.gesture = voxel::AvatarGesture::Wave;
		in.gestureTime = std::fmod(t * 1.05f, 2.4f);
		break;
	case PreviewPose::Fly: in.state = voxel::AvatarState::Fly; break;
	default: break;
	}
	return voxel::ComputeAvatarPose(in);
}

/// Cadre visé, dans le repère du corps : centre en hauteur et étendues à montrer.
struct Framing {
	float centerY = 0.f, height = 2.f, halfWidth = 0.6f;
};
Framing FrameFor(const AvatarModel &model, PreviewFocus focus, bool worldScale) {
	const RigGeom &rg = model.Rig();
	if (worldScale) // même échelle pour tous : on compare aux blocs
		return {0.25f, 2.9f, 1.9f};
	std::vector<BoneMatrix> bones;
	PoseBones(rg, model.Mesh(0).bones, {}, bones);
	FVector3 mn(1e9f), mx(-1e9f);
	for (const BakedQuad &q : model.Mesh(0).quads)
		for (const FVector3 &p : q.p) {
			const FVector3 w = bones[q.bone].Point(p);
			mn = {std::min(mn.x, w.x), std::min(mn.y, w.y), std::min(mn.z, w.z)};
			mx = {std::max(mx.x, w.x), std::max(mx.y, w.y), std::max(mx.z, w.z)};
		}
	if (mx.y < mn.y)
		return {};
	const auto at = [&](AvatarPart p, float y) { return bones[size_t(p)].Point({0.f, y, 0.f}).y; };
	const float gs = rg.gs;
	switch (focus) {
	case PreviewFocus::Head: return {at(AvatarPart::Head, rg.headH * 0.55f), rg.headH * gs * 1.9f, rg.headW * gs * 2.2f};
	case PreviewFocus::Torso: return {at(AvatarPart::Body, rg.bodyTop * 0.5f), rg.bodyTop * gs * 1.9f, 0.62f * gs};
	case PreviewFocus::Hands: return {at(AvatarPart::ArmRight, rg.armBottom * 0.85f), 0.8f * gs, 0.75f * gs};
	case PreviewFocus::Legs: return {at(AvatarPart::Body, rg.legBottom * 0.5f), std::fabs(rg.legBottom) * gs * 1.7f, 0.6f * gs};
	case PreviewFocus::Feet: return {mn.y + 0.16f * gs, 0.8f * gs, 0.5f * gs};
	default: break;
	}
	const float height = mx.y - mn.y;
	// Une longue queue ou de grandes ailes peuvent sortir un peu du cadre : le corps reste lisible.
	const float half = std::min(std::max({mx.x, -mn.x, (mx.z - mn.z) * 0.35f}), height * 0.75f);
	return {(mn.y + mx.y) * 0.5f, height * 1.16f, half * 1.08f};
}

} // namespace

/// Tampons d'une image en cours de calcul.
struct AvatarPreview::Image {
	View view;
	int x0 = 0, y0 = 0, w = 0, h = 0; // zone calculée, en échantillons
	std::vector<voxel::ModelVertex> vertices;
	std::vector<Tri> tris;
	std::vector<float> depth;
	std::vector<uint32_t> id;
	std::vector<uint8_t> samples, rgba; // suréchantillonné, puis réduit
	int outX = 0, outY = 0, outW = 0, outH = 0;
};

void AvatarPreview::Compose(const Appearance &appearance, int width, int height, const PreviewCamera &camera, const PreviewSettings &st) {
	if (!m_image)
		m_image = std::make_shared<Image>();
	Image &im = *m_image;
	const AvatarModel &model = *m_instance.Model();
	const voxel::AvatarPose pose = st.custom ? *st.custom : MakePose(st);

	// Cadrage : va vers sa cible en un quart de seconde, sauf après une longue absence.
	const float dt = std::clamp(st.time - m_lastTime, 0.f, 0.1f);
	const bool jump = m_unit <= 0.f || st.time - m_lastTime > 0.6f || st.time < m_lastTime;
	m_lastTime = st.time;
	Framing frame{m_held[0], m_held[1], m_held[2]};
	const bool whole = camera.zoom <= 1.001f && camera.panX == 0.f && camera.panY == 0.f; // vue d'ensemble : rien ne doit en sortir
	if (!st.holdFrame || jump || m_held[1] <= 0.f || m_heldFocus != camera.focus) {
		frame = FrameFor(model, camera.focus, st.gameplayPreview);
	} else if (whole && !st.fast) {
		const Framing now = FrameFor(model, camera.focus, st.gameplayPreview);
		const float low = std::min(frame.centerY - frame.height * 0.5f, now.centerY - now.height * 0.5f), high = std::max(frame.centerY + frame.height * 0.5f, now.centerY + now.height * 0.5f);
		frame = {(low + high) * 0.5f, high - low, std::max(frame.halfWidth, now.halfWidth)};
	}
	m_held = {frame.centerY, frame.height, frame.halfWidth}, m_heldFocus = camera.focus;
	const float unit = std::min(float(height) / frame.height, float(width) * 0.5f / frame.halfWidth) * std::clamp(camera.zoom, 0.3f, 6.f);
	const float ease = jump ? 1.f : 1.f - std::exp(-dt * 11.f);
	m_centerY += (frame.centerY - m_centerY) * ease;
	m_unit = jump ? unit : m_unit * std::pow(unit / m_unit, ease);
	m_settled = std::fabs(m_unit / unit - 1.f) < 1e-3f && std::fabs(m_centerY - frame.centerY) < 1e-3f;
	if (m_settled)
		m_unit = unit, m_centerY = frame.centerY;

	View &view = im.view;
	view.centerY = m_centerY;
	view.cyaw = std::cos(camera.yaw), view.syaw = std::sin(camera.yaw);
	view.cpitch = std::cos(camera.pitch), view.spitch = std::sin(camera.pitch);

	// Le personnage avance pour de vrai en courant : cape, cheveux et queue suivent.
	m_travel += st.pose == PreviewPose::Run ? dt * 5.4f : st.pose == PreviewPose::Fly ? dt * 3.f : 0.f;
	AvatarFrame f;
	f.pose = &pose;
	f.origin = {0.f, 0.f, -m_travel};
	f.dt = dt;
	f.time = st.time;
	f.walkPhase = st.pose == PreviewPose::Run ? st.time * 7.2f : 0.f;
	f.deploy = st.deploy;
	f.flap = st.pose == PreviewPose::Fly ? 1.f : 0.f;
	f.expression = st.expression;
	f.simulate = !st.still;
	im.vertices.clear();
	const AvatarRanges ranges = m_instance.Build(f, im.vertices);

	const Theme th = ThemeFor(st.light);
	const FVector3 sun = FVector3{-0.42f, 0.66f, -0.62f}.Normalized(); // fixée à la caméra : haut, gauche, devant
	const bool cel = appearance.fx.celShading, dither = appearance.fx.dithering;

	// Suréchantillonnage 2×2 tant que l'image reste raisonnable.
	const bool skinned = model.Look().wearSkin;
	float panX = camera.panX, panY = camera.panY;
	float minX = 0.f, minY = 0.f, maxX = 0.f, maxY = 0.f;
	const auto project = [&](int samples) {
		m_samples = samples;
		view.unit = m_unit * float(samples);
		view.cx = (float(width) * 0.5f + panX) * float(samples);
		view.cy = (float(height) * 0.5f + panY) * float(samples);
		im.tris.clear();
		minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
		const auto add = [&](const std::array<FVector3, 3> &p, const std::array<std::array<float, 2>, 3> &uv, const std::array<FVector3, 3> &normals, const std::array<float, 3> &open, uint8_t code, Skin skin, bool glass) {
			Tri t;
			const std::array<FVector3, 3> w{view.ToView(p[0]), view.ToView(p[1]), view.ToView(p[2])};
			// `Turn` inverse x : le produit vectoriel change de sens. Les blocs du décor donnent leur seule normale.
			const FVector3 face = skin == Skin::Atlas || skin == Skin::Ink ? (w[2] - w[0]).Cross(w[1] - w[0]) : view.Turn(normals[0]);
			if (face.Dot(FVector3{0.f, 0.f, -kDistance} - w[0]) <= 0.f)
				return;
			for (size_t i = 0; i < 3; ++i) {
				if (!view.Project(w[i], t.x[i], t.y[i], t.iw[i]))
					return;
				t.u[i] = uv[i][0] * t.iw[i], t.v[i] = uv[i][1] * t.iw[i];
				t.n[i] = view.Turn(normals[i]), t.up[i] = normals[i].y, t.open[i] = open[i];
				minX = std::min(minX, t.x[i]), maxX = std::max(maxX, t.x[i]);
				minY = std::min(minY, t.y[i]), maxY = std::max(maxY, t.y[i]);
			}
			t.code = code, t.skin = skin, t.glass = glass;
			constexpr float kSkinCorner = 64.f / float(AvatarModel::kAtlas);
			const float tall = float(model.AtlasHeight()) / float(AvatarModel::kAtlas); // peau ajourée, ou image d'une pièce
			t.cutout = skin == Skin::Atlas && (std::ranges::all_of(uv, [&](const std::array<float, 2> &c) { return skinned && c[0] <= kSkinCorner && c[1] * tall <= kSkinCorner; }) ||
											   std::ranges::all_of(uv, [&](const std::array<float, 2> &c) { return c[1] * tall > 1.f; }));
			im.tris.push_back(t);
		};
		if (st.gameplayPreview) { // sol d'herbe, un bloc et une pile de deux
			const auto face = [&](FVector3 o, FVector3 du, FVector3 dv, float tu, float tv, float u0, float v0, FVector3 n, Skin skin) {
				const std::array<FVector3, 4> p{o, o + du, o + du + dv, o + dv};
				const std::array<std::array<float, 2>, 4> uv{{{u0, v0}, {u0 + tu, v0}, {u0 + tu, v0 + tv}, {u0, v0 + tv}}};
				add({p[0], p[1], p[2]}, {uv[0], uv[1], uv[2]}, {n, n, n}, {1.f, 1.f, 1.f}, 0, skin, false);
				add({p[0], p[2], p[3]}, {uv[0], uv[2], uv[3]}, {n, n, n}, {1.f, 1.f, 1.f}, 0, skin, false);
			};
			const auto block = [&](float x, float y, float z, float w, float h, Skin top, Skin side, float d = 1.f) {
				face({x, y + h, z}, {w, 0, 0}, {0, 0, d}, w * 16.f, d * 16.f, x * 16.f, z * 16.f, {0, 1, 0}, top);
				face({x, y + h, z}, {w, 0, 0}, {0, -h, 0}, w * 16.f, h * 16.f, 0.f, 0.f, {0, 0, -1}, side);
				face({x, y + h, z + d}, {w, 0, 0}, {0, -h, 0}, w * 16.f, h * 16.f, 0.f, 0.f, {0, 0, 1}, side);
				face({x, y + h, z}, {0, 0, d}, {0, -h, 0}, d * 16.f, h * 16.f, 0.f, 0.f, {-1, 0, 0}, side);
				face({x + w, y + h, z}, {0, 0, d}, {0, -h, 0}, d * 16.f, h * 16.f, 0.f, 0.f, {1, 0, 0}, side);
			};
			block(-2.5f, -1.4f, -1.5f, 5.f, 0.5f, Skin::Grass, Skin::Dirt, 4.f);
			block(-2.f, -0.9f, 0.6f, 1.f, 1.f, Skin::Grass, Skin::Dirt);
			block(1.f, -0.9f, 0.6f, 1.f, 2.f, Skin::Stone, Skin::Stone);
		}
		const auto range = [&](uint32_t first, uint32_t count, bool glass) {
			for (uint32_t i = first; i + 2 < first + count; i += 3) {
				const voxel::ModelVertex *v = &im.vertices[i];
				std::array<FVector3, 3> n;
				std::array<float, 3> open;
				uint8_t code = 0;
				for (size_t k = 0; k < 3; ++k) { // inverse de `PackSurface`
					n[k] = {v[k].nx, v[k].ny, v[k].nz};
					const float len = std::max(n[k].Length(), 1e-4f), packed = len - 0.5f, kind = std::clamp(std::floor(packed), 0.f, float(SurfaceCode::Count) - 1.f);
					n[k] = n[k] * (1.f / len), open[k] = std::clamp((packed - kind - 0.05f) / 0.9f, 0.f, 1.f), code = uint8_t(kind);
				}
				add({FVector3{v[0].x, v[0].y, v[0].z}, FVector3{v[1].x, v[1].y, v[1].z}, FVector3{v[2].x, v[2].y, v[2].z}},
					{{{v[0].u, v[0].v}, {v[1].u, v[1].v}, {v[2].u, v[2].v}}}, n, open, code, code == uint8_t(SurfaceCode::Outline) ? Skin::Ink : Skin::Atlas, glass);
			}
		};
		range(ranges.opaqueFirst, ranges.opaqueCount, false);
		range(ranges.glassFirst, ranges.glassCount, true);
		const int limitX = width * samples, limitY = height * samples;
		im.x0 = std::clamp(int(std::floor(minX)) - 1, 0, limitX) / samples * samples, im.y0 = std::clamp(int(std::floor(minY)) - 1, 0, limitY) / samples * samples;
		im.w = std::max(0, (std::clamp(int(std::ceil(maxX)) + 2, 0, limitX) - im.x0 + samples - 1) / samples * samples);
		im.h = std::max(0, (std::clamp(int(std::ceil(maxY)) + 2, 0, limitY) - im.y0 + samples - 1) / samples * samples);
	};
	if (camera.fit) { // une pièce seule : elle remplit la vue, où qu'elle soit sur le corps
		for (int pass = 0; pass < 2; ++pass) {
			project(1);
			if (im.tris.empty())
				break;
			const float scale = std::clamp(0.86f * std::min(float(width) / std::max(maxX - minX, 1.f), float(height) / std::max(maxY - minY, 1.f)), 0.2f, 14.f);
			panX = (panX - ((minX + maxX) - float(width)) * 0.5f) * scale, panY = (panY - ((minY + maxY) - float(height)) * 0.5f) * scale;
			m_unit *= scale;
		}
	}
	project(st.fast ? 1 : 2);
	if (m_samples > 1 && im.w * im.h > kMaxSamples)
		project(1);
	const int ss = m_samples;
	im.outX = im.x0 / ss, im.outY = im.y0 / ss, im.outW = im.w / ss, im.outH = im.h / ss;
	if (im.outW <= 0 || im.outH <= 0) {
		im.outW = im.outH = 0;
		return;
	}
	const size_t count = size_t(im.w) * size_t(im.h);
	im.depth.resize(count), im.id.resize(count), im.samples.resize(count * 4), im.rgba.resize(size_t(im.outW) * size_t(im.outH) * 4);

	const uint8_t *atlas = model.Atlas().data();
	const int atlasHeight = model.AtlasHeight();
	const float invUnit = 1.f / view.unit;
	const auto opaqueAt = [&](float u, float v) {
		constexpr int kA = AvatarModel::kAtlas;
		return atlas[(size_t(std::clamp(int(v * float(atlasHeight)), 0, atlasHeight - 1)) * kA + size_t(std::clamp(int(u * float(kA)), 0, kA - 1))) * 4 + 3] >= 128;
	};
	const auto shade = [&](const Tri &t, float px, float py, float iw, float w0, float w1, float w2, uint8_t *out) {
		const float depth = 1.f / iw;
		const auto mix = [&](const std::array<float, 3> &a) { return a[0] * w0 + a[1] * w1 + a[2] * w2; };
		const float u = mix(t.u) * depth, v = mix(t.v) * depth;
		Rgb c;
		if (t.skin == Skin::Ink) {
			out[0] = 13, out[1] = 15, out[2] = 23, out[3] = 255;
			return;
		}
		if (t.skin == Skin::Atlas) {
			constexpr int kA = AvatarModel::kAtlas;
			const int tx = std::clamp(int(u * float(kA)), 0, kA - 1), ty = std::clamp(int(v * float(atlasHeight)), 0, atlasHeight - 1);
			const uint8_t *p = atlas + (size_t(ty) * kA + size_t(tx)) * 4;
			c = Rgb{float(p[0]), float(p[1]), float(p[2])} * (1.f / 255.f);
		} else { // blocs de référence : grain au pixel, ombre du personnage sur l'herbe
			const int tx = int(std::floor(u)), ty = int(std::floor(v));
			const float n = Hash01(tx, ty, t.skin == Skin::Grass ? 7u : t.skin == Skin::Dirt ? 11u : 23u);
			c = t.skin == Skin::Stone ? Rgb{0.46f, 0.47f, 0.50f} * (0.84f + 0.26f * n)
				: t.skin == Skin::Dirt && ty >= 3						 ? Rgb{0.46f, 0.32f, 0.21f} * (0.82f + 0.30f * n)
																		 : Rgb{0.36f, 0.58f, 0.26f} * (0.84f + 0.28f * n);
			if ((tx & 15) == 0 || (ty & 15) == 0)
				c = c * 0.9f;
			if (t.skin == Skin::Grass) {
				const float r = std::sqrt(u * u + v * v) / 16.f;
				c = c * (0.62f + 0.38f * std::clamp((r - 0.22f) / 0.35f, 0.f, 1.f));
			}
		}
		const FVector3 n = (t.n[0] * w0 + t.n[1] * w1 + t.n[2] * w2).Normalized();
		const float ndl = n.Dot(sun), up = mix(t.up);
		Rgb rgb = c * (th.ambient + th.sun * std::max(ndl, 0.f)) * (0.82f + 0.18f * up);
		if (t.skin == Skin::Atlas) { // mêmes règles que `ShadeAvatar` (model.frag)
			const FVector3 ray = FVector3{(px - view.cx) * invUnit, (view.cy - py) * invUnit, kDistance}.Normalized();
			const auto smooth = [](float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.f, 1.f); return x * x * (3.f - 2.f * x); };
			const float open = 0.42f + 0.58f * mix(t.open), ndv = std::max(-n.Dot(ray), 0.f);
			float lit = std::pow(std::clamp((ndl + 0.22f) / 1.22f, 0.f, 1.f), 1.25f), sky = 0.64f + 0.36f * smooth(-1.f, 0.9f, up);
			if (cel) {
				lit = lit > 0.55f ? 0.95f : lit > 0.20f ? 0.5f : 0.f;
				sky = sky > 0.88f ? 1.f : sky > 0.74f ? 0.86f : 0.68f;
			}
			const float away = 1.f - ndv, rim = away * away * away, edge = away * away * open;
			rgb = c * ((th.ambient + th.sun * (lit * 1.08f)) * (sky * open) + th.sky * (rim * 0.30f * open));
			const FVector3 h = (sun - ray).Normalized();
			const float gloss = std::max(0.f, n.Dot(h));
			const auto white = [&](float k) { return Rgb{k, k, k} * open; };
			switch (SurfaceCode(t.code)) {
			case SurfaceCode::Plastic: rgb = rgb + white(0.30f * std::pow(gloss, 32.f)); break;
			case SurfaceCode::Metallic: {
				const FVector3 r = ray - n * (2.f * n.Dot(ray)); // la caméra du Studio reste presque à l'horizontale
				rgb = rgb * 0.62f + (c * (0.16f + 0.42f * smooth(-0.35f, 0.65f, r.y) + 0.80f * std::pow(gloss, 18.f)) + th.sky * (rim * 0.30f)) * open + white(0.34f * std::pow(gloss, 70.f));
				break;
			}
			case SurfaceCode::Fabric: rgb = rgb + c * (edge * 0.22f); break;
			case SurfaceCode::GlowSoft:
			case SurfaceCode::Glow:
			case SurfaceCode::GlowStrong: {
				const float level = float(t.code) - 4.f;
				rgb = Mix(rgb, c * (0.62f + 0.24f * level), std::min(0.55f + 0.15f * level, 1.f));
				break;
			}
			case SurfaceCode::Glass: rgb = rgb + white(0.55f * std::pow(gloss, 40.f) + 0.25f * rim); break;
			case SurfaceCode::Skin: {
				const float d = (ndl - 0.05f) * 3.2f, limit = std::exp(-d * d) * open;
				rgb = rgb + c * Rgb{0.13f * limit + 0.12f * edge, 0.025f * limit + 0.06f * edge, 0.04f * edge} + white(0.055f * std::pow(gloss, 14.f));
				break;
			}
			case SurfaceCode::Hair: {
				const FVector3 axis = view.Turn({0.f, 1.f, 0.f}), along = axis - n * n.Dot(axis);
				const float size = along.Length(), across = size > 0.05f ? along.Dot(h) / size : 1.f, band = std::sqrt(std::max(1.f - across * across, 0.f));
				rgb = rgb + (c * 0.55f + Rgb{0.05f, 0.05f, 0.05f}) * (std::pow(band, 26.f) * (0.35f + 0.65f * lit) * smooth(0.05f, 0.5f, size) * open) + c * (edge * 0.15f);
				break;
			}
			case SurfaceCode::Leather: rgb = rgb + white(0.13f * std::pow(gloss, 12.f) + 0.05f * std::pow(gloss, 48.f)); break;
			default: break;
			}
			if (dither) {
				const float b = Bayer(int(px) / (ss * 2), int(py) / (ss * 2));
				const auto step = [&](float value) { return std::floor(std::clamp(value, 0.f, 1.f) * 7.f + 0.5f + b) / 7.f; };
				rgb = {step(rgb.r), step(rgb.g), step(rgb.b)};
			}
		}
		const auto q = [](float value) { return uint8_t(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f); };
		out[0] = q(rgb.r), out[1] = q(rgb.g), out[2] = q(rgb.b), out[3] = 255;
	};

	const auto band = [&](int from, int to) { // lignes de sortie [from, to)
		const int y0 = im.y0 + from * ss, y1 = im.y0 + to * ss;
		const size_t first = size_t(from * ss) * size_t(im.w), last = size_t(to * ss) * size_t(im.w);
		std::fill(im.depth.begin() + long(first), im.depth.begin() + long(last), 0.f);
		std::fill(im.id.begin() + long(first), im.id.begin() + long(last), kNothing);
		std::fill(im.samples.begin() + long(first * 4), im.samples.begin() + long(last * 4), uint8_t(0));
		const auto raster = [&](const Tri &t, auto &&hit) {
			const float top = std::min({t.y[0], t.y[1], t.y[2]}), bottom = std::max({t.y[0], t.y[1], t.y[2]});
			if (bottom < float(y0) || top >= float(y1))
				return;
			float area = (t.x[1] - t.x[0]) * (t.y[2] - t.y[0]) - (t.x[2] - t.x[0]) * (t.y[1] - t.y[0]);
			if (std::fabs(area) < 1e-6f)
				return;
			const float inv = 1.f / area;
			const int left = std::max(im.x0, int(std::floor(std::min({t.x[0], t.x[1], t.x[2]})))), right = std::min(im.x0 + im.w - 1, int(std::ceil(std::max({t.x[0], t.x[1], t.x[2]}))));
			const int low = std::max(y0, int(std::floor(top))), high = std::min(y1 - 1, int(std::ceil(bottom)));
			// Poids des sommets 1 et 2, affines en x et y ; le reste va au sommet 0.
			const float d1x = (t.y[2] - t.y[0]) * inv, d1y = -(t.x[2] - t.x[0]) * inv, d2x = -(t.y[1] - t.y[0]) * inv, d2y = (t.x[1] - t.x[0]) * inv;
			constexpr float kEdge = -1e-4f; // une arête partagée ne laisse pas de trou
			for (int y = low; y <= high; ++y) {
				const float py = float(y) + 0.5f - t.y[0], px = float(left) + 0.5f - t.x[0];
				float w1 = px * d1x + py * d1y, w2 = px * d2x + py * d2y;
				size_t at = size_t(y - im.y0) * size_t(im.w) + size_t(left - im.x0);
				for (int x = left; x <= right; ++x, ++at, w1 += d1x, w2 += d2x) {
					const float w0 = 1.f - w1 - w2;
					if (w0 < kEdge || w1 < kEdge || w2 < kEdge)
						continue;
					const float iw = w0 * t.iw[0] + w1 * t.iw[1] + w2 * t.iw[2];
					if (iw > im.depth[at])
						hit(at, x, y, iw, w0, w1, w2);
				}
			}
		};
		const auto at2 = [](const std::array<float, 3> &a, float w0, float w1, float w2) { return a[0] * w0 + a[1] * w1 + a[2] * w2; };
		for (uint32_t i = 0; i < im.tris.size(); ++i)
			if (!im.tris[i].glass)
				raster(im.tris[i], [&](size_t at, int, int, float iw, float w0, float w1, float w2) {
					const Tri &t = im.tris[i];
					if (t.cutout && !opaqueAt(at2(t.u, w0, w1, w2) / iw, at2(t.v, w0, w1, w2) / iw))
						return; // texel vide de la seconde couche du skin
					im.depth[at] = iw, im.id[at] = i;
				});
		for (size_t at = first; at < last; ++at) {
			if (im.id[at] == kNothing)
				continue;
			const Tri &t = im.tris[im.id[at]];
			const float px = float(im.x0 + int(at % size_t(im.w))) + 0.5f, py = float(im.y0 + int(at / size_t(im.w))) + 0.5f;
			const float inv = 1.f / ((t.x[1] - t.x[0]) * (t.y[2] - t.y[0]) - (t.x[2] - t.x[0]) * (t.y[1] - t.y[0]));
			const float w1 = ((px - t.x[0]) * (t.y[2] - t.y[0]) - (py - t.y[0]) * (t.x[2] - t.x[0])) * inv;
			const float w2 = ((py - t.y[0]) * (t.x[1] - t.x[0]) - (px - t.x[0]) * (t.y[1] - t.y[0])) * inv, w0 = 1.f - w1 - w2;
			shade(t, px, py, im.depth[at], w0, w1, w2, &im.samples[at * 4]);
		}
		for (uint32_t i = 0; i < im.tris.size(); ++i) { // verre : mélangé, puis écrit dans la profondeur comme en jeu
			const Tri &t = im.tris[i];
			if (!t.glass)
				continue;
			raster(t, [&](size_t at, int x, int y, float iw, float w0, float w1, float w2) {
				uint8_t c[4];
				shade(t, float(x) + 0.5f, float(y) + 0.5f, iw, w0, w1, w2, c);
				uint8_t *o = &im.samples[at * 4];
				constexpr int kAlpha = 132;
				const int under = int(o[3]) * (255 - kAlpha) / 255, alpha = kAlpha + under;
				for (int k = 0; k < 3; ++k)
					o[k] = uint8_t((int(c[k]) * kAlpha + int(o[k]) * under) / std::max(alpha, 1));
				o[3] = uint8_t(alpha);
				im.depth[at] = iw;
			});
		}
		for (int y = from; y < to; ++y) // réduction : couleur pondérée par la couverture
			for (int x = 0; x < im.outW; ++x) {
				int sum[4]{};
				for (int j = 0; j < ss; ++j)
					for (int i = 0; i < ss; ++i) {
						const uint8_t *p = &im.samples[(size_t(y * ss + j) * size_t(im.w) + size_t(x * ss + i)) * 4];
						for (int k = 0; k < 3; ++k)
							sum[k] += p[k] * p[3];
						sum[3] += p[3];
					}
				uint8_t *o = &im.rgba[(size_t(y) * size_t(im.outW) + size_t(x)) * 4];
				for (int k = 0; k < 3; ++k)
					o[k] = sum[3] ? uint8_t(sum[k] / sum[3]) : 0;
				o[3] = uint8_t(sum[3] / (ss * ss));
			}
	};
	constexpr size_t kBand = 24;
	jobs::ParallelFor(jobs::ThreadPool::Global(), 0, (size_t(im.outH) + kBand - 1) / kBand, 1, [&](size_t i) {
		band(int(i * kBand), std::min(im.outH, int((i + 1) * kBand)));
	});
}

namespace {

void DrawBackground(sdl3::Canvas &c, const sdl3::FRect &area, const Theme &th, const PreviewSettings &st) {
	c.FillGradientV(area, th.top, th.bottom);
	if (st.light == StudioLight::Neon) {
		c.FillCircle(area.x + area.w * 0.22f, area.y + area.h * 0.35f, area.h * 0.35f, sdl3::Rgba(255, 60, 200, 26));
		c.FillCircle(area.x + area.w * 0.8f, area.y + area.h * 0.25f, area.h * 0.3f, sdl3::Rgba(0, 230, 255, 28));
	}
	if (st.gridBackground) {
		const float step = 34.f;
		const sdl3::Color g = sdl3::Rgba(255, 255, 255, 16);
		for (float x = area.x + std::fmod(area.w * 0.5f, step); x < area.Right(); x += step)
			c.Line(x, area.y, x, area.Bottom(), g, 1.f);
		for (float y = area.y + std::fmod(area.h * 0.4f, step); y < area.Bottom(); y += step)
			c.Line(area.x, y, area.Right(), y, g, 1.f);
	}
}

using LineFn = std::function<void(const FVector3 &, const FVector3 &, sdl3::Color, float)>;
void DrawBox(const LineFn &line, const std::function<FVector3(const FVector3 &)> &place, const FVector3 &mn, const FVector3 &mx, sdl3::Color color, float width) {
	for (int i = 0; i < 8; ++i)
		for (int axis = 0; axis < 3; ++axis)
			if (!(i >> axis & 1)) {
				const auto corner = [&](int k) { return place({k & 1 ? mx.x : mn.x, k & 2 ? mx.y : mn.y, k & 4 ? mx.z : mn.z}); };
				line(corner(i), corner(i | 1 << axis), color, width);
			}
}

} // namespace

void AvatarPreview::Draw(sdl3::Canvas &c, const Appearance &appearance, const sdl3::FRect &area, const PreviewCamera &camera, const PreviewSettings &st) {
	if (area.w <= 8.f || area.h <= 8.f)
		return;
	const uint64_t key = st.model ? 0 : AppearanceHash(appearance) ^ (st.hideBody ? 0x5Bull : 0ull) ^ (st.skin.empty() ? 0ull : 0xA700ull);
	if (st.model) {
		m_instance.SetModel(st.model);
		m_key = 0;
	} else if (!m_instance.Model() || key != m_key) {
		m_key = key;
		m_instance.SetModel(std::make_shared<const AvatarModel>(appearance, st.skin, key, ModelScope{.hideBody = st.hideBody, .onlyPart = {}, .onlySocket = {}, .lods = 1}));
	}
	const float scale = std::max(0.5f, c.Scale());
	const int w = int(area.w * scale), h = int(area.h * scale);
	PreviewCamera cam = camera;
	cam.panX *= scale, cam.panY *= scale;
	// Au repos, une image identique à la précédente n'est pas recalculée.
	uint64_t frame = 0;
	if (st.still) {
		std::vector<float> seen{cam.yaw, cam.pitch, cam.zoom, cam.panX, cam.panY, st.expression.blink, st.expression.pupil, st.expression.lookX, st.expression.lookY, st.deploy};
		for (const int v : {w, h, int(cam.focus), int(st.light), int(st.expression.expression), int(st.expression.micro), int(st.fast), int(appearance.fx.celShading), int(appearance.fx.dithering), int(st.gameplayPreview)})
			seen.push_back(float(v));
		const auto add = [&seen](const FVector3 &r) { seen.insert(seen.end(), {r.x, r.y, r.z}); };
		if (st.custom) {
			std::ranges::for_each(st.custom->rotation, add);
			add(st.custom->rootRotation), add(st.custom->rootOffset);
		}
		frame = core::HashBytes(seen.data(), seen.size() * sizeof(float), uint64_t(reinterpret_cast<uintptr_t>(m_instance.Model().get())));
	}
	const bool known = frame && frame == m_frameKey && m_settled && m_image && m_texture;
	if (!known)
		Compose(appearance, w, h, cam, st);
	m_frameKey = frame;
	m_lastTime = st.time;
	m_area = area;
	m_toSamples = scale * float(m_samples);
	const Image &im = *m_image;

	c.PushClip(area);
	if (!st.transparentBackground)
		DrawBackground(c, area, ThemeFor(st.light), st);
	const float toUi = 1.f / (scale * float(m_samples));
	const LineFn line = [&](const FVector3 &a, const FVector3 &b, sdl3::Color color, float width) {
		float x0, y0, x1, y1, z;
		if (im.view.Project(im.view.ToView(a), x0, y0, z) && im.view.Project(im.view.ToView(b), x1, y1, z))
			c.Line(area.x + x0 * toUi, area.y + y0 * toUi, area.x + x1 * toUi, area.y + y1 * toUi, color, width);
	};
	if (!st.gameplayPreview) { // ombre au sol
		for (const float r : {0.52f, 0.38f, 0.26f}) {
			std::array<float, 48> xy{};
			bool visible = true;
			for (size_t i = 0; i < 24 && visible; ++i) {
				const float a = float(i) * 0.2617994f, g = m_instance.Model()->Rig().gs;
				float x = 0.f, y = 0.f, z = 0.f;
				visible = im.view.Project(im.view.ToView({std::cos(a) * r * g, -0.905f, std::sin(a) * r * g}), x, y, z);
				xy[i * 2] = area.x + x * toUi, xy[i * 2 + 1] = area.y + y * toUi;
			}
			if (visible)
				c.FillPolygon(xy.data(), 24, sdl3::Rgba(0, 0, 0, 34));
		}
	}
	if (im.outW > 0) {
		// Texture un peu plus grande que nécessaire : elle n'est recréée que rarement.
		if (!m_texture || m_texture.GetWidth() < im.outW || m_texture.GetHeight() < im.outH) {
			const int tw = (im.outW + 127) / 128 * 128, thh = (im.outH + 127) / 128 * 128;
			if (auto t = sdl3::Texture::Create(c.Renderer(), std::max(tw, !m_texture ? 0 : m_texture.GetWidth()), std::max(thh, !m_texture ? 0 : m_texture.GetHeight()), sdl3::PixelFormat::RGBA32); t.IsOk()) {
				m_texture = std::move(t).Unwrap();
				m_texture.SetScaleMode(sdl3::ScaleMode::NEAREST);
				m_texture.SetBlendMode(sdl3::BlendMode::BLEND);
			}
		}
		if (m_texture) {
			if (!known)
				m_texture.Update(im.rgba.data(), im.outW * 4, Some(sdl3::Rect{0, 0, im.outW, im.outH}));
			const float x0 = area.x + float(im.outX) / scale, y0 = area.y + float(im.outY) / scale, x1 = x0 + float(im.outW) / scale, y1 = y0 + float(im.outH) / scale;
			const float u = float(im.outW) / float(m_texture.GetWidth()), v = float(im.outH) / float(m_texture.GetHeight());
			const float xy[8] = {x0, y0, x1, y0, x1, y1, x0, y1}, uv[8] = {0, 0, u, 0, u, v, 0, v};
			c.TexturedQuad(m_texture, xy, uv);
		}
	}
	const auto same = [](const FVector3 &p) { return p; };
	if (st.gameplayPreview) // boîte de collision : la même pour toutes les silhouettes
		DrawBox(line, same, {-0.3f, -0.9f, -0.3f}, {0.3f, 0.9f, 0.3f}, sdl3::Rgba(255, 190, 90, 130), 1.4f);
	if (st.gridBox && !m_instance.Bones().empty()) {
		const GridFrame g = FrameOf(m_instance.Model()->Rig(), *st.gridBox);
		if (g.bone < m_instance.Bones().size()) {
			const BoneMatrix &m = m_instance.Bones()[g.bone];
			const auto place = [&](const FVector3 &p) { return m.Point(p); };
			const FVector3 size = FVector3{float(st.gridBox->sx), float(st.gridBox->sy), float(st.gridBox->sz)} * g.cell;
			DrawBox(line, place, g.origin, g.origin + size, sdl3::Rgba(120, 220, 255, 90), 1.2f);
			if (st.cursor) {
				const FVector3 at = g.origin + FVector3{float((*st.cursor)[0]), float((*st.cursor)[1]), float((*st.cursor)[2])} * g.cell;
				DrawBox(line, place, at, at + FVector3(g.cell), sdl3::Rgba(255, 255, 255, 230), 1.6f);
			}
		}
	}
	if ((appearance.fx.snow || appearance.fx.dust) && !st.transparentBackground) // quelques flocons ou grains
		for (int i = 0; i < 18; ++i) {
			const float u = Hash01(i, 3, 0x5F0Fu), v = std::fmod(Hash01(i, 9, 0xABCDu) + st.time * 0.05f * (0.4f + u * 0.5f), 1.f);
			c.FillCircle(area.x + u * area.w, area.y + v * area.h, 1.2f + u * 1.8f, appearance.fx.snow ? sdl3::Rgba(245, 250, 255, 150) : sdl3::Rgba(220, 200, 160, 100));
		}
	c.PopClip();
}

std::optional<std::array<int, 3>> AvatarPreview::PickCell(const CustomVoxelGrid &grid, float mouseX, float mouseY, bool outside) const {
	if (!m_image || !m_instance.Model() || !m_area.Contains(mouseX, mouseY) || m_area.w <= 0.f)
		return std::nullopt;
	const Image &im = *m_image;
	const GridFrame g = FrameOf(m_instance.Model()->Rig(), grid);
	if (g.bone >= m_instance.Bones().size())
		return std::nullopt;
	const float px = (mouseX - m_area.x) * m_toSamples, py = (mouseY - m_area.y) * m_toSamples;
	const FVector3 slope{(px - im.view.cx) / (im.view.unit * kDistance), (im.view.cy - py) / (im.view.unit * kDistance), 1.f};
	const auto onRay = [&](float depth) { return im.view.ToBody({slope.x * depth, slope.y * depth, depth - kDistance}); };
	const BoneMatrix &m = m_instance.Bones()[g.bone];
	const float inv = 1.f / std::max(m.x.LengthSq(), 1e-6f);
	const auto toCell = [&](const FVector3 &body) {
		const FVector3 d = body - m.t;
		return (FVector3{d.Dot(m.x), d.Dot(m.y), d.Dot(m.z)} * inv - g.origin) * (1.f / g.cell);
	};
	const auto cellAt = [&](const FVector3 &p) -> std::optional<std::array<int, 3>> {
		const std::array<int, 3> c{int(std::floor(p.x)), int(std::floor(p.y)), int(std::floor(p.z))};
		return grid.InBounds(c[0], c[1], c[2]) ? std::optional(c) : std::nullopt;
	};
	// Le rayon parcourt la grille : premier voxel plein, avec la case libre traversée juste avant.
	const FVector3 a = toCell(onRay(0.2f)), b = toCell(onRay(kDistance * 2.f)), dir = b - a;
	const int steps = int(dir.Length() * 6.f);
	std::optional<std::array<int, 3>> previous, firstInside;
	float surface = std::numeric_limits<float>::max(); // profondeur de la première surface dessinée
	const int sx = int(px) - im.x0, sy = int(py) - im.y0;
	if (sx >= 0 && sy >= 0 && sx < im.w && sy < im.h)
		if (const float iw = im.depth[size_t(sy) * size_t(im.w) + size_t(sx)]; iw > 0.f)
			surface = 1.f / iw;
	for (int i = 0; i <= steps; ++i) {
		const float t = float(i) / float(std::max(steps, 1)), depth = 0.2f + (kDistance * 2.f - 0.2f) * t;
		const auto cell = cellAt(a + dir * t);
		if (!cell)
			continue;
		if (!firstInside)
			firstInside = cell;
		if (!grid.At((*cell)[0], (*cell)[1], (*cell)[2]).Empty())
			return outside ? previous : cell;
		if (depth > surface) // le corps : on pose devant lui, il n'y a rien à gommer
			return outside ? (previous ? previous : cell) : std::nullopt;
		previous = cell;
	}
	return outside ? previous : std::nullopt; // rien touché : le fond de la grille
}

std::optional<std::array<float, 2>> AvatarPreview::ToScreen(const FVector3 &body, float *depth) const {
	float x = 0.f, y = 0.f, inverse = 0.f;
	if (!m_image || m_toSamples <= 0.f || !m_image->view.Project(m_image->view.ToView(body), x, y, inverse))
		return std::nullopt;
	if (depth)
		*depth = 1.f / inverse;
	return std::array{m_area.x + x / m_toSamples, m_area.y + y / m_toSamples};
}

math::FRay AvatarPreview::RayAt(float mouseX, float mouseY) const {
	if (!m_image)
		return {};
	const View &v = m_image->view;
	const FVector3 slope{((mouseX - m_area.x) * m_toSamples - v.cx) / (v.unit * kDistance), (v.cy - (mouseY - m_area.y) * m_toSamples) / (v.unit * kDistance), 1.f};
	const FVector3 eye = v.ToBody({0.f, 0.f, -kDistance});
	return {eye, (v.ToBody({slope.x, slope.y, 1.f - kDistance}) - eye).Normalized()};
}

bool AvatarPreview::Visible(const FVector3 &body, float slack) const {
	if (!m_image)
		return false;
	const Image &im = *m_image;
	float x = 0.f, y = 0.f, inverse = 0.f;
	if (!im.view.Project(im.view.ToView(body), x, y, inverse))
		return false;
	const int sx = int(x) - im.x0, sy = int(y) - im.y0;
	if (sx < 0 || sy < 0 || sx >= im.w || sy >= im.h || im.depth.size() < size_t(im.w) * size_t(im.h))
		return true; // hors de la silhouette : rien ne le cache
	const float front = im.depth[size_t(sy) * size_t(im.w) + size_t(sx)];
	return front <= 0.f || 1.f / inverse <= 1.f / front + slack;
}

std::vector<uint8_t> RenderAvatar(const Appearance &appearance, int width, int height, const PreviewCamera &camera, const PreviewSettings &st) {
	AvatarPreview p;
	p.m_instance.SetModel(std::make_shared<const AvatarModel>(appearance, st.skin, 0, ModelScope{.hideBody = st.hideBody, .onlyPart = {}, .onlySocket = {}, .lods = 1}));
	p.Compose(appearance, width, height, camera, st);
	const Theme th = ThemeFor(st.light);
	std::vector<uint8_t> out(size_t(width) * size_t(height) * 4);
	const AvatarPreview::Image &im = *p.m_image;
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			uint8_t *o = &out[(size_t(y) * size_t(width) + size_t(x)) * 4];
			const float t = float(y) / float(height);
			const uint8_t bg[3] = {uint8_t(std::lerp(float(th.top.r), float(th.bottom.r), t)), uint8_t(std::lerp(float(th.top.g), float(th.bottom.g), t)),
								   uint8_t(std::lerp(float(th.top.b), float(th.bottom.b), t))};
			const int ix = x - im.outX, iy = y - im.outY;
			const uint8_t *p4 = ix >= 0 && iy >= 0 && ix < im.outW && iy < im.outH ? &im.rgba[(size_t(iy) * size_t(im.outW) + size_t(ix)) * 4] : nullptr;
			const int a = p4 ? p4[3] : 0;
			if (st.transparentBackground) {
				for (int k = 0; k < 4; ++k)
					o[k] = p4 ? p4[k] : 0;
				continue;
			}
			for (int k = 0; k < 3; ++k)
				o[k] = uint8_t(((p4 ? p4[k] : 0) * a + bg[k] * (255 - a)) / 255);
			o[3] = 255;
		}
	return out;
}

struct ThumbnailCache::Job {
	static constexpr int kSize = 112;
	std::vector<uint8_t> pixels;
	uint64_t key = 0;
	std::atomic<bool> done{false};
};

void ThumbnailCache::Draw(sdl3::Canvas &c, const sdl3::FRect &area, const Request &r) {
	constexpr int kSize = Job::kSize, kAtOnce = 3;
	Entry &e = m_entries[r.id];
	if (e.job && e.job->done.load(std::memory_order_acquire)) {
		--m_running;
		if (!e.texture)
			if (auto t = sdl3::Texture::Create(c.Renderer(), kSize, kSize, sdl3::PixelFormat::RGBA32); t.IsOk()) {
				e.texture = std::move(t).Unwrap();
				e.texture.SetBlendMode(sdl3::BlendMode::BLEND);
				e.texture.SetScaleMode(sdl3::ScaleMode::LINEAR);
			}
		if (e.texture)
			e.ready = e.texture.Update(e.job->pixels.data(), kSize * 4);
		e.key = e.job->key;
		e.job.reset();
	}
	if (!e.job && (!e.ready || e.key != r.key) && m_budget > 0 && m_running < kAtOnce) {
		--m_budget, ++m_running;
		e.job = std::make_shared<Job>();
		e.job->key = r.key;
		Appearance look = r.look();
		look.wearSkin = bool(r.skin);
		look.fx.outline = false;
		look.budgets = {};
		PreviewCamera cam;
		cam.yaw = r.yaw, cam.pitch = 0.16f, cam.focus = r.focus;
		cam.fit = !r.onlyPart.empty() || !r.onlySocket.empty() || r.onlyPiece >= 0 || r.pose;
		if (cam.focus == PreviewFocus::Head)
			cam.zoom = 1.18f;
		jobs::ThreadPool::Global().Submit([job = e.job, look = std::move(look), cam, scope = ModelScope{.hideBody = false, .onlyPart = r.onlyPart, .onlySocket = r.onlySocket, .onlyPiece = r.onlyPiece, .lods = 1},
										   pose = r.pose, skin = r.skin ? r.skin() : std::vector<uint8_t>{}] {
			AvatarPreview p;
			p.m_instance.SetModel(std::make_shared<const AvatarModel>(look, skin, 0, scope));
			PreviewSettings st;
			st.expression.expression = look.face.defaultExpression;
			st.custom = pose ? &*pose : nullptr;
			p.Compose(look, kSize, kSize, cam, st);
			const AvatarPreview::Image &im = *p.m_image;
			job->pixels.assign(size_t(kSize) * kSize * 4, 0);
			for (int y = 0; y < im.outH; ++y)
				std::copy_n(&im.rgba[size_t(y) * size_t(im.outW) * 4], size_t(im.outW) * 4, &job->pixels[(size_t(y + im.outY) * kSize + size_t(im.outX)) * 4]);
			job->done.store(true, std::memory_order_release);
		}, jobs::Priority::Low);
	}
	const float side = std::min(area.w, area.h);
	const sdl3::FRect box{area.x + (area.w - side) * 0.5f, area.y + (area.h - side) * 0.5f, side, side};
	if (e.ready)
		c.Image(e.texture, box);
	else
		c.FillRoundRect({box.x + side * 0.3f, box.y + side * 0.3f, side * 0.4f, side * 0.4f}, 6.f, sdl3::Rgba(255, 255, 255, 14));
}

void DrawOptionSwatch(sdl3::Canvas &c, const sdl3::FRect &area, sdl3::Color color, bool selected, bool hovered) {
	c.FillRoundRect(area, 6.f, color);
	c.StrokeRoundRect(area, 6.f, selected ? sdl3::Rgba(255, 255, 255) : hovered ? sdl3::Rgba(255, 255, 255, 150) : sdl3::Rgba(0, 0, 0, 110), selected ? 2.f : 1.f);
}

} // namespace voxelia::avatar
