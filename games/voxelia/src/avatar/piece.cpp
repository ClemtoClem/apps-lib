#include "voxelia/avatar/piece.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <numeric>
#include <queue>
#include <unordered_map>

#include <archive/archive.hpp>
#include <core/hash.hpp>
#include <jobs/jobs.hpp>

#include "build.hpp"
#include "data_io.hpp"

namespace voxelia::avatar {

using build::kLower;
using build::kPi;
using build::PartRing;
using build::Ring;
using dataio::Node;
using dataio::NodePtr;
using voxel::AvatarPart;

using namespace data;

namespace {

constexpr size_t kBones = 7;
constexpr float kGrid = 8192.f; ///< pas du fichier : 0,12 mm

FVector3 Of(const std::array<float, 3> &v) { return {v[0], v[1], v[2]}; }
float SmoothStep(float t) {
	t = std::clamp(t, 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}
AvatarPart PartOf(uint8_t bone) { return bone == kLower ? AvatarPart::Body : AvatarPart(bone); }
bool IsLeg(uint8_t b) { return b == uint8_t(AvatarPart::LegRight) || b == uint8_t(AvatarPart::LegLeft); }

bool IsArm(uint8_t b) { return b == uint8_t(AvatarPart::ArmRight) || b == uint8_t(AvatarPart::ArmLeft); }

struct Range {
	float low, high;
};
Range Heights(const RigGeom &rg, uint8_t bone) {
	switch (PartOf(bone)) {
	case AvatarPart::Head: return {0.f, rg.headH};
	case AvatarPart::ArmRight:
	case AvatarPart::ArmLeft: return {rg.armBottom, rg.armTop};
	case AvatarPart::LegRight:
	case AvatarPart::LegLeft: return {rg.legBottom, 0.f};
	default: return {0.f, rg.bodyTop};
	}
}

/// Distance d'un point (repère de l'os) à la surface d'un membre, négative dedans.
float LimbDistance(const RigGeom &rg, uint8_t bone, const FVector3 &p) {
	const Range h = Heights(rg, bone);
	const float y = std::clamp(p.y, h.low, h.high), over = std::fabs(p.y - y);
	const Ring r = PartRing(rg, PartOf(bone), y);
	const float dx = p.x - r.cx, dz = p.z - r.cz, k = std::hypot(dx / std::max(r.hx, 1e-3f), dz / std::max(r.hz, 1e-3f));
	const float side = k < 1e-4f ? -std::min(r.hx, r.hz) : std::hypot(dx, dz) * (1.f - 1.f / k);
	return over <= 0.f ? side : std::hypot(std::max(side, 0.f), over);
}

FVector3 PivotOf(const RigGeom &rg, uint8_t bone) { return rg.Pivot(PartOf(bone)); }

/// Corps qui a servi à modeler la pièce, avec le style de celui qui la porte.
RigGeom RigOf(const MeshPiece &p, const Appearance &look) {
	Appearance a;
	a.rig = look.rig;
	a.rig.proportions = p.shaped;
	a.rig.proportions.globalScale = 1.f;
	a.rig.gender = p.shapedGender;
	a.face.headShape = p.shapedHead;
	a.wearSkin = look.wearSkin;
	return MakeRigGeom(a);
}
bool SameBody(const RigGeom &a, const RigGeom &b) {
	return a.sw == b.sw && a.waist == b.waist && a.td == b.td && a.bodyTop == b.bodyTop && a.al == b.al && a.at == b.at && a.ll == b.ll && a.hs == b.hs && a.head == b.head && a.gender == b.gender && a.bust == b.bust && a.legHalf == b.legHalf;
}

/// Groupes de sommets reliés par des faces.
std::vector<uint32_t> Islands(const polymesh::Mesh &m) {
	std::vector<uint32_t> root(m.points.size());
	std::iota(root.begin(), root.end(), 0u);
	const auto find = [&](uint32_t i) {
		while (root[i] != i)
			i = root[i] = root[root[i]];
		return i;
	};
	for (const polymesh::Face &f : m.faces)
		for (size_t i = 1; i < f.points.size(); ++i)
			root[find(f.points[i])] = find(f.points[0]);
	for (uint32_t i = 0; i < root.size(); ++i)
		root[i] = find(i);
	return root;
}

struct Weight {
	uint8_t bone = 0, other = 0;
	float mix = 0.f;
};
/// Os permis à une pièce : un bit par os.
uint8_t BonesOf(const MeshPiece &p, const RigGeom &rg) {
	uint8_t mask = 0;
	for (uint8_t a = 0; a < uint8_t(BodyAnchor::Count); ++a)
		if (p.limbs >> a & 1)
			mask |= uint8_t(1u << PlaceOf(rg, BodyAnchor(a)).bone);
	return mask ? mask : uint8_t(0x7F);
}
/// Os d'un point parmi `allowed` ; `main` : os de son groupe (−1 : aucun ne domine).
Weight WeightOf(const RigGeom &rg, const FVector3 &p, int main, uint8_t allowed) {
	std::array<float, kBones> d{};
	d.fill(1e9f);
	const uint8_t torso = uint8_t(AvatarPart::Body);
	int best = main >= 0 ? main : int(std::countr_zero(allowed));
	for (uint8_t b = 0; b < kBones; ++b) {
		if ((rg.HumanLegs() ? b == kLower : IsLeg(b)) || !(allowed >> b & 1))
			continue;
		if (main >= 0 && main != torso && main != kLower && b != main && b != torso)
			continue; // une manche ne suit que son bras et le buste
		d[b] = LimbDistance(rg, b, p - PivotOf(rg, b));
		if (b == kLower && p.y > PivotOf(rg, b).y)
			d[b] += 0.05f;
		if (b == main)
			d[b] -= 0.03f;
		if (d[b] < d[size_t(best)])
			best = b;
	}
	if (main >= 0 && IsArm(uint8_t(main))) { // bras le long du corps : le tissu frôle le buste sans en dépendre, sauf à l'épaule
		const uint8_t arm = uint8_t(main);
		const float near = d[torso] > 1e8f ? 0.f : SmoothStep(1.f - ((p - PivotOf(rg, arm)).Length() - 0.12f) / 0.14f);
		const float share = near * (1.f - SmoothStep(0.5f + (d[torso] - d[arm]) / 0.18f)); // part du buste
		return share <= 0.f ? Weight{arm, arm, 0.f} : share <= 0.5f ? Weight{arm, torso, share} : Weight{torso, arm, 1.f - share};
	}
	Weight w{uint8_t(best), uint8_t(best), 0.f};
	if (IsLeg(w.bone) && (main < 0 || main == torso)) { // jupe : le tissu entre les jambes suit les deux
		const uint8_t twin = w.bone == uint8_t(AvatarPart::LegRight) ? uint8_t(AvatarPart::LegLeft) : uint8_t(AvatarPart::LegRight);
		if (const float share = 0.5f - std::fabs(p.x) / std::max(rg.pivotLegX * 1.6f, 1e-3f); share > 0.f && d[w.bone] > 0.02f && main == torso) {
			w.other = twin, w.mix = share;
			if (p.y < PivotOf(rg, w.bone).y - 0.12f)
				return w;
		}
	}
	// Autour d'une articulation, la part de chaque os glisse de l'un à l'autre.
	const auto blend = [&](uint8_t limb) {
		const float reach = 1.f - std::clamp(((p - PivotOf(rg, limb)).Length() - 0.12f) / 0.14f, 0.f, 1.f);
		if (reach <= 0.f || d[limb] > 1e8f || d[torso] > 1e8f)
			return;
		const float width = 0.09f * reach, share = SmoothStep(0.5f + (d[torso] - d[limb]) / (2.f * std::max(width, 1e-4f))); // part du membre
		if (share <= 0.f || share >= 1.f)
			return;
		w = share >= 0.5f ? Weight{limb, torso, 1.f - share} : Weight{torso, limb, share};
	};
	if (w.bone == torso) {
		uint8_t limb = torso;
		for (uint8_t b = 0; b < kBones; ++b)
			if (b != torso && b != kLower && d[b] < 1e8f && (limb == torso || d[b] < d[limb]))
				limb = b;
		if (limb != torso)
			blend(limb);
	} else if (w.bone != kLower) {
		blend(w.bone);
	}
	return w;
}

/// Sommets de la pièce dans le repère du corps, adaptés à ses proportions, et leur os.
struct Posed {
	std::vector<FVector3> rest;
	std::vector<Weight> weights;
};
/// Choisit les os de chaque sommet d'après sa place ; un morceau (manche, jambe) garde le sien.
void Attach(Posed &out, const MeshPiece &piece, uint8_t root, const RigGeom &rg) {
	if (piece.fit != PieceFit::Fitted || (piece.kind != PieceKind::Clothing && piece.kind != PieceKind::Accessory))
		return;
	const bool torso = root == uint8_t(AvatarPart::Body);
	constexpr uint8_t kArms = 1u << uint8_t(AvatarPart::ArmRight) | 1u << uint8_t(AvatarPart::ArmLeft);
	const uint8_t allowed = BonesOf(piece, rg);
	const std::vector<uint32_t> island = Islands(piece.Mesh());
	std::unordered_map<uint32_t, std::array<uint32_t, kBones>> votes;
	for (size_t i = 0; i < out.rest.size(); ++i)
		++votes[island[i]][WeightOf(rg, out.rest[i], torso ? -1 : int(root), allowed).bone];
	// Bras et buste se touchent : le tissu entre les deux tient au membre dont il est le plus proche en suivant la maille.
	constexpr float kBetween = 0.06f;
	const uint8_t body = uint8_t(AvatarPart::Body), none = 255;
	std::vector<uint8_t> side(out.rest.size(), none);
	std::vector<float> far(out.rest.size(), 1e9f);
	using Step = std::pair<float, uint32_t>;
	std::priority_queue<Step, std::vector<Step>, std::greater<>> queue;
	bool between = false;
	for (uint32_t i = 0; i < side.size() && (allowed & kArms); ++i) {
		const uint8_t arm = uint8_t(out.rest[i].x > 0.f ? AvatarPart::ArmRight : AvatarPart::ArmLeft);
		const float a = LimbDistance(rg, arm, out.rest[i] - PivotOf(rg, arm)), b = LimbDistance(rg, body, out.rest[i] - PivotOf(rg, body));
		const bool outer = std::fabs(out.rest[i].x) >= rg.pivotArmX; // au-delà de l'axe du bras : sûrement une manche
		if (a < kBetween && (!outer || a < -0.004f)) { // du côté du buste, ou pris dans le bras
			between = true;
			continue;
		}
		side[i] = outer && a < b ? arm : body, far[i] = 0.f;
		queue.push({0.f, i});
	}
	if (between) {
		std::vector<std::vector<uint32_t>> next(out.rest.size());
		for (const polymesh::Edge &e : piece.Mesh().Edges())
			next[e.first].push_back(e.second), next[e.second].push_back(e.first);
		while (!queue.empty()) {
			const auto [d, i] = queue.top();
			queue.pop();
			if (d > far[i])
				continue;
			for (const uint32_t j : next[i])
				if (const float to = d + (out.rest[j] - out.rest[i]).Length(); to < far[j])
					far[j] = to, side[j] = side[i], queue.push({to, j});
		}
	}
	for (size_t i = 0; i < out.rest.size(); ++i) {
		const auto &v = votes[island[i]];
		const auto most = std::ranges::max_element(v);
		const uint32_t all = std::accumulate(v.begin(), v.end(), 0u);
		int main = *most * 5 >= all * 3 ? int(most - v.begin()) : torso ? int(root) : -1;
		if (main == body && side[i] != none && IsArm(side[i]))
			main = side[i];
		out.weights[i] = WeightOf(rg, out.rest[i], main, main >= 0 && !IsArm(uint8_t(main)) ? uint8_t(allowed & ~kArms) : allowed);
	}
}
Posed PoseRest(const MeshPiece &piece, const Appearance &look, const RigGeom &to) {
	Posed out;
	const polymesh::Mesh &mesh = piece.Mesh();
	const RigGeom from = RigOf(piece, look);
	const bool same = SameBody(from, to);
	const AnchorPlace a = PlaceOf(from, piece.anchor);
	const FVector3 base = PivotOf(from, a.bone) + a.at, size = Of(piece.scale), turn = Of(piece.rotation) * (kPi / 180.f), offset = Of(piece.offset);
	out.rest.reserve(mesh.points.size());
	for (const FVector3 &p : mesh.points)
		out.rest.push_back(math::RotateEulerXYZ(FVector3{p.x * size.x, p.y * size.y, p.z * size.z}, turn) + offset + base);
	out.weights.assign(mesh.points.size(), {a.bone, a.bone, 0.f});
	if (piece.fit == PieceFit::Rigid) {
		if (same)
			return out;
		// L'objet garde sa forme et suit le point du corps où il est posé ; seule la tête l'agrandit.
		const FVector3 origin = base + offset, at = WarpPoint(from, to, a.bone, origin - PivotOf(from, a.bone)) + PivotOf(to, a.bone);
		const FVector3 grow = a.bone == uint8_t(AvatarPart::Head) ? FVector3{to.headW / from.headW, to.headH / from.headH, to.headD / from.headD} : FVector3(1.f);
		for (FVector3 &p : out.rest) {
			const FVector3 d = p - origin;
			p = at + FVector3{d.x * grow.x, d.y * grow.y, d.z * grow.z};
		}
		return out;
	}
	Attach(out, piece, a.bone, from);
	if (!same)
		for (size_t i = 0; i < out.rest.size(); ++i) {
			const Weight &w = out.weights[i];
			const FVector3 p = out.rest[i];
			FVector3 q = WarpPoint(from, to, w.bone, p - PivotOf(from, w.bone)) + PivotOf(to, w.bone);
			if (w.mix > 0.f)
				q = q + (WarpPoint(from, to, w.other, p - PivotOf(from, w.other)) + PivotOf(to, w.other) - q) * w.mix;
			out.rest[i] = q;
		}
	return out;
}

/// Vêtement déjà en place, os par os.
using Garment = std::array<physics::Surface, kBones>;
Garment ByBone(const PlacedPiece &p) {
	std::array<std::vector<uint32_t>, kBones> parts;
	for (size_t t = 0; t + 2 < p.triangles.size(); t += 3)
		parts[p.points[p.triangles[t]].bone % kBones].insert(parts[p.points[p.triangles[t]].bone % kBones].end(), {p.triangles[t], p.triangles[t + 1], p.triangles[t + 2]});
	Garment g;
	for (size_t b = 0; b < kBones; ++b)
		if (!parts[b].empty())
			g[b] = physics::Surface(p.rest, std::move(parts[b]));
	return g;
}

/// Sort un vêtement de la peau et des vêtements du dessous ; ses deux faces avancent ensemble.
/// Rend le plus grand déplacement.
float KeepOut(const MeshPiece &piece, Posed &posed, const BodyShape &body, const std::vector<Garment> &under) {
	constexpr float kReach = 0.2f, kNear = 0.07f;
	const size_t n = posed.rest.size();
	std::vector<FVector3> push(n);
	std::atomic<bool> any = false;
	const uint8_t root = PlaceOf(body.Rig(), piece.anchor).bone;
	jobs::ParallelFor(size_t(0), n, size_t(64), [&](size_t i) {
		const FVector3 p = posed.rest[i];
		const Weight &w = posed.weights[i];
		const auto clear = [&](uint8_t bone) {
			const physics::Surface &skin = body.Limb(bone);
			const auto near = skin.Closest(p, kReach);
			if (!near)
				return;
			const bool inside = skin.Contains(p);
			const FVector3 gap = p - near->point;
			const FVector3 up = !inside && gap.LengthSq() > 1e-10f ? gap.Normalized() : near->normal;
			const float height = inside ? -near->distance : near->distance;
			float need = piece.margin;
			const auto over = [&](const physics::Surface &s) {
				if (s.Empty())
					return;
				if (const auto hit = s.Raycast({near->point + up * kReach, up * -1.f}, kReach))
					need = std::max(need, kReach - hit->distance + 0.006f);
			};
			over(body.Worn(bone));
			for (const Garment &g : under)
				over(g[bone]);
			if (const float d = need - height; d > 0.f && d * d > push[i].LengthSq())
				push[i] = up * d, any = true;
		};
		if (piece.kind == PieceKind::Hair) { // la chevelure couvre le crâne, mais ne traverse ni cou ni épaules
			for (uint8_t b = 0; b < kBones; ++b)
				if (b != root && !body.Limb(b).Empty() && body.Limb(b).Bounds().Contains(p))
					clear(b);
			return;
		}
		// Le bassin est à cheval sur le buste et la cuisse, dont les bouts plats se touchent : on s'y écarte à l'horizontale.
		const uint8_t torso = uint8_t(AvatarPart::Body), leg = uint8_t(p.x > 0.f ? AvatarPart::LegRight : AvatarPart::LegLeft);
		const float hip = body.Pivot(leg).y;
		if (!body.Rig().HumanLegs() || (w.bone != torso && w.bone != leg) || std::fabs(p.y - hip) > 0.1f) {
			clear(w.bone);
			return;
		}
		for (const uint8_t bone : {torso, leg}) {
			const FVector3 axis{body.Pivot(bone).x, bone == torso ? std::max(p.y, hip + 0.01f) : std::min(p.y, hip - 0.01f), 0.f};
			FVector3 out{p.x - axis.x, 0.f, p.z};
			const float radius = out.Length();
			if (radius < 1e-3f)
				continue;
			out = out * (1.f / radius);
			if (bone == leg && out.x * p.x < 0.f && std::fabs(out.x) > 0.3f)
				continue; // entre les cuisses
			const auto edge = [&](const physics::Surface &s) {
				const auto hit = s.Empty() ? std::nullopt : s.Raycast({axis + out * 0.5f, out * -1.f}, 0.5f);
				return hit ? 0.5f - hit->distance : 0.f;
			};
			const float skin = edge(body.Limb(bone));
			if (skin <= 0.f)
				continue;
			float need = std::max(skin + piece.margin, edge(body.Worn(bone)) + 0.006f);
			for (const Garment &g : under)
				need = std::max(need, edge(g[bone]) + 0.006f);
			if (const float d = need - radius; d > 0.f && d * d > push[i].LengthSq())
				push[i] = out * d, any = true;
		}
	});
	if (!any)
		return 0.f;
	float most = 0.f;
	for (const FVector3 &d : push)
		most = std::max(most, d.Length());
	const auto cell = [](const FVector3 &p, int dx, int dy, int dz) {
		const auto c = [](float f, int d) { return uint64_t(int64_t(std::floor(f / kNear)) + d + 512) & 0x3FF; };
		return c(p.x, dx) | c(p.y, dy) << 10 | c(p.z, dz) << 20;
	};
	std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
	for (uint32_t i = 0; i < n; ++i)
		if (push[i].LengthSq() > 0.f)
			grid[cell(posed.rest[i], 0, 0, 0)].push_back(i);
	std::vector<FVector3> moved = posed.rest;
	for (size_t i = 0; i < n; ++i) {
		FVector3 best = push[i];
		for (int dx = -1; dx <= 1; ++dx)
			for (int dy = -1; dy <= 1; ++dy)
				for (int dz = -1; dz <= 1; ++dz)
					if (const auto it = grid.find(cell(posed.rest[i], dx, dy, dz)); it != grid.end())
						for (const uint32_t j : it->second) {
							const float d = (posed.rest[j] - posed.rest[i]).Length(), k = std::clamp(2.f - 2.f * d / kNear, 0.f, 1.f);
							if (k > 0.f && push[j].LengthSq() * k * k > best.LengthSq())
								best = push[j] * k;
						}
		moved[i] = posed.rest[i] + best;
	}
	posed.rest = std::move(moved);
	return most;
}

void FlipFaces(polymesh::Mesh &m) {
	for (polymesh::Face &f : m.faces) {
		std::ranges::reverse(f.points);
		std::ranges::reverse(f.uv);
	}
}

} // namespace

// ── Types ────────────────────────────────────────────────────────────────────

const char *PieceKindId(PieceKind k) noexcept {
	static constexpr std::array<const char *, size_t(PieceKind::Count)> kIds{"body", "clothing", "hair", "accessory"};
	return kIds[std::min(size_t(k), kIds.size() - 1)];
}
const char *PieceFitId(PieceFit f) noexcept { return f == PieceFit::Fitted ? "fitted" : "rigid"; }

void PieceImage::SetPixels(int w, int h, std::vector<uint8_t> rgba) {
	width = w, height = h;
	hash = core::HashBytes(rgba.data(), rgba.size(), uint64_t(w) << 32 | uint64_t(uint32_t(h)));
	solid = true;
	for (size_t i = 3; i < rgba.size(); i += 4)
		solid &= rgba[i] >= 128;
	pixels = std::make_shared<const std::vector<uint8_t>>(std::move(rgba));
}

const polymesh::Mesh &MeshPiece::Mesh() const noexcept {
	static const polymesh::Mesh kNone;
	return mesh ? *mesh : kNone;
}
void MeshPiece::SetMesh(polymesh::Mesh m) {
	const auto snap = [](float f, float most) { return std::isfinite(f) ? std::round(std::clamp(f, -most, most) * kGrid) / kGrid : 0.f; };
	uint64_t h = m.points.size() * 0x9E3779B97F4A7C15ull ^ m.faces.size();
	const auto add = [&h](uint64_t v) {
		h = (h ^ v) * 0xD6E8FEB86659FD93ull;
		h ^= h >> 32;
	};
	const auto bits = [](float f) { return uint64_t(uint32_t(int32_t(std::lround(f * kGrid)))); };
	for (FVector3 &p : m.points) {
		p = {snap(p.x, 3.9f), snap(p.y, 3.9f), snap(p.z, 3.9f)};
		add(bits(p.x) | bits(p.y) << 32), add(bits(p.z));
	}
	for (polymesh::Face &f : m.faces) {
		f.uv.resize(f.points.size());
		add(f.points.size() | uint64_t(f.material) << 16 | uint64_t(f.smooth) << 40);
		for (size_t i = 0; i < f.points.size(); ++i) {
			f.uv[i] = {snap(f.uv[i].x, 3.9f), snap(f.uv[i].y, 3.9f)};
			add(f.points[i]), add(bits(f.uv[i].x) | bits(f.uv[i].y) << 32);
		}
	}
	meshHash = h;
	mesh = std::make_shared<const polymesh::Mesh>(std::move(m));
}

// ── Corps ────────────────────────────────────────────────────────────────────

FVector3 WarpPoint(const RigGeom &from, const RigGeom &to, uint8_t bone, const FVector3 &p) {
	const Range a = Heights(from, bone), b = Heights(to, bone);
	const AvatarPart part = PartOf(bone);
	const float grow = (b.high - b.low) / std::max(a.high - a.low, 1e-4f);
	FVector3 q = p;
	if (part == AvatarPart::Body && p.y < 0.f) // pan de manteau, jupe : la longueur des jambes
		q.y = p.y * (to.legBottom / from.legBottom);
	else if (p.y > a.high)
		q.y = b.high + (p.y - a.high) * (part == AvatarPart::Head ? grow : 1.f);
	else if (p.y < a.low)
		q.y = b.low + (p.y - a.low);
	else
		q.y = b.low + (p.y - a.low) * grow;
	const Ring r = PartRing(from, part, std::clamp(p.y, a.low, a.high)), s = PartRing(to, part, std::clamp(q.y, b.low, b.high));
	// À l'intérieur du membre on suit sa largeur ; au-delà, l'écart à la peau est gardé.
	const auto side = [](float d, float h0, float h1) { return std::fabs(d) <= h0 ? d * h1 / std::max(h0, 1e-4f) : d + (d > 0.f ? h1 - h0 : h0 - h1); };
	q.x = s.cx + side(p.x - r.cx, r.hx, s.hx);
	q.z = s.cz + side(p.z - r.cz, r.hz, s.hz);
	return q;
}

BodyShape::BodyShape(const Appearance &look) : m_rig(MakeRigGeom(look)) {
	for (uint8_t b = 0; b < kBones; ++b)
		m_pivots[b] = PivotOf(m_rig, b);
	struct Part {
		std::vector<FVector3> points;
		std::vector<uint32_t> triangles;
		std::unordered_map<uint64_t, uint32_t> known;
		void Add(const std::array<FVector3, 4> &p) {
			std::array<uint32_t, 4> at{};
			for (size_t i = 0; i < 4; ++i) {
				const auto k = [](float f) { return uint64_t(int64_t(std::lround(f * 20000.f)) & 0x1FFFFF); };
				const auto [it, fresh] = known.try_emplace(k(p[i].x) | k(p[i].y) << 21 | k(p[i].z) << 42, uint32_t(points.size()));
				if (fresh)
					points.push_back(p[i]);
				at[i] = it->second;
			}
			for (const auto &t : {std::array{at[0], at[1], at[2]}, std::array{at[0], at[2], at[3]}})
				if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2])
					triangles.insert(triangles.end(), t.begin(), t.end());
		}
		physics::Surface Take() { return triangles.empty() ? physics::Surface{} : physics::Surface(std::move(points), std::move(triangles)); }
	};
	std::array<Part, kBones> limbs, worn;
	Part fixtures;
	GeometryOptions o;
	o.noPieces = true;
	o.lod = 1;
	o.bodyOnly = true;
	const auto rest = [&](const Geometry &g, auto &&take) {
		std::vector<BoneMatrix> bones;
		RigGeom unit = m_rig;
		unit.gs = 1.f, unit.groundLift = 0.f;
		PoseBones(unit, g.bones, {}, bones);
		for (const Quad &q : g.quads) {
			std::array<FVector3, 4> p;
			for (size_t i = 0; i < 4; ++i)
				p[i] = bones[q.bone].Point(q.p[i]);
			take(q, p);
		}
	};
	rest(BuildGeometry(look, o), [&](const Quad &q, const std::array<FVector3, 4> &p) { limbs[q.bone < kBones ? q.bone : size_t(kLower)].Add(p); });
	// Une partie du corps remodelée prend la place de l'originale.
	for (const MeshPiece &piece : look.pieces) {
		if (piece.kind != PieceKind::Body || !piece.visible)
			continue;
		const Posed posed = PoseRest(piece, look, m_rig);
		const std::vector<uint32_t> triangles = piece.Mesh().Triangles();
		for (int copy = 0; copy < (piece.mirror ? 2 : 1); ++copy) {
			Part &limb = limbs[PlaceOf(m_rig, copy ? MirroredAnchor(piece.anchor) : piece.anchor).bone];
			if (piece.replace)
				limb = {};
			for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
				std::array<FVector3, 4> p{posed.rest[triangles[t]], posed.rest[triangles[t + 1]], posed.rest[triangles[t + 2]], {}};
				if (copy) {
					for (FVector3 &v : p)
						v.x = -v.x;
					std::swap(p[1], p[2]);
				}
				p[3] = p[2];
				limb.Add(p);
			}
		}
	}
	o.bodyOnly = false;
	o.hideBody = true;
	o.cull = false;
	rest(BuildGeometry(look, o), [&](const Quad &q, const std::array<FVector3, 4> &p) {
		if (q.group == QuadGroup::Layer && q.chain < 0 && q.bone < kBones)
			worn[q.bone].Add(p);
		else if (q.group == QuadGroup::Appendix || q.group == QuadGroup::Accessory || q.group == QuadGroup::Custom)
			fixtures.Add(p);
	});
	std::vector<FVector3> points;
	std::vector<uint32_t> triangles;
	for (uint8_t b = 0; b < kBones; ++b) {
		const uint32_t first = uint32_t(points.size());
		points.insert(points.end(), limbs[b].points.begin(), limbs[b].points.end());
		for (const uint32_t t : limbs[b].triangles)
			triangles.push_back(first + t);
		m_owner.insert(m_owner.end(), limbs[b].triangles.size() / 3, b);
		m_limbs[b] = limbs[b].Take();
		m_worn[b] = worn[b].Take();
	}
	m_skin = physics::Surface(std::move(points), std::move(triangles));
	m_fixtures = fixtures.Take();
}

