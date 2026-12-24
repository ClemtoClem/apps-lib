#pragma once
/**
 * @file app.hpp
 * @brief Application graphique d'Ambre & Airain : boucle SDL3, rendu 3D
 *        (sdl3::Renderer3D), menus, HUD, effets et sauvegarde.
 */
#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <app/app.hpp>
#include <sdl3/render/render3d.hpp>

#include "ambre/game.hpp"
#include "ambre/obj_loader.hpp"

namespace ambre {

struct AppOptions {
	int level = 0;
	bool play = false;
	int quality = -1;
	int language = -1;
	std::string languageCode; ///< langue par code (« fr », « en »…) si --lang=code
	float zoom = 0.f;
	float at = -1.f;
	bool stats = false;
	bool borka = false;
};

class AmbreApp final : public app::Application {
public:
	explicit AmbreApp(AppOptions options) : m_options(options) {}

protected:
	bool OnInit() override;
	void OnFixedUpdate(double step) override;
	void OnUpdate(double frameSeconds) override;
	void OnOffscreen() override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	void OnShutdown() override;

private:
	enum class Screen : uint8_t { Menu, Playing, Paused, Options, LevelComplete, Victory, GameOver };

	struct GpuModel {
		std::vector<sdl3::MeshId> meshes;
		std::vector<sdl3::Material> materials;
	};
	struct GpuTerrain {
		sdl3::MeshId mesh = 0;
		sdl3::Material material;
	};
	struct SaveData {
		bool exists = false;
		bool progress = false;
		int level = 0;
		int score = 0;
		std::string language;
		int quality = 2;
	};

	bool LoadModels();
	void BuildLevelResources();
	void ReleaseLevelResources();
	[[nodiscard]] sdl3::Material TerrainMaterial(Surface surface) const;

	void StartLevel(int index, int score, int hearts);
	void StartNewGame();
	void ContinueGame();
	void RestartLevel();
	void ActivateMainMenu();
	void OnLevelComplete();
	void CycleLanguage(int delta);
	void CycleQuality(int delta);
	void SaveProgress();
	void LoadProgress();

	void CameraPosition(float dt, bool menu);
	void BuildLighting(sdl3::Lighting &lighting);
	void DrawScene();
	void DrawModel(std::string_view name, const math::FMatrix4 &transform, const math::FVector4 &tint = {1.f, 1.f, 1.f, 1.f});
	void DrawActors();
	void DrawEnemies();
	void DrawBursts();
	void DrawShadow(const math::FVector3 &feet, float radius);
	void DrawHud(const sdl3::FRect &area);
	void DrawBossBar(const sdl3::FRect &area);
	void DrawMenu(const sdl3::FRect &area);
	void DrawOptions(const sdl3::FRect &area);
	void DrawPause(const sdl3::FRect &area);
	void DrawLevelComplete(const sdl3::FRect &area);
	void DrawGameOver(const sdl3::FRect &area);
	void DrawVictory(const sdl3::FRect &area);
	bool Button(const sdl3::FRect &rect, std::string_view label, bool primary = false, bool enabled = true);
	void Card(const sdl3::FRect &rect);
	[[nodiscard]] sdl3::FRect CenteredCard(const sdl3::FRect &area, float width, float height) const;
	[[nodiscard]] std::filesystem::path SavePath() const;

	AppOptions m_options;
	std::unique_ptr<sdl3::Renderer3D> m_r3d;
	sdl3::RenderTarget3D m_target;
	sdl3::FRect m_view{};
	sdl3::Camera3D m_camera;
	math::FVector3 m_cameraEye{0.f, 3.f, 12.f};
	math::FVector3 m_cameraTarget{0.f, 1.f, 0.f};
	float m_cameraDistance = 10.f;

	ModelLibrary m_library;
	std::unordered_map<std::string, GpuModel> m_gpuModels;
	std::vector<GpuTerrain> m_terrain;
	std::array<sdl3::TextureId, size_t(Surface::Count)> m_textures{};
	sdl3::MeshId m_liquidMesh = 0;
	sdl3::MeshId m_backdropMesh = 0;
	sdl3::MeshId m_sphereMesh = 0;
	sdl3::MeshId m_cubeMesh = 0;
	sdl3::Material m_waterMaterial;
	sdl3::Material m_lavaMaterial;
	sdl3::Material m_auraMaterial;
	sdl3::Material m_swingMaterial;
	sdl3::Material m_shadowMaterial;
	sdl3::Material m_flameMaterial;
	sdl3::Material m_sparkMaterial;
	sdl3::Material m_hitMaterial;
	sdl3::Material m_amberMaterial;
	sdl3::Material m_splinterMaterial;
	sdl3::Material m_slamMaterial;
	sdl3::Material m_emberMaterial;

	Game m_game;
	Screen m_screen = Screen::Menu;
	Screen m_optionsReturn = Screen::Menu;
	Input m_input;

	std::size_t m_language = 0; ///< indice dans i18n::Languages()
	int m_quality = 2;
	bool m_stats = false;
	float m_time = 0.f;
	int m_levelStartScore = 0;
	int m_menuSelection = 0;
	float m_flash = 0.f;
	SaveData m_save;
};

/// Point d'entrée (arguments : --level=N, --play, --borka, --quality=N, --lang=N, --zoom=F, --at=X, --stats).
int Run(int argc, char **argv);

} // namespace ambre
