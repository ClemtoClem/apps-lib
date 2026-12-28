#include "voxel/mesher.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include <diagnostics/trace.hpp>

#include "voxel/orientation.hpp"
#include "voxel/skylight.hpp"

namespace voxel {

std::shared_ptr<const MeshContext> MeshContext::Build(const BlockRegistry &reg, bool connectedTextures) {
	auto ctx = std::make_shared<MeshContext>();
	const size_t n = reg.Count();
	ctx->opaque.resize(n);
	ctx->visible.resize(n);
	ctx->cross.resize(n);
	ctx->detail.resize(n);
	ctx->light.resize(n);
	ctx->material.resize(n);
	ctx->layers.resize(n);
	ctx->reflectivity.resize(n);
	ctx->lightCost.resize(n);
	ctx->liquidRange.resize(n);
	ctx->thickness.resize(n);
	ctx->connected.resize(n);
	ctx->connectedTiles.resize(n);
	for (size_t i = 0; i < n; ++i) {
		const BlockDef &d = reg.Get(static_cast<BlockId>(i));
		ctx->opaque[i] = d.IsOpaque();
		ctx->visible[i] = d.IsVisible();
		ctx->cross[i] = d.cross;
		ctx->detail[i] = d.HasShape();
		ctx->light[i] = d.light;
		ctx->material[i] = d.material;
		ctx->layers[i] = d.layers;
		ctx->liquidRange[i] = d.liquidRange;
		ctx->thickness[i] = d.thickness;
		ctx->connected[i] = connectedTextures && d.connectedFrame > 0 && d.connectedTiles[0] > 0;
		ctx->connectedTiles[i] = d.connectedTiles;
		ctx->lightCost[i] = d.IsOpaque() ? kLightOpaque : d.IsLiquid() ? uint8_t{1} : d.material == Material::Cutout && !d.cross && !d.HasShape() ? uint8_t{1} : uint8_t{0};
		ctx->reflectivity[i] = static_cast<uint8_t>(std::clamp(d.reflectivity, 0.f, 1.f) * 255.f);
	}
	ctx->boxes.resize(n);
	ctx->meshes.resize(n);
	ctx->connect.resize(n);
	ctx->connectsTo.resize(n);
	for (size_t i = 0; i < n; ++i) {
		const BlockDef &d = reg.Get(static_cast<BlockId>(i));
		ctx->boxes[i] = d.boxes;
		ctx->meshes[i] = d.mesh;
		ctx->connect[i] = d.connect;
		if (!d.connect.Empty()) {
			ctx->connectsTo[i].resize(n);
			for (size_t o = 0; o < n; ++o)
				ctx->connectsTo[i][o] = reg.Connects(d.connect, static_cast<BlockId>(o)) ? 1 : 0;
		}
	}
	return ctx;
}

void ConnectTile(std::span<const uint8_t> source, std::span<uint8_t> out, int size, int frame, uint8_t mask) {
	const bool left = mask & 1, right = mask & 2, top = mask & 4, bottom = mask & 8;
	const auto inward = [size, frame](int p) { return p < frame ? 2 * frame - 1 - p : p >= size - frame ? 2 * (size - frame) - 1 - p : p; };
	for (int y = 0; y < size; ++y)
		for (int x = 0; x < size; ++x) {
			const bool l = x < frame, r = x >= size - frame, t = y < frame, b = y >= size - frame;
			const bool openX = (l && left) || (r && right), openY = (t && top) || (b && bottom);
			// Coin entre deux côtés unis : il ne disparaît que si le bloc en diagonale est là aussi.
			const bool kept = openX && openY && !(mask >> (4 + int(r) + 2 * int(b)) & 1);
			const int sx = openX && !kept ? inward(x) : x, sy = openY && !kept ? inward(y) : y;
			std::memcpy(out.data() + size_t(y * size + x) * 4, source.data() + size_t(sy * size + sx) * 4, 4);
		}
}

void ShapeBoxes(const MeshContext &ctx, BlockId block, const std::array<BlockId, 6> &neighbors, std::vector<BlockBox> &out) {
	out = ctx.boxes[block];
	const std::vector<uint8_t> &to = ctx.connectsTo[block];
	if (to.empty())
		return;
	for (size_t f = 0; f < 6; ++f)
		if (neighbors[f] < to.size() && to[neighbors[f]])
			out.insert(out.end(), ctx.connect[block].faces[f].begin(), ctx.connect[block].faces[f].end());
}

namespace {

struct FaceKey {
	uint16_t layer;
	uint8_t ao; // 4 × 2 bits
	uint8_t light;
	uint8_t reflect; // réflectance 0..255
	uint8_t valid; // 0 = aucune face, 1 = opaque/découpé, 2 = translucide
	uint8_t drop = 0; // liquide, bloc plat : surface abaissée (1/16 de bloc)
	uint8_t rise = 0; // liquide : bas du côté relevé (1/16), quand le voisin est moins haut
	bool operator==(const FaceKey &) const = default;
};

inline int Ao(bool s1, bool s2, bool c) noexcept { return (s1 && s2) ? 0 : 3 - (int(s1) + int(s2) + int(c)); }

void EmitQuad(std::vector<ChunkVertex> &out, const int corners[4][3], int face, const FaceKey &k, int texS, int texT) {
	const int ao[4] = {k.ao & 3, (k.ao >> 2) & 3, (k.ao >> 4) & 3, (k.ao >> 6) & 3};
	// Diagonale la plus lumineuse : évite les dégradés asymétriques de l'AO.
	const int start = (ao[0] + ao[2] < ao[1] + ao[3]) ? 1 : 0;
	const int topY = std::max({corners[0][1], corners[1][1], corners[2][1], corners[3][1]});
	for (int n = 0; n < 4; ++n) {
		const int c = (n + start) & 3;
		ChunkVertex v{};
		v.x = static_cast<uint8_t>(corners[c][0]);
		v.y = static_cast<uint8_t>(corners[c][1]);
		v.z = static_cast<uint8_t>(corners[c][2]);
		v.face = static_cast<uint8_t>(face);
		v.u = static_cast<uint8_t>(corners[c][texS]);
		v.v = static_cast<uint8_t>(kChunkSize - corners[c][texT]);
		v.ao = static_cast<uint8_t>(ao[c]);
		v.light = k.light;
		v.layer = k.layer;
		// Octet haut : décalage vertical signé (positif : plus bas), en 1/16 de bloc.
		const int shift = face == 3 ? 0 : face == 2 || corners[c][1] == topY ? int(k.drop) : -int(k.rise);
		v.pad = uint16_t(k.reflect | (uint16_t(uint8_t(int8_t(shift))) << 8));
		out.push_back(v);
	}
}

void EmitCross(std::vector<ChunkVertex> &out, int x, int y, int z, uint16_t layer, uint8_t light) {
	// Deux plans diagonaux, chacun dans les deux sens (pas de suppression des faces arrière).
	const int quads[4][4][3] = {
		{{x, y, z}, {x + 1, y, z + 1}, {x + 1, y + 1, z + 1}, {x, y + 1, z}},
		{{x + 1, y, z + 1}, {x, y, z}, {x, y + 1, z}, {x + 1, y + 1, z + 1}},
		{{x + 1, y, z}, {x, y, z + 1}, {x, y + 1, z + 1}, {x + 1, y + 1, z}},
		{{x, y, z + 1}, {x + 1, y, z}, {x + 1, y + 1, z}, {x, y + 1, z + 1}},
	};
	static constexpr uint8_t us[4] = {0, 1, 1, 0}, vs[4] = {1, 1, 0, 0};
	for (const auto &q : quads)
		for (int c = 0; c < 4; ++c)
			out.push_back(ChunkVertex{static_cast<uint8_t>(q[c][0]), static_cast<uint8_t>(q[c][1]), static_cast<uint8_t>(q[c][2]), 6,
									  us[c], vs[c], 3, light, layer, 0});
}

void PushDetail(std::vector<DetailVertex> &out, float x, float y, float z, float u, float v, uint16_t layer, int face, uint8_t light) {
	out.push_back({x, y, z, u, v, layer, uint16_t(face | (light << 8))});
}

/// Faces d'une boîte (centre du bloc cx, cy, cz), tournée selon l'orientation `o` ; une face posée
/// sur le bord du bloc est omise quand le voisin de ce côté est un cube opaque. Les images tournent
/// avec le bloc, sauf le dessus et le dessous d'un bloc d'une seule image : alignés sur le monde, ils
/// se prolongent d'un bloc à l'autre (marches, dalles).
void EmitDetailBox(std::vector<DetailVertex> &out, float cx, float cy, float cz, const BlockBox &b, uint8_t o, const std::array<BlockId, 6> &nb,
				   const MeshContext &ctx, const std::array<uint16_t, 6> &layers, uint8_t light) {
	const float x0 = b[0], y0 = b[1], z0 = b[2], x1 = b[3], y1 = b[4], z1 = b[5];
	const math::FVector3 quads[6][4] = {
		{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}, {{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}},
		{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}, {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}},
		{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}, {{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}},
	};
	const float edge[6] = {x1, -x0, y1, -y0, z1, -z0}; // distance de la face au centre
	const bool uniform = std::ranges::all_of(layers, [&](uint16_t l) { return l == layers[0]; });
	const float k = float(kChunkSize);
	for (int face = 0; face < 6; ++face) { // face affichée (monde)
		const int f = o == 0 ? face : OrientFace(o, face); // face du bloc
		if (edge[f] >= 0.4999f && nb[size_t(face)] < ctx.opaque.size() && ctx.opaque[nb[size_t(face)]])
			continue; // collée à un cube plein : invisible
		const bool world = uniform && o < 4 && f >> 1 == 1;
		const int texS = f >> 1 == 0 ? 2 : 0, texT = f >> 1 == 1 ? 2 : 1;
		const float base[3] = {cx, cy, cz};
		for (const math::FVector3 &q : quads[f]) {
			const math::FVector3 p = o == 0 ? q : RotateOrient(q, o);
			const math::FVector3 &uv = world ? p : q;
			PushDetail(out, cx + p.x, cy + p.y, cz + p.z, base[texS] + uv[texS] + b[6], k - (base[texT] + uv[texT]) + b[7], layers[size_t(f)], face, light);
		}
	}
}

void EmitDetailTriangle(std::vector<DetailVertex> &out, float cx, float cy, float cz, const BlockTriangle &t, uint16_t layer, uint8_t light) {
	// Face dominante (ombrage) d'après la normale.
	const float ax = t.position[3] - t.position[0], ay = t.position[4] - t.position[1], az = t.position[5] - t.position[2];
	const float bx = t.position[6] - t.position[0], by = t.position[7] - t.position[1], bz = t.position[8] - t.position[2];
	const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
	const float mx = std::fabs(nx), my = std::fabs(ny), mz = std::fabs(nz);
	const int face = my >= mx && my >= mz ? (ny > 0 ? 2 : 3) : mx >= mz ? (nx > 0 ? 0 : 1) : (nz > 0 ? 4 : 5);
	for (int k = 0; k < 4; ++k) {
		const int i = std::min(k, 2);
		PushDetail(out, cx + t.position[size_t(i * 3)], cy + t.position[size_t(i * 3 + 1)], cz + t.position[size_t(i * 3 + 2)], t.uv[size_t(i * 2)],
				   t.uv[size_t(i * 2 + 1)], layer, face, light);
	}
}

} // namespace

