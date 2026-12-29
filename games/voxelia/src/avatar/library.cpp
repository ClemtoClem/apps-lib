// Modèles de la bibliothèque : chaque entrée assemble quelques volumes sur le corps de référence.
//
// Repères : ceux des os (voir geometry.hpp). Buste : y = 0 au bassin, 0,65 aux épaules. Tête : 0 au cou, 0,5 au
// sommet. Bras : 0,05 à l'épaule, −0,60 au poignet. Jambe : 0 à la hanche, −0,65 au sol. Avant = −Z.
#include "voxelia/avatar/library.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>

#include "build.hpp"

namespace voxelia::avatar {

using voxel::AvatarPart;

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr auto kHead = AvatarPart::Head;
constexpr auto kTorso = AvatarPart::Body;
constexpr auto kArm = AvatarPart::ArmRight;
constexpr auto kLeg = AvatarPart::LegRight;
using V = FVector3;

constexpr uint8_t Bit(BodyAnchor a) { return uint8_t(1u << uint8_t(a)); }
constexpr uint8_t kOnTorso = Bit(BodyAnchor::Torso), kOnArms = Bit(BodyAnchor::ArmRight) | Bit(BodyAnchor::ArmLeft), kOnLegs = Bit(BodyAnchor::LegRight) | Bit(BodyAnchor::LegLeft);

PieceMaterial Role(std::string_view role) {
	PieceMaterial m;
	m.role = role;
	return m;
}
PieceMaterial Flat(uint32_t rgb, MaterialType surface = MaterialType::Fabric, PatternType pattern = PatternType::None, float roughness = 0.7f, float emission = 0.f, uint32_t alt = 0) {
	PieceMaterial m;
	m.role.clear();
	m.color = {uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb), 255};
	if (alt)
		m.alt = {uint8_t(alt >> 16), uint8_t(alt >> 8), uint8_t(alt), 255};
	m.surface = surface, m.pattern = pattern, m.roughness = roughness, m.emission = emission;
	return m;
}
PieceMaterial Metal(uint32_t rgb) { return Flat(rgb, MaterialType::Metallic, PatternType::None, 0.3f); }
PieceMaterial Shiny(uint32_t rgb) { return Flat(rgb, MaterialType::Plastic, PatternType::None, 0.35f); }
PieceMaterial Glow(uint32_t rgb) { return Flat(rgb, MaterialType::Emissive, PatternType::None, 0.3f, 1.4f); }

struct Level {
	float y, x, z, power = 2.4f;
	V shift{};
};

/// Atelier d'un modèle : les volumes s'ajoutent dans le repère de l'os courant.
class Kit {
public:
	Kit() {
		Appearance a = DefaultAppearance();
		a.rig = {};
		a.rig.gender = Gender::Neutral;
		a.face.headShape = HeadShape::Cube;
		a.wearSkin = false;
		m_rig = MakeRigGeom(a);
		piece.shaped = {}, piece.shapedGender = Gender::Neutral, piece.shapedHead = HeadShape::Cube;
		piece.materials.clear();
	}
	MeshPiece piece;

	Kit &On(BodyAnchor anchor, PieceFit fit = PieceFit::Rigid, uint8_t limbs = 0) {
		piece.anchor = anchor, piece.fit = fit, piece.limbs = limbs;
		const AnchorPlace p = PlaceOf(m_rig, anchor);
		m_origin = m_rig.Pivot(AvatarPart(p.bone)) + p.at;
		return Bone(AvatarPart(p.bone));
	}
	Kit &Bone(AvatarPart part) {
		m_part = part;
		m_bone = m_rig.Pivot(part);
		return *this;
	}
	Kit &Pair() { return piece.mirror = true, *this; }
	Kit &Soft(float s) { return piece.softness = s, *this; }
	Kit &Margin(float m) { return piece.margin = m, *this; }
	Kit &Use(const PieceMaterial &m) {
		m_material = uint16_t(piece.materials.size());
		piece.materials.push_back(m);
		return *this;
	}
	Kit &Pick(int i) { return m_material = uint16_t(i), *this; }
	Kit &Hard() { return m_smooth = false, *this; } ///< facettes pour les volumes suivants
	Kit &Round() { return m_smooth = true, *this; }

	Kit &Add(polymesh::Mesh m, const V &at = {}, const V &degrees = {}, const V &size = V(1.f)) {
		for (V &p : m.points)
			p = math::RotateEulerXYZ(V{p.x * size.x, p.y * size.y, p.z * size.z}, degrees * (kPi / 180.f)) + at + m_bone - m_origin;
		for (polymesh::Face &f : m.faces)
			f.material = m_material, f.smooth = m_smooth;
		(void)polymesh::Append(m_mesh, m);
		return *this;
	}
	/// Tissu ajusté au membre courant : écart à la peau `low` en bas, `high` en haut.
	Kit &Wrap(float y0, float y1, float low, float high, float thick = 0.01f, int rows = 8, int sides = 20) {
		std::vector<Level> s;
		for (int i = 0; i <= rows; ++i) {
			const float t = float(i) / float(rows), y = y0 + (y1 - y0) * t, e = low + (high - low) * t;
			const build::Ring r = build::PartRing(m_rig, m_part, y);
			s.push_back({y, r.hx + e, r.hz + e, r.e, {r.cx, 0.f, r.cz}});
		}
		return Cloth(s, thick, sides);
	}
	[[nodiscard]] Level Section(float y, float ease) const {
		const build::Ring r = build::PartRing(m_rig, m_part, y);
		return {y, r.hx + ease, r.hz + ease, r.e, {r.cx, 0.f, r.cz}};
	}
	/// Nappe épaisse de section en section ; ouverte aux deux bouts.
	Kit &Cloth(const std::vector<Level> &levels, float thick = 0.01f, int sides = 20) {
		polymesh::Mesh m = polymesh::MakeLoft(Sections(levels), sides, false, false);
		polymesh::Solidify(m, thick);
		return Add(std::move(m));
	}
	/// Même chose, plissée : `folds` plis de profondeur `depth` en bas.
	Kit &Pleats(const std::vector<Level> &levels, int folds, float depth, float thick = 0.01f, int sides = 48) {
		polymesh::Mesh m = polymesh::MakeLoft(Sections(levels), sides, false, false);
		const float low = std::ranges::min(levels, {}, &Level::y).y, high = std::ranges::max(levels, {}, &Level::y).y;
		for (V &p : m.points) {
			const float k = 1.f + depth * std::clamp((high - p.y) / (high - low), 0.f, 1.f) * std::cos(std::atan2(p.z, p.x) * float(folds)) / std::max(std::hypot(p.x, p.z), 0.05f);
			p.x *= k, p.z *= k;
		}
		polymesh::Solidify(m, thick);
		return Add(std::move(m));
	}
	/// Volume plein.
	Kit &Solid(const std::vector<Level> &levels, int sides = 18, const V &at = {}, const V &degrees = {}) { return Add(polymesh::MakeLoft(Sections(levels), sides), at, degrees); }
	/// Garde de la nappe précédente ce qui passe `keep` : décolleté, ouverture, fente.
	Kit &Cut(const std::function<bool(const V &)> &keep) {
		std::vector<polymesh::Index> gone;
		for (uint32_t f = 0; f < m_mesh.faces.size(); ++f)
			if (m_mesh.faces[f].material == m_material && !keep(m_mesh.FaceCenter(f) - m_bone + m_origin))
				gone.push_back(f);
		polymesh::DeleteFaces(m_mesh, gone);
		(void)polymesh::FillHoles(m_mesh);
		return *this;
	}
	/// Enveloppe fermée en bas et ouverte en haut : chaussure, moufle.
	Kit &Pouch(std::vector<Level> levels, float thick = 0.01f, int sides = 20) {
		levels.insert(levels.begin(), {levels.front().y - 0.003f, 0.f, 0.f, levels.front().power, levels.front().shift});
		return Cloth(levels, thick, sides);
	}
	/// Tissu matelassé : `count` boudins qui ne rentrent jamais dans le membre.
	Kit &Puffs(float y0, float y1, int count, float ease, float bulge, float thick = 0.012f, int sides = 24) {
		std::vector<Level> s;
		for (int i = 0; i <= count * 4; ++i) {
			const float y = y0 + (y1 - y0) * float(i) / float(count * 4), e = ease + bulge * std::sin(kPi * float(i % 4) / 4.f);
			const build::Ring r = build::PartRing(m_rig, m_part, y);
			s.push_back({y, r.hx + e, r.hz + e, r.e, {r.cx, 0.f, r.cz}});
		}
		return Cloth(s, thick, sides);
	}
	/// Déplace les points déjà posés dans la matière courante.
	Kit &Bend(const std::function<void(V &)> &move) {
		std::vector<bool> mine(m_mesh.points.size());
		for (const polymesh::Face &f : m_mesh.faces)
			if (f.material == m_material)
				for (const polymesh::Index i : f.points)
					mine[i] = true;
		for (size_t i = 0; i < mine.size(); ++i)
			if (mine[i]) {
				V p = m_mesh.points[i] - m_bone + m_origin;
				move(p);
				m_mesh.points[i] = p + m_bone - m_origin;
			}
		return *this;
	}
	Kit &Ball(const V &at, const V &radius, int sides = 14, const V &degrees = {}) { return Add(polymesh::MakePrimitive(polymesh::Primitive::Sphere, {sides, std::max(4, sides / 2), 0.5f}), at, degrees, radius * 2.f); }
	Kit &Box(const V &at, const V &size, const V &degrees = {}) {
		const bool was = std::exchange(m_smooth, false);
		Add(polymesh::MakePrimitive(polymesh::Primitive::Box), at, degrees, size);
		m_smooth = was;
		return *this;
	}
	/// Boîte aux angles adoucis.
	Kit &Pad(const V &at, const V &size, const V &degrees = {}, float power = 5.f) {
		const float h = size.y * 0.5f, x = size.x * 0.5f, z = size.z * 0.5f, b = std::min({h, x, z}) * 0.45f;
		return Solid({{-h, x - b, z - b, power}, {-h + b, x, z, power}, {h - b, x, z, power}, {h, x - b, z - b, power}}, 20, at, degrees);
	}
	Kit &Rod(const V &at, float radius, float length, const V &degrees = {}, int sides = 14) { return Add(polymesh::MakePrimitive(polymesh::Primitive::Cylinder, {sides, 1, 0.5f}), at, degrees, {radius * 2.f, length, radius * 2.f}); }
	Kit &Cone(const V &at, float radius, float length, const V &degrees = {}, int sides = 14) { return Add(polymesh::MakePrimitive(polymesh::Primitive::Cone, {sides, 1, 0.5f}), at, degrees, {radius * 2.f, length, radius * 2.f}); }
	/// Anneau couché (axe y) : rayons en x et z, épaisseur `thick`.
	Kit &Hoop(const V &at, float x, float z, float thick, const V &degrees = {}, int sides = 24, float tall = 1.f) {
		std::vector<V> path;
		for (int i = 0; i < sides; ++i) {
			const float a = 2.f * kPi * float(i) / float(sides);
			path.push_back({std::cos(a) * x, 0.f, -std::sin(a) * z});
		}
		constexpr int kRound = 8;
		polymesh::Mesh m;
		for (const V &p : path)
			for (int k = 0; k < kRound; ++k) {
				const float b = 2.f * kPi * float(k) / float(kRound);
				m.points.push_back(p + p.Normalized() * (std::cos(b) * thick) + V{0.f, std::sin(b) * thick * tall, 0.f});
			}
		const auto id = [&](int i, int k) { return polymesh::Index((i % sides) * kRound + k % kRound); };
		for (int i = 0; i < sides; ++i)
			for (int k = 0; k < kRound; ++k)
				m.faces.push_back({{id(i, k), id(i + 1, k), id(i + 1, k + 1), id(i, k + 1)}, std::vector<math::FVector2>(4), 0, true});
		return Add(std::move(m), at, degrees);
	}
	Kit &Tube(const std::vector<V> &path, const std::vector<float> &radii, int sides = 10) { return Add(polymesh::MakeTube(path, radii, sides)); }
	/// Contour plat épaissi, dans le plan XY (antihoraire vu de l'avant, donc de −Z).
	Kit &Plate(const std::vector<std::array<float, 2>> &outline, float thick, const V &at = {}, const V &degrees = {}) {
		polymesh::Mesh m;
		polymesh::Face f;
		for (const auto &p : outline)
			f.points.push_back(polymesh::Index(m.points.size())), m.points.push_back({p[0], p[1], -thick * 0.5f});
		f.uv.resize(f.points.size());
		m.faces.push_back(std::move(f));
		if (m.FaceNormal(0).z > 0.f)
			polymesh::Flip(m, std::array{polymesh::Index(0)});
		polymesh::Solidify(m, thick);
		const bool was = std::exchange(m_smooth, false);
		Add(std::move(m), at, degrees);
		m_smooth = was;
		return *this;
	}
	/// Répète autour de l'axe y.
	Kit &Around(int count, float x, float z, float y, const std::function<void(Kit &, const V &, float)> &each, float from = 0.f, float sweep = 360.f) {
		for (int i = 0; i < count; ++i) {
			const float deg = from + sweep * float(i) / float(sweep >= 360.f ? count : std::max(1, count - 1)), a = deg * kPi / 180.f;
			each(*this, {std::sin(a) * x, y, -std::cos(a) * z}, deg); // 0° : devant
		}
		return *this;
	}
	/// Manches ou jambes des deux côtés, dans la même pièce.
	Kit &Both(AvatarPart right, const std::function<void(Kit &)> &each) {
		each(Bone(right));
		return each(Bone(right == kArm ? AvatarPart::ArmLeft : AvatarPart::LegLeft)), Bone(kTorso);
	}

	MeshPiece Take() {
		polymesh::Clean(m_mesh);
		polymesh::UnwrapFaces(m_mesh, polymesh::Unwrap::Box);
		piece.SetMesh(std::move(m_mesh));
		return std::move(piece);
	}

private:
	static std::vector<polymesh::Section> Sections(const std::vector<Level> &levels) {
		std::vector<polymesh::Section> s;
		for (const Level &l : levels)
			s.push_back({{l.shift.x, l.y + l.shift.y, l.shift.z}, l.x, l.z, l.power});
		if (!s.empty() && s.front().center.y > s.back().center.y)
			std::ranges::reverse(s); // de bas en haut ; un creux au sommet reste un creux
		return s;
	}
	RigGeom m_rig;
	polymesh::Mesh m_mesh;
	V m_bone{}, m_origin{};
	AvatarPart m_part = kTorso;
	uint16_t m_material = 0;
	bool m_smooth = true;
};

using Make = std::function<void(Kit &)>;
struct Entry {
	PieceTemplate about;
	Make make;
};

