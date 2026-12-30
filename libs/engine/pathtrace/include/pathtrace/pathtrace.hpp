#pragma once
/**
 * @file pathtrace.hpp
 * @brief Traceur de chemins sur CPU : images finales d'une scène de triangles, avec lumière
 *        indirecte, ombres douces, reflets et transparences, sans GPU ni fenêtre.
 *
 * ```
 * pathtrace::Scene scene;
 * const int red = scene.AddMaterial({.color = {0.8f, 0.1f, 0.1f}});
 * scene.AddMesh({positions, normals, uvs, indices, red}, transform);
 * scene.Build();
 * pathtrace::Film film(1280, 720);
 * for (int i = 0; i < 128; ++i)          // progressif : l'image est exploitable à chaque passe
 *     pathtrace::RenderPass(scene, camera, {}, film);
 * std::vector<uint8_t> rgba = film.Resolve(exposure);
 * ```
 *
 * Conventions : repère main droite, Y vers le haut, couleurs LINÉAIRES. Les noms et valeurs des
 * matériaux, du ciel et des lampes suivent ceux de `sdl3::Renderer3D` : la même scène donne la
 * même ambiance en temps réel et en image finale.
 *
 * Résultat déterministe : chaque pixel de chaque passe a sa propre graine, l'image ne dépend ni
 * du nombre de threads ni de l'ordre d'exécution.
 */
#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

#include <jobs/jobs.hpp>
#include <math/math.hpp>

namespace pathtrace {

using math::FVector2;
using math::FVector3;

/// Image de texture en couleurs linéaires, répétée, lue en bilinéaire (v vers le bas).
struct Texture {
	uint32_t width = 0, height = 0;
	std::vector<FVector3> texels;
	std::vector<float> heights; ///< canal alpha : hauteur du relief (`Material::bump`)

	/// Depuis des octets RGBA (ligne par ligne depuis le haut). `srgb` faux : valeurs déjà linéaires
	/// (c'est ainsi que `sdl3::Renderer3D` lit ses textures).
	[[nodiscard]] static Texture FromRgba(std::span<const uint8_t> rgba, uint32_t width, uint32_t height, bool srgb = false);
	[[nodiscard]] FVector3 Sample(FVector2 uv) const noexcept;
	[[nodiscard]] float Height(FVector2 uv) const noexcept;
};

struct Material {
	FVector3 color{0.8f, 0.8f, 0.8f};
	float metallic = 0.f;
	float roughness = 0.5f;
	/// < 1 : verre mince (la lumière traverse tout droit, teintée par `color`, sans réfraction :
	/// une face seule et un volume fermé se comportent tous deux correctement).
	float opacity = 1.f;
	FVector3 emissive{};
	int texture = -1; ///< multipliée par `color` et `emissive`
	FVector2 uvScale{1.f, 1.f};
	float bump = 0.f;	///< relief (mètres) d'après l'alpha de la texture
	bool unlit = false; ///< couleur telle quelle, ni éclairée ni éclairante pour les autres
};

struct Mesh {
	std::span<const FVector3> positions;
	std::span<const FVector3> normals; ///< vide : normales des triangles
	std::span<const FVector2> uvs;	   ///< vide : (0, 0)
	std::span<const uint32_t> indices;
	int material = 0;
};

/// Ciel analytique (dégradé zénith / horizon / sol) et soleil, brouillard exponentiel.
struct Sky {
	FVector3 zenith{0.05f, 0.16f, 0.47f}, horizon{0.48f, 0.61f, 0.74f}, ground{0.07f, 0.06f, 0.05f};
	float intensity = 1.f;
	FVector3 sunDirection{-0.4f, -1.f, -0.3f}; ///< sens de propagation
	FVector3 sunColor{1.f, 0.97f, 0.92f};
	float sunIntensity = 2.5f;	  ///< 0 : sans soleil
	float sunAngle = 0.0093f;	  ///< diamètre apparent (radians) : largeur des pénombres
	FVector3 fogColor{0.48f, 0.61f, 0.74f};
	float fogDensity = 0.f;

	[[nodiscard]] FVector3 Color(const FVector3 &direction) const noexcept;
};

/// Lampe ponctuelle ou (si `cosOuter` > -1) projecteur. Atténuation nulle au-delà de `range`.
struct Lamp {
	FVector3 position{};
	FVector3 color{1.f, 1.f, 1.f}; ///< intensité comprise
	float range = 12.f;
	FVector3 direction{0.f, -1.f, 0.f};
	float cosOuter = -2.f, cosInner = -2.f;
	/// Ce qui est à moins de cette distance de la lampe ne lui fait pas d'ombre (ampoule, abat-jour
	/// qui l'entoure).
	float radius = 0.f;
};

struct Camera {
	FVector3 position{0.f, 2.f, 6.f}, target{}, up{0.f, 1.f, 0.f};
	float fovY = 0.87f; ///< radians
	bool orthographic = false;
	float orthoHeight = 10.f;
	float aperture = 0.f;	   ///< rayon de l'objectif (m) : profondeur de champ ; 0 : tout est net
	float focusDistance = 0.f; ///< distance nette ; 0 : celle de la cible

