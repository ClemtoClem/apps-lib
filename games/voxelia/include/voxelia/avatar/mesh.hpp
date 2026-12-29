#pragma once
/**
 * @file mesh.hpp
 * @brief Maillage cuit d'un personnage, partagé par l'aperçu du Studio et par le jeu.
 *
 * `AvatarModel` est immuable et commun à tous les personnages identiques (`AppearanceHash`) :
 * trois niveaux de détail, un seul atlas 512×512 et les os. `AvatarInstance` garde ce qui
 * change pour un joueur : chaînes souples, expression, ailes. Un personnage tient en deux
 * dessins : opaque (émissif compris) puis verre.
 *
 * Le code de matière et la lumière ambiante voyagent dans la longueur de la normale (`PackSurface`) : le
 * shader des modèles ne les lit que quand `tint.a` ≥ 2 (`StyleTint`), les autres modèles n'en savent rien.
 */
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <voxel/model.hpp>

#include "voxelia/avatar/geometry.hpp"

namespace voxelia::avatar {

/// Matière lue par le shader (`model.frag`) et par l'aperçu.
enum class SurfaceCode : uint8_t { Matte, Plastic, Metallic, Fabric, Stone, GlowSoft, Glow, GlowStrong, Glass, Outline, Skin, Hair, Leather, Count };

/// Longueur d'une normale : code entier et ombre ambiante (0 : creux, 1 : à découvert). `model.vert` fait l'inverse.
[[nodiscard]] inline float PackSurface(SurfaceCode code, float ao) noexcept { return float(code) + 0.55f + 0.9f * (ao < 0.f ? 0.f : ao > 1.f ? 1.f : ao); }

struct BakedQuad {
	std::array<FVector3, 4> p;
	std::array<FVector3, 4> out{}; // direction lissée : contour
	std::array<FVector3, 4> vn{};  // normale de chaque coin
	std::array<float, 4> ao{1.f, 1.f, 1.f, 1.f};
	FVector3 n; // normale de la face
	std::array<float, 8> uv{};
	std::array<float, 4> t{};
	float gain = 0.f;
	int16_t chain = -1;
	uint8_t bone = 0;
	SurfaceCode code = SurfaceCode::Matte;
	bool triangle = false;
	bool firstPerson = true; // reste visible quand la caméra est dans la tête
};

struct BakedMesh {
	std::vector<BakedQuad> quads; // opaques, puis verre à partir de `glass`
	size_t glass = 0;
	std::vector<Bone> bones;
	std::vector<Chain> chains;
	int triangles = 0;
};

/// Lueur d'un personnage : au plus `BudgetLimits::maxEmitters` éclairent le décor.
struct AvatarLight {
	uint8_t bone = 0;
	FVector3 at{};
	FVector3 color{1.f, 1.f, 1.f};
	float strength = 0.f;
};

/// Ce qu'un modèle doit contenir : tout pour le jeu, une vue partielle pour le Studio.
struct ModelScope {
	bool hideBody = false; // sculpture : les calques seuls
	std::string onlyPart, onlySocket; // vignette d'une pièce
	int lods = 3;
	[[nodiscard]] bool Whole() const noexcept { return !hideBody && onlyPart.empty() && onlySocket.empty(); }
};

class AvatarModel {
public:
	static constexpr int kAtlas = 512;
	static constexpr int kLods = 3;

	/// `skin` : image 64×64 RGBA, employée quand `appearance.wearSkin`.
	AvatarModel(const Appearance &appearance, std::span<const uint8_t> skin, uint64_t hash, const ModelScope &scope = {});

	[[nodiscard]] const Appearance &Look() const noexcept { return m_look; }
	[[nodiscard]] const RigGeom &Rig() const noexcept { return m_rig; }
	[[nodiscard]] uint64_t Hash() const noexcept { return m_hash; }
	[[nodiscard]] const BakedMesh &Mesh(int lod) const noexcept { return m_lods[size_t(lod < 0 ? 0 : lod >= m_built ? m_built - 1 : lod)]; }
	[[nodiscard]] std::span<const uint8_t> Atlas() const noexcept { return m_atlas; }
	[[nodiscard]] const std::vector<AvatarLight> &Lights() const noexcept { return m_lights; }
	[[nodiscard]] int Tiles() const noexcept { return int(m_tiles.size()); }
	/// Visage seul pour une expression ; ses couleurs sont déjà dans l'atlas.
	[[nodiscard]] std::vector<BakedQuad> Face(const ExpressionState &expression) const;

private:
	struct Tile {
		uint16_t x = 0, y = 0;
		bool mini = false;
	};
	[[nodiscard]] const Tile &TileFor(const Paint &paint, uint8_t dirt, bool mini);
	[[nodiscard]] const Tile *FindTile(const Paint &paint, uint8_t dirt) const;
	void PaintTile(const Tile &tile, const Paint &paint, uint8_t dirt);
	[[nodiscard]] uint8_t DirtOf(const Quad &q, const FVector3 &normal) const;
	[[nodiscard]] BakedQuad BakeQuad(const Quad &q, const Tile &tile, const FVector3 &normal) const;
	[[nodiscard]] bool Transparent(const Quad &q) const;
	void Bake(const Geometry &g, BakedMesh &out, int maxDetail);
	void Occlude(BakedMesh &mesh) const;
	void FindLights(const Geometry &g);