// ── Familles ─────────────────────────────────────────────────────────────────

/// Calotte creuse posée sur la tête ; `rows` : hauteur, demi-largeurs.
void Shell(Kit &k, const std::vector<Level> &rows, float thick = 0.014f, int sides = 24) {
	std::vector<Level> closed = rows;
	closed.push_back({rows.back().y + 0.004f, 0.f, 0.f, 2.f, rows.back().shift});
	k.Cloth(closed, thick, sides);
}
void Dome(Kit &k, float y, float x, float z, float height, float power = 2.6f, float thick = 0.014f) {
	std::vector<Level> r;
	for (int i = 0; i <= 6; ++i) {
		const float a = float(i) / 6.f * kPi * 0.5f * 0.94f;
		r.push_back({y + std::sin(a) * height, x * std::cos(a), z * std::cos(a), power});
	}
	Shell(k, r, thick);
}
void Brim(Kit &k, float y, float inX, float inZ, float outX, float outZ, float droop = 0.f, float side = 0.f) {
	std::vector<Level> r{{y, inX, inZ, 2.6f}, {y - droop * 0.4f, (inX + outX) * 0.5f, (inZ + outZ) * 0.5f, 2.3f}, {y - droop, outX, outZ, 2.f}};
	polymesh::Mesh m;
	constexpr int kSides = 32;
	for (const Level &l : r)
		for (int s = 0; s < kSides; ++s) {
			const float a = 2.f * kPi * float(s) / kSides, e = 2.f / l.power, c = std::cos(a), n = std::sin(a);
			const float x = std::copysign(std::pow(std::fabs(c), e), c) * l.x, z = -std::copysign(std::pow(std::fabs(n), e), n) * l.z;
			m.points.push_back({x, l.y + side * std::pow(std::fabs(c), 3.f) * (l.x - inX) / std::max(outX - inX, 1e-3f), z});
		}
	for (polymesh::Index i = 0; i + 1 < r.size(); ++i)
		for (polymesh::Index s = 0; s < kSides; ++s) {
			const polymesh::Index t = (s + 1) % kSides;
			m.faces.push_back({{i * kSides + s, (i + 1) * kSides + s, (i + 1) * kSides + t, i * kSides + t}, std::vector<math::FVector2>(4), 0, true});
		}
	polymesh::Solidify(m, 0.014f);
	k.Add(std::move(m));
}
/// Maillot : buste, manches jusqu'à `sleeve` (0,05 : aucune), écart `ease`.
void Shirt(Kit &k, float hem, float neck, float sleeve, float ease, float cuff = 0.02f, float thick = 0.01f) {
	k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | (hem < -0.02f ? kOnLegs : 0) | (sleeve < 0.04f ? kOnArms : 0)));
	if (hem < 0.f) { // le bas descend sur les hanches, d'un seul tenant
		std::vector<Level> r;
		for (int i = 0; i < 4; ++i) {
			const float y = hem * (1.f - float(i) / 4.f);
			r.push_back({y, 0.262f + ease, 0.135f + ease, 3.f});
		}
		for (int i = 0; i <= 8; ++i) {
			const float y = 0.02f + (neck - 0.02f) * float(i) / 8.f;
			const float x = y > 0.55f ? 0.255f - (y - 0.55f) * 1.3f : 0.235f, z = y > 0.55f ? 0.135f - (y - 0.55f) * 0.5f : 0.13f;
			r.push_back({y, std::max(x, 0.12f) + ease, std::max(z, 0.07f) + ease, 2.8f});
		}
		k.Cloth(r, thick, 24);
	} else {
		k.Wrap(hem, neck, ease, ease * 0.8f, thick, 10, 24);
	}
	if (sleeve < 0.04f)
		k.Both(kArm, [&](Kit &s) { s.Wrap(sleeve, 0.045f, cuff, ease, thick, 7, 16); });
}
/// Ouvre le devant sur `half` de part et d'autre du milieu, au-dessus de `low`.
void Open(Kit &k, float half, float low = -9.f) {
	k.Cut([=](const V &p) { return !(p.z < 0.f && std::fabs(p.x) < half && p.y > low); });
}
void Buttons(Kit &k, int count, float y0, float y1, float z, float radius = 0.012f, float x = 0.f) {
	for (int i = 0; i < count; ++i)
		k.Ball({x, y0 + (y1 - y0) * float(i) / float(std::max(1, count - 1)), z}, {radius, radius, radius * 0.6f}, 8);
}
/// Jambes de pantalon et ceinture ; `low` : bas de jambe, écarts en haut et en bas.
void Trousers(Kit &k, float low, float ease, float hem, float thick = 0.01f, float waist = 0.10f) {
	k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs));
	k.Wrap(-0.001f, waist, ease + 0.004f, ease, thick, 3, 24);
	k.Both(kLeg, [&](Kit &s) { s.Wrap(low, 0.02f, hem, ease, thick, 8, 18); });
}
std::vector<Level> Skirt(float top, float low, float flare, float power = 2.4f) {
	std::vector<Level> r;
	for (int i = 0; i <= 8; ++i) {
		const float t = float(i) / 8.f, y = low + (top - low) * t, k = (1.f - t) * flare;
		r.push_back({y, 0.262f + k, 0.150f + k * 1.1f, power});
	}
	return r;
}
/// Sections du pied à `ease` de la peau, bout allongé de `toe`.
std::vector<Level> FootLevels(float ease, float toe) {
	constexpr float h = 0.125f;
	const auto at = [&](float y, float x, float z, float c, float k, float p) { return Level{y, x * h + ease, z * h + ease + toe * 0.5f * k, p, {0, 0, c * h - toe * 0.5f * k}}; };
	return {at(-0.646f, 0.74f, 1.20f, -0.34f, 1.f, 3.f), at(-0.625f, 0.78f, 1.27f, -0.34f, 1.f, 3.f), at(-0.595f, 0.78f, 1.20f, -0.28f, 0.8f, 2.8f), at(-0.565f, 0.74f, 0.98f, -0.10f, 0.3f, 2.7f), at(-0.535f, 0.68f, 0.80f, 0.f, 0.f, 2.7f)};
}
/// Chaussure d'un seul tenant : pied fermé dessous, tige ouverte jusqu'à `top`.
void Shoe(Kit &k, float top, float ease, float toe = 0.03f) {
	k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair();
	std::vector<Level> l = FootLevels(ease, toe);
	for (float y = -0.50f; y < top + 0.02f; y += 0.05f)
		l.push_back(k.Section(std::min(y, top), ease));
	k.Pouch(l, 0.01f, 22);
}
void Sole(Kit &k, float height, float ease, float toe) {
	Level low = FootLevels(ease, toe)[1], high = low;
	low.y = -0.649f, high.y = -0.649f + height;
	k.Solid({low, high}, 22);
}
void Lens(Kit &k, float x, float y, float z, float rx, float ry) { k.Ball({x, y, z}, {rx, ry, 0.012f}, 14); }
void Temples(Kit &k, float y) {
	for (const float s : {-1.f, 1.f})
		k.Box({s * 0.262f, y, -0.12f}, {0.012f, 0.018f, 0.28f});
}
std::vector<std::array<float, 2>> Star(float r, float inner, int points = 5) {
	std::vector<std::array<float, 2>> o;
	for (int i = 0; i < points * 2; ++i) {
		const float a = kPi * float(i) / float(points) + kPi * 0.5f, q = i % 2 ? inner : r;
		o.push_back({std::cos(a) * q, std::sin(a) * q});
	}
	return o;
}
std::vector<std::array<float, 2>> Heart(float r) {
	std::vector<std::array<float, 2>> o;
	for (int i = 0; i < 20; ++i) {
		const float t = 2.f * kPi * float(i) / 20.f, s = std::sin(t);
		o.push_back({r * s * s * s, r / 16.f * (13.f * std::cos(t) - 5.f * std::cos(2 * t) - 2.f * std::cos(3 * t) - std::cos(4 * t))});
	}
	return o;
}
/// Mèche effilée le long d'une ligne.
void Lock(Kit &k, std::vector<V> path, float radius) {
	std::vector<float> r;
	for (size_t i = 0; i < path.size(); ++i)
		r.push_back(std::max(radius * (1.f - 0.85f * float(i) / float(path.size() - 1)), 0.004f));
	k.Tube(path, r, 8);
}
void Scalp(Kit &k, float grow, float front = 0.40f, float back = 0.14f) { // coiffe creuse, visage dégagé
	k.On(BodyAnchor::Head, PieceFit::Rigid);
	std::vector<Level> r;
	for (int i = 0; i <= 16; ++i) {
		const float t = float(i) / 16.f, y = back + (0.525f + grow - back) * std::sin(t * kPi * 0.5f), c = std::sqrt(std::max(0.f, 1.f - std::pow(std::max(0.f, (y - 0.28f) / (0.25f + grow)), 2.6f)));
		r.push_back({y, (0.255f + grow) * std::max(c, 0.1f), (0.255f + grow) * std::max(c, 0.1f), 2.8f});
	}
	Shell(k, r, 0.02f, 28);
	k.Cut([=](const V &p) { return !(p.z < -0.13f && p.y < front); });
}

// ── Modèles ──────────────────────────────────────────────────────────────────

