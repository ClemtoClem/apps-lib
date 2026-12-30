#pragma once
/**
 * @file renderer3d.hpp
 * @brief Rendu 3D sur SDL_GPU (SPIR-V embarqué), intégré au wrapper `sdl3`.
 *
 * Chaque image, l'application empile ses dessins puis appelle `Render`, qui :
 *  1. téléverse toutes les instances et tous les segments de l'image en une passe de copie ;
 *  2. rend la carte d'ombre du soleil (projection orthographique, PCF 3×3) et l'atlas d'ombres
 *     des spots qui en portent (`SpotLight::castShadow`, une case par spot) ;
 *  3. dessine le ciel, les maillages opaques, les segments puis les transparents (triés
 *     de l'arrière vers l'avant) dans la `RenderTarget3D`.
 * Tous les maillages sont instanciés : un `Draw` est une instance, `DrawInstances` en
 * dessine des milliers en un appel. La cible s'affiche sans copie dans le renderer 2D
 * créé sur le même device (`app::AppConfig::gpu`, `RenderTarget3D::View`).
 *
 * ```
 * auto r3d = sdl3::Renderer3D::Create(*Gpu());
 * const sdl3::MeshId cube = r3d->Upload(sdl3::MeshData::Cube());
 * // OnOffscreen :
 * target.Resize(*r3d, Renderer(), w, h);
 * r3d->Draw(cube, transform.Matrix(), sdl3::Material::Plastic(sdl3::Srgb(0x4a90ff)));
 * auto cmd = Gpu()->AcquireCommandBuffer();
 * r3d->Render(cmd, target, camera, lighting);
 * (void)cmd.Submit();
 * // OnRender : Canvas().Image(*target.View(), area);
 * ```
 */
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <math/math.hpp>
#include <sdl3/render/gpu.hpp>
#include <sdl3/render/render.hpp>

#include "sdl3/render/mesh3d.hpp"
#include "sdl3/render/scene3d.hpp"

