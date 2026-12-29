#pragma once
/**
 * @file preview.hpp
 * @brief Aperçu 3D du personnage dans l'interface : Studio, menu principal, vignettes, image de partage.
 *
 * Le dessin part du même `AvatarModel` que le jeu (géométrie, atlas, os, chaînes souples) et
 * applique les règles de lumière de `model.frag` : ce que montre le Studio est ce que voit le
 * monde. Un tampon de visibilité évite d'ombrer un pixel plus d'une fois ; l'image est calculée
 * par bandes sur le pool de threads, puis envoyée comme une texture ordinaire au canvas.
 */
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <sdl3/core/structs.hpp>
#include <sdl3/render/render.hpp>

#include "voxelia/avatar/appearance.hpp"
#include "voxelia/avatar/mesh.hpp"

namespace sdl3 {
class Canvas;
}

namespace voxelia::avatar {

enum class PreviewPose : uint8_t { Idle, Run, Attack, Sit, Wave, Fly, Count };
enum class StudioLight : uint8_t { Neutral, Night, Neon, Biome, Count };
/// Partie du corps que la caméra encadre.
enum class PreviewFocus : uint8_t { Body, Head, Torso, Hands, Legs, Feet, Count };

struct PreviewCamera {
	float yaw = 0.45f;
	float pitch = 0.12f;
	float zoom = 1.0f; // 1 : la zone visée remplit la vue
	float panX = 0.f, panY = 0.f;
	PreviewFocus focus = PreviewFocus::Body;
	bool fit = false; // cadre au plus près ce qui est dessiné (vignettes de pièces)
};

struct PreviewSettings {
	PreviewPose pose = PreviewPose::Idle;
	StudioLight light = StudioLight::Neutral;
	bool gridBackground = true;
	bool gameplayPreview = false; // à l'échelle du monde, à côté de blocs et de la boîte de collision
	bool hideBody = false;		  // masque le corps de base pendant le sculptage d'une armure
	bool transparentBackground = false; // laisse voir le monde derrière (menu principal)
	float time = 0.f;
	ExpressionState expression{};
	float deploy = 1.f; // déploiement des ailes (0 … 1)
	std::span<const uint8_t> skin; // image 64×64 RGBA du skin de base (`Appearance::wearSkin`)
	const CustomVoxelGrid *gridBox = nullptr; // sculpture : volume de la grille en fil de fer
	std::optional<std::array<int, 3>> cursor; // voxel visé dans cette grille
};

class AvatarPreview {
public:
	/// Dessine le personnage dans `area` ; le modèle n'est reconstruit que si l'apparence change.
	void Draw(sdl3::Canvas &canvas, const Appearance &appearance, const sdl3::FRect &area, const PreviewCamera &camera, const PreviewSettings &settings);
	/// Voxel de `grid` sous le pointeur, d'après la dernière image. `outside` : la case libre devant
	/// la surface touchée (crayon) plutôt que la case pleine (gomme).
	[[nodiscard]] std::optional<std::array<int, 3>> PickCell(const CustomVoxelGrid &grid, float mouseX, float mouseY, bool outside) const;
	/// Triangles et tuiles d'atlas du dernier modèle dessiné.
	[[nodiscard]] const AvatarModel *Model() const noexcept { return m_instance.Model().get(); }

	struct Image;

private:
	void Compose(const Appearance &appearance, int width, int height, const PreviewCamera &camera, const PreviewSettings &settings);

	AvatarInstance m_instance;
	uint64_t m_key = 0;
	std::shared_ptr<Image> m_image; // tampons gardés d'une image à l'autre
	sdl3::Texture m_texture;
	sdl3::FRect m_area{};
	float m_centerY = 0.f, m_unit = 0.f; // cadrage lissé : hauteur visée, pixels par bloc
	float m_lastTime = -100.f, m_travel = 0.f;
	int m_samples = 1;
	float m_toSamples = 1.f; // unités d'interface → échantillons

	friend std::vector<uint8_t> RenderAvatar(const Appearance &, int, int, const PreviewCamera &, const PreviewSettings &);
	friend class ThumbnailCache;
};

/// Image RGBA hors écran (partage en PNG).
[[nodiscard]] std::vector<uint8_t> RenderAvatar(const Appearance &appearance, int width, int height, const PreviewCamera &camera, const PreviewSettings &settings);

/// Vignettes 3D réelles des choix de l'inspecteur : peu d'entre elles sont calculées par image, les
/// autres gardent leur dernière version ; un catalogue entier s'affiche donc sans à-coup.
class ThumbnailCache {
public:
	struct Request {
		std::string id;	  // unique dans l'interface : "part/cape", "species/elf"
		uint64_t key = 0; // change quand le contenu change
		std::function<Appearance()> look;
		PreviewFocus focus = PreviewFocus::Body;
		std::string onlyPart, onlySocket;
		float yaw = 0.45f;
	};
	void BeginFrame(int budget = 3) { m_budget = budget; }
	void Draw(sdl3::Canvas &canvas, const sdl3::FRect &area, const Request &request);

private:
	struct Entry {
		sdl3::Texture texture;
		uint64_t key = 0;
		bool ready = false;
	};
	std::unordered_map<std::string, Entry> m_entries;
	int m_budget = 3;
};

/// Pastille de couleur (palette, favoris).
void DrawOptionSwatch(sdl3::Canvas &canvas, const sdl3::FRect &area, sdl3::Color color, bool selected, bool hovered);

} // namespace voxelia::avatar