const std::vector<Entry> &Entries() {
	using G = PieceGroup;
	constexpr auto C = PieceKind::Clothing, A = PieceKind::Accessory, H = PieceKind::Hair, B = PieceKind::Body;
	const auto head = [](Kit &k) -> Kit & { return k.On(BodyAnchor::Head); };
	static const std::vector<Entry> kEntries{
		// ── Tête ──
		{{"beret", G::Head, C}, [=](Kit &k) { head(k).Use(Role("primary")); Shell(k, {{0.40f, 0.262f, 0.262f}, {0.44f, 0.31f, 0.30f, 2.f, {0.03f, 0, 0.01f}}, {0.50f, 0.32f, 0.30f, 2.f, {0.05f, 0, 0.01f}}, {0.545f, 0.22f, 0.21f, 2.f, {0.05f, 0, 0.01f}}, {0.56f, 0.06f, 0.06f, 2.f, {0.05f, 0, 0.01f}}}); k.Tube({{0.05f, 0.555f, 0.01f}, {0.055f, 0.60f, 0.01f}}, {0.012f}); }},
		{{"bucket_hat", G::Head, C}, [=](Kit &k) { head(k).Use(Role("cloth")); Shell(k, {{0.40f, 0.268f, 0.268f}, {0.50f, 0.255f, 0.255f}, {0.565f, 0.235f, 0.235f}, {0.575f, 0.10f, 0.10f}}); Brim(k, 0.405f, 0.262f, 0.262f, 0.37f, 0.37f, 0.10f); }},
		{{"bowler", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x26262C)); Dome(k, 0.42f, 0.265f, 0.265f, 0.21f); Brim(k, 0.425f, 0.262f, 0.262f, 0.345f, 0.345f, 0.f, 0.035f); k.Use(Flat(0x5B1F2A)).Hoop({0, 0.45f, 0}, 0.268f, 0.268f, 0.012f, {}, 28, 2.2f); }},
		{{"fedora", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x5C4634)); Shell(k, {{0.42f, 0.265f, 0.275f}, {0.52f, 0.235f, 0.255f}, {0.62f, 0.20f, 0.23f}, {0.605f, 0.09f, 0.17f}}); Brim(k, 0.425f, 0.262f, 0.27f, 0.39f, 0.42f, 0.025f); k.Use(Flat(0x201A17)).Hoop({0, 0.455f, 0}, 0.264f, 0.274f, 0.012f, {}, 28, 2.6f); }},
		{{"sombrero", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0xD9A441)); Shell(k, {{0.42f, 0.265f, 0.265f}, {0.55f, 0.19f, 0.19f}, {0.70f, 0.09f, 0.09f}, {0.73f, 0.03f, 0.03f}}); Brim(k, 0.425f, 0.262f, 0.262f, 0.62f, 0.62f, -0.10f); k.Use(Role("accent")).Hoop({0, 0.525f, 0}, 0.62f, 0.62f, 0.018f, {}, 40).Hoop({0, 0.46f, 0}, 0.255f, 0.255f, 0.014f, {}, 28, 2.f); }},
		{{"cowboy_hat", G::Head, C}, [=](Kit &k) { head(k).Use(Role("leather")); Shell(k, {{0.42f, 0.265f, 0.28f}, {0.54f, 0.23f, 0.26f}, {0.65f, 0.19f, 0.235f}, {0.625f, 0.07f, 0.17f}}); Brim(k, 0.425f, 0.262f, 0.275f, 0.44f, 0.42f, 0.02f, 0.17f); k.Use(Metal(0xC9A24B)).Hoop({0, 0.45f, 0}, 0.264f, 0.279f, 0.011f, {}, 28, 1.6f).Plate(Star(0.035f, 0.015f), 0.012f, {0, 0.475f, -0.292f}); }},
		{{"turban", G::Head, C}, [=](Kit &k) { k.On(BodyAnchor::Head, PieceFit::Fitted, Bit(BodyAnchor::Head)).Use(Role("cloth")); Dome(k, 0.40f, 0.265f, 0.265f, 0.20f); for (int i = 0; i < 5; ++i) k.Hoop({0, 0.41f + 0.038f * float(i), 0}, 0.268f - 0.014f * float(i), 0.268f - 0.014f * float(i), 0.034f, {i % 2 ? 9.f : -9.f, 0, i % 2 ? -6.f : 6.f}, 28); k.Use(Flat(0x2F9E77, MaterialType::Glass)).Ball({0, 0.47f, -0.302f}, {0.03f, 0.038f, 0.02f}); }},
		{{"fez", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x9B2335)); Shell(k, {{0.44f, 0.235f, 0.235f}, {0.56f, 0.205f, 0.205f}, {0.67f, 0.175f, 0.175f}, {0.675f, 0.08f, 0.08f}}); k.Use(Flat(0x1C1C22)).Tube({{0, 0.68f, 0}, {0.10f, 0.695f, 0}, {0.19f, 0.66f, 0}, {0.215f, 0.56f, 0}}, {0.008f}).Cone({0.215f, 0.53f, 0}, 0.022f, 0.08f); }},
		{{"nightcap", G::Head, C}, [=](Kit &k) { k.On(BodyAnchor::Head, PieceFit::Fitted, Bit(BodyAnchor::Head)).Use(Flat(0x7FA3D9, MaterialType::Fabric, PatternType::Stripes, 0.7f, 0.f, 0xF4F1EA)).Soft(0.35f); Shell(k, {{0.40f, 0.268f, 0.268f}, {0.52f, 0.24f, 0.24f}, {0.62f, 0.15f, 0.15f, 2.f, {0.05f, 0, 0.03f}}}); k.Tube({{0.05f, 0.60f, 0.03f}, {0.16f, 0.67f, 0.06f}, {0.28f, 0.60f, 0.09f}, {0.34f, 0.44f, 0.10f}}, {0.13f, 0.09f, 0.055f, 0.03f}); k.Use(Flat(0xF4F1EA)).Ball({0.345f, 0.40f, 0.10f}, V(0.05f)).Hoop({0, 0.41f, 0}, 0.268f, 0.268f, 0.022f, {}, 28, 1.6f); }},
		{{"aviator_cap", G::Head, C}, [=](Kit &k) { head(k).Use(Role("leather")); Dome(k, 0.32f, 0.272f, 0.272f, 0.235f); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.272f, 0.22f, 0.02f}, {0.035f, 0.26f, 0.17f}); k.Use(Metal(0xB08D57)).Hoop({-0.10f, 0.45f, -0.255f}, 0.07f, 0.06f, 0.014f, {75, 0, 0}, 18).Hoop({0.10f, 0.45f, -0.255f}, 0.07f, 0.06f, 0.014f, {75, 0, 0}, 18).Use(Flat(0x8FC7D8, MaterialType::Glass)).Ball({-0.10f, 0.45f, -0.255f}, {0.066f, 0.06f, 0.015f}, 14, {-15, 0, 0}).Ball({0.10f, 0.45f, -0.255f}, {0.066f, 0.06f, 0.015f}, 14, {-15, 0, 0}); }},
		{{"pompom_hat", G::Head, C}, [=](Kit &k) { k.On(BodyAnchor::Head, PieceFit::Fitted, Bit(BodyAnchor::Head)).Use(Role("primary")); Dome(k, 0.40f, 0.27f, 0.27f, 0.21f, 2.4f); k.Use(Role("secondary")).Hoop({0, 0.41f, 0}, 0.268f, 0.268f, 0.026f, {}, 28, 1.7f).Ball({0, 0.665f, 0}, V(0.07f)); for (const float s : {-1.f, 1.f}) k.Pick(0).Pad({s * 0.272f, 0.27f, 0}, {0.03f, 0.20f, 0.13f}).Pick(1).Ball({s * 0.275f, 0.13f, 0}, V(0.032f), 10); }},
		{{"cat_beanie", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x3A3A44)); Dome(k, 0.39f, 0.27f, 0.27f, 0.20f, 3.f); for (const float s : {-1.f, 1.f}) k.Pick(0).Cone({s * 0.15f, 0.615f, 0}, 0.075f, 0.14f, {0, 0, s * -14.f}, 4); k.Use(Flat(0xF29CB7)); for (const float s : {-1.f, 1.f}) k.Cone({s * 0.15f, 0.605f, -0.02f}, 0.045f, 0.10f, {0, 0, s * -14.f}, 4); }},
		{{"jester_hat", G::Head, C}, [=](Kit &k) { k.On(BodyAnchor::Head, PieceFit::Fitted, Bit(BodyAnchor::Head)).Use(Role("primary")).Soft(0.25f); Dome(k, 0.40f, 0.268f, 0.268f, 0.17f); k.Tube({{-0.10f, 0.52f, 0}, {-0.27f, 0.66f, 0}, {-0.42f, 0.60f, 0}, {-0.47f, 0.46f, 0}}, {0.13f, 0.09f, 0.05f, 0.02f}).Use(Role("accent")).Tube({{0.10f, 0.52f, 0}, {0.27f, 0.66f, 0}, {0.42f, 0.60f, 0}, {0.47f, 0.46f, 0}}, {0.13f, 0.09f, 0.05f, 0.02f}).Use(Metal(0xE2BC4A)).Ball({-0.475f, 0.43f, 0}, V(0.035f), 12).Ball({0.475f, 0.43f, 0}, V(0.035f), 12); }},
		{{"samurai_kabuto", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x2A2A33, MaterialType::Metallic)); Dome(k, 0.36f, 0.28f, 0.285f, 0.25f, 2.3f); for (int i = 0; i < 3; ++i) k.Cloth({{0.20f + 0.05f * float(i), 0.33f - 0.012f * float(i), 0.33f - 0.012f * float(i), 2.2f}, {0.262f + 0.05f * float(i), 0.285f, 0.285f, 2.2f}}, 0.012f, 28); k.Cut([](const V &p) { return !(p.z < -0.12f && p.y < 0.34f); }); k.Use(Metal(0xD6AF45)).Plate({{-0.02f, 0}, {0.02f, 0}, {0.10f, 0.13f}, {0.20f, 0.27f}, {0.10f, 0.20f}, {0, 0.07f}, {-0.10f, 0.20f}, {-0.20f, 0.27f}, {-0.10f, 0.13f}}, 0.014f, {0, 0.44f, -0.302f}).Ball({0, 0.455f, -0.30f}, {0.035f, 0.035f, 0.02f}); }},
		{{"spartan_helmet", G::Head, C}, [=](Kit &k) { head(k).Use(Metal(0xB98A3E)); Dome(k, 0.30f, 0.28f, 0.285f, 0.27f, 2.5f); k.Cloth({{0.02f, 0.285f, 0.285f, 2.8f}, {0.16f, 0.282f, 0.288f, 2.7f}, {0.31f, 0.28f, 0.285f, 2.6f}}, 0.014f, 28); k.Cut([](const V &p) { return !(p.z < -0.1f && p.y < 0.30f && std::fabs(p.x) < (p.y > 0.17f ? 0.20f : 0.05f)); }); k.Use(Role("accent")); for (int i = 0; i < 9; ++i) { const float a = -1.0f + 0.33f * float(i); k.Box({0, 0.32f + std::cos(a) * 0.32f, std::sin(a) * 0.34f}, {0.045f, 0.13f, 0.10f}, {a * 57.3f, 0, 0}); } }},
		{{"diving_helmet", G::Head, C}, [=](Kit &k) { head(k).Use(Metal(0xB87333)); Dome(k, 0.26f, 0.32f, 0.32f, 0.32f, 2.f); k.Cloth({{-0.02f, 0.30f, 0.27f, 2.2f}, {0.10f, 0.32f, 0.31f, 2.f}, {0.262f, 0.32f, 0.32f, 2.f}}, 0.014f, 28); k.Use(Flat(0xA8DDE8, MaterialType::Glass)).Ball({0, 0.27f, -0.30f}, {0.125f, 0.125f, 0.04f}, 18).Ball({-0.31f, 0.27f, 0}, {0.03f, 0.075f, 0.075f}).Ball({0.31f, 0.27f, 0}, {0.03f, 0.075f, 0.075f}).Use(Metal(0xD9A35C)).Hoop({0, 0.27f, -0.315f}, 0.135f, 0.135f, 0.02f, {90, 0, 0}).Hoop({-0.318f, 0.27f, 0}, 0.085f, 0.085f, 0.014f, {0, 0, 90}).Hoop({0.318f, 0.27f, 0}, 0.085f, 0.085f, 0.014f, {0, 0, 90}).Hoop({0, -0.01f, 0}, 0.30f, 0.27f, 0.022f); }},
		{{"astronaut_helmet", G::Head, C}, [=](Kit &k) { head(k).Use(Shiny(0xF2F3F5)); Dome(k, 0.26f, 0.33f, 0.33f, 0.33f, 2.2f); k.Cloth({{-0.01f, 0.30f, 0.27f, 2.3f}, {0.10f, 0.325f, 0.32f, 2.2f}, {0.262f, 0.33f, 0.33f, 2.2f}}, 0.016f, 28); k.Cut([](const V &p) { return !(p.z < -0.17f && p.y > 0.10f && p.y < 0.42f); }); k.Use(Flat(0xE8B54A, MaterialType::Glass)).Cloth({{0.09f, 0.318f, 0.315f, 2.2f}, {0.262f, 0.326f, 0.326f, 2.2f}, {0.35f, 0.315f, 0.315f, 2.2f}, {0.43f, 0.285f, 0.285f, 2.2f}}, 0.006f, 28).Cut([](const V &p) { return p.z < -0.15f; }).Use(Flat(0xD8432F, MaterialType::Plastic)).Hoop({0, 0.0f, 0}, 0.30f, 0.27f, 0.024f); }},
		{{"hard_hat", G::Head, C}, [=](Kit &k) { head(k).Use(Shiny(0xF2B61F)); Dome(k, 0.41f, 0.275f, 0.285f, 0.21f, 2.4f); Brim(k, 0.415f, 0.268f, 0.275f, 0.31f, 0.37f, 0.012f); k.Tube({{0, 0.50f, -0.27f}, {0, 0.61f, -0.12f}, {0, 0.63f, 0}, {0, 0.61f, 0.12f}, {0, 0.50f, 0.27f}}, {0.024f}); }},
		{{"tiara", G::Head, A}, [=](Kit &k) { head(k).Use(Metal(0xE9E4D4)); k.Hoop({0, 0.44f, 0.0f}, 0.262f, 0.262f, 0.011f, {-8, 0, 0}, 32); k.Around(7, 0.265f, 0.265f, 0.47f, [](Kit &q, const V &p, float a) { const float h = 0.10f - std::fabs(a) * 0.0012f; q.Cone(p + V{0, h * 0.5f, 0}, 0.016f, h, {}, 6); }, -45.f, 90.f); k.Use(Flat(0xE0476B, MaterialType::Glass)).Ball({0, 0.50f, -0.278f}, {0.022f, 0.028f, 0.014f}, 10); }},
		{{"graduation_cap", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x1E2230)); Dome(k, 0.40f, 0.268f, 0.268f, 0.14f, 3.f); k.Box({0, 0.56f, 0}, {0.60f, 0.018f, 0.60f}, {0, 45, 0}).Use(Role("accent")).Tube({{0, 0.575f, 0}, {-0.18f, 0.578f, -0.06f}, {-0.36f, 0.575f, -0.10f}, {-0.40f, 0.45f, -0.11f}}, {0.008f}).Cone({-0.40f, 0.41f, -0.11f}, 0.024f, 0.09f).Ball({0, 0.575f, 0}, {0.02f, 0.012f, 0.02f}, 10); }},
		{{"propeller_cap", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0x3B7DD8, MaterialType::Fabric, PatternType::Stripes, 0.7f, 0.f, 0xF6C52E)); Dome(k, 0.40f, 0.268f, 0.268f, 0.20f, 2.3f); k.Use(Flat(0xE8433B)); k.Pad({0, 0.41f, -0.33f}, {0.30f, 0.022f, 0.17f}); k.Use(Shiny(0xF6C52E)).Rod({0, 0.63f, 0}, 0.012f, 0.08f).Ball({0.11f, 0.67f, 0}, {0.11f, 0.008f, 0.03f}, 12, {18, 0, 0}).Ball({-0.11f, 0.67f, 0}, {0.11f, 0.008f, 0.03f}, 12, {-18, 0, 0}).Ball({0, 0.672f, 0}, V(0.022f), 10); }},
		{{"headphones", G::Head, A}, [=](Kit &k) { head(k).Use(Shiny(0x23252E)); std::vector<V> arc; for (int i = 0; i <= 12; ++i) { const float a = kPi * float(i) / 12.f; arc.push_back({std::cos(a) * 0.30f, 0.25f + std::sin(a) * 0.32f, 0.f}); } k.Tube(arc, {0.022f}); for (const float s : {-1.f, 1.f}) k.Pick(0).Ball({s * 0.305f, 0.24f, 0}, {0.045f, 0.095f, 0.085f}); k.Use(Glow(0x35D6FF)); for (const float s : {-1.f, 1.f}) k.Hoop({s * 0.345f, 0.24f, 0}, 0.05f, 0.05f, 0.008f, {0, 0, 90}, 18); }},
		{{"bridal_veil", G::Head, C}, [=](Kit &k) { head(k).Use(Flat(0xFBF9F4)).Soft(0.55f); std::vector<Level> r; for (int i = 0; i <= 8; ++i) { const float t = float(i) / 8.f; r.push_back({-0.45f + 0.95f * t, 0.36f - 0.09f * t, 0.33f - 0.05f * t, 2.2f, {0, 0, 0.09f * (1.f - t)}}); } r.push_back({0.55f, 0.15f, 0.15f, 2.f}); Shell(k, r, 0.008f, 32); k.Cut([](const V &p) { return p.y > 0.47f || p.z > (p.y > 0.06f ? -0.02f : 0.17f); }); k.Use(Role("accent")); k.Around(7, 0.27f, 0.27f, 0.49f, [](Kit &q, const V &p, float) { q.Ball(p, V(0.028f), 8); }, -75.f, 150.f); }},
		// ── Visage ──
		{{"heart_glasses", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0xF0386B)); for (const float s : {-1.f, 1.f}) k.Plate(Heart(0.075f), 0.022f, {s * 0.105f, 0.27f, -0.285f}); k.Box({0, 0.28f, -0.285f}, {0.07f, 0.014f, 0.014f}); Temples(k, 0.285f); k.Use(Flat(0x5A1530, MaterialType::Glass)); for (const float s : {-1.f, 1.f}) k.Plate(Heart(0.055f), 0.028f, {s * 0.105f, 0.27f, -0.287f}); }},
		{{"star_glasses", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0xF7C32E)); for (const float s : {-1.f, 1.f}) k.Plate(Star(0.095f, 0.048f), 0.022f, {s * 0.11f, 0.27f, -0.285f}); k.Box({0, 0.275f, -0.285f}, {0.08f, 0.014f, 0.014f}); Temples(k, 0.28f); k.Use(Flat(0x2B2440, MaterialType::Glass)); for (const float s : {-1.f, 1.f}) Lens(k, s * 0.11f, 0.268f, -0.296f, 0.042f, 0.042f); }},
		{{"vr_headset", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0xE9EBEF)).Pad({0, 0.27f, -0.315f}, {0.40f, 0.19f, 0.13f}).Use(Flat(0x2B2E38)).Hoop({0, 0.28f, 0}, 0.272f, 0.272f, 0.014f, {}, 28, 2.6f).Use(Glow(0x5AD1FF)).Box({0, 0.27f, -0.382f}, {0.26f, 0.014f, 0.008f}); }},
		{{"plague_mask", G::Face, A}, [=](Kit &k) { head(k).Use(Role("leather")); k.Tube({{0, 0.20f, -0.24f}, {0, 0.18f, -0.36f}, {0, 0.13f, -0.48f}, {0, 0.05f, -0.58f}}, {0.12f, 0.085f, 0.05f, 0.012f}, 14).Pad({0, 0.24f, -0.262f}, {0.42f, 0.28f, 0.05f}); k.Use(Metal(0xB59A5B)); for (const float s : {-1.f, 1.f}) k.Hoop({s * 0.105f, 0.29f, -0.292f}, 0.052f, 0.052f, 0.012f, {90, 0, 0}, 18); k.Use(Flat(0x5E2B2B, MaterialType::Glass)); for (const float s : {-1.f, 1.f}) Lens(k, s * 0.105f, 0.29f, -0.292f, 0.047f, 0.047f); }},
		{{"hockey_mask", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0xEEE9DC)); k.Cloth({{0.03f, 0.17f, 0.285f, 2.3f}, {0.12f, 0.24f, 0.295f, 2.4f}, {0.28f, 0.27f, 0.295f, 2.6f}, {0.44f, 0.25f, 0.285f, 2.5f}}, 0.016f, 32); k.Cut([](const V &p) { return p.z < -0.14f && !(std::fabs(p.y - 0.28f) < 0.03f && std::fabs(std::fabs(p.x) - 0.10f) < 0.045f); }); k.Use(Flat(0xC23A33)).Plate({{-0.03f, 0.06f}, {0, -0.05f}, {0.03f, 0.06f}}, 0.012f, {0, 0.385f, -0.292f}); }},
		{{"clown_nose", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0xE5322D)).Ball({0, 0.20f, -0.285f}, V(0.048f)); }},
		{{"opera_mask", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0xF6F3EC)); k.Cloth({{0.14f, 0.24f, 0.29f, 2.4f}, {0.26f, 0.268f, 0.294f, 2.6f}, {0.42f, 0.255f, 0.285f, 2.5f}}, 0.014f, 32); k.Cut([](const V &p) { return p.z < -0.12f && p.x > -0.012f && !(std::fabs(p.y - 0.28f) < 0.03f && std::fabs(p.x - 0.10f) < 0.045f); }); }},
		{{"snorkel_mask", G::Face, A}, [=](Kit &k) { head(k).Use(Shiny(0x1E7FD1)).Hoop({0, 0.27f, -0.285f}, 0.18f, 0.085f, 0.022f, {90, 0, 0}, 28).Hoop({0, 0.29f, 0}, 0.268f, 0.268f, 0.01f, {}, 28, 2.f).Tube({{0.04f, 0.10f, -0.30f}, {0.20f, 0.10f, -0.30f}, {0.315f, 0.18f, -0.14f}, {0.32f, 0.42f, -0.04f}, {0.31f, 0.68f, 0.f}}, {0.022f}).Use(Flat(0xBFE9F5, MaterialType::Glass)).Ball({0, 0.27f, -0.285f}, {0.175f, 0.08f, 0.014f}, 18); }},
		{{"bubble_pipe", G::Face, A}, [=](Kit &k) { head(k).Use(Flat(0x6B3E22, MaterialType::Plastic)).Tube({{0.05f, 0.12f, -0.26f}, {0.09f, 0.10f, -0.34f}, {0.12f, 0.08f, -0.41f}}, {0.014f}).Solid({{0.05f, 0.03f, 0.03f}, {0.09f, 0.045f, 0.045f}, {0.15f, 0.042f, 0.042f}}, 14, {0.125f, 0, -0.43f}).Use(Flat(0xCDEBFA, MaterialType::Glass)).Ball({0.12f, 0.20f, -0.44f}, V(0.035f), 12).Ball({0.17f, 0.29f, -0.42f}, V(0.025f), 10).Ball({0.10f, 0.36f, -0.45f}, V(0.042f), 12); }},
		// ── Cou ──
		{{"bow_tie", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Role("accent")); for (const float s : {-1.f, 1.f}) k.Solid({{0, 0.018f, 0.018f}, {0.05f, 0.045f, 0.02f}, {0.085f, 0.05f, 0.016f}}, 12, {0, 0.585f, -0.148f}, {0, 0, s * -90.f}); k.Ball({0, 0.585f, -0.152f}, V(0.024f), 10); }},
		{{"neck_tie", G::Neck, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Rigid).Use(Role("accent")).Soft(0.12f).Pad({0, 0.565f, -0.150f}, {0.055f, 0.045f, 0.026f}); k.Plate({{-0.022f, 0.f}, {-0.05f, -0.34f}, {0, -0.41f}, {0.05f, -0.34f}, {0.022f, 0.f}}, 0.014f, {0, 0.55f, -0.156f}); }},
		{{"pearl_necklace", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Use(Shiny(0xF5EFE3)); k.Around(22, 0.155f, 0.115f, 0.58f, [](Kit &q, const V &p, float a) { q.Ball(p + V{0, -0.06f * (0.5f + 0.5f * std::cos(a * kPi / 180.f)), 0}, V(0.016f), 8); }); }},
		{{"choker", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0x1C1A22)).Hoop({0, 0.632f, 0}, 0.186f, 0.118f, 0.010f, {}, 28, 1.6f).Use(Metal(0xD8DCE2)).Ball({0, 0.612f, -0.130f}, V(0.018f), 10); }},
		{{"dog_tags", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Metal(0xBFC5CC)).Soft(0.15f).Tube({{-0.13f, 0.632f, -0.085f}, {-0.055f, 0.52f, -0.145f}, {0, 0.42f, -0.15f}, {0.055f, 0.52f, -0.145f}, {0.13f, 0.632f, -0.085f}}, {0.006f}).Pad({-0.012f, 0.385f, -0.155f}, {0.045f, 0.075f, 0.01f}, {0, 0, 7}).Pad({0.016f, 0.38f, -0.166f}, {0.045f, 0.075f, 0.01f}, {0, 0, -9}); }},
		{{"ruff_collar", G::Neck, C}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0xF7F4EC)).Pleats({{0.602f, 0.25f, 0.235f, 2.f}, {0.622f, 0.22f, 0.19f, 2.f}, {0.640f, 0.180f, 0.120f, 2.f}}, 18, 0.016f, 0.010f, 72); }},
		{{"feather_boa", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Use(Role("accent")).Soft(0.35f); const auto fluff = [&](V p, float r) { k.Ball(p, {r, r * 0.8f, r}, 8, {p.x * 700.f, p.y * 900.f, 0}); }; k.Around(12, 0.215f, 0.175f, 0.605f, [&](Kit &, const V &p, float) { fluff(p, 0.050f); }); for (const float s : {-1.f, 1.f}) for (int i = 0; i < 6; ++i) fluff({s * (0.11f + 0.012f * float(i % 2)), 0.56f - 0.09f * float(i), -0.195f}, 0.055f); }},
		{{"bell_collar", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0xC9303E)).Hoop({0, 0.628f, 0}, 0.190f, 0.122f, 0.014f, {}, 24, 1.7f).Use(Metal(0xE8BE45)).Ball({0, 0.585f, -0.160f}, V(0.038f)).Hoop({0, 0.585f, -0.160f}, 0.036f, 0.036f, 0.006f, {}, 16); }},
		{{"flower_lei", G::Neck, A}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Margin(0.03f).Use(Flat(0xF2588B)).Use(Flat(0xF9C846)).Use(Flat(0xFFF6EC)); int n = 0; k.Around(18, 0.19f, 0.155f, 0.57f, [&](Kit &q, const V &p, float a) { q.Pick(n++ % 3).Ball(p + V{0, -0.13f * (0.5f + 0.5f * std::cos(a * kPi / 180.f)), 0}, {0.036f, 0.030f, 0.036f}, 8); }); }},
		// ── Buste ──
		{{"tank_top", G::Torso, C}, [=](Kit &k) { k.Use(Role("primary")); Shirt(k, -0.03f, 0.60f, 1.f, 0.012f); k.Cut([](const V &p) { return !(p.y > 0.53f && (std::fabs(p.x) < 0.085f || std::fabs(p.x) > 0.185f)); }); }},
		{{"crop_top", G::Torso, C}, [=](Kit &k) { k.Use(Role("accent")); Shirt(k, 0.33f, 0.61f, -0.10f, 0.013f); }},
		{{"bomber_jacket", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x4A5A3C)); Shirt(k, -0.02f, 0.63f, -0.54f, 0.042f, 0.034f, 0.016f); Open(k, 0.035f); k.Use(Flat(0x2B2E26, MaterialType::Fabric, PatternType::Stripes)); k.Wrap(0.f, 0.055f, 0.034f, 0.040f, 0.016f, 2, 24); Open(k, 0.035f); k.Both(kArm, [](Kit &s) { s.Wrap(-0.59f, -0.53f, 0.018f, 0.026f, 0.014f, 2, 16); }).Hoop({0, 0.655f, 0}, 0.15f, 0.125f, 0.024f, {}, 24, 1.4f); }},
		{{"denim_jacket", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x4F74A8)); Shirt(k, 0.06f, 0.63f, -0.55f, 0.032f, 0.03f, 0.014f); Open(k, 0.04f); k.Use(Flat(0x3E5F8F)); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.125f, 0.42f, -0.172f}, {0.10f, 0.09f, 0.014f}); k.Pad({-0.10f, 0.64f, -0.10f}, {0.13f, 0.05f, 0.05f}, {0, 0, -18}).Pad({0.10f, 0.64f, -0.10f}, {0.13f, 0.05f, 0.05f}, {0, 0, 18}); k.Use(Metal(0xC58B4A)); Buttons(k, 5, 0.12f, 0.54f, -0.176f, 0.011f, 0.058f); }},
		{{"duffle_coat", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0xB08850)); Shirt(k, -0.30f, 0.64f, -0.55f, 0.045f, 0.045f, 0.016f); k.Hoop({0, 0.64f, 0.06f}, 0.20f, 0.17f, 0.05f, {-12, 0, 0}); k.Use(Flat(0x5A3A20, MaterialType::Plastic)); for (int i = 0; i < 4; ++i) k.Rod({0, 0.06f + 0.14f * float(i), -0.20f}, 0.014f, 0.09f, {0, 0, 90}, 10); k.Use(Flat(0x3B2616)); for (int i = 0; i < 4; ++i) k.Box({0, 0.06f + 0.14f * float(i), -0.190f}, {0.16f, 0.012f, 0.012f}); }},
		{{"blazer", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x27304A)); Shirt(k, -0.08f, 0.62f, -0.56f, 0.026f, 0.022f, 0.014f); k.Cut([](const V &p) { return !(p.z < 0.f && std::fabs(p.x) < std::max(0.012f, (p.y - 0.24f) * 0.26f)); }); k.Use(Flat(0x1C2338)); for (const float s : {-1.f, 1.f}) k.Plate({{0, 0}, {s * 0.075f, 0.27f}, {s * 0.12f, 0.24f}, {s * 0.09f, 0.18f}}, 0.012f, {s * 0.012f, 0.30f, -0.178f}); k.Use(Metal(0xD2B25A)); Buttons(k, 2, 0.12f, 0.23f, -0.178f, 0.013f); }},
		{{"kimono_top", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x8E3B52, MaterialType::Fabric, PatternType::Spots, 0.7f, 0.f, 0xF0C9B0)); Shirt(k, -0.12f, 0.62f, 1.f, 0.026f, 0.02f, 0.012f); k.piece.limbs |= kOnArms; k.Both(kArm, [](Kit &s) { s.Cloth({{-0.52f, 0.15f, 0.22f, 3.f}, {-0.34f, 0.15f, 0.20f, 3.f}, {-0.16f, 0.148f, 0.17f, 3.f}, {0.045f, 0.145f, 0.145f, 3.f}}, 0.01f, 18); }); k.Use(Flat(0xF4E6D8)).Box({-0.055f, 0.50f, -0.176f}, {0.04f, 0.30f, 0.012f}, {0, 0, -26}).Box({0.055f, 0.50f, -0.170f}, {0.04f, 0.30f, 0.012f}, {0, 0, 26}); }},
		{{"poncho", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Rigid).Soft(0.45f).Use(Flat(0xB5532F, MaterialType::Fabric, PatternType::Stripes, 0.7f, 0.f, 0xE9D7A8)).Cloth({{0.10f, 0.63f, 0.38f, 1.9f}, {0.28f, 0.61f, 0.33f, 2.1f}, {0.46f, 0.59f, 0.27f, 2.4f}, {0.60f, 0.565f, 0.22f, 2.8f}, {0.68f, 0.52f, 0.19f, 2.8f}, {0.725f, 0.44f, 0.165f, 2.6f}, {0.725f, 0.33f, 0.150f, 2.4f}, {0.66f, 0.205f, 0.130f, 2.2f}}, 0.010f, 40).Bend([](V &p) { p.y = std::min(p.y, 0.642f + std::clamp(std::fabs(p.x) - 0.20f, 0.f, 0.13f) * 0.70f); }).Use(Flat(0xE9D7A8)).Hoop({0, 0.10f, 0}, 0.62f, 0.375f, 0.014f, {}, 40); }},
		{{"puffer_vest", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Use(Shiny(0xE5562C)).Puffs(0.0f, 0.60f, 6, 0.018f, 0.045f).Use(Flat(0x2B2B31)).Box({0, 0.29f, -0.198f}, {0.018f, 0.56f, 0.012f}).Hoop({0, 0.605f, 0}, 0.235f, 0.135f, 0.022f, {}, 28, 1.2f); }},
		{{"sports_jersey", G::Torso, C}, [=](Kit &k) { k.Use(Role("primary")); Shirt(k, -0.06f, 0.61f, -0.20f, 0.018f, 0.032f); k.Use(Role("secondary")).Hoop({0, 0.615f, 0}, 0.16f, 0.115f, 0.012f).Both(kArm, [](Kit &s) { s.Hoop({0, -0.20f, 0}, 0.155f, 0.155f, 0.010f); }).Box({-0.045f, 0.36f, -0.160f}, {0.022f, 0.16f, 0.01f}).Box({0.045f, 0.36f, -0.160f}, {0.022f, 0.16f, 0.01f}).Box({0.045f, 0.43f, -0.161f}, {0.075f, 0.02f, 0.01f}).Box({0.045f, 0.29f, -0.161f}, {0.075f, 0.02f, 0.01f}); }},
		{{"corset", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Use(Flat(0x4B1F33)).Wrap(0.03f, 0.43f, 0.016f, 0.018f, 0.012f, 8, 28).Use(Flat(0xD9C3A5)); for (int i = 0; i < 5; ++i) k.Box({0, 0.09f + 0.07f * float(i), -0.150f}, {0.09f, 0.008f, 0.01f}, {0, 0, 24}).Box({0, 0.09f + 0.07f * float(i), -0.150f}, {0.09f, 0.008f, 0.01f}, {0, 0, -24}); }},
		{{"lab_coat", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0xF5F6F8)); Shirt(k, -0.42f, 0.62f, -0.56f, 0.032f, 0.032f, 0.012f); Open(k, 0.05f); k.Use(Flat(0xE1E5EA)); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.15f, -0.05f, -0.182f}, {0.12f, 0.12f, 0.014f}); k.Pad({0.13f, 0.43f, -0.172f}, {0.09f, 0.10f, 0.014f}).Use(Shiny(0x2C6CD6)).Rod({0.115f, 0.485f, -0.184f}, 0.007f, 0.08f, {}, 8).Use(Shiny(0xD33A3A)).Rod({0.14f, 0.485f, -0.184f}, 0.007f, 0.08f, {}, 8); }},
		{{"raincoat", G::Torso, C}, [=](Kit &k) { k.Use(Shiny(0xF4C21F)); Shirt(k, -0.34f, 0.64f, -0.53f, 0.05f, 0.05f, 0.012f); k.Cloth({{0.62f, 0.20f, 0.17f, 2.f, {0, 0, 0.05f}}, {0.70f, 0.26f, 0.20f, 2.f, {0, 0, 0.10f}}, {0.80f, 0.22f, 0.15f, 2.f, {0, 0, 0.18f}}}, 0.012f, 24); k.Use(Metal(0xDDE1E6)); Buttons(k, 5, -0.18f, 0.46f, -0.196f, 0.014f, 0.03f); }},
		{{"chainmail", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x8D949D, MaterialType::Metallic, PatternType::Scales, 0.4f)); Shirt(k, -0.20f, 0.63f, -0.26f, 0.022f, 0.034f, 0.012f); k.Use(Metal(0xB9A15A)).Hoop({0, -0.20f, 0}, 0.285f, 0.158f, 0.010f, {}, 32); }},
		{{"samurai_armor", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Use(Flat(0x7C2230, MaterialType::Plastic)); for (int i = 0; i < 5; ++i) k.Wrap(0.08f + 0.095f * float(i), 0.185f + 0.095f * float(i), 0.040f, 0.026f, 0.012f, 2, 28); k.Use(Flat(0x24242B, MaterialType::Metallic)); k.Around(7, 0.275f, 0.18f, -0.06f, [](Kit &q, const V &p, float a) { q.Pad(p, {0.12f, 0.22f, 0.02f}, {8, -a, 0}); }); k.Use(Metal(0xD6AF45)).Hoop({0, 0.075f, 0}, 0.272f, 0.172f, 0.012f, {}, 32, 1.8f); }},
		{{"tabard", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Soft(0.2f).Use(Role("primary")).Pad({0, 0.17f, -0.180f}, {0.34f, 0.92f, 0.016f}, {}, 9.f).Pad({0, 0.17f, 0.180f}, {0.34f, 0.92f, 0.016f}, {}, 9.f); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.135f, 0.655f, 0}, {0.075f, 0.016f, 0.37f}); k.Use(Role("accent")).Plate({{-0.07f, 0.09f}, {-0.07f, -0.02f}, {0, -0.10f}, {0.07f, -0.02f}, {0.07f, 0.09f}}, 0.012f, {0, 0.38f, -0.194f}); }},
		{{"cardigan", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x5E7F6B)); Shirt(k, -0.10f, 0.61f, -0.56f, 0.026f, 0.028f, 0.014f); k.Cut([](const V &p) { return !(p.z < 0.f && std::fabs(p.x) < 0.03f + std::max(0.f, p.y - 0.30f) * 0.25f); }); k.Use(Flat(0xE8D9B8)); Buttons(k, 4, -0.03f, 0.26f, -0.172f, 0.014f, 0.045f); }},
		{{"life_jacket", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Use(Shiny(0xF26A21)); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.115f, 0.32f, -0.200f}, {0.19f, 0.50f, 0.09f}); k.Pad({0, 0.34f, 0.195f}, {0.42f, 0.50f, 0.08f}); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.15f, 0.655f, 0}, {0.09f, 0.035f, 0.40f}); k.Use(Flat(0x26262C)).Hoop({0, 0.22f, 0}, 0.262f, 0.245f, 0.008f, {}, 32, 3.f).Hoop({0, 0.42f, 0}, 0.262f, 0.245f, 0.008f, {}, 32, 3.f).Use(Shiny(0xE8EAED)).Pad({0, 0.22f, -0.255f}, {0.05f, 0.035f, 0.02f}).Pad({0, 0.42f, -0.255f}, {0.05f, 0.035f, 0.02f}); }},
		{{"tailcoat", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0x1B1C24)); Shirt(k, 0.05f, 0.63f, -0.56f, 0.028f, 0.022f, 0.014f); k.Cut([](const V &p) { return !(p.z < 0.f && std::fabs(p.x) < 0.05f + std::max(0.f, p.y - 0.10f) * 0.14f); }); for (const float s : {-1.f, 1.f}) k.Plate({{s * 0.01f, 0.f}, {s * 0.20f, 0.f}, {s * 0.12f, -0.42f}, {s * 0.03f, -0.46f}}, 0.014f, {0, 0.08f, 0.172f}); k.Use(Metal(0xD9BE6B)); for (const float s : {-1.f, 1.f}) Buttons(k, 3, 0.16f, 0.40f, -0.176f, 0.012f, s * 0.12f); }},
		{{"apron", G::Torso, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Soft(0.15f).Use(Flat(0xF1E9DA)).Plate({{-0.12f, 0.50f}, {-0.13f, 0.18f}, {-0.24f, 0.12f}, {-0.24f, -0.34f}, {0.24f, -0.34f}, {0.24f, 0.12f}, {0.13f, 0.18f}, {0.12f, 0.50f}}, 0.014f, {0, 0, -0.172f}).Hoop({0, 0.10f, 0}, 0.252f, 0.166f, 0.008f, {}, 32, 2.f).Use(Role("accent")).Pad({0, -0.08f, -0.188f}, {0.22f, 0.13f, 0.014f}); for (const float s : {-1.f, 1.f}) k.Tube({{s * 0.11f, 0.49f, -0.17f}, {s * 0.145f, 0.605f, -0.125f}, {s * 0.175f, 0.648f, 0}, {s * 0.12f, 0.61f, 0.115f}, {0, 0.585f, 0.130f}}, {0.009f}); }},
		{{"summer_dress", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0xF7D25C, MaterialType::Fabric, PatternType::Spots, 0.7f, 0.f, 0xFFFFFF)); Shirt(k, 0.04f, 0.56f, 1.f, 0.014f); k.piece.limbs |= kOnLegs; k.Pleats(Skirt(0.10f, -0.42f, 0.13f), 14, 0.012f); for (const float s : {-1.f, 1.f}) k.Tube({{s * 0.10f, 0.545f, -0.145f}, {s * 0.115f, 0.65f, -0.03f}, {s * 0.105f, 0.56f, 0.145f}}, {0.014f}); k.Use(Flat(0xFFFFFF)).Hoop({0, 0.10f, 0}, 0.255f, 0.150f, 0.012f, {}, 32, 1.8f); }},
		{{"ball_gown", G::Torso, C}, [=](Kit &k) { k.Use(Role("primary")); Shirt(k, 0.04f, 0.50f, 1.f, 0.015f); k.piece.limbs |= kOnLegs; k.Pleats({{-0.62f, 0.60f, 0.56f, 2.f}, {-0.48f, 0.57f, 0.52f, 2.f}, {-0.32f, 0.51f, 0.45f, 2.f}, {-0.16f, 0.43f, 0.35f, 2.1f}, {-0.02f, 0.33f, 0.24f, 2.2f}, {0.10f, 0.248f, 0.142f, 2.5f}}, 16, 0.024f, 0.012f, 64); k.Use(Role("accent")).Hoop({0, 0.10f, 0}, 0.256f, 0.152f, 0.016f, {}, 32, 1.6f).Hoop({0, 0.50f, 0}, 0.255f, 0.150f, 0.020f); }},
		{{"toga", G::Torso, C}, [=](Kit &k) { k.Use(Flat(0xF6F2E8)); Shirt(k, -0.02f, 0.60f, 1.f, 0.022f); k.piece.limbs |= kOnLegs; k.Pleats(Skirt(0.06f, -0.52f, 0.06f), 12, 0.012f); k.Use(Flat(0x9A2F4B)).Tube({{-0.20f, 0.62f, 0.f}, {-0.13f, 0.52f, -0.17f}, {0.05f, 0.30f, -0.185f}, {0.24f, 0.10f, -0.10f}, {0.255f, 0.05f, 0.06f}, {0.05f, 0.28f, 0.185f}, {-0.13f, 0.52f, 0.17f}, {-0.20f, 0.62f, 0.f}}, {0.035f}, 8); }},
		// ── Bras ──
		{{"mittens", G::Arms, C}, [=](Kit &k) { k.On(BodyAnchor::ArmRight, PieceFit::Fitted, Bit(BodyAnchor::ArmRight)).Pair().Use(Role("accent")).Pouch({{-0.645f, 0.05f, 0.07f}, {-0.625f, 0.085f, 0.115f, 2.8f}, {-0.56f, 0.100f, 0.128f, 2.8f}, {-0.48f, 0.098f, 0.120f, 2.8f}, {-0.41f, 0.106f, 0.116f, 2.6f}}).Ball({-0.085f, -0.53f, -0.115f}, {0.035f, 0.065f, 0.04f}, 12, {0, 0, 20}).Use(Flat(0xFAF7F0)).Wrap(-0.425f, -0.375f, 0.030f, 0.030f, 0.014f, 3); }},
		{{"boxing_gloves", G::Arms, C}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Pair().Use(Shiny(0xC9262B)).Pouch({{-0.695f, 0.06f, 0.08f, 2.2f}, {-0.675f, 0.105f, 0.135f, 2.2f}, {-0.63f, 0.130f, 0.175f, 2.3f}, {-0.56f, 0.133f, 0.185f, 2.3f}, {-0.49f, 0.120f, 0.160f, 2.3f}, {-0.44f, 0.110f, 0.125f, 2.4f}}, 0.012f, 24).Ball({-0.085f, -0.53f, -0.155f}, {0.045f, 0.08f, 0.05f}, 12).Use(Flat(0xF1EEE8)).Wrap(-0.455f, -0.34f, 0.028f, 0.022f, 0.014f, 2); }},
		{{"elbow_pads", G::Arms, A}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Pair().Use(Flat(0x2A2C35)).Wrap(-0.36f, -0.20f, 0.012f, 0.012f, 0.01f, 3).Use(Shiny(0xE4572E)).Ball({0, -0.28f, 0.115f}, {0.075f, 0.075f, 0.045f}); }},
		{{"opera_gloves", G::Arms, C}, [=](Kit &k) { k.On(BodyAnchor::ArmRight, PieceFit::Fitted, Bit(BodyAnchor::ArmRight)).Pair().Use(Flat(0xF5F1EA)).Wrap(-0.60f, -0.12f, 0.012f, 0.014f, 0.008f, 10).Hoop({0, -0.12f, 0}, 0.128f, 0.128f, 0.010f); }},
		{{"wrist_watch", G::Arms, A}, [=](Kit &k) { k.On(BodyAnchor::ArmLeft).Use(Role("leather")).Wrap(-0.50f, -0.455f, 0.012f, 0.012f, 0.012f, 2).Use(Metal(0xD9B65A)).Rod({-0.130f, -0.478f, 0}, 0.045f, 0.026f, {0, 0, 90}, 20).Use(Flat(0xF8F8F4, MaterialType::Emissive, PatternType::None, 0.4f, 0.3f)).Rod({-0.145f, -0.478f, 0}, 0.036f, 0.008f, {0, 0, 90}, 20); }},
		{{"bangles", G::Arms, A}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Pair().Use(Metal(0xE8C04E)).Hoop({0, -0.42f, 0}, 0.128f, 0.128f, 0.011f).Hoop({0, -0.485f, 0}, 0.128f, 0.128f, 0.011f, {4, 0, 0}).Use(Flat(0x2DA8A0, MaterialType::Plastic)).Hoop({0, -0.452f, 0}, 0.128f, 0.128f, 0.011f, {-3, 0, 0}); }},
		{{"shoulder_pads", G::Arms, C}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Pair().Use(Role("metal")); for (int i = 0; i < 3; ++i) k.Cloth({{-0.14f - 0.07f * float(i), 0.158f, 0.178f - 0.008f * float(i), 2.4f, {0.036f, 0, 0}}, {-0.04f - 0.07f * float(i), 0.140f, 0.146f, 2.4f, {0.018f, 0, 0}}}, 0.010f, 20); Shell(k, {{-0.045f, 0.150f, 0.158f, 2.3f, {0.028f, 0, 0}}, {0.02f, 0.138f, 0.142f, 2.3f, {0.028f, 0, 0}}, {0.07f, 0.108f, 0.112f, 2.2f, {0.028f, 0, 0}}, {0.095f, 0.06f, 0.062f, 2.f, {0.028f, 0, 0}}}, 0.010f, 20); }},
		{{"spiked_pauldrons", G::Arms, C}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Pair().Use(Flat(0x2C2C34, MaterialType::Metallic)); Shell(k, {{-0.09f, 0.158f, 0.175f, 2.3f, {0.036f, 0, 0}}, {-0.01f, 0.155f, 0.168f, 2.3f, {0.036f, 0, 0}}, {0.055f, 0.130f, 0.140f, 2.2f, {0.034f, 0, 0}}, {0.10f, 0.085f, 0.09f, 2.f, {0.032f, 0, 0}}, {0.115f, 0.04f, 0.042f, 2.f, {0.032f, 0, 0}}}, 0.012f, 20); k.Use(Metal(0xC9CDD4)).Cone({0.06f, 0.17f, 0}, 0.035f, 0.15f, {0, 0, -22}, 10).Cone({0.14f, 0.09f, 0}, 0.032f, 0.14f, {0, 0, -58}, 10).Cone({0.03f, 0.13f, -0.12f}, 0.028f, 0.11f, {-48, 0, 0}, 10).Cone({0.03f, 0.13f, 0.12f}, 0.028f, 0.11f, {48, 0, 0}, 10); }},
		{{"arm_warmers", G::Arms, C}, [=](Kit &k) { k.On(BodyAnchor::ArmRight, PieceFit::Fitted, Bit(BodyAnchor::ArmRight)).Pair().Use(Flat(0x6A4C93, MaterialType::Fabric, PatternType::Stripes)).Wrap(-0.55f, -0.18f, 0.020f, 0.014f, 0.01f, 8); }},
		{{"buckler", G::Arms, A}, [=](Kit &k) { k.On(BodyAnchor::ArmLeft).Use(Flat(0x7B5232, MaterialType::Matte)).Rod({-0.17f, -0.40f, 0}, 0.20f, 0.030f, {0, 0, 90}, 28).Use(Metal(0xA9AFB8)).Hoop({-0.17f, -0.40f, 0}, 0.20f, 0.20f, 0.018f, {0, 0, 90}, 32).Ball({-0.185f, -0.40f, 0}, {0.045f, 0.06f, 0.06f}).Around(8, 1.f, 1.f, 0.f, [](Kit &q, const V &p, float) { q.Ball({-0.188f, -0.40f + p.x * 0.145f, p.z * 0.145f}, V(0.012f), 8); }); }},
		// ── Taille ──
		{{"fanny_pack", G::Waist, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0x24252D)).Hoop({0, 0.07f, 0}, 0.248f, 0.142f, 0.010f, {}, 32, 2.6f).Use(Shiny(0xE94F9B)).Pad({0.03f, 0.06f, -0.195f}, {0.25f, 0.13f, 0.09f}).Use(Flat(0xF6E94B)).Box({0.03f, 0.085f, -0.242f}, {0.20f, 0.010f, 0.008f}); }},
		{{"champion_belt", G::Waist, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0x1F1A1A, MaterialType::Plastic)).Hoop({0, 0.09f, 0}, 0.248f, 0.143f, 0.013f, {}, 32, 4.f).Use(Metal(0xE7B93C)).Ball({0, 0.09f, -0.165f}, {0.13f, 0.095f, 0.022f}, 20).Ball({-0.18f, 0.09f, -0.135f}, {0.05f, 0.05f, 0.02f}, 14, {0, 30, 0}).Ball({0.18f, 0.09f, -0.135f}, {0.05f, 0.05f, 0.02f}, 14, {0, -30, 0}).Use(Flat(0xC4283A, MaterialType::Glass)).Ball({0, 0.09f, -0.185f}, {0.034f, 0.034f, 0.016f}); }},
		{{"obi", G::Waist, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, kOnTorso).Margin(0.02f).Use(Role("accent")).Wrap(0.11f, 0.30f, 0.032f, 0.030f, 0.012f, 4, 28).Use(Role("secondary")).Hoop({0, 0.205f, 0}, 0.245f, 0.160f, 0.010f, {}, 32).Pad({0, 0.23f, 0.205f}, {0.26f, 0.20f, 0.07f}); }},
		{{"chain_belt", G::Waist, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Metal(0xC5CAD1)); int n = 0; k.Around(26, 0.258f, 0.150f, 0.06f, [&](Kit &q, const V &p, float a) { q.Hoop(p, 0.030f, 0.020f, 0.006f, {n++ % 2 ? 90.f : 20.f, -a, 0}, 10); }); k.Tube({{0.18f, 0.05f, -0.135f}, {0.21f, -0.10f, -0.17f}, {0.26f, -0.04f, -0.06f}}, {0.007f}); }},
		{{"grass_skirt", G::Waist, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Soft(0.35f).Use(Flat(0x9FB04A)).Use(Flat(0xC7B35A)); int n = 0; k.Around(34, 0.262f, 0.160f, 0.05f, [&](Kit &q, const V &p, float) { const V out{p.x * 0.22f, 0, p.z * 0.30f}; q.Pick(n++ % 2).Tube({p, p + out * 0.6f + V{0, -0.18f, 0}, p + out + V{0, -0.40f, 0}}, {0.024f, 0.020f, 0.006f}, 5); }); k.Use(Flat(0x7A5A2E)).Hoop({0, 0.055f, 0}, 0.262f, 0.160f, 0.016f, {}, 32); }},
		{{"tutu", G::Waist, C}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0xF8BBD5)); for (int i = 0; i < 3; ++i) k.Pleats({{-0.065f - 0.035f * float(i), 0.46f - 0.03f * float(i), 0.40f - 0.03f * float(i), 2.f}, {-0.045f - 0.022f * float(i), 0.33f, 0.26f, 2.f}, {0.05f - 0.012f * float(i), 0.262f, 0.160f, 2.2f}}, 20, 0.020f, 0.008f, 80); k.Use(Flat(0xF18FB9)).Hoop({0, 0.055f, 0}, 0.255f, 0.150f, 0.016f, {}, 32, 1.6f); }},
		// ── Jambes ──
		{{"jeans", G::Legs, C}, [=](Kit &k) { k.Use(Flat(0x3F5F92)); Trousers(k, -0.62f, 0.014f, 0.016f); k.Use(Flat(0xD8A24A)).Box({0, 0.075f, -0.155f}, {0.022f, 0.022f, 0.01f}); k.Use(Flat(0x34507C)); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.12f, -0.02f, 0.158f}, {0.10f, 0.11f, 0.014f}); }},
		{{"cargo_pants", G::Legs, C}, [=](Kit &k) { k.Use(Flat(0x6D6A4B, MaterialType::Fabric, PatternType::Camo)); Trousers(k, -0.60f, 0.028f, 0.030f); k.Use(Flat(0x59563C)); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.295f, -0.26f, 0}, {0.05f, 0.16f, 0.13f}).Box({s * 0.322f, -0.195f, 0}, {0.008f, 0.03f, 0.13f}); }},
		{{"bell_bottoms", G::Legs, C}, [=](Kit &k) { k.Use(Flat(0x7A3FA0)); k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Wrap(-0.001f, 0.10f, 0.016f, 0.013f, 0.01f, 3, 24); k.Both(kLeg, [](Kit &s) { s.Cloth({{-0.645f, 0.205f, 0.215f, 2.2f}, {-0.52f, 0.165f, 0.170f, 2.3f}, {-0.36f, 0.130f, 0.130f, 2.6f}, {-0.18f, 0.137f, 0.137f, 2.8f}, {0.02f, 0.141f, 0.141f, 3.f}}, 0.01f, 20); }); }},
		{{"kilt", G::Legs, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Soft(0.15f).Use(Flat(0xA32A32, MaterialType::Fabric, PatternType::Checker, 0.7f, 0.f, 0x24402F)).Pleats(Skirt(0.10f, -0.36f, 0.055f), 22, 0.010f, 0.012f, 88).Use(Role("leather")).Hoop({0, 0.095f, 0}, 0.272f, 0.160f, 0.012f, {}, 32, 2.f).Ball({0, -0.07f, -0.215f}, {0.06f, 0.075f, 0.025f}, 14); }},
		{{"pleated_skirt", G::Legs, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Soft(0.3f).Use(Role("primary")).Pleats(Skirt(0.10f, -0.25f, 0.12f), 18, 0.016f, 0.01f, 72).Use(Role("secondary")).Hoop({0, 0.10f, 0}, 0.268f, 0.156f, 0.012f, {}, 32, 2.f); }},
		{{"maxi_skirt", G::Legs, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Soft(0.25f).Use(Flat(0x2E8C83)).Pleats(Skirt(0.10f, -0.62f, 0.17f), 12, 0.018f, 0.01f, 60); }},
		{{"hakama", G::Legs, C}, [=](Kit &k) { k.On(BodyAnchor::Torso, PieceFit::Fitted, uint8_t(kOnTorso | kOnLegs)).Use(Flat(0x2B3558)).Wrap(-0.001f, 0.14f, 0.032f, 0.022f, 0.012f, 3, 24); k.Both(kLeg, [](Kit &s) { s.Pleats({{-0.62f, 0.215f, 0.245f, 2.6f}, {-0.42f, 0.19f, 0.215f, 2.6f}, {-0.20f, 0.165f, 0.185f, 2.7f}, {0.02f, 0.150f, 0.160f, 2.8f}}, 8, 0.012f, 0.01f, 40); }); k.Use(Flat(0xE8E2D2)).Hoop({0, 0.13f, 0}, 0.262f, 0.160f, 0.011f, {}, 32, 2.4f).Box({0, 0.10f, -0.185f}, {0.03f, 0.15f, 0.014f}, {0, 0, 14}).Box({0, 0.10f, -0.185f}, {0.03f, 0.15f, 0.014f}, {0, 0, -14}); }},
		{{"knee_pads", G::Legs, A}, [=](Kit &k) { k.On(BodyAnchor::LegRight).Pair().Use(Flat(0x2A2C35)).Wrap(-0.40f, -0.22f, 0.012f, 0.012f, 0.01f, 3).Use(Shiny(0xE4572E)).Ball({0, -0.31f, -0.125f}, {0.085f, 0.085f, 0.045f}); }},
		{{"striped_stockings", G::Legs, C}, [=](Kit &k) { k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair().Use(Flat(0xF2F0EA, MaterialType::Fabric, PatternType::Stripes, 0.7f, 0.f, 0x2B2B33)).Wrap(-0.54f, -0.14f, 0.010f, 0.012f, 0.008f, 10).Pouch(FootLevels(0.007f, 0.f), 0.006f).Use(Role("accent")).Hoop({0, -0.14f, 0}, 0.135f, 0.135f, 0.010f, {}, 24, 1.6f); }},
		{{"swim_trunks", G::Legs, C}, [=](Kit &k) { k.Use(Flat(0x23A6B8, MaterialType::Fabric, PatternType::Spots, 0.7f, 0.f, 0xF7D25C)); Trousers(k, -0.24f, 0.022f, 0.036f); k.Use(Flat(0xFFFFFF)); for (const float s : {-1.f, 1.f}) k.Tube({{0, 0.08f, -0.158f}, {s * 0.03f, 0.03f, -0.172f}, {s * 0.035f, -0.03f, -0.176f}}, {0.006f}, 6); }},
		{{"leg_warmers", G::Legs, C}, [=](Kit &k) { k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair().Use(Flat(0xF06A8A)).Puffs(-0.55f, -0.28f, 7, 0.010f, 0.022f, 0.008f, 20); }},
		{{"shin_guards", G::Legs, A}, [=](Kit &k) { k.On(BodyAnchor::LegRight).Pair().Use(Shiny(0xF0F2F4)).Wrap(-0.55f, -0.27f, 0.018f, 0.020f, 0.014f, 4, 24).Cut([](const V &p) { return p.z < -0.02f; }); k.Use(Flat(0x2A2C35)).Hoop({0, -0.34f, 0}, 0.136f, 0.136f, 0.008f, {}, 24, 2.f).Hoop({0, -0.48f, 0}, 0.132f, 0.132f, 0.008f, {}, 24, 2.f); }},
		// ── Pieds ──
		{{"bunny_slippers", G::Feet, C}, [=](Kit &k) { k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair().Use(Flat(0xF7E3EA)).Pouch(FootLevels(0.022f, 0.05f), 0.012f, 22).Ball({-0.045f, -0.52f, -0.17f}, {0.026f, 0.085f, 0.018f}, 10, {-25, 0, 10}).Ball({0.045f, -0.52f, -0.17f}, {0.026f, 0.085f, 0.018f}, 10, {-25, 0, -10}).Use(Flat(0x2A2024, MaterialType::Plastic)).Ball({-0.045f, -0.588f, -0.258f}, V(0.014f), 8).Ball({0.045f, -0.588f, -0.258f}, V(0.014f), 8).Use(Flat(0xF0719A)).Ball({0, -0.612f, -0.276f}, V(0.018f), 8); }},
		{{"rain_boots", G::Feet, C}, [=](Kit &k) { k.Use(Shiny(0xE8402F)); Shoe(k, -0.24f, 0.022f, 0.036f); k.Use(Flat(0x232323, MaterialType::Plastic)); Sole(k, 0.03f, 0.024f, 0.036f); k.Use(Flat(0xF7F5F0, MaterialType::Plastic)).Hoop({0, -0.24f, 0}, 0.136f, 0.142f, 0.012f, {}, 24, 1.6f); }},
		{{"roller_skates", G::Feet, C}, [=](Kit &k) { k.Use(Shiny(0xF4F5F7)); Shoe(k, -0.40f, 0.014f, 0.032f); k.Use(Role("accent")); for (const float z : {-0.14f, 0.08f}) for (const float x : {-0.065f, 0.065f}) k.Rod({x, -0.655f, z}, 0.036f, 0.04f, {0, 0, 90}, 16); k.Use(Metal(0xAEB4BC)).Box({0, -0.64f, -0.03f}, {0.09f, 0.02f, 0.30f}); }},
		{{"ice_skates", G::Feet, C}, [=](Kit &k) { k.Use(Shiny(0x20242E)); Shoe(k, -0.38f, 0.014f, 0.032f); k.Use(Metal(0xDDE4EC)).Box({0, -0.675f, -0.04f}, {0.012f, 0.055f, 0.36f}).Tube({{0, -0.69f, -0.21f}, {0, -0.67f, -0.25f}, {0, -0.62f, -0.245f}}, {0.008f}, 6); }},
		{{"wooden_clogs", G::Feet, C}, [=](Kit &k) { k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair().Use(Flat(0xD7A860, MaterialType::Matte)).Pouch(FootLevels(0.020f, 0.05f), 0.012f, 22).Cone({0, -0.585f, -0.275f}, 0.045f, 0.10f, {-50, 0, 0}); }},
		{{"ballet_shoes", G::Feet, C}, [=](Kit &k) { k.Use(Flat(0xF6B6C6)); Shoe(k, -0.55f, 0.008f, 0.018f); k.Hoop({0, -0.47f, 0}, 0.096f, 0.104f, 0.006f, {18, 0, 0}, 20).Hoop({0, -0.47f, 0}, 0.096f, 0.104f, 0.006f, {-18, 0, 0}, 20).Hoop({0, -0.40f, 0}, 0.104f, 0.112f, 0.007f, {}, 20); }},
		{{"cowboy_boots", G::Feet, C}, [=](Kit &k) { k.Use(Role("leather")); Shoe(k, -0.26f, 0.020f, 0.045f); k.Use(Flat(0x3A2415, MaterialType::Matte)); Sole(k, 0.024f, 0.020f, 0.045f); k.Box({0, -0.63f, 0.09f}, {0.16f, 0.05f, 0.09f}); k.Use(Metal(0xD6DAE0)).Plate(Star(0.045f, 0.02f, 6), 0.01f, {0, -0.55f, 0.20f}, {0, 90, 0}); }},
		{{"platform_boots", G::Feet, C}, [=](Kit &k) { k.Use(Shiny(0x2A2030)); Shoe(k, -0.30f, 0.018f, 0.027f); k.Use(Glow(0xC04CFF)); Sole(k, 0.07f, 0.022f, 0.032f); k.Use(Metal(0xC9CDD4)); for (int i = 0; i < 3; ++i) k.Hoop({0, -0.50f + 0.075f * float(i), 0}, 0.120f, 0.126f, 0.008f, {}, 24, 1.8f); }},
		{{"swim_fins", G::Feet, C}, [=](Kit &k) { k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair().Use(Shiny(0x1FA3C9)).Pouch(FootLevels(0.014f, 0.02f), 0.01f, 22).Plate({{-0.08f, 0.f}, {-0.115f, 0.34f}, {-0.06f, 0.38f}, {0, 0.32f}, {0.06f, 0.38f}, {0.115f, 0.34f}, {0.08f, 0.f}}, 0.022f, {0, -0.632f, -0.17f}, {-84, 0, 0}); }},
		{{"ankle_socks", G::Feet, C}, [=](Kit &k) { k.On(BodyAnchor::LegRight, PieceFit::Fitted, Bit(BodyAnchor::LegRight)).Pair().Use(Flat(0xFBFBFA)).Pouch({FootLevels(0.007f, 0.f)[0], FootLevels(0.007f, 0.f)[1], FootLevels(0.007f, 0.f)[2], FootLevels(0.007f, 0.f)[3], FootLevels(0.007f, 0.f)[4], k.Section(-0.50f, 0.009f), k.Section(-0.46f, 0.010f)}, 0.006f).Use(Role("accent")).Hoop({0, -0.47f, 0.004f}, 0.100f, 0.105f, 0.009f, {}, 24, 1.6f); }},
		{{"snowshoes", G::Feet, A}, [=](Kit &k) { k.On(BodyAnchor::LegRight).Pair().Use(Flat(0x9A6B3D, MaterialType::Matte)).Hoop({0, -0.655f, -0.04f}, 0.155f, 0.31f, 0.014f, {}, 32); for (int i = 0; i < 5; ++i) k.Box({0, -0.655f, -0.22f + 0.09f * float(i)}, {i == 0 || i == 4 ? 0.23f : 0.29f, 0.010f, 0.012f}); k.Use(Role("leather")).Hoop({0, -0.61f, -0.02f}, 0.136f, 0.150f, 0.010f, {}, 24, 2.f); }},
		// ── Dos ──
		{{"butterfly_wings", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Soft(0.12f).Use(Flat(0xF08A24)).Use(Flat(0x1D1A22)); for (const float s : {-1.f, 1.f}) { const std::vector<std::array<float, 2>> up{{0, 0}, {s * 0.16f, 0.26f}, {s * 0.42f, 0.44f}, {s * 0.62f, 0.36f}, {s * 0.58f, 0.12f}, {s * 0.34f, -0.02f}}, low{{0, 0}, {s * 0.34f, -0.04f}, {s * 0.47f, -0.18f}, {s * 0.38f, -0.38f}, {s * 0.20f, -0.36f}, {s * 0.06f, -0.16f}}; const V at{s * 0.02f, 0.42f, 0.19f}, turn{0, s * -16.f, 0}; for (const auto &o : {up, low}) { V mid; for (const auto &p : o) mid = mid + V{p[0], p[1], 0} * (1.f / float(o.size())); auto small = o; for (auto &p : small) p = {mid.x + (p[0] - mid.x) * 0.78f, mid.y + (p[1] - mid.y) * 0.78f}; k.Pick(1).Plate(o, 0.012f, at, turn).Pick(0).Plate(small, 0.020f, at, turn); } } k.Pick(1).Ball({0, 0.38f, 0.17f}, {0.025f, 0.17f, 0.025f}); }},
		{{"school_bag", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Flat(0xB8342E, MaterialType::Plastic)).Pad({0, 0.30f, 0.235f}, {0.38f, 0.42f, 0.18f}).Pad({0, 0.40f, 0.27f}, {0.39f, 0.24f, 0.17f}).Use(Metal(0xE6C35C)).Pad({-0.09f, 0.28f, 0.355f}, {0.035f, 0.05f, 0.02f}).Pad({0.09f, 0.28f, 0.355f}, {0.035f, 0.05f, 0.02f}).Use(Role("leather")); for (const float s : {-1.f, 1.f}) k.Tube({{s * 0.13f, 0.50f, 0.15f}, {s * 0.145f, 0.66f, 0.05f}, {s * 0.15f, 0.61f, -0.13f}, {s * 0.155f, 0.40f, -0.165f}, {s * 0.20f, 0.18f, -0.13f}, {s * 0.24f, 0.12f, 0.05f}, {s * 0.16f, 0.13f, 0.15f}}, {0.018f}, 8); }},
		{{"guitar_case", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Flat(0x23202A, MaterialType::Plastic)).Solid({{-0.30f, 0.12f, 0.055f, 2.4f}, {-0.22f, 0.19f, 0.06f, 2.4f}, {-0.05f, 0.14f, 0.06f, 2.4f}, {0.08f, 0.155f, 0.06f, 2.4f}, {0.18f, 0.06f, 0.05f, 2.6f}, {0.50f, 0.05f, 0.045f, 2.8f}, {0.56f, 0.03f, 0.03f, 2.6f}}, 20, {0, 0.26f, 0.225f}, {0, 0, 18}).Use(Role("accent")).Plate(Star(0.055f, 0.024f), 0.012f, {0.04f, 0.10f, 0.290f}); }},
		{{"surfboard", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Flat(0x39B7D4, MaterialType::Plastic, PatternType::Stripes, 0.4f, 0.f, 0xF6F6F2)).Solid({{-0.62f, 0.05f, 0.012f, 2.f}, {-0.45f, 0.16f, 0.024f, 2.2f}, {-0.05f, 0.215f, 0.028f, 2.2f}, {0.35f, 0.19f, 0.026f, 2.2f}, {0.62f, 0.08f, 0.016f, 2.f}, {0.68f, 0.01f, 0.008f, 2.f}}, 20, {0, 0.24f, 0.300f}, {0, 0, -14}).Use(Shiny(0xF6F6F2)).Plate({{0, 0}, {0.05f, -0.08f}, {-0.03f, -0.09f}}, 0.012f, {-0.10f, -0.17f, 0.345f}, {0, 90, 0}); }},
		{{"parachute_pack", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Flat(0x4C5A34)).Pad({0, 0.32f, 0.225f}, {0.36f, 0.46f, 0.15f}).Pad({0, 0.32f, 0.285f}, {0.24f, 0.30f, 0.08f}).Use(Flat(0xE3692A)).Hoop({0.19f, 0.36f, -0.165f}, 0.035f, 0.035f, 0.008f, {90, 0, 0}, 14).Use(Flat(0x2B2F22)); for (const float s : {-1.f, 1.f}) k.Tube({{s * 0.14f, 0.52f, 0.15f}, {s * 0.15f, 0.66f, 0.05f}, {s * 0.155f, 0.60f, -0.135f}, {s * 0.17f, 0.35f, -0.165f}, {s * 0.22f, 0.12f, -0.12f}, {s * 0.23f, 0.10f, 0.08f}, {s * 0.15f, 0.14f, 0.16f}}, {0.020f}, 8); }},
		{{"scuba_tanks", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Metal(0xF0C22E)); for (const float s : {-1.f, 1.f}) k.Add(polymesh::MakePrimitive(polymesh::Primitive::Capsule), {s * 0.085f, 0.30f, 0.245f}, {}, {0.16f, 0.27f, 0.16f}); k.Use(Metal(0x9BA3AD)).Rod({0, 0.60f, 0.245f}, 0.018f, 0.18f, {0, 0, 90}).Ball({0, 0.62f, 0.245f}, V(0.03f), 10).Use(Flat(0x1C1D22, MaterialType::Plastic)).Hoop({0, 0.22f, 0.245f}, 0.172f, 0.090f, 0.010f, {}, 24, 1.8f).Hoop({0, 0.42f, 0.245f}, 0.172f, 0.090f, 0.010f, {}, 24, 1.8f).Tube({{0.03f, 0.62f, 0.24f}, {0.20f, 0.68f, 0.15f}, {0.28f, 0.68f, -0.02f}, {0.20f, 0.66f, -0.20f}}, {0.013f}, 8); }},
		{{"wind_up_key", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Metal(0xE0B344)).Rod({0, 0.36f, 0.24f}, 0.022f, 0.20f, {90, 0, 0}).Hoop({-0.085f, 0.36f, 0.35f}, 0.07f, 0.07f, 0.020f, {90, 0, 0}, 20).Hoop({0.085f, 0.36f, 0.35f}, 0.07f, 0.07f, 0.020f, {90, 0, 0}, 20).Rod({0, 0.36f, 0.150f}, 0.055f, 0.02f, {90, 0, 0}); }},
		{{"twin_katanas", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Flat(0x1D1F29, MaterialType::Plastic)).Use(Role("accent")).Use(Metal(0xD6B04A)); for (const float s : {-1.f, 1.f}) { const V turn{0, 0, s * 38.f}; const auto at = [&](float along) { return V{-std::sin(turn.z * kPi / 180.f) * along, 0.33f + std::cos(turn.z * kPi / 180.f) * along, 0.185f + (s > 0 ? 0.035f : 0.f)}; }; k.Pick(0).Rod(at(-0.12f), 0.019f, 0.66f, turn, 10).Pick(1).Rod(at(0.31f), 0.017f, 0.18f, turn, 10).Pick(2).Rod(at(0.215f), 0.040f, 0.014f, turn, 14); } }},
		{{"balloons", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Soft(0.2f).Use(Flat(0xEFEFEF)).Use(Shiny(0xE8443A)).Use(Shiny(0x3C86E0)).Use(Shiny(0xF5C330)); const std::array<V, 3> at{V{-0.17f, 1.05f, 0.44f}, V{0.16f, 1.10f, 0.48f}, V{0.f, 1.28f, 0.42f}}; for (size_t i = 0; i < 3; ++i) k.Pick(0).Tube({{0, 0.40f, 0.17f}, {at[i].x * 0.5f, 0.62f, 0.35f}, at[i] - V{0, 0.16f, 0}}, {0.004f}, 5).Pick(int(i) + 1).Ball(at[i], {0.125f, 0.15f, 0.125f}, 16).Cone(at[i] - V{0, 0.155f, 0}, 0.02f, 0.03f, {}, 8); }},
		{{"teddy_backpack", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Flat(0xA9743F, MaterialType::Fabric, PatternType::Fur)).Ball({0, 0.22f, 0.27f}, {0.15f, 0.16f, 0.12f}, 16).Ball({0, 0.46f, 0.27f}, {0.12f, 0.11f, 0.105f}, 16).Ball({-0.09f, 0.55f, 0.27f}, V(0.042f), 10).Ball({0.09f, 0.55f, 0.27f}, V(0.042f), 10).Ball({-0.15f, 0.28f, 0.29f}, {0.045f, 0.09f, 0.045f}, 10, {0, 0, -30}).Ball({0.15f, 0.28f, 0.29f}, {0.045f, 0.09f, 0.045f}, 10, {0, 0, 30}).Use(Flat(0xE4C59A)).Ball({0, 0.44f, 0.362f}, {0.05f, 0.04f, 0.03f}, 12).Ball({0, 0.22f, 0.352f}, {0.09f, 0.10f, 0.045f}, 12).Use(Flat(0x1E1712, MaterialType::Plastic)).Ball({-0.045f, 0.49f, 0.363f}, V(0.013f), 8).Ball({0.045f, 0.49f, 0.363f}, V(0.013f), 8).Ball({0, 0.455f, 0.392f}, V(0.014f), 8); }},
		{{"hang_glider", G::Back, A}, [=](Kit &k) { k.On(BodyAnchor::Back).Use(Role("primary")).Plate({{0, 0.42f}, {-0.86f, -0.10f}, {-0.42f, -0.06f}, {0, -0.16f}, {0.42f, -0.06f}, {0.86f, -0.10f}}, 0.014f, {0, 0.36f, 0.33f}, {12, 0, 0}).Use(Metal(0xB9C0C8)).Tube({{0, 0.76f, 0.40f}, {-0.86f, 0.25f, 0.31f}}, {0.010f}, 6).Tube({{0, 0.76f, 0.40f}, {0.86f, 0.25f, 0.31f}}, {0.010f}, 6).Rod({0, 0.36f, 0.23f}, 0.014f, 0.20f, {90, 0, 0}, 8); }},
		// ── Tenus, portés ──
		{{"umbrella", G::Held, A}, [=](Kit &k) { k.On(BodyAnchor::ArmLeft).Use(Metal(0x9AA1AB)).Rod({0, 0.145f, -0.20f}, 0.010f, 1.55f, {}, 8).Use(Role("accent")).Pleats({{0.76f, 0.50f, 0.50f, 2.f, {0, 0, -0.20f}}, {0.86f, 0.38f, 0.38f, 2.f, {0, 0, -0.20f}}, {0.92f, 0.20f, 0.20f, 2.f, {0, 0, -0.20f}}, {0.95f, 0.02f, 0.02f, 2.f, {0, 0, -0.20f}}}, 8, 0.02f, 0.008f, 40).Use(Flat(0x6B4426, MaterialType::Matte)).Tube({{0, -0.58f, -0.20f}, {0, -0.67f, -0.20f}, {0, -0.69f, -0.24f}, {0, -0.65f, -0.27f}}, {0.016f}, 8); }},
		{{"giant_lollipop", G::Held, A}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Use(Shiny(0xF7F3EA)).Rod({0, -0.40f, -0.21f}, 0.014f, 0.62f, {}, 8).Use(Shiny(0xF0569B)).Rod({0, 0.06f, -0.21f}, 0.17f, 0.04f, {90, 0, 0}, 28).Use(Shiny(0xFFFFFF)).Hoop({0, 0.06f, -0.232f}, 0.12f, 0.12f, 0.012f, {90, 0, 0}).Hoop({0, 0.06f, -0.232f}, 0.065f, 0.065f, 0.012f, {90, 0, 0}, 18); }},
		{{"camera", G::Held, A}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Flat(0x25262D, MaterialType::Plastic)).Pad({0, 0.30f, -0.205f}, {0.18f, 0.12f, 0.07f}).Rod({0, 0.295f, -0.26f}, 0.048f, 0.06f, {90, 0, 0}, 20).Use(Flat(0x7FB6E8, MaterialType::Glass)).Ball({0, 0.295f, -0.29f}, {0.038f, 0.038f, 0.012f}).Use(Role("leather")); for (const float s : {-1.f, 1.f}) k.Tube({{s * 0.085f, 0.34f, -0.20f}, {s * 0.125f, 0.53f, -0.165f}, {s * 0.15f, 0.605f, -0.130f}, {s * 0.18f, 0.650f, 0}, {s * 0.12f, 0.61f, 0.118f}, {0, 0.585f, 0.135f}}, {0.010f}, 6); }},
		{{"bouquet", G::Held, A}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Use(Flat(0xF3EFE4)).Cone({0, -0.55f, -0.21f}, 0.10f, 0.26f, {180, 0, 0}, 12).Use(Flat(0x3F8F4A)).Ball({0, -0.42f, -0.21f}, {0.10f, 0.05f, 0.10f}, 12).Use(Flat(0xE33E5A)).Use(Flat(0xF7C948)).Use(Flat(0xF6F2FA)); int n = 0; k.Around(6, 0.075f, 0.075f, -0.375f, [&](Kit &q, const V &p, float) { q.Pick(2 + n++ % 3).Ball(p + V{0, 0, -0.21f}, V(0.038f), 10); }); k.Pick(2).Ball({0, -0.345f, -0.21f}, V(0.042f), 10); }},
		{{"torch_lantern_staff", G::Held, A}, [=](Kit &k) { k.On(BodyAnchor::ArmLeft).Use(Flat(0x6A4527, MaterialType::Matte)).Rod({0, -0.18f, -0.20f}, 0.018f, 1.15f, {}, 8).Tube({{0, 0.39f, -0.20f}, {0, 0.47f, -0.24f}, {0, 0.44f, -0.31f}}, {0.014f}, 8).Use(Metal(0xB08D57)).Hoop({0, 0.39f, -0.31f}, 0.05f, 0.05f, 0.008f, {}, 14).Hoop({0, 0.28f, -0.31f}, 0.05f, 0.05f, 0.010f, {}, 14).Use(Glow(0xFFC45A)).Ball({0, 0.335f, -0.31f}, {0.040f, 0.050f, 0.040f}, 12); }},
		{{"head_frog", G::Held, A}, [=](Kit &k) { head(k).Use(Flat(0x62B34B, MaterialType::Plastic)).Ball({0, 0.575f, 0.f}, {0.105f, 0.065f, 0.115f}, 16).Ball({-0.05f, 0.64f, -0.055f}, V(0.036f), 12).Ball({0.05f, 0.64f, -0.055f}, V(0.036f), 12).Ball({-0.10f, 0.545f, -0.05f}, {0.035f, 0.025f, 0.06f}, 10).Ball({0.10f, 0.545f, -0.05f}, {0.035f, 0.025f, 0.06f}, 10).Use(Flat(0x141414, MaterialType::Plastic)).Ball({-0.05f, 0.645f, -0.084f}, V(0.016f), 8).Ball({0.05f, 0.645f, -0.084f}, V(0.016f), 8); }},
		// ── Coiffures ──
		{{"hair_buzz", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.008f, 0.36f, 0.20f); }},
		{{"hair_layered", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.025f); k.Around(15, 0.27f, 0.27f, 0.36f, [](Kit &q, const V &p, float a) { Lock(q, {p, p * 1.02f + V{0, -0.13f, 0}, V{p.x * 1.02f, p.y - 0.27f, p.z * 1.04f} + V{std::sin(a * 0.05f) * 0.02f, 0, 0}}, 0.062f); }, 60.f, 240.f); k.Around(5, 0.25f, 0.285f, 0.44f, [](Kit &q, const V &p, float) { Lock(q, {p, p + V{0.02f, -0.06f, -0.01f}, p + V{0.035f, -0.11f, 0}}, 0.055f); }, -42.f, 84.f); }},
		{{"hair_pigtails", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.02f); k.Soft(0.4f); for (const float s : {-1.f, 1.f}) Lock(k, {{s * 0.27f, 0.42f, 0.06f}, {s * 0.37f, 0.40f, 0.11f}, {s * 0.41f, 0.26f, 0.17f}, {s * 0.40f, 0.08f, 0.23f}, {s * 0.42f, -0.10f, 0.25f}}, 0.085f); k.Use(Role("accent")); for (const float s : {-1.f, 1.f}) k.Ball({s * 0.29f, 0.42f, 0.065f}, V(0.045f), 10); }},
		{{"hair_top_knot", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.012f, 0.37f, 0.16f); k.Ball({0, 0.60f, 0.05f}, {0.085f, 0.075f, 0.085f}).Use(Role("accent")).Hoop({0, 0.545f, 0.04f}, 0.055f, 0.055f, 0.014f, {}, 16); }},
		{{"hair_long_waves", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.028f); k.Soft(0.45f); k.Around(13, 0.27f, 0.27f, 0.36f, [](Kit &q, const V &p, float a) { std::vector<V> l; for (int i = 0; i < 7; ++i) { const float t = float(i) / 6.f; l.push_back({p.x * (1.f + 0.10f * t) + std::sin(t * 9.f + a) * 0.022f, p.y - 0.62f * t, std::max(p.z, 0.02f) + 0.03f + (p.z < 0.15f ? 0.30f : 0.09f) * t}); } Lock(q, l, 0.066f); }, 75.f, 210.f); }},
		{{"hair_spikes", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.02f, 0.36f, 0.16f); for (int r = 0; r < 3; ++r) k.Around(8 - r * 2, 0.21f - 0.07f * float(r), 0.21f - 0.07f * float(r), 0.46f + 0.05f * float(r), [r](Kit &q, const V &p, float) { const V out = V{p.x, 0.12f + 0.05f * float(r), p.z + 0.05f}.Normalized(); q.Tube({p - out * 0.05f, p + out * 0.08f, p + out * 0.19f}, {0.062f, 0.042f, 0.004f}, 7); }, 20.f * float(r)); }},
		{{"hair_pompadour", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.014f, 0.37f, 0.15f); k.Ball({0, 0.545f, -0.17f}, {0.20f, 0.10f, 0.15f}, 18).Ball({0, 0.53f, 0.02f}, {0.20f, 0.075f, 0.20f}, 16); }},
		{{"hair_side_braid", G::Hair, H}, [=](Kit &k) { k.Use(Role("hair")); Scalp(k, 0.02f); k.Soft(0.35f); for (int i = 0; i < 8; ++i) k.Ball({0.29f + (i % 2 ? 0.018f : -0.012f), 0.26f - 0.075f * float(i), -0.12f - 0.024f * float(std::min(i, 4))}, {0.052f - 0.003f * float(i), 0.052f, 0.05f}, 10); k.Use(Role("accent")).Hoop({0.29f, -0.30f, -0.216f}, 0.032f, 0.032f, 0.012f, {}, 14); }},
		// ── Corps ──
		{{"ears_pointed", G::Body, B}, [=](Kit &k) { head(k).Pair().Use(Role("skin")).Solid({{0, 0.055f, 0.022f}, {0.06f, 0.050f, 0.020f}, {0.16f, 0.022f, 0.012f}, {0.21f, 0.004f, 0.004f}}, 12, {0.235f, 0.22f, 0.f}, {0, 60, -52}); }},
		{{"ears_animal", G::Body, B}, [=](Kit &k) { head(k).Pair().Use(Role("hair")).Cone({0.15f, 0.575f, 0}, 0.085f, 0.18f, {0, 0, -12}, 12).Use(Flat(0xF1A7B5)).Cone({0.15f, 0.565f, -0.026f}, 0.055f, 0.13f, {0, 0, -12}, 12); }},
		{{"horns_ram", G::Body, B}, [=](Kit &k) { head(k).Pair().Use(Flat(0xCDBB98, MaterialType::Matte)); std::vector<V> p; std::vector<float> r; for (int i = 0; i <= 14; ++i) { const float t = float(i) / 14.f, a = t * 5.2f; p.push_back({0.22f + 0.13f * t, 0.42f + std::cos(a) * 0.11f * (1.f - 0.35f * t), std::sin(a) * 0.12f * (1.f - 0.35f * t)}); r.push_back(0.05f * (1.f - 0.85f * t)); } k.Tube(p, r, 10); }},
		{{"horn_unicorn", G::Body, B}, [=](Kit &k) { head(k).Use(Shiny(0xFBEFC8)); std::vector<Level> l; for (int i = 0; i <= 8; ++i) { const float t = float(i) / 8.f, w = 0.040f * (1.f - t) + (i % 2 ? 0.004f : 0.f); l.push_back({0.30f * t, w, w, 2.f}); } k.Solid(l, 12, {0, 0.42f, -0.235f}, {-38, 0, 0}); }},
		{{"antlers", G::Body, B}, [=](Kit &k) { head(k).Pair().Use(Flat(0x8A6A45, MaterialType::Matte)).Tube({{0.11f, 0.47f, 0}, {0.17f, 0.62f, 0.02f}, {0.28f, 0.72f, 0.04f}, {0.31f, 0.88f, 0.02f}}, {0.028f, 0.024f, 0.018f, 0.004f}, 8).Tube({{0.18f, 0.64f, 0.02f}, {0.20f, 0.72f, -0.07f}, {0.19f, 0.80f, -0.10f}}, {0.018f, 0.013f, 0.004f}, 8).Tube({{0.27f, 0.71f, 0.04f}, {0.37f, 0.75f, 0.03f}, {0.42f, 0.84f, 0.02f}}, {0.016f, 0.012f, 0.004f}, 8); }},
		{{"tail_devil", G::Body, B}, [=](Kit &k) { k.On(BodyAnchor::Torso).Soft(0.35f).Use(Role("skin")).Tube({{0, 0.04f, 0.10f}, {0, -0.04f, 0.24f}, {0.05f, -0.22f, 0.36f}, {0.02f, -0.38f, 0.46f}, {-0.03f, -0.30f, 0.60f}, {-0.02f, -0.14f, 0.66f}}, {0.035f, 0.030f, 0.026f, 0.022f, 0.018f, 0.012f}, 10).Use(Role("accent")).Plate({{0, 0.12f}, {-0.075f, 0}, {0, 0.025f}, {0.075f, 0}}, 0.022f, {-0.02f, -0.15f, 0.66f}); }},
		{{"muzzle", G::Body, B}, [=](Kit &k) { head(k).Use(Role("skin")).Ball({0, 0.15f, -0.265f}, {0.125f, 0.085f, 0.115f}, 18).Use(Flat(0x2A2023, MaterialType::Plastic)).Ball({0, 0.205f, -0.365f}, {0.038f, 0.026f, 0.022f}, 12); }},
		{{"round_belly", G::Body, B}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Role("skin")).Ball({0, 0.20f, -0.05f}, {0.23f, 0.20f, 0.19f}, 22); }},
		{{"strong_chest", G::Body, B}, [=](Kit &k) { k.On(BodyAnchor::Torso).Use(Role("skin")); for (const float s : {-1.f, 1.f}) k.Pad({s * 0.112f, 0.465f, -0.118f}, {0.215f, 0.170f, 0.085f}, {-6, 0, s * 5.f}, 3.2f); }},
		{{"strong_arms", G::Body, B}, [=](Kit &k) { k.On(BodyAnchor::ArmRight).Pair().Use(Role("skin")).Ball({0, -0.06f, 0}, {0.150f, 0.125f, 0.145f}, 18).Ball({0, -0.20f, -0.025f}, {0.125f, 0.13f, 0.125f}, 18).Ball({0, -0.41f, 0}, {0.118f, 0.13f, 0.118f}, 18); }},
		{{"hooves", G::Body, B}, [=](Kit &k) { k.On(BodyAnchor::LegRight).Pair().Use(Flat(0x3A2E28, MaterialType::Plastic)).Pouch(FootLevels(0.018f, 0.f), 0.01f).Use(Role("hair")).Hoop({0, -0.51f, 0}, 0.095f, 0.10f, 0.026f); }},
	};
	return kEntries;
}

} // namespace

