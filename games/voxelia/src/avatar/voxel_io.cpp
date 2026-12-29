#include "voxelia/avatar/voxel_io.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
#include <sstream>
#include <unordered_map>

#include <archive/archive_deflate.hpp>
#include <dataio/base64.hpp>
#include <dataio/documents/gltf.hpp>
#include <sdl3/render/canvas.hpp>
#include <sdl3/render/image.hpp>

namespace voxelia::avatar {

namespace {

std::vector<uint8_t> ReadFile(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return {};
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool WriteFile(const std::string &path, const std::vector<uint8_t> &bytes) {
	std::ofstream out(path, std::ios::binary);
	if (!out)
		return false;
	out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
	return bool(out);
}

void PutU16(std::vector<uint8_t> &b, uint16_t v) {
	b.push_back(uint8_t(v & 0xff));
	b.push_back(uint8_t((v >> 8) & 0xff));
}
void PutU32(std::vector<uint8_t> &b, uint32_t v) {
	for (int i = 0; i < 4; ++i)
		b.push_back(uint8_t((v >> (8 * i)) & 0xff));
}
uint16_t GetU16(const std::vector<uint8_t> &b, size_t at) {
	return at + 1 < b.size() ? uint16_t(b[at] | (uint16_t(b[at + 1]) << 8)) : 0;
}
uint32_t GetU32(const std::vector<uint8_t> &b, size_t at) {
	if (at + 3 >= b.size())
		return 0;
	return uint32_t(b[at]) | (uint32_t(b[at + 1]) << 8) | (uint32_t(b[at + 2]) << 16) | (uint32_t(b[at + 3]) << 24);
}
void AppendChunk(std::vector<uint8_t> &out, const char id[4], const std::vector<uint8_t> &content, const std::vector<uint8_t> &children = {}) {
	out.insert(out.end(), id, id + 4);
	PutU32(out, uint32_t(content.size()));
	PutU32(out, uint32_t(children.size()));
	out.insert(out.end(), content.begin(), content.end());
	out.insert(out.end(), children.begin(), children.end());
}

/// Pose un voxel et ses copies pour chaque combinaison des miroirs actifs.
void PutOne(CustomVoxelGrid &g, int x, int y, int z, const Voxel &v, bool mx, bool my, bool mz) {
	if (!g.InBounds(x, y, z))
		return;
	for (int mask = 0; mask < 8; ++mask)
		if (!((mask & 1) && !mx) && !((mask & 2) && !my) && !((mask & 4) && !mz))
			g.At(mask & 1 ? g.sx - 1 - x : x, mask & 2 ? g.sy - 1 - y : y, mask & 4 ? g.sz - 1 - z : z) = v;
}

/// Voxels lus dans un fichier, déjà tournés dans le repère du personnage (Y en haut, avant −Z).
struct Cloud {
	struct Item {
		int x, y, z;
		Voxel v;
	};
	std::vector<Item> items;
	void Add(int x, int y, int z, sdl3::Color c, MaterialType m = MaterialType::Matte) {
		if (items.size() < 4'000'000)
			items.push_back({x, y, z, {c.r, c.g, c.b, 255, uint8_t(m)}});
	}
	/// Dimensionne la grille au nuage ; réduit d'un facteur entier ce qui dépasse 32 voxels.
	bool Fill(CustomVoxelGrid &g) const {
		if (items.empty())
			return false;
		std::array<int, 3> mn{items[0].x, items[0].y, items[0].z}, mx = mn;
		for (const Item &i : items) {
			mn = {std::min(mn[0], i.x), std::min(mn[1], i.y), std::min(mn[2], i.z)};
			mx = {std::max(mx[0], i.x), std::max(mx[1], i.y), std::max(mx[2], i.z)};
		}
		const int largest = std::max({mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]}) + 1;
		const int step = (largest + kMaxVoxelDim - 1) / kMaxVoxelDim;
		g.sx = (mx[0] - mn[0]) / step + 1, g.sy = (mx[1] - mn[1]) / step + 1, g.sz = (mx[2] - mn[2]) / step + 1;
		g.voxels.clear();
		g.EnsureSize();
		for (const Item &i : items)
			g.At((i.x - mn[0]) / step, (i.y - mn[1]) / step, (i.z - mn[2]) / step) = i.v;
		return true;
	}
};

/// Palette par défaut de MagicaVoxel : cube 6×6×6 sans le noir, puis quatre dégradés.
std::array<sdl3::Color, 256> DefaultVoxPalette() {
	std::array<sdl3::Color, 256> p{};
	size_t at = 1;
	for (int r = 5; r >= 0; --r)
		for (int g = 5; g >= 0; --g)
			for (int b = 5; b >= 0; --b)
				if (r + g + b > 0)
					p[at++] = sdl3::Rgba(uint8_t(r * 51), uint8_t(g * 51), uint8_t(b * 51));
	static constexpr uint8_t kRamp[10] = {0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11};
	for (int c = 0; c < 4; ++c)
		for (const uint8_t v : kRamp)
			p[at++] = sdl3::Rgba(c == 0 || c == 3 ? v : 0, c == 1 || c == 3 ? v : 0, c == 2 || c == 3 ? v : 0);
	return p;
}

// ── Triangles vers voxels ────────────────────────────────────────────────────

struct Image {
	std::vector<uint8_t> rgba;
	int w = 0, h = 0;
	[[nodiscard]] sdl3::Color At(float u, float v) const {
		const int x = std::clamp(int((u - std::floor(u)) * float(w)), 0, w - 1), y = std::clamp(int((v - std::floor(v)) * float(h)), 0, h - 1);
		const uint8_t *p = rgba.data() + (size_t(y) * size_t(w) + size_t(x)) * 4;
		return sdl3::Rgba(p[0], p[1], p[2], p[3]);
	}
};
Image Decode(std::span<const uint8_t> bytes) {
	Image img;
	if (bytes.empty())
		return img;
	if (auto s = sdl3::ImgLoadMemory(bytes.data(), bytes.size()); s.IsOk()) {
		img.w = s.Value().GetWidth(), img.h = s.Value().GetHeight();
		img.rgba = s.Value().ToRgba8();
		if (img.rgba.size() < size_t(img.w) * size_t(img.h) * 4)
			img = {};
	}
	return img;
}

struct Surface {
	sdl3::Color color{200, 200, 200, 255};
	MaterialType material = MaterialType::Matte;
	int image = -1;
};
struct Soup {
	struct Corner {
		std::array<float, 3> p{};
		std::array<float, 2> uv{};
	};
	struct Triangle {
		std::array<Corner, 3> c;
		int surface = 0;
	};
	std::vector<Triangle> triangles;
	std::vector<Surface> surfaces;
	std::vector<Image> images;