FVector3 BodyShape::Origin(BodyAnchor anchor) const {
	const AnchorPlace a = PlaceOf(m_rig, anchor);
	return Pivot(a.bone) + a.at;
}

BodyAnchor BodyShape::AnchorOf(uint32_t triangle) const noexcept {
	switch (triangle < m_owner.size() ? m_owner[triangle] : uint8_t(AvatarPart::Body)) {
	case uint8_t(AvatarPart::Head): return BodyAnchor::Head;
	case uint8_t(AvatarPart::ArmRight): return BodyAnchor::ArmRight;
	case uint8_t(AvatarPart::ArmLeft): return BodyAnchor::ArmLeft;
	case uint8_t(AvatarPart::LegRight): return BodyAnchor::LegRight;
	case uint8_t(AvatarPart::LegLeft): return BodyAnchor::LegLeft;
	default: return BodyAnchor::Torso;
	}
}

// ── Placement ────────────────────────────────────────────────────────────────

PieceFrame FrameOf(const MeshPiece &piece, const Appearance &look, const BodyShape &body) {
	const RigGeom &to = body.Rig(), from = RigOf(piece, look);
	const AnchorPlace a = PlaceOf(from, piece.anchor);
	const FVector3 pivot = PivotOf(from, a.bone), turn = Of(piece.rotation) * (kPi / 180.f);
	PieceFrame f;
	f.origin = pivot + a.at + Of(piece.offset);
	f.axes = {math::RotateEulerXYZ({piece.scale[0], 0, 0}, turn), math::RotateEulerXYZ({0, piece.scale[1], 0}, turn), math::RotateEulerXYZ({0, 0, piece.scale[2]}, turn)};
	if (SameBody(from, to))
		return f;
	f.origin = WarpPoint(from, to, a.bone, f.origin - pivot) + PivotOf(to, a.bone);
	if (a.bone == uint8_t(AvatarPart::Head))
		for (FVector3 &v : f.axes)
			v = {v.x * to.headW / from.headW, v.y * to.headH / from.headH, v.z * to.headD / from.headD};
	return f;
}