	/// Rayon passant par (`u`, `v`), 0..1 depuis le coin haut gauche ; `lens` : point du disque unité.
	[[nodiscard]] math::FRay Ray(float u, float v, float aspect, FVector2 lens = {}) const noexcept;
};

struct Hit {
	float t = 0.f;
	uint32_t triangle = 0;
	float b1 = 0.f, b2 = 0.f; ///< coordonnées barycentriques des sommets 1 et 2
};

class Scene {
public:
	int AddTexture(Texture texture);
	int AddMaterial(const Material &material);
	void AddLamp(const Lamp &lamp) { m_lamps.push_back(lamp); }
	/// Ajoute les triangles, transformés. Indices hors limites et triangles dégénérés ignorés.
	void AddMesh(const Mesh &mesh, const math::FMatrix4 &transform = math::FMatrix4::Identity());
	/// Construit l'accélérateur ; à rappeler après un ajout, avant tout rendu.
	void Build();

	/// Triangle le plus proche dans ]tMin, tMax[ ; faux si le rayon s'échappe.
	[[nodiscard]] bool Intersect(const math::FRay &ray, float tMin, float tMax, Hit &hit) const noexcept;
	/// Part de lumière (par composante) qui passe entre deux points : 0 derrière un opaque,
	/// teintée derrière un verre.
	[[nodiscard]] FVector3 Transmittance(const math::FRay &ray, float tMin, float tMax) const noexcept;

	[[nodiscard]] bool Ready() const noexcept { return m_built; }
	[[nodiscard]] size_t TriangleCount() const noexcept { return m_triangles.size(); }
	[[nodiscard]] const math::FAABB &Bounds() const noexcept { return m_bounds; }

	Sky sky;

private:
	friend struct Tracer;
	struct Triangle {
		FVector3 a, e1, e2; ///< sommet et deux arêtes
		FVector3 n[3];
		FVector2 uv[3];
		FVector3 dpdu, dpdv; ///< dérivées de la position selon la texture (relief)
		int material = 0;
	};
	/// Nœud : boîte ; feuille si `count` > 0 (`first` : premier triangle), sinon fils `first` et `first + 1`.
	struct Node {
		FVector3 min, max;
		uint32_t first = 0, count = 0;
	};
	template <typename OnHit> void Traverse(const math::FRay &ray, float tMin, float &tMax, OnHit &&onHit) const noexcept;

	std::vector<Triangle> m_triangles;
	std::vector<Node> m_nodes;
	std::vector<Material> m_materials;
	std::vector<Texture> m_textures;
	std::vector<Lamp> m_lamps;
	std::vector<uint32_t> m_emitters;	///< triangles émissifs
	std::vector<float> m_emitterCdf;	///< puissance cumulée, normalisée
	std::vector<float> m_emitterChance; ///< par triangle émissif : probabilité d'être choisi
	std::vector<int32_t> m_emitterOf;	///< triangle → rang dans `m_emitters` (-1 : aucun)
	math::FAABB m_bounds{};
	bool m_built = false;
};

struct Settings {
	int maxBounces = 6;		  ///< rebonds de lumière indirecte (0 : éclairage direct seul)
	float clampIndirect = 12.f; ///< borne des rebonds (points brillants isolés) ; 0 : aucune
	bool showSky = true;	  ///< faux : fond uni `background` (l'éclairage du ciel est conservé)
	FVector3 background{1.f, 1.f, 1.f};
	uint32_t seed = 1;
};

/// Image accumulée en virgule flottante.
class Film {
public:
	Film() = default;
	Film(uint32_t width, uint32_t height) { Reset(width, height); }
	void Reset(uint32_t width, uint32_t height);
	[[nodiscard]] uint32_t Width() const noexcept { return m_width; }
	[[nodiscard]] uint32_t Height() const noexcept { return m_height; }
	/// Échantillons par pixel déjà accumulés.
	[[nodiscard]] uint32_t Samples() const noexcept { return m_samples; }
	/// Moyenne linéaire d'un pixel (sans exposition).
	[[nodiscard]] FVector3 Pixel(uint32_t x, uint32_t y) const noexcept;
	/// Part du pixel couverte par de la matière (1 : aucun rayon ne s'est échappé).
	[[nodiscard]] float Coverage(uint32_t x, uint32_t y) const noexcept;
	/// Image RGBA 8 bits : exposition, courbe ACES, saturation, gamma 2,2. `transparent` : le fond
	/// devient transparent.
	[[nodiscard]] std::vector<uint8_t> Resolve(float exposure = 1.f, float saturation = 1.f, bool transparent = false) const;

private:
	friend bool RenderPass(const Scene &, const Camera &, const Settings &, Film &, jobs::ThreadPool &, const std::atomic<bool> *);
	uint32_t m_width = 0, m_height = 0, m_samples = 0;
	std::vector<math::FVector4> m_sum; ///< somme des couleurs, somme des couvertures
};

/// Ajoute un échantillon à chaque pixel, réparti sur `pool`. Faux (image inchangée) si la scène
/// n'est pas construite ou si `cancel` devient vrai.
bool RenderPass(const Scene &scene, const Camera &camera, const Settings &settings, Film &film, jobs::ThreadPool &pool = jobs::ThreadPool::Global(),
				const std::atomic<bool> *cancel = nullptr);

} // namespace pathtrace