	bool Fill(CustomVoxelGrid &g, int dim) const {
		if (triangles.empty())
			return false;
		std::array<float, 3> mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
		for (const Triangle &t : triangles)
			for (const Corner &c : t.c)
				for (size_t i = 0; i < 3; ++i) {
					if (!std::isfinite(c.p[i]))
						return false;
					mn[i] = std::min(mn[i], c.p[i]), mx[i] = std::max(mx[i], c.p[i]);
				}
		const float largest = std::max({mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]});
		if (largest <= 0.f)
			return false;
		const float scale = float(std::clamp(dim, 4, kMaxVoxelDim)) / largest;
		Cloud cloud;
		for (const Triangle &t : triangles) {
			const Surface &s = surfaces[size_t(t.surface)];
			std::array<std::array<float, 3>, 3> q;
			float longest = 0.f;
			for (size_t i = 0; i < 3; ++i)
				for (size_t k = 0; k < 3; ++k)
					q[i][k] = (t.c[i].p[k] - mn[k]) * scale;
			for (size_t i = 0; i < 3; ++i)
				for (size_t k = 0; k < 3; ++k)
					longest = std::max(longest, std::abs(q[i][k] - q[(i + 1) % 3][k]));
			const int steps = std::clamp(int(longest * 2.5f) + 1, 1, 96); // deux échantillons par voxel au moins
			for (int i = 0; i <= steps; ++i)
				for (int j = 0; j <= steps - i; ++j) {
					// Un peu en retrait des bords : un sommet posé sur une frontière reste dans sa face.
					const float u = (float(i) + 0.01f) / (float(steps) + 0.03f), v = (float(j) + 0.01f) / (float(steps) + 0.03f), w = 1.f - u - v;
					std::array<int, 3> at{};
					for (size_t k = 0; k < 3; ++k)
						at[k] = std::clamp(int((q[0][k] * w + q[1][k] * u + q[2][k] * v) - 1e-3f), 0, kMaxVoxelDim - 1);
					sdl3::Color c = s.color;
					if (s.image >= 0 && images[size_t(s.image)].w > 0) {
						const sdl3::Color x = images[size_t(s.image)].At(t.c[0].uv[0] * w + t.c[1].uv[0] * u + t.c[2].uv[0] * v,
																		t.c[0].uv[1] * w + t.c[1].uv[1] * u + t.c[2].uv[1] * v);
						if (x.a < 32)
							continue;
						c = sdl3::Rgba(uint8_t(int(c.r) * x.r / 255), uint8_t(int(c.g) * x.g / 255), uint8_t(int(c.b) * x.b / 255));
					}
					cloud.Add(at[0], at[1], at[2], c, s.material);
				}
		}
		return cloud.Fill(g);
	}
};

sdl3::Color FromUnit(float r, float g, float b) {
	const auto q = [](float f) { return uint8_t(std::clamp(f, 0.f, 1.f) * 255.f + 0.5f); };
	return sdl3::Rgba(q(r), q(g), q(b));
}

} // namespace

bool SliceToCell(const CustomVoxelGrid &g, int axis, int slice, int u, int v, int &x, int &y, int &z) noexcept {
	if (axis == 0) {
		x = slice, y = u, z = v;
	} else if (axis == 1) {
		x = u, y = slice, z = v;
	} else {
		x = u, y = v, z = slice;
	}
	return g.InBounds(x, y, z);
}

void SetVoxel(CustomVoxelGrid &g, int x, int y, int z, const Voxel &v, bool mirrorX, bool mirrorY, bool mirrorZ) {
	g.EnsureSize();
	PutOne(g, x, y, z, v, mirrorX, mirrorY, mirrorZ);
}

void FloodFillSlice(CustomVoxelGrid &g, int axis, int slice, int u, int v, const Voxel &fill, bool mirrorX, bool mirrorY, bool mirrorZ) {
	g.EnsureSize();
	int x = 0, y = 0, z = 0;
	if (!SliceToCell(g, axis, slice, u, v, x, y, z))
		return;
	const Voxel target = g.At(x, y, z);
	const bool same = target.Empty() ? fill.Empty() : (!fill.Empty() && target.r == fill.r && target.g == fill.g && target.b == fill.b && target.a == fill.a);
	if (same)
		return;
	const int extentU = axis == 0 ? g.sy : g.sx;
	const int extentV = axis == 2 ? g.sy : g.sz;
	const auto sameAsTarget = [&](int cu, int cv) {
		int cx = 0, cy = 0, cz = 0;
		if (!SliceToCell(g, axis, slice, cu, cv, cx, cy, cz))
			return false;
		const Voxel &q = g.At(cx, cy, cz);
		if (target.Empty())
			return q.Empty();
		return !q.Empty() && q.r == target.r && q.g == target.g && q.b == target.b && q.a == target.a;
	};
	std::vector<std::pair<int, int>> stack{{u, v}};
	std::vector<uint8_t> seen(size_t(std::max(0, extentU)) * size_t(std::max(0, extentV)), 0);
	auto push = [&](int cu, int cv) {
		if (cu < 0 || cv < 0 || cu >= extentU || cv >= extentV)
			return;
		const size_t k = size_t(cv) * size_t(extentU) + size_t(cu);
		if (seen[k] || !sameAsTarget(cu, cv))
			return;
		seen[k] = 1;
		stack.emplace_back(cu, cv);
	};
	push(u, v);
	while (!stack.empty()) {
		const auto [cu, cv] = stack.back();
		stack.pop_back();
		int cx = 0, cy = 0, cz = 0;
		if (SliceToCell(g, axis, slice, cu, cv, cx, cy, cz))
			PutOne(g, cx, cy, cz, fill, mirrorX, mirrorY, mirrorZ);
		push(cu + 1, cv);
		push(cu - 1, cv);
		push(cu, cv + 1);
		push(cu, cv - 1);
	}
}