namespace sdl3 {

class Renderer3D;

using MeshId = uint32_t; // 0 : invalide

/// Une instance de maillage : matrice monde et teinte (multipliée par la couleur du matériau).
struct MeshInstance {
	math::FMatrix4 model = math::FMatrix4::Identity();
	math::FVector4 tint{1.f, 1.f, 1.f, 1.f};
};
static_assert(sizeof(MeshInstance) == 80);

/// Aspect d'un segment : couleur d'écran (sRGB) mélangée selon `a`, épaisseur en pixels de la cible.
struct LineStyle {
	uint8_t r = 255, g = 255, b = 255, a = 255;
	float width = 1.f;
	bool onTop = false; ///< dessiné même derrière un objet
};

/// Segment tel que lu par le shader : extrémités dans le monde, couleur linéaire 8 bits.
struct LineInstance {
	math::FVector3 start;
	uint8_t r, g, b, a;
	math::FVector3 end;
	float width; ///< négative : par-dessus tout
};
static_assert(sizeof(LineInstance) == 32);

/// Bloc d'éclairage tel que lu par les shaders (std140, uniquement des vec4).
struct LightBlock {
	math::FVector4 cameraPos, sunDir, sunColor, skyZenith, skyHorizon, groundColor, fogColor, counts;
	math::FVector4 pointPos[kMaxPointLights], pointColor[kMaxPointLights];
	math::FVector4 spotPos[kMaxSpotLights], spotDir[kMaxSpotLights], spotColor[kMaxSpotLights];
	math::FVector4 water0, water1; // milieu sous-marin (voir lights.glsl)
	math::FVector4 pointMin[kMaxPointLights], pointMax[kMaxPointLights]; // pièce éclairée par la lampe
	math::FMatrix4 spotMatrix[kMaxSpotLights];
	math::FVector4 spotShadow, spotAtlas;
};

/// Remplit le bloc d'éclairage (lumières en surnombre ignorées, directions normalisées).
[[nodiscard]] LightBlock PackLights(const Lighting &lighting, const math::FVector3 &cameraPos, bool shadow, float shadowTexel) noexcept;

struct RenderStats {
	uint32_t drawCalls = 0; // toutes passes (ombre comprise)
	uint32_t instances = 0; // image principale
	uint64_t triangles = 0;
	uint32_t lines = 0;
};

/// Cible couleur + profondeur, et sa vue dans le renderer 2D.
class RenderTarget3D {
public:
	/// (Re)crée les textures si la taille change ; `view2d` : renderer 2D (créé sur le même
	/// device) qui affichera la cible, nullptr pour un rendu hors écran seulement.
	/// Faux si la taille est nulle ou en cas d'échec.
	bool Resize(Renderer3D &renderer, sdl3::Renderer *view2d, int width, int height);
	[[nodiscard]] bool Ready() const noexcept { return m_color && m_depth; }
	[[nodiscard]] int Width() const noexcept { return m_width; }
	[[nodiscard]] int Height() const noexcept { return m_height; }
	[[nodiscard]] float Aspect() const noexcept { return m_height > 0 ? float(m_width) / float(m_height) : 1.f; }
	[[nodiscard]] sdl3::GpuTexture &Color() noexcept { return m_color; }
	[[nodiscard]] sdl3::GpuTexture &Depth() noexcept { return m_depth; }
	/// Cible HDR de la scène (les passes de post-traitement la consomment).
	[[nodiscard]] sdl3::GpuTexture &Hdr() noexcept { return m_color; }
	/// Cible finale (LDR) affichée — résultat du post-traitement.
	[[nodiscard]] sdl3::GpuTexture &Post() noexcept { return m_post; }
	/// Texture du renderer 2D affichant la cible (nullptr tant que la cible n'existe pas).
	[[nodiscard]] sdl3::Texture *View() noexcept { return m_view ? &*m_view : nullptr; }
	/// Relit la couleur (RGBA, ligne par ligne depuis le haut) ; attend la fin du GPU. Vide en cas d'échec.
	[[nodiscard]] std::vector<uint8_t> ReadPixels(sdl3::GpuDevice &device);
	/// Oublie l'historique de l'anticrénelage temporel (coupure de caméra, téléportation) :
	/// la prochaine image repart de l'image courante seule.
	void ResetHistory() noexcept { m_historyValid = false; }

private:
	friend class Renderer3D;
	/// Crée les deux textures d'historique du TAA si besoin ; faux en cas d'échec.
	bool EnsureHistory(Renderer3D &renderer);

	sdl3::GpuTexture m_color, m_depth, m_post; // couleur HDR, profondeur, sortie LDR
	std::optional<sdl3::Texture> m_view;
	int m_width = 0, m_height = 0;
	// Anticrénelage temporel : historique HDR en ping-pong (écrit dans [m_historyIndex], lu
	// dans l'autre), vue-projection non décalée de l'image précédente.
	sdl3::GpuTexture m_history[2];
	uint32_t m_historyIndex = 0;
	uint32_t m_taaFrame = 0;
	bool m_historyValid = false;
	math::FMatrix4 m_prevViewProj = math::FMatrix4::Identity();
};

class Renderer3D {
public:
	static constexpr SDL_GPUTextureFormat kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	/// Format HDR de la cible de scène (bloom, rayons, mappage de tons).
	static constexpr SDL_GPUTextureFormat kHdrFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

	/// Crée les pipelines, la carte d'ombre (`shadowMapSize`²) et la texture blanche ;
	/// nullptr (erreur journalisée) si le device ne les accepte pas.
	[[nodiscard]] static std::unique_ptr<Renderer3D> Create(sdl3::GpuDevice &device, uint32_t shadowMapSize = 2048);
	~Renderer3D();
	Renderer3D(const Renderer3D &) = delete;
	Renderer3D &operator=(const Renderer3D &) = delete;