std::vector<PlacedPiece> PlacePieces(const Appearance &look, const BodyShape &body) {
	std::vector<PlacedPiece> out;
	std::vector<Garment> under;
	for (size_t index = 0; index < look.pieces.size(); ++index) {
		const MeshPiece &piece = look.pieces[index];
		if (!piece.visible || piece.Mesh().Empty())
			continue;
		Posed posed = PoseRest(piece, look, body.Rig());
		if (piece.fit == PieceFit::Fitted && piece.kind != PieceKind::Body)
			for (int round = 0; round < 6 && KeepOut(piece, posed, body, under) > 5e-4f; ++round) {
			}
		const bool cloth = piece.fit == PieceFit::Fitted && piece.kind == PieceKind::Clothing;
		const bool moves = piece.kind != PieceKind::Body && (piece.fit == PieceFit::Fitted || piece.softness > 0.f);
		const size_t first = out.size();
		for (int copy = 0; copy < (piece.mirror ? 2 : 1); ++copy) {
			PlacedPiece p;
			p.piece = index;
			p.mirrored = copy == 1;
			p.rest = posed.rest;
			p.triangles = piece.Mesh().Triangles(&p.owners);
			const auto twin = [&](uint8_t b) -> uint8_t {
				switch (AvatarPart(b)) {
				case AvatarPart::ArmRight: return uint8_t(AvatarPart::ArmLeft);
				case AvatarPart::ArmLeft: return uint8_t(AvatarPart::ArmRight);
				case AvatarPart::LegRight: return uint8_t(AvatarPart::LegLeft);
				case AvatarPart::LegLeft: return uint8_t(AvatarPart::LegRight);
				default: return b;
				}
			};
			if (copy) {
				for (FVector3 &v : p.rest)
					v.x = -v.x;
				for (size_t t = 0; t + 2 < p.triangles.size(); t += 3)
					std::swap(p.triangles[t + 1], p.triangles[t + 2]);
			}
			p.points.resize(p.rest.size());
			for (size_t i = 0; i < p.rest.size(); ++i) {
				SkinnedPoint &s = p.points[i];
				const Weight &w = posed.weights[i];
				s.bone = copy ? twin(w.bone) : w.bone, s.other = copy ? twin(w.other) : w.other, s.mix = w.mix;
				s.at = p.rest[i] - body.Pivot(s.bone), s.atOther = p.rest[i] - body.Pivot(s.other);
				s.collide = moves;
			}
			out.push_back(std::move(p));
		}
		if (cloth)
			for (size_t i = first; i < out.size(); ++i)
				under.push_back(ByBone(out[i]));
	}
	return out;
}