const char *PieceGroupId(PieceGroup g) noexcept {
	static constexpr std::array<const char *, size_t(PieceGroup::Count)> kIds{"head", "face", "neck", "torso", "arms", "waist", "legs", "feet", "back", "held", "hair", "body"};
	return kIds[std::min(size_t(g), kIds.size() - 1)];
}

const std::vector<PieceTemplate> &PieceTemplates() {
	static const std::vector<PieceTemplate> kList = [] {
		std::vector<PieceTemplate> l;
		for (const Entry &e : Entries())
			l.push_back(e.about);
		for (const BodyAnchor a : {BodyAnchor::Head, BodyAnchor::Torso, BodyAnchor::ArmRight, BodyAnchor::ArmLeft, BodyAnchor::LegRight, BodyAnchor::LegLeft})
			l.push_back({std::string("body_") + BodyAnchorId(a), PieceGroup::Body, PieceKind::Body});
		return l;
	}();
	return kList;
}

const PieceTemplate *FindPieceTemplate(std::string_view id) {
	const auto it = std::ranges::find(PieceTemplates(), id, &PieceTemplate::id);
	return it == PieceTemplates().end() ? nullptr : &*it;
}

bool Suits(PieceTopic topic, std::string_view id, PieceGroup group) noexcept {
	const auto any = [id](std::initializer_list<std::string_view> list) { return std::ranges::find(list, id) != list.end(); };
	const bool ears = any({"ears_pointed", "ears_animal"}), horns = any({"horns_ram", "horn_unicorn", "antlers"}), wings = any({"butterfly_wings", "hang_glider"}), tail = id == "tail_devil";
	const bool eyes = any({"heart_glasses", "star_glasses", "vr_headset"});
	switch (topic) {
	case PieceTopic::Head: return group == PieceGroup::Head || id == "body_head";
	case PieceTopic::Eyes: return eyes;
	case PieceTopic::Features: return (group == PieceGroup::Face && !eyes) || id == "muzzle";
	case PieceTopic::Ears: return ears || id == "headphones";
	case PieceTopic::Horns: return horns || id == "tiara";
	case PieceTopic::Hair: return group == PieceGroup::Hair;
	case PieceTopic::Body: return any({"round_belly", "strong_arms", "strong_chest", "body_torso", "body_arm_right", "body_arm_left"});
	case PieceTopic::Chest: return any({"strong_chest", "corset", "crop_top", "tank_top", "body_torso"});
	case PieceTopic::Lower: return group == PieceGroup::Legs || group == PieceGroup::Feet || any({"hooves", "grass_skirt", "tutu", "body_leg_right", "body_leg_left"});
	case PieceTopic::Wings: return wings;
	case PieceTopic::Tail: return tail;
	case PieceTopic::Extras: return group == PieceGroup::Back && !wings;
	default: return false;
	}
}