namespace {
/// Classes d'une cellule, lues une fois par voxel : les tests de faces se font sur ces octets.
enum CellClass : uint8_t { kOpaque = 1, kCube = 2, kCross = 4, kDetail = 8 };
} // namespace

void BuildChunkMesh(std::span<const BlockId> pad, std::span<const uint8_t> orient, const MeshContext &ctx, MeshData &out, std::span<const uint8_t> sky) {
	DIAG_ZONE("Mesher::Build");
	out.opaque.clear();
	out.translucent.clear();
	const size_t known = ctx.visible.size();
	auto at = [&](int x, int y, int z) -> BlockId {
		const BlockId b = pad[static_cast<size_t>(PaddedIndex(x, y, z))];
		return b < known ? b : kAir; // bloc enregistré après la construction des tables
	};
	auto oat = [&](int x, int y, int z) -> uint8_t {
		return orient.empty() ? uint8_t{0} : orient[static_cast<size_t>(PaddedIndex(x, y, z))];
	};
	// Lumière du ciel d'une cellule, rangée dans les 4 bits hauts de l'octet de lumière.
	auto skyAt = [&](int x, int y, int z) -> uint8_t { return sky.empty() ? uint8_t{0xF0} : uint8_t(sky[LightIndex(x, y, z)] << 4); };

	static thread_local std::vector<uint8_t> cells;
	cells.resize(size_t(kPaddedVolume));
	uint8_t present = 0;
	for (size_t i = 0; i < size_t(kPaddedVolume); ++i) {
		const BlockId b = pad[i];
		uint8_t c = 0;
		if (b < known) {
			c = ctx.opaque[b] ? kOpaque : 0;
			c |= ctx.cross[b] ? uint8_t(kCross) : ctx.detail[b] ? uint8_t(kDetail) : ctx.visible[b] ? uint8_t(kCube) : uint8_t{0};
		}
		cells[i] = c;
		present |= c;
	}

	FaceKey mask[kChunkArea];
	uint32_t rows[kChunkSize]; // faces présentes de chaque rangée du masque
	constexpr std::ptrdiff_t kStride[3] = {1, std::ptrdiff_t(kPadded) * kPadded, kPadded};
	const uint8_t *const cell0 = cells.data() + PaddedIndex(0, 0, 0);
	for (int face = 0; face < 6 && (present & kCube); ++face) {
		const int d = face >> 1;
		const int sign = (face & 1) ? -1 : 1;
		const int u = (d + 1) % 3, v = (d + 2) % 3;
		// Axes de texture : s horizontal, t vertical (Y vers le haut sur les côtés).
		const int texS = d == 0 ? 2 : 0;
		const int texT = d == 1 ? 2 : 1;
		const std::ptrdiff_t su = kStride[u], sv = kStride[v], front = sign * kStride[d];
		for (int s = 0; s < kChunkSize; ++s) {
			// 1) Masque des faces visibles de la tranche.
			uint32_t any = 0;
			for (int j = 0; j < kChunkSize; ++j) {
				rows[j] = 0;
				const uint8_t *cell = cell0 + s * kStride[d] + j * sv;
				for (int i = 0; i < kChunkSize; ++i, cell += su) {
					if (!(*cell & kCube) || (cell[front] & kOpaque))
						continue;
					int p[3];
					p[d] = s;
					p[u] = i;
					p[v] = j;
					int q[3] = {p[0], p[1], p[2]};
					q[d] += sign;
					const BlockId a = at(p[0], p[1], p[2]), b = at(q[0], q[1], q[2]);
					const Material ma = ctx.material[a];
					const bool transparentA = ma == Material::Translucent || ma == Material::Liquid;
					uint8_t drop = 0, rise = 0;
					if (ma == Material::Liquid) {
						// Surface : un peu sous le bord du bloc, plus basse quand le courant faiblit.
						auto lowered = [&](int x, int y, int z) -> uint8_t {
							if (at(x, y + 1, z) == a)
								return uint8_t{0}; // liquide au-dessus : pleine hauteur
							const uint8_t l = oat(x, y, z);
							return uint8_t(l == 0 || l >= 16 ? 2 : std::min(14, 2 + int(l) * 12 / std::max(1, int(ctx.liquidRange[a]) + 1)));
						};
						drop = lowered(p[0], p[1], p[2]);
						if (b == a) {
							if (d == 1)
								continue;
							const uint8_t other = lowered(q[0], q[1], q[2]);
							if (other <= drop)
								continue; // voisin aussi haut : rien à voir
							rise = uint8_t(16 - other);
						}
					} else if (const uint8_t thick = ctx.thickness[a]; thick < 16) {
						// Bloc plat : dessus abaissé, côté limité à ce qui dépasse du voisin.
						drop = uint8_t(16 - thick);
						if (const uint8_t other = ctx.thickness[b]; other < 16 && d != 1) {
							if (other >= thick)
								continue;
							rise = other;
						}
					} else if (face == 2 && ctx.thickness[b] < 16 && ma == Material::Opaque) {
						continue; // sol sous une couche opaque : invisible
					} else if (transparentA && b == a) {
						continue; // pas de faces internes dans le verre
					}
					if (ma == Material::Cutout && b == a && (sign < 0 || ctx.connected[a]))
						continue; // feuilles adjacentes : une seule face partagée
					int ao = 3 | (3 << 2) | (3 << 4) | (3 << 6);
					if (!transparentA) {
						const uint8_t *f = cell + front;
						const auto solid = [f](std::ptrdiff_t offset) { return (f[offset] & kOpaque) != 0; };
						const bool n0 = solid(-su), n1 = solid(su), n2 = solid(-sv), n3 = solid(sv);
						const int a0 = Ao(n0, n2, solid(-su - sv));
						const int a1 = Ao(n1, n2, solid(su - sv));
						const int a2 = Ao(n1, n3, solid(su + sv));
						const int a3 = Ao(n0, n3, solid(-su + sv));
						ao = a0 | (a1 << 2) | (a2 << 4) | (a3 << 6);
					}
					FaceKey &k = mask[i + j * kChunkSize];
					// Liquide : l'octet d'orientation est son niveau, pas une rotation.
					k.layer = ctx.layers[a][ma == Material::Liquid ? size_t(face) : static_cast<size_t>(OrientFace(oat(p[0], p[1], p[2]), face))];
					if (ctx.connected[a]) {
						// Voisins dans le plan de la face, dans le repère de l'image (t vers le haut).
						const auto same = [&](int ds, int dt) {
							int n[3] = {p[0], p[1], p[2]};
							n[texS] += ds;
							n[texT] += dt;
							return int(at(n[0], n[1], n[2]) == a);
						};
						const int around = same(-1, 0) | same(1, 0) << 1 | same(0, 1) << 2 | same(0, -1) << 3 | same(-1, 1) << 4 | same(1, 1) << 5 | same(-1, -1) << 6 | same(1, -1) << 7;
						if (const uint8_t tile = kConnected.tile[size_t(around)])
							k.layer = uint16_t(ctx.connectedTiles[a][size_t(OrientFace(oat(p[0], p[1], p[2]), face))] + tile - 1);
					}
					k.drop = drop;
					k.rise = rise;
					k.ao = static_cast<uint8_t>(ao);
					k.light = uint8_t(ctx.light[a] | skyAt(q[0], q[1], q[2]));
					k.reflect = ctx.reflectivity[a];
					k.valid = transparentA ? 2 : 1;
					rows[j] |= 1u << i;
				}
				any |= rows[j];
			}
			if (!any)
				continue;
			// 2) Fusion gloutonne des rectangles identiques.
			for (int j = 0; j < kChunkSize; ++j) {
				while (rows[j]) {
					const int i = std::countr_zero(rows[j]);
					const FaceKey k = mask[i + j * kChunkSize];
					int w = 1;
					while (i + w < kChunkSize && (rows[j] >> (i + w) & 1u) && mask[i + w + j * kChunkSize] == k)
						++w;
					const uint32_t span = (w == 32 ? ~0u : (1u << w) - 1u) << i;
					int h = 1;
					for (; j + h < kChunkSize && (rows[j + h] & span) == span; ++h) {
						const FaceKey *row = mask + i + (j + h) * kChunkSize;
						if (!std::all_of(row, row + w, [&k](const FaceKey &o) { return o == k; }))
							break;
					}
					for (int y = 0; y < h; ++y)
						rows[j + y] &= ~span;
					const int plane = s + (sign > 0 ? 1 : 0);
					int corners[4][3];
					const int cu[4] = {i, i + w, i + w, i}, cv[4] = {j, j, j + h, j + h};
					for (int c = 0; c < 4; ++c) {
						corners[c][d] = plane;
						corners[c][u] = cu[c];
						corners[c][v] = cv[c];
					}
					if (sign < 0) { // ordre inversé : face vue depuis -d
						std::swap(corners[1][0], corners[3][0]);
						std::swap(corners[1][1], corners[3][1]);
						std::swap(corners[1][2], corners[3][2]);
					}
					FaceKey ek = k;
					if (sign < 0) // l'AO suit les coins permutés
						ek.ao = static_cast<uint8_t>((k.ao & 3) | (((k.ao >> 6) & 3) << 2) | (((k.ao >> 4) & 3) << 4) | (((k.ao >> 2) & 3) << 6));
					EmitQuad(k.valid == 2 ? out.translucent : out.opaque, corners, face, ek, texS, texT);
				}
			}
		}
	}
	// Végétation en croix, formes détaillées (nodebox, connectivité, maillages).
	out.detail.clear();
	if (!(present & (kCross | kDetail)))
		return;
	std::vector<BlockBox> boxes;
	for (int y = 0; y < kChunkSize; ++y)
		for (int z = 0; z < kChunkSize; ++z)
			for (int x = 0; x < kChunkSize; ++x) {
				const uint8_t cell = cell0[PaddedIndex(x, y, z) - PaddedIndex(0, 0, 0)];
				if (!(cell & (kCross | kDetail)))
					continue;
				const BlockId b = at(x, y, z);
				if (cell & kCross) {
					EmitCross(out.opaque, x, y, z, ctx.layers[b][0], uint8_t(ctx.light[b] | skyAt(x, y, z)));
					continue;
				}
				std::array<BlockId, 6> nb;
				for (size_t f = 0; f < 6; ++f)
					nb[f] = at(x + kFaceNormals[f].x, y + kFaceNormals[f].y, z + kFaceNormals[f].z);
				ShapeBoxes(ctx, b, nb, boxes);
				const float cx = float(x) + 0.5f, cy = float(y) + 0.5f, cz = float(z) + 0.5f;
				const uint8_t o = oat(x, y, z);
				const auto lit = uint8_t(ctx.light[b] | skyAt(x, y, z));
				for (const BlockBox &bx : boxes)
					EmitDetailBox(out.detail, cx, cy, cz, bx, o, nb, ctx, ctx.layers[b], lit);
				for (const BlockTriangle &t : ctx.meshes[b]) {
					if (o == 0) {
						EmitDetailTriangle(out.detail, cx, cy, cz, t, ctx.layers[b][t.slot], lit);
						continue;
					}
					BlockTriangle rt = t;
					for (int k = 0; k < 4; ++k) {
						const int vi = std::min(k, 2);
						const math::FVector3 p = RotateOrient({t.position[size_t(vi * 3)], t.position[size_t(vi * 3 + 1)], t.position[size_t(vi * 3 + 2)]}, o);
						rt.position[size_t(vi * 3)] = p.x;
						rt.position[size_t(vi * 3 + 1)] = p.y;
						rt.position[size_t(vi * 3 + 2)] = p.z;
					}
					EmitDetailTriangle(out.detail, cx, cy, cz, rt, ctx.layers[b][t.slot], lit);
				}
			}
}

MeshJob::MeshJob()
	: blocks(kLightCells), orient(size_t(kPaddedVolume)), open(size_t(kLightSize) * kLightSize), padded(size_t(kPaddedVolume)), cost(kLightCells),
	  sky(kLightCells) {}

void MeshSnapshot(MeshJob &job, const MeshContext &ctx, MeshData &out) {
	const std::vector<uint8_t> &lightCost = ctx.lightCost;
	for (size_t i = 0; i < kLightCells; ++i)
		job.cost[i] = job.blocks[i] < lightCost.size() ? lightCost[job.blocks[i]] : uint8_t{0};
	SpreadSkyLight(job.cost, kLightSize, job.open, job.sky);
	for (int y = 0; y < kPadded; ++y) // le volume rembourré est au centre de la grille de lumière
		for (int z = 0; z < kPadded; ++z)
			std::copy_n(job.blocks.data() + LightIndex(-1, y - 1, z - 1), kPadded,
						job.padded.data() + (y * kPadded + z) * kPadded);
	BuildChunkMesh(job.padded, job.oriented ? std::span<const uint8_t>(job.orient) : std::span<const uint8_t>{}, ctx, out, job.sky);
}

} // namespace voxel