	Appearance m_look;
	RigGeom m_rig;
	uint64_t m_hash = 0;
	int m_built = kLods;
	bool m_faceless = false; // vue partielle : pas de visage
	std::array<BakedMesh, kLods> m_lods;
	std::vector<uint8_t> m_atlas;
	std::unordered_map<uint64_t, Tile> m_tiles;
	std::vector<AvatarLight> m_lights;
	int m_nextCell = 0, m_nextMini = 0, m_miniCell = -1;
};

/// Modèles partagés : deux joueurs de même apparence emploient le même maillage.
class AvatarCache {
public:
	[[nodiscard]] std::shared_ptr<const AvatarModel> Acquire(const Appearance &appearance, std::span<const uint8_t> skin);
	/// Modèle `hash` (`AppearanceHash`) s'il existe ; sinon sa cuisson part sur le pool et l'appel suivant
	/// le trouvera. `skin` n'est appelé qu'au moment de la lancer.
	[[nodiscard]] std::shared_ptr<const AvatarModel> Request(uint64_t hash, const std::shared_ptr<const Appearance> &appearance,
															 const std::function<std::vector<uint8_t>()> &skin);
	[[nodiscard]] size_t Alive() const;

private:
	struct Baking {
		std::atomic<bool> done{false};
		std::shared_ptr<const AvatarModel> model;
	};
	std::unordered_map<uint64_t, std::shared_ptr<Baking>> m_baking;
	std::unordered_map<uint64_t, std::weak_ptr<const AvatarModel>> m_models;
};

/// Style global envoyé dans `ModelDraw::tint.w` : 2 + cel (1) + trame (2).
[[nodiscard]] float StyleTint(const SurfaceFx &fx) noexcept;

struct AvatarFrame {
	const voxel::AvatarPose *pose = nullptr;
	math::FVector3 origin{}; // centre du corps dans le monde
	float yaw = 0.f;
	float dt = 0.f, time = 0.f, walkPhase = 0.f;
	float deploy = 1.f, flap = 0.f;
	ExpressionState expression{};
	int lod = 0;
	bool firstPerson = false;
	bool simulate = true; // faux hors champ ou loin : les chaînes restent au repos
};

struct AvatarRanges {
	uint32_t opaqueFirst = 0, opaqueCount = 0, glassFirst = 0, glassCount = 0;
};

class AvatarInstance {
public:
	void SetModel(std::shared_ptr<const AvatarModel> model);
	[[nodiscard]] const std::shared_ptr<const AvatarModel> &Model() const noexcept { return m_model; }
	/// Pose, simule et ajoute les triangles à `out` (repère du corps).
	AvatarRanges Build(const AvatarFrame &frame, std::vector<voxel::ModelVertex> &out);
	/// Matrices du dernier `Build` (repère du corps) : objets tenus, lumières.
	[[nodiscard]] const std::vector<BoneMatrix> &Bones() const noexcept { return m_bones; }

private:
	struct ChainState {
		std::array<FVector3, Chain::kMaxNodes> pos{}, prev{}, offset{}; // monde, monde, écart (corps)
	};
	void Simulate(const AvatarFrame &frame, const BakedMesh &mesh);
	void Emit(const BakedQuad &q, bool firstPerson, std::vector<voxel::ModelVertex> &out) const;

	std::shared_ptr<const AvatarModel> m_model;
	std::vector<BoneMatrix> m_bones;
	std::vector<ChainState> m_chains;
	std::vector<BakedQuad> m_face;
	uint64_t m_faceKey = ~0ull;
	FVector3 m_lastOrigin{};
	bool m_reset = true;
};

/// Distance (blocs) → niveau de détail : 0 près, 1 à mi-distance, 2 au loin.
[[nodiscard]] inline int AvatarLod(float distance) noexcept { return distance < 10.f ? 0 : distance < 30.f ? 1 : 2; }

} // namespace voxelia::avatar