void DrawLineSlice(CustomVoxelGrid &g, int axis, int slice, int u0, int v0, int u1, int v1, const Voxel &v, bool mirrorX, bool mirrorY,
				   bool mirrorZ) {
	g.EnsureSize();
	const int steps = std::max(std::abs(u1 - u0), std::abs(v1 - v0));
	if (steps == 0) {
		int x = 0, y = 0, z = 0;
		if (SliceToCell(g, axis, slice, u0, v0, x, y, z))
			PutOne(g, x, y, z, v, mirrorX, mirrorY, mirrorZ);
		return;
	}
	for (int i = 0; i <= steps; ++i) {
		const float t = float(i) / float(steps);
		const int u = int(std::lround(float(u0) + float(u1 - u0) * t));
		const int vv = int(std::lround(float(v0) + float(v1 - v0) * t));
		int x = 0, y = 0, z = 0;
		if (SliceToCell(g, axis, slice, u, vv, x, y, z))
			PutOne(g, x, y, z, v, mirrorX, mirrorY, mirrorZ);
	}
}

void DrawSphere(CustomVoxelGrid &g, int cx, int cy, int cz, int radius, const Voxel &v, bool mirrorX, bool mirrorY, bool mirrorZ) {
	g.EnsureSize();
	const int r = std::max(0, radius);
	for (int z = cz - r; z <= cz + r; ++z)
		for (int y = cy - r; y <= cy + r; ++y)
			for (int x = cx - r; x <= cx + r; ++x) {
				const int dx = x - cx, dy = y - cy, dz = z - cz;
				if (dx * dx + dy * dy + dz * dz <= r * r)
					PutOne(g, x, y, z, v, mirrorX, mirrorY, mirrorZ);
			}
}

void DrawCylinder(CustomVoxelGrid &g, int cx, int cy, int cz, int radius, int height, int axis, const Voxel &v, bool mirrorX, bool mirrorY,
				  bool mirrorZ) {
	g.EnsureSize();
	const int r = std::max(0, radius), h = std::max(1, height);
	for (int step = 0; step < h; ++step)
		for (int a = -r; a <= r; ++a)
			for (int b = -r; b <= r; ++b) {
				if (a * a + b * b > r * r)
					continue;
				int x = cx, y = cy, z = cz;
				if (axis == 0)
					y += a, z += b, x += step;
				else if (axis == 1)
					x += a, z += b, y += step;
				else
					x += a, y += b, z += step;
				PutOne(g, x, y, z, v, mirrorX, mirrorY, mirrorZ);
			}
}

void ExtrudeSlice(CustomVoxelGrid &g, int axis, int fromSlice, int toSlice, const Voxel &v, bool mirrorX, bool mirrorY, bool mirrorZ) {
	g.EnsureSize();
	const int extentU = axis == 0 ? g.sy : g.sx;
	const int extentV = axis == 2 ? g.sy : g.sz;
	const int maxSlice = axis == 0 ? g.sx : (axis == 1 ? g.sy : g.sz);
	if (fromSlice < 0 || fromSlice >= maxSlice)
		return;
	const int range = axis == 0 ? g.sx : (axis == 1 ? g.sy : g.sz);
	for (int u = 0; u < extentU; ++u)
		for (int w = 0; w < extentV; ++w) {
			int sx = 0, sy = 0, sz = 0;
			if (!SliceToCell(g, axis, fromSlice, u, w, sx, sy, sz) || g.At(sx, sy, sz).Empty())
				continue;
			const int step = toSlice >= fromSlice ? 1 : -1;
			for (int s = fromSlice + step; s != toSlice + step; s += step) {
				int tx = 0, ty = 0, tz = 0;
				if (s < 0 || s >= range || !SliceToCell(g, axis, s, u, w, tx, ty, tz))
					break;
				Voxel nv = g.At(sx, sy, sz);
				if (!v.Empty())
					nv = v;
				PutOne(g, tx, ty, tz, nv, mirrorX, mirrorY, mirrorZ);
			}
		}
}

void FloodFill(CustomVoxelGrid &g, int x, int y, int z, const Voxel &fill, bool mirrorX, bool mirrorY, bool mirrorZ) {
	g.EnsureSize();
	if (!g.InBounds(x, y, z) || g.At(x, y, z).Empty())
		return;
	const Voxel target = g.At(x, y, z);
	const auto same = [](const Voxel &a, const Voxel &b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a && a.material == b.material; };
	if (same(target, fill))
		return;
	std::vector<std::array<int, 3>> stack{{x, y, z}};
	while (!stack.empty()) {
		const auto [cx, cy, cz] = stack.back();
		stack.pop_back();
		if (!g.InBounds(cx, cy, cz) || !same(g.At(cx, cy, cz), target))
			continue;
		PutOne(g, cx, cy, cz, fill, mirrorX, mirrorY, mirrorZ);
		for (int axis = 0; axis < 3; ++axis)
			for (const int d : {-1, 1})
				stack.push_back({cx + (axis == 0 ? d : 0), cy + (axis == 1 ? d : 0), cz + (axis == 2 ? d : 0)});
	}
}

