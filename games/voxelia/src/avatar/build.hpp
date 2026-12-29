#pragma once
/**
 * @file build.hpp
 * @brief Outils internes de construction du personnage, communs à geometry.cpp, sculpt.cpp, attach.cpp et lower.cpp.
 *
 * Deux familles de volumes : les boîtes et troncs d'origine (`AddTaper`, `AddFrustum`…), et les
 * surfaces profilées (`AddGrid`, `AddLoft`) du style « sculpté ». Avec `Geom::soft`, les premiers
 * s'adoucissent d'eux-mêmes : arêtes biseautées et normales continues. Sans lui, les profils
 * redeviennent des boîtes : une même pièce convient aux deux styles.
 */
#include <functional>
#include <string_view>
#include <vector>

#include "voxelia/avatar/geometry.hpp"

namespace voxelia::avatar::build {

using voxel::AvatarPart;

inline constexpr float kPi = 3.14159265358979f;
inline constexpr int kLower = 6; // os du bas du corps : suit la racine, pas le buste
inline constexpr int kBodyOwner = 1;

/// Géométrie en cours : les réglages courants marquent chaque quadrilatère ajouté.
struct Geom : Geometry {
	struct Block { // volume opaque et rigide : cache les faces qu'il contient
		uint8_t bone;
		int owner;
		FVector3 min, max;
	};
	struct Cover { // vêtement ajusté : cache la surface du membre entre deux hauteurs
		uint8_t bone;
		int owner;
		float y0, y1, shell;
	};
	std::vector<Block> solids;
	std::vector<Cover> covers;
	std::vector<int> owners; // pièce de chaque quadrilatère
	int owner = 0; // 1 (`kBodyOwner`) : le corps, toujours construit en premier
	QuadGroup group = QuadGroup::Body;
	uint8_t detail = 0, face = 0;
	bool soft = false; // style sculpté
	int lod = 0;
	float lift = 0.f; // décalage propre au rang du calque : deux pièces ne partagent jamais un plan
	float stiffness = 0.6f, damping = 0.85f;
	std::vector<std::pair<float, int>> softChains; // phase → chaîne, pour la pièce en cours

