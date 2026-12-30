#pragma once
/**
 * @file viewport.hpp
 * @brief Vue 3D du sandbox : document → maillages sdl3 (un par matériau et par modèle,
 *        reconstruits quand la géométrie change), arêtes, axes, sélection, aperçus d'outil.
 *
 * Style « SketchUp » : faces mates des deux côtés, arêtes sombres, axes rouge / bleu (vertical)
 * / vert pleins du côté positif et pointillés du côté négatif, ciel clair ; ombres et rayons X
 * facultatifs. Pendant l'édition d'un groupe, le reste du modèle est estompé.
 */
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include <sdl3/render/render3d.hpp>
#include <sdl3/render/gpu.hpp>
#include <sdl3/render/render.hpp>

#include "sandbox/editor/editor.hpp"
#include "sandbox/game/session.hpp"
#include "sandbox/render/image_render.hpp"
#include "sandbox/render/scene_view.hpp"

namespace sandbox {

/// Niveau de qualité du rendu : post-traitement (bloom, rayons, saturation, vignettage).
enum class RenderQuality : uint8_t { Low, Medium, High, Ultra };

/// Réglages de post-traitement d'un niveau de qualité (les valeurs par défaut = Élevé).
[[nodiscard]] inline sdl3::Post PostFor(RenderQuality quality) noexcept {
	sdl3::Post p;
	switch (quality) {
		case RenderQuality::Low:
			p.bloomStrength = 0.f;
			p.raysStrength = 0.f;
			p.saturation = 1.0f;
			p.vignette = 0.f;
			break;
		case RenderQuality::Medium:
			p.bloomStrength = 0.2f;
			p.raysStrength = 0.f;
			p.vignette = 0.2f;
			break;
		case RenderQuality::High:
			break; // valeurs par défaut
		case RenderQuality::Ultra:
			p.bloomStrength = 0.6f;
			p.raysStrength = 0.85f;
			p.saturation = 1.2f;
			p.vignette = 0.45f;
			break;
	}
	return p;
}

struct DisplayOptions {
	bool edges = true;
	bool axes = true;
	bool shadows = false;
	bool sky = true;
	bool xray = false; ///< faces translucides
	bool lamps = true; ///< lampes des groupes visibles aussi en édition
	RenderQuality quality = RenderQuality::High; ///< post-traitement (bloom, rayons…)
	int triangleBudget = 100000; ///< budget de triangles (avertissement au-delà)
};

class Viewport {
public:
	bool Init(sdl3::GpuDevice &device);
	/// Rend le document dans une cible `width`×`height` (pixels) ; à appeler dans OnOffscreen.
	/// `game` : partie en cours (caméra du joueur, groupes déplacés, lumières), sans aides d'édition.
	/// `scale` : pixels de la cible par pixel logique (les traits gardent leur épaisseur sur un écran dense).
	void Render(Editor &editor, sdl3::Renderer &view2d, int width, int height, const DisplayOptions &options, const game::GameSession *game = nullptr,
				float scale = 1.f);
	/// Image finale du document vue par `camera`, sans aides d'édition ; à appeler hors d'une passe
	/// de rendu 2D (OnOffscreen). Erreur si le GPU refuse la taille demandée.
	[[nodiscard]] Result<Picture, String> RenderImage(const Document &doc, const sdl3::Camera3D &camera, const RenderSettings &settings);
	/// Dossier des images de matériaux (`MaterialFolder`).
	void SetMaterialFolder(std::filesystem::path folder);
	/// Images de matériaux illisibles depuis le dernier appel (à signaler une fois).
	[[nodiscard]] std::vector<String> TakeWarnings() { return std::exchange(m_warnings, {}); }
	[[nodiscard]] sdl3::Texture *View() noexcept { return m_target.View(); }
	[[nodiscard]] float Aspect() const noexcept { return m_target.Aspect(); }
	[[nodiscard]] const sdl3::RenderStats &Stats() const noexcept { return m_r3d->Stats(); }

private:
	struct Part {
		sdl3::MeshId mesh = 0;
		uint32_t material = 0;
	};
	struct Cache {
		uint64_t revision = ~uint64_t(0);
		std::vector<Part> parts;
		std::vector<std::pair<modeling::EdgeId, std::pair<modeling::Vec3, modeling::Vec3>>> edges;
		/// Arête adoucie, dessinée seulement quand elle forme le contour apparent d'une surface courbe.
		struct Contour {
			modeling::Vec3 a, b;
			modeling::Vec3 left, right; ///< normales des deux faces
		};
		std::vector<Contour> contours;
	};
	using Segment = std::pair<math::FVector3, math::FVector3>;
	/// Arêtes adoucies de `cache` vues sur le contour apparent, dans le repère du modèle.
	[[nodiscard]] std::vector<Segment> Outline(const Cache &cache, const math::FMatrix4 &transform) const;
	void Sync(const modeling::Model &model, Cache &cache);
	void SyncEdges(const modeling::Model &model, Cache &cache);
	void DrawFaces(const Document &doc, const modeling::Model &model, Cache &cache, const math::FMatrix4 &transform, float opacity);
	/// Trait de `width` pixels logiques.
	[[nodiscard]] sdl3::LineStyle Stroke(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float width) const;
	/// Segments sélectionnés : trait bleu à liseré blanc, deviné à travers les objets.
	void Highlight(std::span<const Segment> segments, const math::FMatrix4 &transform);
	/// Arêtes, sauf celles de `selection` (non nul), dessinées à part.
	void DrawEdges(const Cache &cache, const math::FMatrix4 &transform, uint8_t alpha, const modeling::Selection *selection);
	void DrawModel(const Editor &editor, const modeling::Model &model, Cache &cache, const math::FMatrix4 &transform, bool active, float opacity,
				   const DisplayOptions &options);
	/// Libère les maillages des groupes disparus et invalide les caches si le document a changé.
	void Refresh(const Document &doc);
	/// Recrée les textures des matériaux modifiés.
	void SyncTextures(const Document &doc);
	void DrawSelection(Editor &editor);
	void DrawAxes();
	void DrawGrid(const Editor &editor);
	void DrawPreview(const Editor &editor);
	[[nodiscard]] sdl3::Material MaterialFor(const Document &doc, uint32_t index, float opacity) const;

	std::unique_ptr<sdl3::Renderer3D> m_r3d;
	sdl3::RenderTarget3D m_target;
	std::unordered_map<EntityId, Cache> m_cache;
	std::unordered_map<EntityId, Cache> m_lodCache; ///< maillages simplifiés (LOD) par groupe
	struct LodModel {
		modeling::Model model;
		uint64_t sourceRevision = 0;
		float cell = 0.f;
	};
	std::unordered_map<EntityId, LodModel> m_lodModels;
	uint64_t m_docRevision = 0;
	std::unordered_map<EntityId, Cache> m_baseCache; ///< arêtes de la base d'un groupe à modificateurs, ouvert
	/// Texture d'un matériau de la palette, et le matériau pour lequel elle a été faite.
	struct TextureSlot {
		sdl3::TextureId id = 0;
		std::optional<modeling::Material> built;
	};
	std::vector<TextureSlot> m_textures;
	std::filesystem::path m_materialFolder;
	std::vector<String> m_warnings;
	sdl3::MeshId m_selectionMesh = 0;
	uint64_t m_selectionKey = 0;
	sdl3::Camera3D m_camera; ///< point de vue du rendu en cours
	float m_lineScale = 1.f; ///< pixels de la cible par pixel logique
};

} // namespace sandbox