void DrawLine(CustomVoxelGrid &g, const std::array<int, 3> &from, const std::array<int, 3> &to, const Voxel &v, bool mirrorX, bool mirrorY, bool mirrorZ) {
	g.EnsureSize();
	const int steps = std::max({std::abs(to[0] - from[0]), std::abs(to[1] - from[1]), std::abs(to[2] - from[2]), 1});
	for (int i = 0; i <= steps; ++i) {
		const auto at = [&](size_t k) { return from[k] + int(std::lround(float(to[k] - from[k]) * float(i) / float(steps))); };
		PutOne(g, at(0), at(1), at(2), v, mirrorX, mirrorY, mirrorZ);
	}
}

void ExtrudeFace(CustomVoxelGrid &g, const std::array<int, 3> &cell, const std::array<int, 3> &dir, bool inward) {
	g.EnsureSize();
	const int axis = dir[0] ? 0 : dir[1] ? 1 : 2;
	const auto filled = [&](const std::array<int, 3> &c) { return g.InBounds(c[0], c[1], c[2]) && !g.At(c[0], c[1], c[2]).Empty(); };
	const auto ahead = [&](const std::array<int, 3> &c) { return std::array<int, 3>{c[0] + dir[0], c[1] + dir[1], c[2] + dir[2]}; };
	std::vector<std::array<int, 3>> stack{cell}, face;
	std::vector<uint8_t> seen(g.voxels.size(), 0);
	while (!stack.empty()) { // voxels du même plan dont la face est visible
		const std::array<int, 3> c = stack.back();
		stack.pop_back();
		if (!filled(c) || filled(ahead(c)) || std::exchange(seen[g.Index(c[0], c[1], c[2])], uint8_t(1)))
			continue;
		face.push_back(c);
		for (int k = 1; k <= 2; ++k)
			for (const int d : {-1, 1}) {
				std::array<int, 3> n = c;
				n[size_t((axis + k) % 3)] += d;
				stack.push_back(n);
			}
	}
	for (const std::array<int, 3> &c : face) {
		if (inward)
			g.At(c[0], c[1], c[2]) = Voxel{};
		else if (const std::array<int, 3> n = ahead(c); g.InBounds(n[0], n[1], n[2]))
			g.At(n[0], n[1], n[2]) = g.At(c[0], c[1], c[2]);
	}
}

namespace {
constexpr uint8_t kGridVersion = 2;
constexpr size_t kMaxGridBytes = size_t(kMaxVoxelDim * kMaxVoxelDim * kMaxVoxelDim) * 7;

bool ReadRuns(const std::vector<uint8_t> &b, size_t at, CustomVoxelGrid &g) {
	size_t index = 0;
	for (; at + 7 <= b.size() && index < g.voxels.size(); at += 7) {
		const size_t run = std::min<size_t>(GetU16(b, at), g.voxels.size() - index);
		std::fill_n(g.voxels.begin() + long(index), run, Voxel{b[at + 2], b[at + 3], b[at + 4], b[at + 5], b[at + 6]});
		index += run;
	}
	return true;
}
} // namespace

std::string EncodeGridRle(const CustomVoxelGrid &g) {
	std::vector<uint8_t> head{kGridVersion, uint8_t(g.anchor), uint8_t(std::clamp(g.sx, 1, kMaxVoxelDim)), uint8_t(std::clamp(g.sy, 1, kMaxVoxelDim)),
							  uint8_t(std::clamp(g.sz, 1, kMaxVoxelDim)), uint8_t(g.subVoxel)};
	for (const float f : g.offset)
		PutU16(head, uint16_t(int16_t(std::lround(std::clamp(f, -32.f, 32.f) * 1000.f))));
	std::vector<uint8_t> runs;
	const auto same = [](const Voxel &a, const Voxel &b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a && a.material == b.material; };
	for (size_t i = 0; i < g.voxels.size();) {
		const Voxel &v = g.voxels[i];
		size_t run = 1;
		while (i + run < g.voxels.size() && run < 65535 && same(g.voxels[i + run], v))
			++run;
		PutU16(runs, uint16_t(run));
		runs.insert(runs.end(), {v.r, v.g, v.b, v.a, v.material});
		i += run;
	}
	const auto packed = archive::ZlibCompress(runs, 9);
	head.insert(head.end(), packed.begin(), packed.end());
	return dataio::Base64Encode(head);
}

bool DecodeGridRle(std::string_view text, CustomVoxelGrid &g) {
	const auto decoded = dataio::Base64Decode(text);
	if (!decoded || decoded->size() < 11)
		return false;
	const std::vector<uint8_t> &b = *decoded;
	if (b[0] != 1 && b[0] != kGridVersion)
		return false;
	const size_t body = b[0] == 1 ? 11 : 12, offsets = b[0] == 1 ? 5 : 6;
	if (b.size() < body)
		return false;
	g.anchor = BodyAnchor(std::min<uint8_t>(b[1], uint8_t(BodyAnchor::Count) - 1));
	g.sx = std::clamp(int(b[2]), 1, kMaxVoxelDim);
	g.sy = std::clamp(int(b[3]), 1, kMaxVoxelDim);
	g.sz = std::clamp(int(b[4]), 1, kMaxVoxelDim);
	g.subVoxel = b[0] == 1 ? 1 : b[5] >= 4 ? 4 : b[5] >= 2 ? 2 : 1;
	for (size_t i = 0; i < 3; ++i)
		g.offset[i] = float(int16_t(GetU16(b, offsets + i * 2))) / 1000.f;
	g.voxels.assign(size_t(g.sx) * size_t(g.sy) * size_t(g.sz), Voxel{});
	if (b[0] == 1)
		return ReadRuns(b, body, g);
	const auto runs = archive::ZlibDecompress(std::span<const uint8_t>(b).subspan(body), kMaxGridBytes);
	return runs && ReadRuns({runs.Value().begin(), runs.Value().end()}, 0, g);
}