void DrapeLayers(Geometry &g, const RigGeom &rg) {
	if (!rg.HumanLegs())
		return;
	constexpr uint8_t kTorso = uint8_t(AvatarPart::Body);
	constexpr uint8_t kAllowed = 1u << kTorso | 1u << uint8_t(AvatarPart::LegRight) | 1u << uint8_t(AvatarPart::LegLeft);
	std::unordered_map<uint64_t, uint32_t> known; // sommets communs aux faces voisines
	const auto point = [&](const FVector3 &local) -> uint32_t {
		const FVector3 p = local + PivotOf(rg, kTorso);
		const auto key = [](float f) { return uint64_t(int64_t(std::lround(f * 4096.f)) + (1 << 20)) & 0x1FFFFF; };
		const auto [it, fresh] = known.try_emplace(key(p.x) | key(p.y) << 21 | key(p.z) << 42, uint32_t(g.points.size()));
		if (fresh) {
			const Weight w = WeightOf(rg, p, kTorso, kAllowed);
			g.points.push_back({w.bone, w.other, w.mix, p - PivotOf(rg, w.bone), p - PivotOf(rg, w.other), true});
		}
		return it->second;
	};
	for (Quad &q : g.quads) {
		if (q.group != QuadGroup::Layer || q.bone != kTorso || q.skin >= 0 || q.face || std::ranges::none_of(q.p, [](const FVector3 &p) { return p.y < 0.1f; }))
			continue;
		std::array<uint32_t, 4> at{};
		for (size_t k = 0; k < 4; ++k)
			at[k] = point(q.p[k]);
		if (std::ranges::all_of(at, [&](uint32_t i) { return g.points[i].bone == kTorso && g.points[i].mix <= 0.f; }))
			continue;
		q.skin = int32_t(g.corners.size());
		g.corners.insert(g.corners.end(), at.begin(), at.end());
	}
}

void EmitPiece(Geometry &g, const Appearance &look, const PlacedPiece &placed, int lod) {
	const MeshPiece &piece = look.pieces[placed.piece];
	polymesh::Mesh mesh{placed.rest, piece.Mesh().faces};
	if (placed.mirrored)
		FlipFaces(mesh);
	const std::vector<std::vector<FVector3>> normals = mesh.CornerNormals();
	// De loin, les sommets voisins se confondent ; ce qui devient plat disparaît.
	std::vector<uint32_t> same(mesh.points.size());
	std::iota(same.begin(), same.end(), 0u);
	if (lod > 0 && mesh.faces.size() > (lod == 1 ? 150u : 40u)) {
		const float cell = lod == 1 ? 0.034f : 0.1f; // deux pixels environ, à 10 m et à 30 m
		std::unordered_map<uint64_t, uint32_t> kept;
		for (uint32_t i = 0; i < mesh.points.size(); ++i) {
			const auto c = [&](float f) { return uint64_t(int64_t(std::floor(f / cell)) + 1024) & 0xFFF; };
			const FVector3 &p = mesh.points[i];
			same[i] = kept.try_emplace(c(p.x) | c(p.y) << 12 | c(p.z) << 24 | uint64_t(placed.points[i].bone) << 40, i).first->second;
		}
	}
	const uint8_t root = PlaceOf(MakeRigGeom(look), placed.mirrored ? MirroredAnchor(piece.anchor) : piece.anchor).bone;
	int chain = -1;
	float top = 0.f, height = 1.f;
	if (piece.softness > 0.01f && !placed.rest.empty()) {
		const math::FAABB box = mesh.Bounds();
		const FVector3 pivot = placed.rest[0] - placed.points[0].at, mid = box.Center() - pivot; // repère de l'os (premier sommet)
		top = piece.kind == PieceKind::Hair ? box.min.y + (box.max.y - box.min.y) * 0.6f : box.max.y;
		height = std::max(top - box.min.y, 0.02f);
		const FVector3 shift = placed.points[0].bone == root ? FVector3{} : pivot - PivotOf(MakeRigGeom(look), root);
		Chain c;
		c.bone = root;
		c.nodes = 6;
		for (size_t i = 0; i < 6; ++i)
			c.rest[i] = FVector3{mid.x, top - pivot.y - height * float(i) / 5.f, mid.z} + shift;
		c.stiffness = 0.95f - 0.7f * piece.softness;
		c.damping = 0.85f;
		c.phase = float(placed.piece) * 0.7f + (placed.mirrored ? 0.4f : 0.f);
		c.keepOut = mid.z > 0.05f ? int8_t(1) : mid.z < -0.05f && root != uint8_t(AvatarPart::Head) ? int8_t(-1) : int8_t(0);
		chain = int(g.chains.size());
		g.chains.push_back(c);
	}
	const bool skinned = piece.fit == PieceFit::Fitted || chain >= 0;
	const uint32_t base = uint32_t(g.points.size());
	if (skinned)
		g.points.insert(g.points.end(), placed.points.begin(), placed.points.end());

	std::vector<Paint> paints;
	std::vector<int16_t> images;
	for (const PieceMaterial &m : piece.materials) {
		Paint p = m.role.empty() ? build::Solid(m.color, m.surface, m.pattern, m.alt, m.roughness, m.emission) : build::MakePaint(look, m.role, "secondary");
		const auto it = std::ranges::find(look.images, m.image, &PieceImage::name);
		images.push_back(m.image.empty() || it == look.images.end() || !it->Valid() ? int16_t(-1) : int16_t(it - look.images.begin()));
		if (piece.kind == PieceKind::Hair && p.grain == Grain::Plain)
			p.grain = Grain::Hair;
		paints.push_back(p);
	}
	if (paints.empty())
		paints.emplace_back(), images.push_back(-1);

	g.quads.reserve(g.quads.size() + mesh.faces.size());
	for (uint32_t f = 0; f < mesh.faces.size(); ++f) {
		const polymesh::Face &face = mesh.faces[f];
		const size_t material = face.material < paints.size() ? face.material : 0;
		const auto add = [&](const std::array<size_t, 4> &corner) {
			std::array<uint32_t, 4> at{};
			for (size_t i = 0; i < 4; ++i)
				at[i] = same[face.points[corner[i]]];
			if (at[0] == at[1] || at[1] == at[2] || at[0] == at[2])
				return;
			Quad q;
			q.group = QuadGroup::Piece;
			q.paint = paints[material];
			q.image = images[material];
			q.smooth = true;
			q.flow = q.image >= 0;
			q.bone = placed.points[at[0]].bone;
			q.chain = int16_t(chain);
			q.gain = chain >= 0 ? piece.softness : 0.f;
			const FVector3 pivot = placed.rest[at[0]] - placed.points[at[0]].at;
			for (size_t i = 0; i < 4; ++i) {
				q.p[i] = placed.rest[at[i]] - pivot;
				q.n[i] = normals[f][corner[i]];
				q.uv[i * 2] = face.uv[corner[i]].x, q.uv[i * 2 + 1] = face.uv[corner[i]].y;
				q.t[i] = chain >= 0 ? std::clamp((top - placed.rest[at[i]].y) / height, 0.f, 1.f) : 0.f;
			}
			if (skinned) {
				q.skin = int32_t(g.corners.size());
				for (const uint32_t i : at)
					g.corners.push_back(base + i);
			}
			g.quads.push_back(q);
		};
		if (face.points.size() == 4 && same[face.points[2]] != same[face.points[3]] && same[face.points[0]] != same[face.points[3]]) {
			add({0, 1, 2, 3});
		} else {
			for (const auto &t : polymesh::TriangulateFace(mesh, f))
				add({t[0], t[1], t[2], t[2]});
		}
	}
}