PieceGroup GroupOf(const MeshPiece &piece) {
	if (const PieceTemplate *t = FindPieceTemplate(piece.source))
		return t->group;
	if (piece.kind == PieceKind::Hair)
		return PieceGroup::Hair;
	if (const PartDef *part = FindPart(piece.source))
		switch (part->slot) {
		case Slot::Face: return PieceGroup::Face;
		case Slot::Neck: return PieceGroup::Neck;
		case Slot::Belt: return PieceGroup::Waist;
		case Slot::Feet: return PieceGroup::Feet;
		default: break;
		}
	switch (piece.anchor) {
	case BodyAnchor::Head: return PieceGroup::Head;
	case BodyAnchor::Back: return PieceGroup::Back;
	case BodyAnchor::ArmRight:
	case BodyAnchor::ArmLeft: return PieceGroup::Arms;
	case BodyAnchor::LegRight:
	case BodyAnchor::LegLeft: return PieceGroup::Legs;
	default: return PieceGroup::Torso;
	}
}

std::optional<MeshPiece> MakePiece(const Appearance &look, std::string_view id) {
	for (const Entry &e : Entries())
		if (e.about.id == id) {
			Kit k;
			k.piece.kind = e.about.kind;
			e.make(k);
			MeshPiece p = k.Take();
			p.name = p.source = e.about.id;
			p.id = FreePieceId(look, id);
			return p;
		}
	if (id.starts_with("body_"))
		if (const auto anchor = ParseBodyAnchor(id.substr(5)))
			return PieceFromBody(look, *anchor);
	return PieceFromCatalog(look, id);
}

} // namespace voxelia::avatar