// ── MagicaVoxel ──────────────────────────────────────────────────────────────
//
// Repère du fichier : Z en haut, avant vers −Y, couleur `i` à l'entrée `i − 1` du morceau RGBA.
// Une scène à plusieurs modèles donne le plus fourni.

bool LoadVoxFile(const std::string &path, CustomVoxelGrid &g) {
	const std::vector<uint8_t> b = ReadFile(path);
	if (b.size() < 20 || std::memcmp(b.data(), "VOX ", 4) != 0)
		return false;
	std::span<const uint8_t> best;
	std::array<sdl3::Color, 256> palette = DefaultVoxPalette();
	std::array<MaterialType, 256> materials{};
	for (size_t at = 8; at + 12 <= b.size();) {
		const std::string_view id(reinterpret_cast<const char *>(b.data() + at), 4);
		const size_t size = GetU32(b, at + 4);
		at += 12;
		if (size > b.size() - at)
			break;
		if (id == "XYZI" && size >= 4) {
			const size_t n = std::min<size_t>(GetU32(b, at), (size - 4) / 4);
			if (n * 4 > best.size())
				best = std::span<const uint8_t>(b).subspan(at + 4, n * 4);
		} else if (id == "RGBA" && size >= 1024) {
			for (size_t i = 1; i < 256; ++i) {
				const uint8_t *p = b.data() + at + (i - 1) * 4;
				palette[i] = sdl3::Rgba(p[0], p[1], p[2]);
			}
		} else if (id == "MATL" && size >= 8) {
			const uint32_t index = GetU32(b, at);
			const std::string_view dict(reinterpret_cast<const char *>(b.data() + at + 4), size - 4);
			if (index > 0 && index < 256)
				materials[index] = dict.find("_emit") != std::string_view::npos	   ? MaterialType::Emissive
								   : dict.find("_glass") != std::string_view::npos ? MaterialType::Glass
								   : dict.find("_metal") != std::string_view::npos ? MaterialType::Metallic
																				   : MaterialType::Matte;
		}
		at += size; // les enfants de MAIN se suivent : aucun autre morceau n'en a
	}
	Cloud cloud;
	for (size_t i = 0; i + 4 <= best.size(); i += 4)
		cloud.Add(-int(best[i]), best[i + 2], best[i + 1], palette[best[i + 3]], materials[best[i + 3]]);
	return cloud.Fill(g);
}

bool SaveVoxFile(const std::string &path, const CustomVoxelGrid &g) {
	struct Entry {
		sdl3::Color color;
		uint8_t material;
	};
	std::vector<Entry> palette;
	const auto indexOf = [&](const Voxel &v) -> uint8_t {
		size_t best = 0;
		int nearest = 1 << 30;
		for (size_t i = 0; i < palette.size(); ++i) {
			const int dr = int(palette[i].color.r) - v.r, dg = int(palette[i].color.g) - v.g, db = int(palette[i].color.b) - v.b;
			const int d = dr * dr + dg * dg + db * db + (palette[i].material == v.material ? 0 : 1 << 20);
			if (d < nearest)
				nearest = d, best = i;
		}
		if (nearest > 0 && palette.size() < 255) {
			palette.push_back({sdl3::Rgba(v.r, v.g, v.b), v.material});
			return uint8_t(palette.size());
		}
		return uint8_t(best + 1); // palette pleine : la couleur la plus proche
	};
	std::vector<uint8_t> xyz;
	for (int z = 0; z < g.sz; ++z)
		for (int y = 0; y < g.sy; ++y)
			for (int x = 0; x < g.sx; ++x)
				if (const Voxel &v = g.At(x, y, z); !v.Empty())
					xyz.insert(xyz.end(), {uint8_t(g.sx - 1 - x), uint8_t(z), uint8_t(y), indexOf(v)});
	if (xyz.empty())
		return false;
	std::vector<uint8_t> children, chunk;
	for (const int d : {g.sx, g.sz, g.sy})
		PutU32(chunk, uint32_t(d));
	AppendChunk(children, "SIZE", chunk);
	chunk.clear();
	PutU32(chunk, uint32_t(xyz.size() / 4));
	chunk.insert(chunk.end(), xyz.begin(), xyz.end());
	AppendChunk(children, "XYZI", chunk);
	chunk.clear();
	for (size_t i = 0; i < 256; ++i) {
		const sdl3::Color c = i < palette.size() ? palette[i].color : sdl3::Rgba(0, 0, 0, 0);
		chunk.insert(chunk.end(), {c.r, c.g, c.b, uint8_t(i < palette.size() ? 255 : 0)});
	}
	AppendChunk(children, "RGBA", chunk);
	const auto text = [&](std::string_view s) {
		PutU32(chunk, uint32_t(s.size()));
		chunk.insert(chunk.end(), s.begin(), s.end());
	};
	for (size_t i = 0; i < palette.size(); ++i) {
		const MaterialType m = MaterialType(palette[i].material);
		const char *type = m == MaterialType::Emissive ? "_emit" : m == MaterialType::Glass ? "_glass" : m == MaterialType::Metallic ? "_metal" : nullptr;
		if (!type)
			continue;
		chunk.clear();
		PutU32(chunk, uint32_t(i + 1));
		PutU32(chunk, 2);
		text("_type"), text(type);
		text(m == MaterialType::Emissive ? "_emit" : m == MaterialType::Glass ? "_alpha" : "_metal"), text("0.6");
		AppendChunk(children, "MATL", chunk);
	}
	std::vector<uint8_t> out{'V', 'O', 'X', ' ', 150, 0, 0, 0};
	AppendChunk(out, "MAIN", {}, children);
	return WriteFile(path, out);
}