uint8_t LimbsUsed(const PlacedPiece &placed, const RigGeom &rg) {
	uint8_t bones = 0, out = 0;
	for (const SkinnedPoint &p : placed.points)
		bones |= uint8_t(1u << p.bone | (p.mix > 0.f ? 1u << p.other : 0u));
	for (uint8_t a = 0; a < uint8_t(BodyAnchor::Count); ++a)
		if (BodyAnchor(a) != BodyAnchor::Back && bones >> PlaceOf(rg, BodyAnchor(a)).bone & 1)
			out |= uint8_t(1u << a);
	return out;
}

void FreezePiece(Appearance &look, size_t index, const BodyShape &body) {
	if (index >= look.pieces.size())
		return;
	MeshPiece &piece = look.pieces[index];
	polymesh::Mesh mesh = piece.Mesh();
	std::vector<FVector3> rest;
	uint8_t used = 0;
	if (piece.fit == PieceFit::Fitted)
		for (const PlacedPiece &p : PlacePieces(look, body))
			if (p.piece == index && !p.mirrored)
				rest = p.rest, used = LimbsUsed(p, body.Rig());
	if (rest.size() != mesh.points.size())
		rest = PoseRest(piece, look, body.Rig()).rest;
	ShapeFor(piece, look);
	if (piece.fit == PieceFit::Fitted && used)
		piece.limbs = used; // les mêmes membres qu'avant, même si le tissu en frôle d'autres
	const FVector3 size = Of(piece.scale), turn = Of(piece.rotation) * (kPi / 180.f), base = body.Origin(piece.anchor) + Of(piece.offset);
	const FVector3 x = math::RotateEulerXYZ({1, 0, 0}, turn), y = math::RotateEulerXYZ({0, 1, 0}, turn), z = math::RotateEulerXYZ({0, 0, 1}, turn);
	const auto safe = [](float s) { return std::fabs(s) < 1e-3f ? 1e-3f : s; };
	for (size_t i = 0; i < rest.size(); ++i) {
		const FVector3 d = rest[i] - base;
		mesh.points[i] = {d.Dot(x) / safe(size.x), d.Dot(y) / safe(size.y), d.Dot(z) / safe(size.z)};
	}
	piece.SetMesh(std::move(mesh));
}

// ── Recouvrements ────────────────────────────────────────────────────────────

float RootDepth(PieceKind kind) noexcept {
	switch (kind) {
	case PieceKind::Body: return 0.2f; // les membres se rejoignent dans l'articulation
	case PieceKind::Hair: return 0.04f;
	case PieceKind::Accessory: return 0.03f;
	default: return 0.012f;
	}
}

namespace {
/// Entre deux pièces : seules les chevelures se laissent traverser (épingle, corne, peigne).
float PairDepth(const MeshPiece &a, const MeshPiece &b) {
	if (a.fit == PieceFit::Fitted && b.fit == PieceFit::Fitted)
		return 0.015f;
	return a.kind == PieceKind::Hair || b.kind == PieceKind::Hair ? 0.04f : 0.008f;
}
} // namespace

std::vector<PieceOverlap> FindOverlaps(const Appearance &look, const BodyShape &body, const std::vector<PlacedPiece> &placed, size_t only) {
	/// Une paire à comparer : deux pièces, ou une pièce et une surface du corps.
	struct Pair {
		size_t a = 0, b = SIZE_MAX;
		const physics::Surface *fixed = nullptr;
		float tolerance = 0.f;
		size_t other = PieceOverlap::kBody;
		physics::SurfaceOverlap found;
	};
	std::vector<physics::Surface> shapes(placed.size());
	std::vector<Pair> pairs;
	for (size_t i = 0; i < placed.size(); ++i) {
		const PlacedPiece &p = placed[i];
		const MeshPiece &piece = look.pieces[p.piece];
		if (piece.kind == PieceKind::Body)
			continue; // une partie du corps remodelée fait déjà partie de `body`
		const bool wanted = only == SIZE_MAX || p.piece == only;
		if (wanted) {
			const uint8_t root = PlaceOf(body.Rig(), p.mirrored ? MirroredAnchor(piece.anchor) : piece.anchor).bone;
			for (uint8_t b = 0; b < kBones; ++b)
				if (!body.Limb(b).Empty() && !(piece.kind == PieceKind::Hair && b == root) && (piece.fit != PieceFit::Fitted || piece.kind == PieceKind::Hair)) // un vêtement ajusté est déjà sorti de la peau
					pairs.push_back({i, SIZE_MAX, &body.Limb(b), b == root ? RootDepth(piece.kind) : 0.006f, PieceOverlap::kBody, {}});
			if (!body.Fixtures().Empty())
				pairs.push_back({i, SIZE_MAX, &body.Fixtures(), 0.01f, PieceOverlap::kFixture, {}});
		}
		for (size_t j = i + 1; j < placed.size(); ++j)
			if (const PlacedPiece &q = placed[j]; q.piece != p.piece && (wanted || q.piece == only) && look.pieces[q.piece].kind != PieceKind::Body)
				pairs.push_back({i, j, nullptr, PairDepth(piece, look.pieces[q.piece]), q.piece, {}});
	}
	jobs::ParallelFor(size_t(0), placed.size(), size_t(1), [&](size_t i) { shapes[i] = placed[i].Surface(); });
	jobs::ParallelFor(size_t(0), pairs.size(), size_t(1), [&](size_t i) {
		Pair &p = pairs[i];
		p.found = physics::Overlap(shapes[p.a], p.fixed ? *p.fixed : shapes[p.b], p.tolerance);
	});

	std::vector<PieceOverlap> out;
	const auto report = [&](const PlacedPiece &p, size_t other, const std::vector<uint32_t> &triangles, const physics::SurfaceOverlap &o) {
		PieceOverlap r{p.piece, other, p.mirrored, {}, o.depth, o.at};
		for (const uint32_t t : triangles)
			r.faces.push_back(p.owners[t]);
		std::ranges::sort(r.faces);
		const auto rest = std::ranges::unique(r.faces);
		r.faces.erase(rest.begin(), rest.end());
		out.push_back(std::move(r));
	};
	for (const Pair &p : pairs) {
		if (!p.found.Any())
			continue;
		if (only == SIZE_MAX || placed[p.a].piece == only)
			report(placed[p.a], p.other, p.found.a, p.found);
		if (p.b != SIZE_MAX && (only == SIZE_MAX || placed[p.b].piece == only))
			report(placed[p.b], placed[p.a].piece, p.found.b, p.found);
	}
	return out;
}
std::vector<PieceOverlap> FindOverlaps(const Appearance &look, const BodyShape &body, const std::vector<PlacedPiece> &placed) { return FindOverlaps(look, body, placed, SIZE_MAX); }

void PlaceOn(MeshPiece &piece, const BodyShape &body, BodyAnchor anchor, const physics::SurfaceFrame &frame) {
	piece.anchor = anchor;
	const FVector3 at = body.ToAnchor(anchor, frame.point);
	piece.offset = {at.x, at.y, at.z};
	const float deg = 180.f / kPi; // Rz · Ry · Rx, comme `math::RotateEulerXYZ`
	piece.rotation = {std::atan2(frame.up.z, frame.forward.z) * deg, std::asin(std::clamp(-frame.right.z, -1.f, 1.f)) * deg, std::atan2(frame.right.y, frame.right.x) * deg};
}

bool SnapPiece(MeshPiece &piece, const BodyShape &body, const FVector3 &target, float reach) {
	const auto near = body.Skin().Closest(target, reach);
	const auto frame = physics::SnapTo(body.Skin(), target, reach);
	if (!near || !frame)
		return false;
	PlaceOn(piece, body, body.AnchorOf(near->triangle), *frame);
	return true;
}

