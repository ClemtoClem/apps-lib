#pragma once
/**
 * @file renderer.hpp
 * @brief Rendu des chunks voxel sur SDL_GPU (wrapper `sdl3::Gpu*`).
 *
 * - Une paire de tampons de sommets par chunk (opaque/découpé, translucide) ;
 *   tampon d'index de quads partagé (quad i → sommets 4i..4i+3).
 * - Téléversements groupés : un seul tampon de transfert et une seule passe de
 *   copie par image, plafonnés en octets pour éviter les à-coups.
 * - Élimination par frustum (AABB de chunk), opaques triés de l'avant vers
 *   l'arrière (early-Z), translucides de l'arrière vers l'avant.
 * - Texture-tableau des blocs (`kTextureSize`², mipmaps), échantillonnage au plus
 *   proche avec niveau de détail fonction de la distance (un mip de plus tous les
 *   `lodInterval` blocs).
 * - Boîtes instanciées (entités) et contour filaire (bloc visé) en un appel chacun.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/robin_map.hpp>
#include <math/math.hpp>
#include <sdl3/render/gpu.hpp>

#include "mesher.hpp" // ChunkVertex, DetailVertex
#include "model.hpp"  // ModelVertex

namespace voxel {

/// Caméra à la première personne (lacet / tangage), pour le monde voxel.
struct Camera {
	math::FVector3 position{0, 80, 0};
	float yaw = 0.f;   // radians, 0 = -Z
	float pitch = 0.f; // radians
	float roll = 0.f;  // radians : vue penchée (π : tête en bas)
	float fovY = 70.f * math::DEG2RAD;
	float zNear = 0.1f;
	float zFar = 1000.f;

	[[nodiscard]] math::FVector3 Forward() const noexcept { return math::DirectionFromYawPitch(yaw, pitch); }
	[[nodiscard]] math::FMatrix4 View() const noexcept {
		const math::FVector3 forward = Forward(), right{std::cos(yaw), 0.f, std::sin(yaw)};
		const math::FVector3 up = roll == 0.f ? math::FVector3{0.f, 1.f, 0.f} : right.Cross(forward) * std::cos(roll) - right * std::sin(roll);
		return math::FMatrix4::LookAt(position, position + forward, up);
	}
	[[nodiscard]] math::FMatrix4 ViewProjection(float aspect) const noexcept {
		return math::FMatrix4::Perspective(fovY, aspect, zNear, zFar) * View();
	}
};

/// Lumière ponctuelle dynamique (entité porteuse d'un `LightEmitter`).
struct PointLight {
	enum class Type : uint32_t { Point = 0, Spot = 1, Directional = 2 };
	math::FVector3 position{};
	float range = 8.f;
	math::FVector3 color{1.f, 1.f, 1.f};
	float intensity = 1.f;
	Type type = Type::Point;
	math::FVector3 direction{0.f, -1.f, 0.f}; // spot / directionnelle
	float innerCos = 0.75f;					   // spot : cos du demi-angle intérieur
	float outerCos = 0.5f;					   // spot : cos du demi-angle extérieur
	float radius = 0.5f;					   // directionnelle : rayon du faisceau
};
inline constexpr size_t kMaxPointLights = 16;

struct BoxInstance {
	math::FVector3 center;
	math::FVector3 halfExtents;
	uint8_t r, g, b, a;
};

/// Sommet des modèles texturés (skin du joueur) : `voxel::ModelVertex` (model.hpp).

/// Un modèle texturé à dessiner (poignée issue de `UploadModel` + matrice monde).
struct ModelDraw {
	uint64_t model = 0; // poignée de `UploadModel` ; 0 : ignoré
	math::FMatrix4 transform; // matrice monde
	math::FVector4 tint{1.f, 1.f, 1.f, 1.f}; // lumière reçue
	math::FVector4 shader{0.18f, 0.f, 1.f, 0.f}; // x = liseré, y = émissif, z = opacité, w = pulsation
	uint32_t first = 0, count = 0; // sommets dans `SceneContent::vertices`, puis `more`
};

/// Contenu mobile de la scène, dessiné avec le terrain (avant l'eau et le verre).
struct SceneContent {
	std::span<const ModelVertex> vertices;	 // maillages des modèles, à la suite
	std::span<const ModelDraw> models;
	std::span<const DetailVertex> detail;	 // quadrilatères en coordonnées du monde (objets, particules)
	std::span<const std::span<const ModelVertex>> more = {}; // autres maillages, rangés après `vertices` sans copie préalable

	[[nodiscard]] size_t ModelVertices() const noexcept {
		size_t n = vertices.size();
		for (const auto &m : more)
			n += m.size();
		return n;
	}
};

/// Résolution (carrée) des textures de blocs dans la texture-tableau. Chaque face de
/// bloc 1×1 occupe toute la texture (ratio 1:1, aucune rognure) ; une texture source
/// plus grande donne plus de détail. Les mipmaps fournissent le niveau de détail.
inline constexpr int kTextureSize = 128;
/// Nombre de niveaux de mipmaps : 128 → 64 → … → 1.
inline constexpr int kTextureMipLevels = 8;
/// Couches d'une page d'images de blocs (plafond courant des cartes graphiques) et nombre de pages.
inline constexpr uint32_t kTexturePageLayers = 2048, kTexturePages = 4;
inline constexpr uint32_t kMaxTextureLayers = kTexturePageLayers * kTexturePages;

struct SceneParams {
	math::FVector4 skyColor{0.55f, 0.74f, 0.95f, 1.f};
	// Ciel (dégradé + soleil/lune/étoiles/nuages) ; `skyColor` reste la couleur de brume/effacement.
	math::FVector4 skyHorizonColor{0.55f, 0.74f, 0.95f, 1.f};
	math::FVector4 skyZenithColor{0.25f, 0.50f, 0.90f, 1.f};
	math::FVector4 skyGroundColor{0.32f, 0.42f, 0.58f, 1.f};
	math::FVector4 sunDirection{0.35f, 0.85f, 0.25f, 0.f}; // normalisée par le shader
	math::FVector4 sunColor{1.f, 0.95f, 0.80f, 1.f};		// rgb + intensité
	math::FVector4 moonColor{0.78f, 0.85f, 1.f, 0.f};		// rgb + intensité
	math::FVector4 cloudParams{-1.f, 0.f, 1.f, 0.015f};		// x = couche (-1 : aucun), y = couverture, z = échelle, w = vitesse
	float starIntensity = 0.f;
	float fogStart = 120.f;
	float fogEnd = 240.f;
	float daylight = 1.f;
	bool wireframeOutline = true;
	/// Distance (en blocs) entre deux niveaux de détail : au-delà de `lodInterval` on
	/// saute un pixel de plus, puis encore un à 2×`lodInterval`, etc.
	float lodInterval = 16.f;
	/// Tête de la caméra dans un bloc opaque : n'affiche que du noir.
	bool blackout = false;
	/// Intensité des réflexions spéculaires (nombre de rebonds d'un rayon lumineux).
	float reflectionBounces = 2.f;
	float minLight = 0.045f; // lumière au plus noir (lueur des grottes)
	float time = 0.f; // secondes (textures animées)
	/// Caméra sous l'eau : la lumière bleuit avec la profondeur, la vue se trouble, le fond reçoit des caustiques.
	bool underwater = false;
	float waterSurface = 0.f; // altitude de la surface au-dessus de la caméra
	/// Saisons : x = date (0 printemps, 1 été, 2 automne, 3 hiver, jusqu'à 4), y = neige sur les plantes (0..1),
	/// z = feuillage restant des arbres à feuilles caduques (0..1).
	math::FVector3 season{1.5f, 0.f, 1.f};
	int sunShadowSteps = 20; // précision des ombres du soleil (0 : aucune)
	std::vector<PointLight> lights; // au plus kMaxPointLights (les plus proches de la caméra)
};

/// Paramètres du post-traitement plein écran (effets de statut / atmosphère).
struct PostParams {
	math::FVector4 effects{0.f, 0.f, 0.f, 0.f}; // x = sous-marin, y = chaleur, z = éblouissement, w = étourdissement
	math::FVector4 effects2{0.f, 0.f, 0.f, 0.f}; // x = asphyxie, y = temps, z = largeur, w = hauteur
};

struct RenderStats {
	size_t chunksResident = 0;
	size_t chunksDrawn = 0;
	size_t drawCalls = 0;
	size_t verticesDrawn = 0;
	size_t gpuBytes = 0;	 ///< maillages des chunks
	size_t textureBytes = 0; ///< textures des blocs (mipmaps comprises), des modèles et volume d'ombres
	size_t bufferBytes = 0;	 ///< tampons communs : indices, instances, scène, envois
	size_t uploadedBytes = 0;
};

/// Donne aux pixels transparents la couleur moyenne des pixels visibles : vue de loin (images
/// réduites), une plante garde sa couleur au lieu de se mélanger au noir.
void FillTransparentTexels(std::span<uint8_t> rgba);

class Renderer {
public:
	[[nodiscard]] static std::unique_ptr<Renderer> Create(sdl3::GpuDevice &device);
	~Renderer();

	/// Téléverse la texture-tableau des blocs : `layers` images RGBA8 `kTextureSize`²
	/// consécutives (mipmaps générées automatiquement), réparties en pages de `kTexturePageLayers`.
	bool SetBlockTextures(std::span<const uint8_t> rgba, uint32_t layers);
	/// Animation d'une couche : `frames` couches consécutives à `fps` images par seconde.
	struct LayerAnimation {
		uint32_t frames = 1;
		float fps = 0.f;
	};
	/// Animations par couche (indice = couche ; absente ou 1 image : fixe).
	bool SetLayerAnimations(std::span<const LayerAnimation> animations);
	/// Aspect d'une couche (même disposition que `Surface` dans voxel.frag). Les valeurs par défaut ne changent rien.
	struct LayerSurface {
		float shininess = 48.f; // exposant des reflets : grand = lisse, petit = rugueux
		float grain = 0.f;		// variation de clarté par seizième de bloc
		float relief = 1.f;		// force de la carte de normales
		uint32_t normalLayer = UINT32_MAX; // couche de la carte de normales
		uint32_t look = 0; // réaction aux saisons (BlockDef::SeasonLook) ; `kWaterLook` : eau
		static constexpr uint32_t kWaterLook = 7;
	};
	/// Aspects par couche (indice = couche ; absente : défaut).
	bool SetLayerSurfaces(std::span<const LayerSurface> surfaces);

	/// Programme le (re)téléversement d'un maillage de chunk (pris en charge au prochain Render).
	void QueueChunkMesh(uint64_t key, const math::IVec3 &origin, std::vector<ChunkVertex> opaque, std::vector<ChunkVertex> translucent,
						std::vector<DetailVertex> detail = {});
	void RemoveChunk(uint64_t key);
	void Clear();

	/// Enregistre les passes de copie puis de rendu dans le tampon de commandes de l'image,
	/// vers les cibles `color`/`depth` (`aspect` = largeur / hauteur).
	void Render(sdl3::GpuCommandBuffer &cmd, sdl3::GpuTexture &color, sdl3::GpuTexture &depth, float aspect, const Camera &camera,
				const SceneParams &params, std::span<const BoxInstance> boxes, const BoxInstance *outline, const SceneContent &content = {});

	/// Rendu de la scène (mêmes maillages de chunks déjà téléversés) vers des
	/// cibles couleur/profondeur arbitraires — viewport embarqué, éditeur….
	/// `cmd` doit être un tampon de commandes ouvert (non soumis) ; le tampon
	/// d'instances de boîtes est (re)créé à la demande.
	void RenderPass(sdl3::GpuCommandBuffer &cmd, SDL_GPUTexture *color, SDL_GPUTexture *depth, float aspect, const Camera &camera,
					const SceneParams &params, std::span<const BoxInstance> boxes, const BoxInstance *outline, const SceneContent &content = {});

	[[nodiscard]] const RenderStats &Stats() const noexcept { return m_stats; }
	void SetUploadBudget(size_t bytesPerFrame) noexcept { m_uploadBudget = bytesPerFrame; }
	/// Format de profondeur des pipelines (les cibles des viewports doivent l'utiliser).
	[[nodiscard]] SDL_GPUTextureFormat DepthFormat() const noexcept { return m_depthFormat; }

	/// Téléverse la grille d'opacité (taille³ octets, 0 vide → 255 opaque) pour les
	/// ombres portées : les parties transparentes laissent passer une partie de la lumière.
	/// `blockLight` (même taille, facultatif) : lumière émise par les blocs et propagée
	/// (0 → 255), ajoutée à l'éclairage des faces (feu, lave, lampes…).
	bool SetShadowVolume(std::span<const uint8_t> opacity, uint32_t size, const math::FVector3 &center, std::span<const uint8_t> blockLight = {});
	/// Crée (ou retrouve) un modèle texturé nommé et téléverse sa texture ; retourne sa
	/// poignée (0 si vide). La texture n'est téléversée qu'une fois par clé (le jeu fait
	/// varier la clé quand l'image change).
	uint64_t UploadModel(std::string_view key, std::span<const uint8_t> rgba, int w, int h);
	/// Libère un modèle (poignée) : maillage et texture.
	void ReleaseModel(uint64_t handle);
	/// Applique le post-traitement : lit `scene`, écrit `out` (plein écran).
	void PostProcess(sdl3::GpuCommandBuffer &cmd, SDL_GPUTexture *scene, SDL_GPUTexture *out, const PostParams &params);

private:
	Renderer() = default;
	bool Init(sdl3::GpuDevice &device);
	void FlushUploads(sdl3::GpuCommandBuffer &cmd);

	struct ChunkGpu {
		math::IVec3 origin;
		sdl3::GpuBuffer opaque, translucent, detail;
		uint32_t opaqueQuads = 0, translucentQuads = 0, detailQuads = 0;
	};
	struct PendingUpload {
		uint64_t key;
		math::IVec3 origin;
		std::vector<ChunkVertex> opaque, translucent;
		std::vector<DetailVertex> detail;
	};

	SDL_GPUDevice *m_device = nullptr;
	sdl3::GpuDevice *m_dev = nullptr; // appartient au device
	SDL_GPUTextureFormat m_depthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
	sdl3::GpuGraphicsPipeline m_opaque, m_translucent, m_boxes, m_lines, m_detail;
	sdl3::GpuGraphicsPipeline m_model;				   // modèle texturé (skin du joueur)
	sdl3::GpuGraphicsPipeline m_post;				   // post-traitement plein écran
	sdl3::GpuGraphicsPipeline m_sky;				   // ciel procédural (avant les chunks)
	sdl3::GpuBuffer m_quadIndices, m_cubeVertices, m_lineVertices, m_instances;
	uint32_t m_instanceCapacity = 0;
	sdl3::GpuBuffer m_sceneVertices; // modèles puis formes mobiles de l'image
	uint32_t m_sceneCapacity = 0;
	/// Une page d'images de blocs : `layers` couches consécutives, mipmaps comprises.
	std::optional<sdl3::GpuTexture> UploadTexturePage(std::span<const uint8_t> rgba, uint32_t layers);
	bool UploadStorage(sdl3::GpuBuffer &target, std::span<const std::byte> data);
	sdl3::GpuBuffer m_layerSurfaces; // LayerSurface par couche de texture
	sdl3::GpuBuffer m_layerAnim; // uvec2 par couche de texture
	struct ModelGpu {
		sdl3::GpuTexture texture;
		size_t bytes = 0;
	};
	core::RobinMap<std::string, uint64_t, core::Hasher<std::string>> m_modelKeys; // clé → poignée
	core::RobinMap<uint64_t, ModelGpu> m_models;								  // poignée → modèle texturé
	uint64_t m_nextModel = 1;
	std::array<sdl3::GpuTexture, kTexturePages> m_blockTextures;
	sdl3::GpuSampler m_sampler, m_skinSampler;
	sdl3::GpuTexture m_shadowVolume; // grille d'opacité 3D (ombres portées)
	sdl3::GpuSampler m_shadowSampler;
	uint32_t m_shadowSize = 0;		 // 0 : pas de volume d'ombres
	uint32_t m_shadowTexSize = 0;	 // côté de la texture allouée (réutilisée si inchangé)
	math::FVector3 m_shadowCenter{};
	core::RobinMap<uint64_t, ChunkGpu> m_chunks;
	std::vector<PendingUpload> m_pending;
	size_t m_uploadBudget = 16u << 20;
	RenderStats m_stats;
	size_t m_blockTextureBytes = 0;
	sdl3::GpuStagingBuffer m_chunkStaging, m_boxStaging, m_sceneStaging, m_shadowStaging; // un par usage : une copie par image
	static constexpr uint32_t kMaxQuads = 1u << 17;
};

} // namespace voxel