// ── Qubicle ──────────────────────────────────────────────────────────────────
//
// Matrices de couleurs, X puis Y puis Z, Y en haut ; avant vers +Z (repère droit) ou −Z (gauche).

bool LoadQbFile(const std::string &path, CustomVoxelGrid &g) {
	const std::vector<uint8_t> b = ReadFile(path);
	if (b.size() < 24)
		return false;
	const bool bgra = GetU32(b, 4) == 1, rightHanded = GetU32(b, 8) == 1, packed = GetU32(b, 12) == 1;
	const uint32_t matrices = GetU32(b, 20);
	size_t at = 24;
	Cloud cloud;
	for (uint32_t m = 0; m < matrices && at < b.size(); ++m) {
		at += 1 + size_t(b[at]); // nom précédé de sa longueur sur un octet
		if (at + 24 > b.size())
			return false;
		const uint32_t sx = GetU32(b, at), sy = GetU32(b, at + 4), sz = GetU32(b, at + 8);
		const int px = int(GetU32(b, at + 12)), py = int(GetU32(b, at + 16)), pz = int(GetU32(b, at + 20));
		at += 24;
		if (sx == 0 || sy == 0 || sz == 0 || sx > 1024 || sy > 1024 || sz > 1024 || std::abs(px) > 1 << 16 || std::abs(py) > 1 << 16 || std::abs(pz) > 1 << 16)
			return false;
		const auto put = [&](uint32_t index, uint32_t z, uint32_t data) {
			if ((data >> 24) == 0 || index >= sx * sy)
				return;
			const uint8_t c0 = uint8_t(data), c1 = uint8_t(data >> 8), c2 = uint8_t(data >> 16);
			const int x = px + int(index % sx), y = py + int(index / sx), wz = pz + int(z);
			cloud.Add(-x, y, rightHanded ? -wz : wz, bgra ? sdl3::Rgba(c2, c1, c0) : sdl3::Rgba(c0, c1, c2));
		};
		for (uint32_t z = 0; z < sz; ++z) {
			if (!packed) {
				if (at + size_t(sx) * sy * 4 > b.size())
					return false;
				for (uint32_t i = 0; i < sx * sy; ++i, at += 4)
					put(i, z, GetU32(b, at));
				continue;
			}
			for (uint32_t index = 0; at + 4 <= b.size();) {
				const uint32_t data = GetU32(b, at);
				at += 4;
				if (data == 6) // fin de tranche
					break;
				if (data != 2) {
					put(index++, z, data);
					continue;
				}
				if (at + 8 > b.size())
					return false;
				const uint32_t count = std::min(GetU32(b, at), sx * sy), value = GetU32(b, at + 4);
				at += 8;
				for (uint32_t k = 0; k < count; ++k)
					put(index++, z, value);
			}
		}
	}
	return cloud.Fill(g);
}

bool SaveQbFile(const std::string &path, const CustomVoxelGrid &g) {
	if (g.Count() == 0)
		return false;
	std::vector<uint8_t> out{1, 1, 0, 0};
	for (const uint32_t v : {0u, 1u, 0u, 0u, 1u}) // RGBA, repère droit, non compressé, sans masque, une matrice
		PutU32(out, v);
	constexpr std::string_view kName = "avatar";
	out.push_back(uint8_t(kName.size()));
	out.insert(out.end(), kName.begin(), kName.end());
	for (const int d : {g.sx, g.sy, g.sz, 0, 0, 0})
		PutU32(out, uint32_t(d));
	for (int z = g.sz - 1; z >= 0; --z)
		for (int y = 0; y < g.sy; ++y)
			for (int x = g.sx - 1; x >= 0; --x) {
				const Voxel &v = g.At(x, y, z);
				out.insert(out.end(), {v.r, v.g, v.b, uint8_t(v.Empty() ? 0 : 255)});
			}
	return WriteFile(path, out);
}

// ── Modèles à triangles ──────────────────────────────────────────────────────