bool FreePiece(Appearance &look, size_t index, const BodyShape &body, float reach) {
	if (index >= look.pieces.size())
		return false;
	const std::array<float, 3> before = look.pieces[index].offset;
	for (int round = 0; round < 6; ++round) {
		const std::vector<PlacedPiece> placed = PlacePieces(look, body);
		const std::vector<PieceOverlap> found = FindOverlaps(look, body, placed, index);
		if (found.empty())
			return true;
		const PieceOverlap &o = *std::ranges::max_element(found, {}, &PieceOverlap::depth);
		const auto self = std::ranges::find_if(placed, [&](const PlacedPiece &p) { return p.piece == index && p.mirrored == o.mirrored; });
		if (self == placed.end())
			return false;
		MeshPiece &piece = look.pieces[index];
		std::optional<FVector3> shift;
		const auto clear = [&](const physics::Surface &fixed, float tolerance) {
			if (fixed.Empty())
				return;
			if (const auto s = physics::Separation(self->Surface(), fixed, tolerance, reach); s && (!shift || s->LengthSq() > shift->LengthSq()))
				shift = s;
		};
		if (o.other == PieceOverlap::kFixture) {
			clear(body.Fixtures(), 0.009f);
		} else if (o.other == PieceOverlap::kBody) {
			const uint8_t root = PlaceOf(body.Rig(), o.mirrored ? MirroredAnchor(piece.anchor) : piece.anchor).bone;
			for (uint8_t b = 0; b < kBones; ++b)
				if (!(piece.kind == PieceKind::Hair && b == root))
					clear(body.Limb(b), b == root ? RootDepth(piece.kind) * 0.9f : 0.005f);
		} else {
			for (const PlacedPiece &q : placed)
				if (q.piece == o.other)
					clear(q.Surface(), 0.9f * PairDepth(piece, look.pieces[q.piece]));
		}
		if (!shift || shift->LengthSq() < 1e-10f)
			break;
		piece.offset[0] += o.mirrored ? -shift->x : shift->x;
		piece.offset[1] += shift->y, piece.offset[2] += shift->z;
	}
	if (FindOverlaps(look, body, PlacePieces(look, body), index).empty())
		return true;
	look.pieces[index].offset = before;
	return false;
}

// ── Modèles tirés du catalogue ───────────────────────────────────────────────

void ShapeFor(MeshPiece &piece, const Appearance &look) {
	piece.shaped = look.rig.proportions;
	piece.shapedGender = look.rig.gender;
	piece.shapedHead = look.wearSkin ? HeadShape::Cube : look.face.headShape;
}