	/// Envoie un maillage au GPU ; 0 en cas d'échec.
	[[nodiscard]] MeshId Upload(const MeshData &mesh);
	/// Remplace la géométrie d'un maillage existant (édition en direct) ; faux en cas d'échec.
	bool Replace(MeshId id, const MeshData &mesh);
	/// Libère un maillage ; son identifiant sera réutilisé par un prochain Upload.
	void Release(MeshId id);
	/// Boîte englobante du maillage (repère de l'objet).
	[[nodiscard]] math::FAABB Bounds(MeshId mesh) const noexcept;
	/// Texture RGBA 8 bits (`width`×`height`×4 octets), mipmaps, répétée ; 0 en cas d'échec.
	/// `srgb` : couleurs d'écran (photo, dessin), converties en linéaire à la lecture.
	[[nodiscard]] TextureId CreateTexture(std::span<const uint8_t> rgba, uint32_t width, uint32_t height, bool srgb = false);
	/// Remplace le contenu (et la taille) d'une texture ; faux, texture inchangée, en cas d'échec.
	bool ReplaceTexture(TextureId id, std::span<const uint8_t> rgba, uint32_t width, uint32_t height, bool srgb = false);
	/// Libère une texture ; son identifiant sera réutilisé par un prochain `CreateTexture`.
	void ReleaseTexture(TextureId id);

	// ── Dessins de l'image (consommés par Render) ────────────────────────
	void Draw(MeshId mesh, const math::FMatrix4 &model, const Material &material, const math::FVector4 &tint = {1.f, 1.f, 1.f, 1.f});
	void DrawInstances(MeshId mesh, const Material &material, std::span<const MeshInstance> instances);
	/// Segment lissé d'épaisseur constante à l'écran, testé en profondeur (sauf `onTop`). Les segments
	/// se recouvrent dans l'ordre des appels : un trait large puis un plus fin donnent un liseré.
	void Line(const math::FVector3 &a, const math::FVector3 &b, const LineStyle &style);
	/// Segment d'un pixel ; couleur d'écran (sRGB), mélangée selon `alpha`.
	void Line(const math::FVector3 &a, const math::FVector3 &b, uint8_t r, uint8_t g, uint8_t bl, uint8_t alpha = 255);
	/// Segment pointillé : traits de `dash`, espaces de `gap` (unités du monde).
	void DashedLine(const math::FVector3 &a, const math::FVector3 &b, float dash, float gap, const LineStyle &style);
	void DashedLine(const math::FVector3 &a, const math::FVector3 &b, float dash, float gap, uint8_t r, uint8_t g, uint8_t bl, uint8_t alpha = 255);
	/// Grille au sol (plan Y = `y`) de `halfSize` de demi-côté, une ligne tous les `step`.
	void Grid(float halfSize, float step, float y = 0.f, uint8_t gray = 110, uint8_t alpha = 90);
	/// Repère X (rouge), Y (vert), Z (bleu) de longueur `length` en `origin`.
	void Axes(const math::FVector3 &origin, float length);
	/// Arêtes d'une boîte transformée.
	void WireBox(const math::FAABB &box, const math::FMatrix4 &model, const LineStyle &style);
	void WireBox(const math::FAABB &box, const math::FMatrix4 &model, uint8_t r, uint8_t g, uint8_t b);

	/// Rend les dessins empilés dans `target` (passes enregistrées dans `cmd`), puis vide la pile.
	void Render(sdl3::GpuCommandBuffer &cmd, RenderTarget3D &target, const Camera3D &camera, const Lighting &lighting);
	/// Abandonne les dessins empilés (image sautée).
	void Clear() noexcept;

	[[nodiscard]] const RenderStats &Stats() const noexcept { return m_stats; }
	[[nodiscard]] sdl3::GpuDevice &Device() noexcept { return *m_device; }
	[[nodiscard]] SDL_GPUTextureFormat DepthFormat() const noexcept { return m_depthFormat; }
	/// La profondeur peut être relue par un shader (condition de l'anticrénelage temporel).
	[[nodiscard]] bool DepthSampleable() const noexcept { return m_depthSampleable; }

private:
	struct GpuMesh {
		sdl3::GpuBuffer vertices, indices;
		uint32_t indexCount = 0;
		math::FAABB bounds{};
	};
	struct DrawItem {
		MeshId mesh = 0;
		Material material;
		uint32_t firstInstance = 0, instanceCount = 0;
		float depth = 0.f; // distance à la caméra (tri des transparents)
	};