	void Begin(QuadGroup g, float stiff = 0.6f, float damp = 0.85f) {
		++owner;
		group = g;
		detail = 0;
		face = 0;
		stiffness = stiff;
		damping = damp;
		softChains.clear();
	}
};

/// Os d'un quadrilatère : une partie du corps ou un os ajouté.
struct BoneId {
	uint8_t v;
	BoneId(AvatarPart p) : v(uint8_t(p)) {}
	explicit BoneId(int i) : v(uint8_t(i)) {}
};

// ── Peintures ────────────────────────────────────────────────────────────────

sdl3::Color Shade(sdl3::Color c, float f, uint8_t alpha = 0);
sdl3::Color MixCol(sdl3::Color a, sdl3::Color b, float t);
Paint MakePaint(const Appearance &a, std::string_view mainRole, std::string_view accentRole);
Paint Solid(sdl3::Color c, MaterialType mat = MaterialType::Matte, PatternType pat = PatternType::None, sdl3::Color alt = {0, 0, 0, 0}, float rough = 0.65f, float emit = 0.f);
Paint Glow(const Appearance &a, float emit = 2.f);
Paint HairPaint(const Face &f, float shade = 1.f);
Paint Tinted(Paint p, float shade);

// ── Volumes de base ──────────────────────────────────────────────────────────

Quad &AddQuad(Geom &g, BoneId bone, const std::array<FVector3, 4> &pts, const Paint &paint);
int SoftChain(Geom &g, BoneId bone, const FVector3 &top, const FVector3 &bottom, float phase);
void AddTaper(Geom &g, BoneId bone, FVector3 mn, FVector3 mx, float bottomX, float bottomZ, float topX, float topZ, const Paint &paint, float sway = 0.f,
			  uint8_t faceMask = 0x3F, float phase = 0.f);
void AddBoxC(Geom &g, BoneId bone, float x0, float y0, float z0, float x1, float y1, float z1, const Paint &paint, float sway = 0.f, uint8_t faceMask = 0x3F, float phase = 0.f);
void AddFrustum(Geom &g, BoneId bone, FVector3 a, FVector3 b, float ra, float rb, int sides, const Paint &paint, float squash = 1.f, float spin = 0.f, bool capA = true,
				bool capB = true);
void AddEllipsoid(Geom &g, BoneId bone, FVector3 c, FVector3 r, const Paint &paint, int sides = 10, int rings = 6, float from = -1.f, float to = 1.f);
void FrontPanel(Geom &g, BoneId part, float x0, float x1, float y0, float y1, float fz, const Paint &paint, float depth = 0.012f);
void AddFin(Geom &g, BoneId bone, FVector3 a, FVector3 b, FVector3 tip, float half, const Paint &paint);
void AddSail(Geom &g, BoneId bone, FVector3 a, FVector3 b, FVector3 c, FVector3 d, const Paint &paint);
void AddChamfer(Geom &g, BoneId bone, FVector3 mn, FVector3 mx, const Paint &paint, float cut = 0.28f);
int AddBone(Geom &g, AvatarPart source, int parent, FVector3 pivot, FVector3 gain, FVector3 rest = {});
void BuildHead(Geom &g, const Appearance &a, const RigGeom &rg);
FVector3 RotEuler(FVector3 v, const FVector3 &r);

/// Tube souple ou raide (queue, corne, tentacule, corps de serpent).
struct TubeStyle {
	int sides = 6;
	float stiffness = 0.5f, damping = 0.8f, wave = 0.f, waveSpeed = 2.f, phase = 0.f;
	float squash = 1.f;
	bool grounded = false, vertical = false, soft = true;
	int8_t keepOut = 0;
};
/// Tube le long de `pts` ; `paintAt(segment)` choisit la peinture de chaque anneau.
void AddTube(Geom &g, BoneId bone, const std::vector<FVector3> &pts, const std::vector<float> &radii, const TubeStyle &st, const std::function<Paint(int)> &paintAt);

// ── Parties ajoutées : oreilles, cornes, ailes, queues (attach.cpp) ──────────

/// Ligne médiane d'une partie ajoutée : ses accessoires s'y accrochent.
struct Guide {
	uint8_t bone = 0;
	int chain = -1;
	int side = 0; // +1 à droite, −1 à gauche, 0 au milieu
	std::vector<FVector3> pts;
	std::vector<float> radii;
	std::vector<FVector3> edge; // bord d'une partie plate (pavillon d'oreille) ; vide : partie ronde
	FVector3 out{0.f, 0.f, -1.f}; // côté visible
};
/// Nombre de segments selon le niveau de détail.
[[nodiscard]] inline int Fine(const Geom &g, int high, int mid, int low) noexcept { return g.lod == 0 ? high : g.lod == 1 ? mid : low; }
/// Courbe lisse qui passe par `points`, en `n` sommets.
[[nodiscard]] std::vector<FVector3> Curve(const std::vector<FVector3> &points, int n);
/// Lie au nœud `t` d'une chaîne tout ce qui a été ajouté depuis `first`.
void BindFrom(Geom &g, size_t first, int chain, float t);
void AddOrnaments(Geom &g, const Appearance &a, const std::vector<Ornament> &list, const std::vector<Guide> &guides);
/// Hauteur du crâne à l'abscisse `x` : cornes et oreilles restent posées sur une tête ronde.
[[nodiscard]] float HeadTop(const Appearance &a, const RigGeom &rg, float x);
/// Ailes d'un vêtement : une paire, sans réglage de place.
void AddWings(Geom &g, const RigGeom &rg, std::string_view style, const Paint &main, const Paint &accent, float size, float length, float spread, bool flaps, bool deployable);
/// Oreilles, cornes, ailes ou queue ; faux : un autre type d'appendice.
bool BuildAttachment(Geom &g, const Appearance &a, const Appendix &ap, const RigGeom &rg, const Paint &main, const Paint &accent);
void BuildFaceEars(Geom &g, const Appearance &a, const RigGeom &rg);

// ── Bas du corps (lower.cpp) ─────────────────────────────────────────────────

void BuildLowerBody(Geom &g, const Appearance &a, const RigGeom &rg);
/// Os et point d'attache d'une queue : au bas du dos, ou à la croupe.
struct TailRoot {
	int bone = int(AvatarPart::Body);
	FVector3 at{};
};
[[nodiscard]] TailRoot TailAt(const Appearance &a, const RigGeom &rg);

// ── Surfaces profilées ───────────────────────────────────────────────────────

struct GridStyle {
	bool closed = true;	  // la dernière colonne rejoint la première
	bool twoSided = false; // voile : un envers à `thickness`
	float thickness = 0.f;
	float shell = -1.f; // écart au membre : une pièce plus extérieure peut la cacher
	float sway = 0.f, phase = 0.f;
	int chain = -1;		 // chaîne imposée : `t` = ligne / (lignes − 1)
	bool flat = false;	 // facettes
};
/// Surface à `rows` × `cols` sommets, normales continues. Lignes vers le haut, colonnes de +Z vers +X.
void AddGrid(Geom &g, BoneId bone, int rows, int cols, const std::vector<FVector3> &points, const Paint &paint, const GridStyle &style = {});

/// Section d'un profil : superellipse d'exposant `e` (2 : ellipse, 4 : carré très arrondi).
struct Ring {
	float y = 0.f, hx = 0.f, hz = 0.f, cx = 0.f, cz = 0.f, e = 3.f;
};
[[nodiscard]] FVector3 RingPoint(const Ring &r, float angle);

struct LoftStyle {
	int sides = 0; // 0 : selon le niveau de détail
	bool capLow = true, capHigh = true;
	float shell = -1.f, sway = 0.f, phase = 0.f;
	float folds = 0.f; // plis du tissu, plus marqués en bas
	int foldCount = 8;
};
/// Volume lisse d'anneau en anneau, du bas vers le haut.
void AddLoft(Geom &g, BoneId bone, const std::vector<Ring> &rings, const Paint &paint, const LoftStyle &style = {});

/// Section du corps nu à la hauteur `y` (repère de l'os), boîte exacte dans les styles anguleux.
[[nodiscard]] Ring PartRing(const RigGeom &rg, AvatarPart part, float y);
/// Sections de `y0` à `y1`, élargies de `extra`, aux hauteurs clés du corps.
[[nodiscard]] std::vector<Ring> PartRings(const Geom &g, const RigGeom &rg, AvatarPart part, float y0, float y1, float extra);
/// Vêtement ajusté sur un membre, le buste ou la tête.
void AddShell(Geom &g, const RigGeom &rg, AvatarPart part, float y0, float y1, float extra, const Paint &paint);

// ── Style sculpté (sculpt.cpp) ───────────────────────────────────────────────

void SculptBody(Geom &g, const Appearance &a, const RigGeom &rg);
/// Un œil complet, paupières comprises ; faux : cette forme garde son tracé d'origine.
bool SculptEye(Geom &g, const Appearance &a, const RigGeom &rg, const ExpressionState &e, int side, float cx, float cy, float w, float h, float z, bool closed);
void SculptBrow(Geom &g, const RigGeom &rg, int side, float x, float y, float w, float tilt, float thick, float z, const Paint &paint);
void SculptNose(Geom &g, const Appearance &a, const RigGeom &rg, float y, float z);
void SculptMouth(Geom &g, const Appearance &a, const RigGeom &rg, MouthShape shape, float y, float w, float z);
bool SculptEar(Geom &g, const Appearance &a, const RigGeom &rg, int side, const Paint &skin);
void SculptBeard(Geom &g, const Appearance &a, const RigGeom &rg);
/// Trait du visage posé sur la courbure de la tête.
void DrapeFace(Geom &g, const RigGeom &rg, size_t first);
bool SculptHair(Geom &g, const Appearance &a, const RigGeom &rg);
/// Vêtement ou accessoire ; faux : la pièce garde sa construction en boîtes.
bool SculptPart(Geom &g, const Appearance &a, const AvatarLayer &l, const PartDef &def, const RigGeom &rg, float margin, float sway, float phase);
bool SculptSocket(Geom &g, const Appearance &a, const SocketAttachment &s, const RigGeom &rg);

} // namespace voxelia::avatar::build