std::string FreePieceId(const Appearance &look, std::string_view base) {
	std::string stem;
	for (const char c : base)
		if (stem.size() < 32)
			stem += (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ? c : c >= 'A' && c <= 'Z' ? char(c + 32) : '_';
	if (stem.empty())
		stem = "piece";
	for (int i = 1;; ++i) {
		std::string id = i == 1 ? stem : stem + "_" + std::to_string(i);
		if (std::ranges::none_of(look.pieces, [&](const MeshPiece &p) { return p.id == id; }))
			return id;
	}
}

namespace {
/// Quadrilatères (repère du corps au repos) en maillage soudé ; leurs peintures deviennent des matières.
MeshPiece PieceFromQuads(const Appearance &look, const Geometry &g, BodyAnchor anchor, auto &&keep) {
	RigGeom rig = MakeRigGeom(look);
	rig.gs = 1.f, rig.groundLift = 0.f;
	std::vector<BoneMatrix> bones;
	PoseBones(rig, g.bones, {}, bones);
	const AnchorPlace at = PlaceOf(rig, anchor);
	const FVector3 origin = PivotOf(rig, at.bone) + at.at;
	MeshPiece piece;
	piece.anchor = anchor;
	piece.materials.clear();
	std::vector<Paint> paints;
	polymesh::Mesh mesh;
	for (const Quad &q : g.quads) {
		if (!keep(q))
			continue;
		auto it = std::ranges::find(paints, q.paint);
		if (it == paints.end()) {
			if (paints.size() < PieceLimits{}.materials) {
				PieceMaterial m;
				m.role.clear();
				for (size_t r = 0; r < kPaletteRoles && m.role.empty(); ++r)
					if (const PaletteEntry &e = look.palette[r]; e.color.r == q.paint.color.r && e.color.g == q.paint.color.g && e.color.b == q.paint.color.b && e.material == q.paint.mat)
						m.role = PaletteRoleId(PaletteRole(r));
				m.color = q.paint.color, m.color.a = 255;
				m.surface = q.paint.mat, m.pattern = q.paint.pattern, m.roughness = q.paint.roughness, m.emission = q.paint.emission;
				piece.materials.push_back(m);
				paints.push_back(q.paint);
				it = paints.end() - 1;
			} else { // trop de nuances : la plus proche
				it = std::ranges::min_element(paints, {}, [&](const Paint &p) {
					const int r = p.color.r - q.paint.color.r, gr = p.color.g - q.paint.color.g, b = p.color.b - q.paint.color.b;
					return r * r + gr * gr + b * b;
				});
			}
		}
		polymesh::Face f;
		f.material = uint16_t(it - paints.begin());
		f.smooth = q.smooth;
		const size_t corners = q.p[2] == q.p[3] ? 3 : 4;
		for (size_t i = 0; i < corners; ++i) {
			f.points.push_back(polymesh::Index(mesh.points.size()));
			f.uv.push_back({0.f, 0.f});
			mesh.points.push_back(bones[q.bone].Point(q.p[i]) - origin);
		}
		mesh.faces.push_back(std::move(f));
		if (q.chain >= 0)
			piece.softness = 0.5f;
	}
	polymesh::Weld(mesh, {}, 2e-4f);
	polymesh::Clean(mesh);
	polymesh::UnwrapFaces(mesh, polymesh::Unwrap::Box);
	if (piece.materials.empty())
		piece.materials.emplace_back();
	piece.SetMesh(std::move(mesh));
	ShapeFor(piece, look);
	return piece;
}
} // namespace

std::optional<MeshPiece> PieceFromBody(const Appearance &look, BodyAnchor anchor) {
	if (anchor == BodyAnchor::Back)
		anchor = BodyAnchor::Torso;
	Appearance bare = look;
	bare.wearSkin = false;
	GeometryOptions o;
	o.bodyOnly = o.noPieces = true;
	const uint8_t bone = PlaceOf(MakeRigGeom(bare), anchor).bone;
	MeshPiece p = PieceFromQuads(bare, BuildGeometry(bare, o), anchor, [bone](const Quad &q) { return q.bone == bone; });
	if (p.Mesh().Empty())
		return std::nullopt;
	p.kind = PieceKind::Body;
	p.fit = PieceFit::Fitted;
	p.replace = true;
	p.name = p.source = std::string("body_") + BodyAnchorId(anchor);
	p.id = FreePieceId(look, p.name);
	return p;
}

std::optional<MeshPiece> PieceFromCatalog(const Appearance &look, std::string_view id) {
	GeometryOptions o;
	o.noPieces = true;
	const PartDef *part = FindPart(id);
	const SocketDef *socket = part ? nullptr : FindSocket(id);
	if (!part && !socket)
		return std::nullopt;
	(part ? o.onlyPart : o.onlySocket) = id;
	const Geometry g = BuildGeometry(look, o);
	std::array<int, kBones> votes{};
	for (const Quad &q : g.quads)
		++votes[q.bone < kBones ? q.bone : size_t(AvatarPart::Body)];
	const uint8_t most = uint8_t(std::ranges::max_element(votes) - votes.begin());
	const bool head = most == uint8_t(AvatarPart::Head);
	const bool single = votes[most] == int(g.quads.size());
	BodyAnchor anchor = head ? BodyAnchor::Head : BodyAnchor::Torso;
	if (single)
		for (uint8_t a = 0; a < uint8_t(BodyAnchor::Count); ++a)
			if (BodyAnchor(a) != BodyAnchor::Back && PlaceOf(MakeRigGeom(look), BodyAnchor(a)).bone == most)
				anchor = BodyAnchor(a);
	MeshPiece p = PieceFromQuads(look, g, anchor, [](const Quad &) { return true; });
	if (p.Mesh().Empty())
		return std::nullopt;
	p.kind = part ? PieceKind::Clothing : PieceKind::Accessory;
	p.fit = part && part->slot != Slot::Head && part->slot != Slot::Face && part->slot != Slot::Back ? PieceFit::Fitted : PieceFit::Rigid;
	p.name = p.source = std::string(id);
	p.id = FreePieceId(look, id);
	return p;
}

// ── Taille ───────────────────────────────────────────────────────────────────

math::FAABB AvatarBounds(const Appearance &look) {
	math::FAABB box{FVector3(1e9f), FVector3(-1e9f)};
	const auto add = [&](const FVector3 &p) {
		box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
		box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
	};
	GeometryOptions o;
	o.noPieces = true;
	o.cull = false;
	const RigGeom rig = MakeRigGeom(look);
	const Geometry g = BuildGeometry(look, o);
	std::vector<BoneMatrix> bones;
	PoseBones(rig, g.bones, {}, bones);
	for (const Quad &q : g.quads)
		for (const FVector3 &p : q.p)
			add(bones[q.bone].Point(p));
	const BoneMatrix &torso = bones[size_t(AvatarPart::Body)];
	const FVector3 pivot = rig.Pivot(AvatarPart::Body);
	for (const MeshPiece &piece : look.pieces)
		if (piece.visible)
			for (const FVector3 &p : PoseRest(piece, look, rig).rest) {
				add(torso.Point(p - pivot));
				if (piece.mirror)
					add(torso.Point(FVector3{-p.x, p.y, p.z} - pivot));
			}
	return box;
}

bool FitsWorld(const math::FAABB &b) noexcept {
	const FVector3 d = b.max - b.min;
	constexpr float kSlack = 1e-3f;
	return d.x <= kMaxAvatarSize.x + kSlack && d.y <= kMaxAvatarSize.y + kSlack && d.z <= kMaxAvatarSize.z + kSlack;
}

bool FitToWorld(Appearance &look) {
	for (int round = 0; round < 14; ++round) {
		const math::FAABB box = AvatarBounds(look);
		if (FitsWorld(box))
			return true;
		const FVector3 d = box.max - box.min;
		const float side = std::min(kMaxAvatarSize.x / d.x, kMaxAvatarSize.z / d.z), high = kMaxAvatarSize.y / d.y;
		bool changed = false;
		if (round < 8 && side < 1.f) // ailes, queue et pattes d'abord : le corps garde sa taille
			for (Appendix &a : look.appendices) {
				const float k = std::clamp(side * 0.99f, 0.7f, 0.98f);
				const auto shrink = [&](float &v) {
					if (v * k >= 0.3f)
						v *= k, changed = true;
				};
				shrink(a.size), shrink(a.length);
			}
		if (LowerBody &low = look.rig.lower; round < 8 && kMaxAvatarSize.z < d.z && LowerTraitsOf(look.rig.bodyPlan).length && low.length > 0.5f) // longue queue, long dos
			low.length = std::max(0.5f, low.length * std::clamp(side * 0.99f, 0.8f, 0.98f)), changed = true;
		if (!changed || high < 1.f) {
			float &scale = look.rig.proportions.globalScale;
			const float to = std::max(0.55f, scale * std::min(changed ? 1.f : side, high) * 0.998f);
			if (to >= scale && !changed)
				return false;
			scale = std::min(scale, to);
		}
	}
	return FitsWorld(AvatarBounds(look));
}

// ── Données ──────────────────────────────────────────────────────────────────

namespace {

constexpr uint8_t kMeshVersion = 1;
constexpr size_t kMaxMeshBytes = 1u << 20;

void PutVar(std::vector<uint8_t> &b, uint32_t v) {
	for (; v >= 128; v >>= 7)
		b.push_back(uint8_t(v | 128));
	b.push_back(uint8_t(v));
}
void PutSigned(std::vector<uint8_t> &b, int32_t v) { PutVar(b, uint32_t(v) << 1 ^ uint32_t(v >> 31)); }
struct ByteReader {
	std::span<const uint8_t> b;
	size_t at = 0;
	bool ok = true;
	uint8_t Byte() {
		if (at >= b.size())
			return ok = false, uint8_t(0);
		return b[at++];
	}
	uint32_t Var() {
		uint32_t v = 0;
		for (int s = 0; s < 35; s += 7) {
			const uint8_t c = Byte();
			v |= uint32_t(c & 127) << s;
			if (!(c & 128))
				return v;
		}
		ok = false;
		return 0;
	}
	int32_t Signed() {
		const uint32_t v = Var();
		return int32_t(v >> 1) ^ -int32_t(v & 1);
	}
};
struct ProportionField {
	const char *name;
	float Proportions::*field;
	float low, high;
};
constexpr std::array<ProportionField, 9> kProportions{{{"shoulderWidth", &Proportions::shoulderWidth, 0.7f, 1.6f},
													   {"waist", &Proportions::waist, 0.65f, 1.6f},
													   {"torsoDepth", &Proportions::torsoDepth, 0.65f, 1.6f},
													   {"torsoLength", &Proportions::torsoLength, 0.75f, 1.35f},
													   {"headScale", &Proportions::headScale, 0.75f, 1.55f},
													   {"legLength", &Proportions::legLength, 0.65f, 1.45f},
													   {"armLength", &Proportions::armLength, 0.65f, 1.45f},
													   {"armThickness", &Proportions::armThickness, 0.65f, 1.6f},
													   {"bust", &Proportions::bust, 0.f, 2.f}}};

} // namespace

std::string EncodeMesh(const polymesh::Mesh &mesh) {
	std::vector<uint8_t> b{kMeshVersion};
	const auto grid = [](float f) { return int32_t(std::lround(f * kGrid)); };
	PutVar(b, uint32_t(mesh.points.size()));
	PutVar(b, uint32_t(mesh.faces.size()));
	for (float FVector3::*axis : {&FVector3::x, &FVector3::y, &FVector3::z}) { // par axe et en écarts : bien plus compressible
		int32_t last = 0;
		for (const FVector3 &p : mesh.points)
			PutSigned(b, grid(p.*axis) - last), last = grid(p.*axis);
	}
	int32_t last = 0;
	for (const polymesh::Face &f : mesh.faces) {
		b.push_back(uint8_t(f.smooth));
		PutVar(b, f.material);
		PutVar(b, uint32_t(f.points.size()));
		for (const polymesh::Index i : f.points)
			PutSigned(b, int32_t(i) - last), last = int32_t(i);
	}
	for (float math::FVector2::*axis : {&math::FVector2::x, &math::FVector2::y}) {
		int32_t before = 0;
		for (const polymesh::Face &f : mesh.faces)
			for (const math::FVector2 &t : f.uv)
				PutSigned(b, grid(t.*axis) - before), before = grid(t.*axis);
	}
	return Pack(b);
}

std::optional<polymesh::Mesh> DecodeMesh(std::string_view text, const PieceLimits &limits) {
	const auto raw = Unpack(text, kMaxMeshBytes);
	if (!raw)
		return std::nullopt;
	ByteReader r{*raw};
	if (r.Byte() != kMeshVersion)
		return std::nullopt;
	const uint32_t points = r.Var(), faces = r.Var();
	if (!r.ok || points > limits.points || faces > limits.triangles)
		return std::nullopt;
	polymesh::Mesh m;
	m.points.resize(points);
	for (float FVector3::*axis : {&FVector3::x, &FVector3::y, &FVector3::z}) {
		int64_t last = 0;
		for (FVector3 &p : m.points)
			last = std::clamp<int64_t>(last + r.Signed(), -32768, 32768), p.*axis = float(last) / kGrid;
	}
	int64_t last = 0;
	size_t corners = 0;
	m.faces.reserve(faces);
	for (uint32_t i = 0; i < faces && r.ok; ++i) {
		polymesh::Face f;
		f.smooth = r.Byte() != 0;
		f.material = uint16_t(std::min<uint32_t>(r.Var(), 255));
		const uint32_t n = r.Var();
		if (n < 3 || n > points || (corners += n) > limits.triangles * 4)
			return std::nullopt;
		for (uint32_t k = 0; k < n; ++k) {
			last += r.Signed();
			if (last < 0 || last >= int64_t(points))
				return std::nullopt;
			f.points.push_back(polymesh::Index(last));
		}
		f.uv.resize(n);
		m.faces.push_back(std::move(f));
	}
	for (float math::FVector2::*axis : {&math::FVector2::x, &math::FVector2::y}) {
		int64_t before = 0;
		for (polymesh::Face &f : m.faces)
			for (math::FVector2 &t : f.uv)
				before = std::clamp<int64_t>(before + r.Signed(), -32768, 32768), t.*axis = float(before) / kGrid;
	}
	if (!r.ok)
		return std::nullopt;
	return m;
}

NodePtr PieceToNode(const MeshPiece &p, bool withMesh) {
	const auto str = [](std::string_view s) { return Node::MakeString(String(std::string(s))); };
	const auto num = [](float f) { return Node::MakeFloat(std::round(double(f) * 1e4) / 1e4); };
	NodePtr n = Node::MakeObject();
	n->Set("id", str(p.id));
	n->Set("name", str(p.name));
	n->Set("source", str(p.source));
	n->Set("kind", str(PieceKindId(p.kind)));
	n->Set("fit", str(PieceFitId(p.fit)));
	n->Set("anchor", str(BodyAnchorId(p.anchor)));
	n->Set("offset", Vec(p.offset));
	n->Set("rotation", Vec(p.rotation));
	n->Set("scale", Vec(p.scale));
	NodePtr limbs = Node::MakeArray();
	for (uint8_t a = 0; a < uint8_t(BodyAnchor::Count); ++a)
		if (p.limbs >> a & 1)
			limbs->Push(str(BodyAnchorId(BodyAnchor(a))));
	n->Set("limbs", limbs);
	n->Set("margin", num(p.margin));
	n->Set("softness", num(p.softness));
	n->Set("mirror", Node::MakeBool(p.mirror));
	n->Set("visible", Node::MakeBool(p.visible));
	n->Set("replace", Node::MakeBool(p.replace));
	NodePtr shaped = Node::MakeObject();
	shaped->Set("gender", str(GenderId(p.shapedGender)));
	shaped->Set("headShape", str(HeadShapeId(p.shapedHead)));
	for (const ProportionField &f : kProportions)
		shaped->Set(f.name, Node::MakeFloat(double(p.shaped.*f.field)));
	n->Set("shapedOn", shaped);
	NodePtr materials = Node::MakeArray();
	for (const PieceMaterial &m : p.materials) {
		NodePtr e = Node::MakeObject();
		e->Set("role", str(m.role));
		e->Set("color", str(ColorToHex(m.color)));
		if (m.alt.a)
			e->Set("alt", str(ColorToHex(m.alt)));
		e->Set("image", str(m.image));
		e->Set("surface", str(MaterialId(m.surface)));
		e->Set("pattern", str(PatternId(m.pattern)));
		e->Set("roughness", num(m.roughness));
		e->Set("emission", num(m.emission));
		materials->Push(e);
	}
	n->Set("materials", materials);
	if (withMesh)
		n->Set("mesh", str(EncodeMesh(p.Mesh())));
	return n;
}

std::optional<MeshPiece> PieceFromNode(const NodePtr &n, const PieceLimits &limits) {
	if (!n || !n->IsObject())
		return std::nullopt;
	MeshPiece p;
	p.id = Text(n, "id");
	p.name = Text(n, "name");
	p.source = Text(n, "source");
	p.kind = Pick(Text(n, "kind"), PieceKindId, p.kind);
	p.fit = Pick(Text(n, "fit"), PieceFitId, p.fit);
	p.anchor = ParseBodyAnchor(Text(n, "anchor")).value_or(p.anchor);
	p.offset = VecOf(n, "offset", p.offset);
	p.rotation = VecOf(n, "rotation", p.rotation);
	p.scale = VecOf(n, "scale", p.scale);
	if (const NodePtr limbs = n->Get("limbs"); limbs && limbs->IsArray())
		for (const NodePtr &l : limbs->AsArray())
			if (const auto a = ParseBodyAnchor(std::string(l->AsString())))
				p.limbs |= uint8_t(1u << uint8_t(*a));
	p.margin = Num(n, "margin", p.margin);
	p.softness = Num(n, "softness", p.softness);
	p.mirror = Flag(n, "mirror", p.mirror);
	p.visible = Flag(n, "visible", p.visible);
	p.replace = Flag(n, "replace", p.replace);
	if (const NodePtr s = n->Get("shapedOn"); s && s->IsObject()) {
		p.shapedGender = ParseGender(Text(s, "gender")).value_or(p.shapedGender);
		p.shapedHead = Pick(Text(s, "headShape"), HeadShapeId, p.shapedHead);
		for (const ProportionField &f : kProportions)
			p.shaped.*f.field = Num(s, f.name, 1.f);
	}
	if (const NodePtr arr = n->Get("materials"); arr && arr->IsArray()) {
		p.materials.clear();
		for (const NodePtr &e : arr->AsArray()) {
			if (!e || !e->IsObject() || p.materials.size() >= limits.materials)
				break;
			PieceMaterial m;
			m.role = Text(e, "role", m.role);
			m.color = ParseHexColor(Text(e, "color", "#FFFFFF")).value_or(m.color);
			m.alt = ParseHexColor(Text(e, "alt")).value_or(m.alt);
			m.image = Text(e, "image");
			m.surface = ParseMaterial(Text(e, "surface")).value_or(m.surface);
			m.pattern = ParsePattern(Text(e, "pattern")).value_or(m.pattern);
			m.roughness = Num(e, "roughness", m.roughness);
			m.emission = Num(e, "emission", m.emission);
			p.materials.push_back(std::move(m));
		}
	}
	if (const NodePtr mesh = n->Get("mesh"); mesh && mesh->IsString()) {
		auto m = DecodeMesh(std::string(mesh->AsString()), limits);
		if (!m)
			return std::nullopt;
		polymesh::Clean(*m);
		p.SetMesh(std::move(*m));
	}
	return p;
}

NodePtr ImageToNode(const PieceImage &i) {
	NodePtr n = Node::MakeObject();
	n->Set("name", Node::MakeString(String(i.name)));
	n->Set("width", Node::MakeInt(i.width));
	n->Set("height", Node::MakeInt(i.height));
	n->Set("data", Node::MakeString(String(i.Valid() ? Pack(*i.pixels) : std::string())));
	return n;
}

std::optional<PieceImage> ImageFromNode(const NodePtr &n) {
	if (!n || !n->IsObject())
		return std::nullopt;
	PieceImage i;
	i.name = Text(n, "name");
	const float w = Num(n, "width", 0.f), h = Num(n, "height", 0.f);
	if (w < 1.f || h < 1.f || w > float(PieceImage::kMaxSide) || h > float(PieceImage::kMaxSide))
		return std::nullopt;
	auto pixels = Unpack(Text(n, "data"), size_t(w) * size_t(h) * 4);
	if (!pixels || pixels->size() != size_t(w) * size_t(h) * 4)
		return std::nullopt;
	i.SetPixels(int(w), int(h), std::move(*pixels));
	return i;
}

void SanitizePieces(Appearance &a, const PieceLimits &limits) {
	std::vector<PieceImage> images;
	size_t texels = 0;
	for (PieceImage &i : a.images) {
		i.name = SafeName(i.name);
		if (images.size() >= limits.images || i.name.empty() || !i.Valid() || std::ranges::contains(images, i.name, &PieceImage::name))
			continue;
		if (texels + size_t(i.width) * size_t(i.height) > limits.imageTexels)
			continue;
		texels += size_t(i.width) * size_t(i.height);
		images.push_back(std::move(i));
	}
	a.images = std::move(images);
	std::vector<MeshPiece> pieces;
	size_t all = 0;
	for (MeshPiece &p : a.pieces) {
		if (pieces.size() >= limits.pieces)
			break;
		const polymesh::Mesh &m = p.Mesh();
		const size_t triangles = m.TriangleCount(), drawn = triangles * (p.mirror ? 2 : 1);
		if (m.Empty() || m.points.size() > limits.points || triangles > limits.triangles || all + drawn > limits.allTriangles)
			continue;
		all += drawn;
		p.id = SafeName(p.id);
		if (p.id.empty() || std::ranges::contains(pieces, p.id, &MeshPiece::id)) {
			Appearance used;
			used.pieces = pieces;
			p.id = FreePieceId(used, p.id);
		}
		Printable(p.name, 40);
		Printable(p.source, 64);
		if (uint8_t(p.kind) >= uint8_t(PieceKind::Count))
			p.kind = PieceKind::Accessory;
		if (uint8_t(p.fit) >= uint8_t(PieceFit::Count))
			p.fit = PieceFit::Rigid;
		if (uint8_t(p.anchor) >= uint8_t(BodyAnchor::Count))
			p.anchor = BodyAnchor::Torso;
		p.limbs &= (1u << uint8_t(BodyAnchor::Count)) - 1;
		if (p.replace && p.kind != PieceKind::Body)
			p.replace = false;
		for (size_t i = 0; i < 3; ++i) {
			Limit(p.offset[i], -1.5f, 1.5f, 0.f);
			Limit(p.rotation[i], -180.f, 180.f, 0.f);
			Limit(p.scale[i], 0.02f, 8.f, 1.f);
		}
		Limit(p.margin, 0.f, 0.15f, 0.012f);
		Limit(p.softness, 0.f, 1.f, 0.f);
		p.shaped.globalScale = 1.f;
		for (const ProportionField &f : kProportions)
			Limit(p.shaped.*f.field, f.low, f.high, 1.f);
		if (p.materials.size() > limits.materials)
			p.materials.resize(limits.materials);
		if (p.materials.empty())
			p.materials.emplace_back();
		for (PieceMaterial &mat : p.materials) {
			if (!mat.role.empty() && !ParsePaletteRole(mat.role))
				mat.role = "primary";
			mat.color.a = 255;
			mat.alt.a = mat.alt.a ? 255 : 0;
			mat.image = SafeName(mat.image);
			if (!mat.image.empty() && !std::ranges::contains(a.images, mat.image, &PieceImage::name))
				mat.image.clear();
			if (uint8_t(mat.surface) >= uint8_t(MaterialType::Count))
				mat.surface = MaterialType::Matte;
			if (uint8_t(mat.pattern) >= uint8_t(PatternType::Count))
				mat.pattern = PatternType::None;
			Limit(mat.roughness, 0.f, 1.f, 0.65f);
			Limit(mat.emission, 0.f, 8.f, 0.f);
		}
		pieces.push_back(std::move(p));
	}
	a.pieces = std::move(pieces);
}

uint64_t PiecesHash(const Appearance &a) noexcept {
	uint64_t h = a.pieces.size() * 31 + a.images.size();
	const auto add = [&h](uint64_t v) {
		h = (h ^ v) * 0xD6E8FEB86659FD93ull;
		h ^= h >> 32;
	};
	const auto num = [&](float f) { add(uint64_t(int64_t(std::lround(f * 20000.f)))); };
	for (const MeshPiece &p : a.pieces) {
		add(p.meshHash);
		add(uint64_t(p.kind) | uint64_t(p.fit) << 8 | uint64_t(p.anchor) << 16 | uint64_t(p.mirror) << 24 | uint64_t(p.visible) << 25 | uint64_t(p.replace) << 26 | uint64_t(p.shapedGender) << 32 |
			uint64_t(p.shapedHead) << 40);
		for (size_t i = 0; i < 3; ++i)
			num(p.offset[i]), num(p.rotation[i]), num(p.scale[i]);
		num(p.margin), num(p.softness), add(p.limbs);
		for (const ProportionField &f : kProportions)
			num(p.shaped.*f.field);
		for (const PieceMaterial &m : p.materials) {
			add(core::HashString(m.role)), add(core::HashString(m.image));
			add(uint64_t(m.color.r) | uint64_t(m.color.g) << 8 | uint64_t(m.color.b) << 16 | uint64_t(m.surface) << 24 | uint64_t(m.pattern) << 32);
			add(uint64_t(m.alt.r) | uint64_t(m.alt.g) << 8 | uint64_t(m.alt.b) << 16 | uint64_t(m.alt.a) << 24);
			num(m.roughness), num(m.emission);
		}
	}
	for (const PieceImage &i : a.images)
		add(core::HashString(i.name)), add(i.hash);
	return h;
}

} // namespace voxelia::avatar