	Renderer3D() = default;
	bool Init(sdl3::GpuDevice &device, uint32_t shadowMapSize);
	/// Texture prête à lire (contenu et mipmaps envoyés) ; vide en cas d'échec.
	[[nodiscard]] sdl3::GpuTexture MakeTexture(std::span<const uint8_t> rgba, uint32_t width, uint32_t height, bool srgb);
	bool UploadFrameData(sdl3::GpuCommandBuffer &cmd);
	void DrawItems(sdl3::GpuRenderPass &pass, sdl3::GpuCommandBuffer &cmd, std::span<const DrawItem *const> items, bool shadowPass);
	/// (Re)crée les textures de post-traitement (bloom, rayons) à la taille de la cible.
	bool ResizePost(int width, int height);
	void Bloom(sdl3::GpuCommandBuffer &cmd, sdl3::GpuTexture &hdr, const Post &post);
	void Rays(sdl3::GpuCommandBuffer &cmd, const math::FVector2 &sunScreen);
	/// Atlas d'ombres des spots (créé au premier usage) ; faux en cas d'échec.
	bool EnsureSpotShadows();
	/// Occlusion ambiante de l'image d'après sa profondeur (`m_ambientTex`).
	void Ambient(sdl3::GpuCommandBuffer &cmd, RenderTarget3D &target, const Camera3D &camera, const AmbientOcclusion &ambient);
	/// Résout l'anticrénelage temporel dans l'historique courant de `target` ; rend la
	/// texture HDR à utiliser ensuite (bloom, rayons, composite).
	sdl3::GpuTexture &Temporal(sdl3::GpuCommandBuffer &cmd, RenderTarget3D &target, const math::FMatrix4 &viewProj, const Post &post,
							   float exposure);

	sdl3::GpuDevice *m_device = nullptr;
	SDL_GPUTextureFormat m_depthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
	bool m_depthSampleable = false;
	sdl3::GpuGraphicsPipeline m_opaque, m_opaqueTwoSided, m_transparent, m_additive, m_shadow, m_sky, m_lines;
	sdl3::GpuGraphicsPipeline m_bloomDown, m_bloomUp, m_rays, m_post, m_taa, m_ambient;
	sdl3::GpuSampler m_linear, m_shadowSampler, m_clamp, m_point;
	sdl3::GpuTexture m_shadowMap;
	uint32_t m_shadowSize = 0;
	SDL_GPUTextureFormat m_shadowFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
	sdl3::GpuTexture m_spotShadows; // atlas 2×2 (vide tant qu'aucun spot ne porte d'ombre)
	uint32_t m_spotShadowSize = 0;
	sdl3::GpuTexture m_ambientTex; // occlusion ambiante (demi-résolution)
	std::vector<GpuMesh> m_meshes;		   // MeshId - 1
	std::vector<sdl3::GpuTexture> m_textures; // TextureId (0 : blanche)
	std::vector<TextureId> m_freeTextures;	   // identifiants libérés
	std::vector<sdl3::GpuTexture> m_bloom;	// chaîne de bloom (taille décroissante)
	sdl3::GpuTexture m_raysTex;			   // rayons de lumière (demi-résolution)
	int m_postW = 0, m_postH = 0;

	std::vector<DrawItem> m_items;
	std::vector<MeshInstance> m_instances;
	std::vector<LineInstance> m_lineInstances;
	sdl3::GpuBuffer m_instanceBuffer, m_lineBuffer;
	sdl3::GpuTransferBuffer m_staging;
	uint32_t m_instanceCapacity = 0, m_lineCapacity = 0, m_stagingCapacity = 0;
	RenderStats m_stats;
};

} // namespace sdl3