bool LoadObjVoxelized(const std::string &path, CustomVoxelGrid &g, sdl3::Color color, int dim) {
	const std::filesystem::path folder = std::filesystem::path(path).parent_path();
	Soup soup;
	soup.surfaces.push_back({color, MaterialType::Matte, -1});
	std::unordered_map<std::string, int> names;
	const auto rest = [](std::istringstream &in) {
		std::string s;
		std::getline(in >> std::ws, s);
		while (!s.empty() && (s.back() == '\r' || s.back() == ' '))
			s.pop_back();
		return s;
	};
	const auto loadMaterials = [&](const std::string &file) {
		std::ifstream in(folder / file);
		int current = -1;
		for (std::string line; std::getline(in, line);) {
			std::istringstream words(line);
			std::string key;
			words >> key;
			if (key == "newmtl") {
				current = int(soup.surfaces.size());
				names[rest(words)] = current;
				soup.surfaces.push_back({color, MaterialType::Matte, -1});
			} else if (current >= 0 && key == "Kd") {
				float r = 0.8f, gr = 0.8f, b = 0.8f;
				words >> r >> gr >> b;
				soup.surfaces[size_t(current)].color = FromUnit(r, gr, b);
			} else if (current >= 0 && key == "map_Kd") {
				if (Image img = Decode(ReadFile((folder / rest(words)).string())); img.w > 0) {
					soup.surfaces[size_t(current)].image = int(soup.images.size());
					soup.surfaces[size_t(current)].color = sdl3::Rgba(255, 255, 255);
					soup.images.push_back(std::move(img));
				}
			}
		}
	};
	std::ifstream in(path);
	std::vector<std::array<float, 3>> positions;
	std::vector<std::array<float, 2>> uvs;
	int surface = 0;
	for (std::string line; std::getline(in, line);) {
		std::istringstream words(line);
		std::string key;
		words >> key;
		if (key == "v") {
			std::array<float, 3> p{};
			words >> p[0] >> p[1] >> p[2];
			positions.push_back({-p[0], p[1], -p[2]}); // l'avant d'un OBJ est +Z
		} else if (key == "vt") {
			std::array<float, 2> t{};
			words >> t[0] >> t[1];
			uvs.push_back({t[0], 1.f - t[1]});
		} else if (key == "mtllib") {
			loadMaterials(rest(words));
		} else if (key == "usemtl") {
			const auto it = names.find(rest(words));
			surface = it == names.end() ? 0 : it->second;
		} else if (key == "f") {
			std::vector<Soup::Corner> face;
			bool valid = true;
			for (std::string word; words >> word;) {
				Soup::Corner c;
				const auto index = [](long n, size_t count) { return n > 0 ? size_t(n - 1) : count + size_t(n); }; // négatif : depuis la fin
				char *stop = nullptr;
				const size_t p = index(std::strtol(word.c_str(), &stop, 10), positions.size());
				if (p >= positions.size()) {
					valid = false;
					break;
				}
				c.p = positions[p];
				if (*stop == '/' && stop[1] != '/')
					if (const size_t t = index(std::strtol(stop + 1, nullptr, 10), uvs.size()); t < uvs.size())
						c.uv = uvs[t];
				face.push_back(c);
			}
			for (size_t i = 1; valid && i + 1 < face.size() && soup.triangles.size() < 200'000; ++i)
				soup.triangles.push_back({{face[0], face[i], face[i + 1]}, surface});
		}
	}
	return soup.Fill(g, dim);
}

bool LoadGltfVoxelized(const std::string &path, CustomVoxelGrid &g, sdl3::Color color, int dim) {
	auto loaded = dataio::gltf::LoadFile(String(path.c_str()));
	if (loaded.IsError())
		return false;
	const dataio::gltf::Document &doc = loaded.Value();
	Soup soup;
	soup.surfaces.push_back({color, MaterialType::Matte, -1});
	for (const dataio::gltf::Material &m : doc.materials) {
		Surface s{FromUnit(m.baseColor[0], m.baseColor[1], m.baseColor[2]), m.metallic > 0.6f && m.roughness < 0.6f ? MaterialType::Metallic : MaterialType::Matte, -1};
		if (const int t = m.baseColorTexture.index; t >= 0 && size_t(t) < doc.textures.size())
			if (auto bytes = doc.ReadImage(doc.textures[size_t(t)].source); bytes.IsOk())
				if (Image img = Decode(bytes.Value()); img.w > 0) {
					s.image = int(soup.images.size());
					soup.images.push_back(std::move(img));
				}
		soup.surfaces.push_back(s);
	}
	for (const dataio::gltf::MeshInstance &at : doc.Instances())
		for (const dataio::gltf::Primitive &p : doc.meshes[size_t(at.mesh)].primitives) {
			if (p.mode != 4)
				continue;
			auto positions = doc.ReadFloats(p.Find("POSITION"));
			if (positions.IsError())
				continue;
			const std::vector<float> &xyz = positions.Value();
			std::vector<float> uv;
			if (const int t = p.Find("TEXCOORD_0"); t >= 0)
				if (auto read = doc.ReadFloats(t); read.IsOk())
					uv = read.Value();
			std::vector<uint32_t> indices;
			if (p.indices >= 0) {
				if (auto read = doc.ReadIndices(p.indices); read.IsOk())
					indices = read.Value();
			} else {
				indices.resize(xyz.size() / 3);
				std::iota(indices.begin(), indices.end(), 0u);
			}
			const auto corner = [&](size_t i) {
				Soup::Corner c;
				std::array<float, 3> w{};
				for (size_t r = 0; r < 3; ++r)
					w[r] = at.world[r] * xyz[i * 3] + at.world[4 + r] * xyz[i * 3 + 1] + at.world[8 + r] * xyz[i * 3 + 2] + at.world[12 + r];
				c.p = {-w[0], w[1], -w[2]}; // l'avant d'un glTF est +Z
				if (i * 2 + 1 < uv.size())
					c.uv = {uv[i * 2], uv[i * 2 + 1]};
				return c;
			};
			const int surface = p.material >= 0 && size_t(p.material) < doc.materials.size() ? p.material + 1 : 0;
			for (size_t i = 0; i + 2 < indices.size() && soup.triangles.size() < 200'000; i += 3)
				if (std::max({indices[i], indices[i + 1], indices[i + 2]}) < xyz.size() / 3)
					soup.triangles.push_back({{corner(indices[i]), corner(indices[i + 1]), corner(indices[i + 2])}, surface});
		}
	return soup.Fill(g, dim);
}

namespace {
std::string Extension(const std::string &path) {
	std::string e = std::filesystem::path(path).extension().string();
	std::ranges::transform(e, e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return e;
}
} // namespace

std::string ImportVoxelFile(const std::string &path, CustomVoxelGrid &g, sdl3::Color color, int dim) {
	std::error_code ec;
	if (!std::filesystem::is_regular_file(path, ec))
		return "ui.avatar.voxel.error.missing";
	if (std::filesystem::file_size(path, ec) > 64u << 20)
		return "ui.avatar.voxel.error.too_large";
	const std::string e = Extension(path);
	bool ok = false;
	if (e == ".vox")
		ok = LoadVoxFile(path, g);
	else if (e == ".qb")
		ok = LoadQbFile(path, g);
	else if (e == ".obj")
		ok = LoadObjVoxelized(path, g, color, dim);
	else if (e == ".gltf" || e == ".glb")
		ok = LoadGltfVoxelized(path, g, color, dim);
	else
		return "ui.avatar.voxel.error.format";
	return ok ? "" : "ui.avatar.voxel.error.read";
}

std::string ExportVoxelFile(const std::string &path, const CustomVoxelGrid &g) {
	if (g.Count() == 0)
		return "ui.avatar.voxel.error.empty";
	const std::string e = Extension(path);
	if (e != ".vox" && e != ".qb")
		return "ui.avatar.voxel.error.format";
	std::error_code ec;
	std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
	return (e == ".vox" ? SaveVoxFile(path, g) : SaveQbFile(path, g)) ? "" : "ui.avatar.voxel.error.write";
}

// ── Skins 2D ─────────────────────────────────────────────────────────────────

std::vector<uint8_t> NormalizeSkin(std::span<const uint8_t> rgba, int width, int height) {
	const int scale = width / 64;
	if (scale < 1 || width != scale * 64 || (height != width && height * 2 != width) || rgba.size() < size_t(width) * size_t(height) * 4)
		return {};
	std::vector<uint8_t> out(64 * 64 * 4, 0);
	const auto copy = [&](int x, int y, int fromX, int fromY) {
		std::memcpy(&out[(size_t(y) * 64 + size_t(x)) * 4], &rgba[(size_t(fromY * scale + scale / 2) * size_t(width) + size_t(fromX * scale + scale / 2)) * 4], 4);
	};
	const int rows = height / scale;
	for (int y = 0; y < rows; ++y)
		for (int x = 0; x < 64; ++x)
			copy(x, y, x, y);
	if (rows == 32) // ancien format : bras et jambe gauches identiques aux droits
		for (int y = 0; y < 16; ++y)
			for (int x = 0; x < 16; ++x)
				copy(16 + x, 48 + y, x, 16 + y), copy(32 + x, 48 + y, 40 + x, 16 + y);
	return out;
}

// ── Skin en relief ───────────────────────────────────────────────────────────

std::vector<CustomVoxelLayer> SkinRelief(std::span<const uint8_t> rgba, int width, int height, bool solid) {
	std::vector<CustomVoxelLayer> out;
	if (width < 64 || height < 32 || rgba.size() < size_t(width) * size_t(height) * 4)
		return out;
	const int scale = width / 64;
	const bool legacy = height / scale < 64; // 64×32 : membres gauches copiés, seconde couche du chapeau seul
	struct Region {
		BodyAnchor anchor;
		int w, h, d;
		int baseU, baseV, overU, overV; // coin haut gauche du dépliage
		bool mirror;
	};
	const Region regions[6] = {{BodyAnchor::Head, 8, 8, 8, 0, 0, 32, 0, false},
							   {BodyAnchor::Torso, 8, 12, 4, 16, 16, 16, 32, false},
							   {BodyAnchor::ArmRight, 4, 12, 4, 40, 16, 40, 32, false},
							   {BodyAnchor::ArmLeft, 4, 12, 4, legacy ? 40 : 32, legacy ? 16 : 48, 48, 48, legacy},
							   {BodyAnchor::LegRight, 4, 12, 4, 0, 16, 0, 32, false},
							   {BodyAnchor::LegLeft, 4, 12, 4, legacy ? 0 : 16, legacy ? 16 : 48, 0, 48, legacy}};
	const auto texel = [&](int x, int y) {
		const uint8_t *p = rgba.data() + (size_t(y * scale) * size_t(width) + size_t(x * scale)) * 4;
		return Voxel{p[0], p[1], p[2], uint8_t(p[3] >= 128 ? 255 : 0), 0};
	};
	for (const Region &r : regions) {
		CustomVoxelLayer layer;
		layer.name = BodyAnchorId(r.anchor);
		layer.hideBody = solid;
		CustomVoxelGrid &g = layer.grid;
		g.anchor = r.anchor;
		g.sx = r.w + 2, g.sy = r.h + 2, g.sz = r.d + 2;
		g.voxels.clear();
		g.EnsureSize();
		// Dépliage : côté droit du personnage, avant, côté gauche, arrière ; dessus et dessous au-dessus de l'avant.
		// `inset` : 1 pour la première couche, 0 pour la seconde, posée un voxel plus loin.
		const auto wrap = [&](int u0, int v0, int inset) {
			const auto put = [&](int x, int y, int z, int tu, int tv) {
				const int mx = r.mirror ? r.w - 1 - x : x;
				if (const Voxel v = texel(u0 + tu, v0 + tv); !v.Empty())
					g.At(mx + 1, y + 1, z + 1) = v;
			};
			const int lo = inset ? 0 : -1, dx = inset ? r.w - 1 : r.w, dy = inset ? r.h - 1 : r.h, dz = inset ? r.d - 1 : r.d;
			for (int i = 0; i < r.d; ++i)
				for (int k = 0; k < r.h; ++k) {
					put(dx, r.h - 1 - k, r.d - 1 - i, i, r.d + k);			 // côté droit (+X)
					put(lo, r.h - 1 - k, i, r.d + r.w + i, r.d + k);		 // côté gauche (−X)
				}
			for (int i = 0; i < r.w; ++i) {
				for (int k = 0; k < r.d; ++k) {
					put(r.w - 1 - i, dy, r.d - 1 - k, r.d + i, k);			 // dessus
					put(r.w - 1 - i, lo, r.d - 1 - k, r.d + r.w + i, k);	 // dessous
				}
				for (int k = 0; k < r.h; ++k) {
					put(i, r.h - 1 - k, dz, 2 * r.d + r.w + i, r.d + k);	 // arrière (+Z)
					put(r.w - 1 - i, r.h - 1 - k, lo, r.d + i, r.d + k);	 // avant (−Z)
				}
			}
		};
		if (solid)
			wrap(r.baseU, r.baseV, 1);
		if (!legacy || r.anchor == BodyAnchor::Head)
			wrap(r.overU, r.overV, 0);
		if (g.Count() > 0)
			out.push_back(std::move(layer));
	}
	return out;
}

} // namespace voxelia::avatar
