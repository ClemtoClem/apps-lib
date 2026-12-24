#pragma once
/**
 * @file app.hpp
 * @brief Application graphique du remake : boucle SDL3, rendu 3D (sdl3::Renderer3D),
 *        menus, HUD et sauvegarde.
 */
#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <app/app.hpp>
#include <sdl3/render/render3d.hpp>

#include "asterix/game.hpp"
#include "asterix/obj_loader.hpp"
#include "asterix/story_data.hpp"

namespace asterix {

struct AppOptions {
	int level = 0;
	bool play = false;
	int quality = -1;
	int language = -1;
	std::string languageCode; ///< langue par code (« fr », « en »…) si --lang=code
	float zoom = 0.f;
	float at = -1.f;
	bool intro = false;         ///< démarre sur l'introduction (débogage/captures)
	std::string cutscene;      ///< force une scène (débogage/captures)
	int beat = 0;              ///< page de cutscene à afficher (débogage)
	bool stats = false;
};

class AsterixApp final : public app::Application {
public:
	explicit AsterixApp(AppOptions options) : m_options(options) {}

protected:
	bool OnInit() override;
	void OnFixedUpdate(double step) override;
	void OnUpdate(double frameSeconds) override;
	void OnOffscreen() override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	void OnShutdown() override;

private:
	enum class Screen : uint8_t { Menu, Cutscene, Playing, Paused, Options, LevelComplete, Victory, GameOver };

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
	[[nodiscard]] sdl3::TextureId TextureFor(ColorKey key);
	[[nodiscard]] sdl3::Material TerrainMaterial(ColorKey key);

	void StartLevel(int index, int score, int hearts);
	void StartNewGame();
	void ContinueGame();
	void RestartLevel();
	void BeginIntro();
	void StartCutsceneQueue(std::vector<const story::Scene *> scenes, int pendingLevel, bool victory);
	void BeginCutsceneScene(const story::Scene &scene);
	void AdvanceCutscene();
	void SkipCutsceneQueue();
	void FinishCutsceneQueue();
	void AfterLevelNext();
	[[nodiscard]] const story::Scene *CutsceneAfterLevel(int level) const;
	[[nodiscard]] std::string SceneTitle(const story::Scene &scene) const;
	void ActivateMainMenu();
	void OnLevelComplete();
	void BackFromOptions();
	void CycleLanguage(int delta);
	void CycleQuality(int delta);
	void SaveProgress();
	void LoadProgress();

	void CameraPosition(float dt, bool menu);
	void BuildLighting(sdl3::Lighting &lighting);
	void DrawScene();
	void DrawModel(std::string_view name, const math::FMatrix4 &transform, const math::FVector4 &tint = {1.f, 1.f, 1.f, 1.f});
	void DrawLevel();
	void DrawActors();
	void DrawHud(const sdl3::FRect &area);
	void DrawMenu(const sdl3::FRect &area);
	void DrawOptions(const sdl3::FRect &area);
	void DrawPause(const sdl3::FRect &area);
	void DrawLevelComplete(const sdl3::FRect &area);
	void DrawGameOver(const sdl3::FRect &area);
	void DrawVictory(const sdl3::FRect &area);
	void DrawCutscene(const sdl3::FRect &area);
	bool Button(const sdl3::FRect &rect, std::string_view label, bool primary = false, bool enabled = true);
	void Card(const sdl3::FRect &rect);
	[[nodiscard]] float MenuCardWidth(const sdl3::FRect &area) const;
	[[nodiscard]] std::filesystem::path SavePath() const;

	AppOptions m_options;
	std::unique_ptr<sdl3::Renderer3D> m_r3d;
	sdl3::RenderTarget3D m_target;
	sdl3::FRect m_view{};
	sdl3::Camera3D m_camera;
	math::FVector3 m_cameraEye{0.f, 3.f, 12.f};
	math::FVector3 m_cameraTarget{0.f, 1.f, 0.f};
	float m_cameraDistance = 9.8f;

	ModelLibrary m_library;
	std::unordered_map<std::string, GpuModel> m_gpuModels;
	std::vector<GpuTerrain> m_terrain;
	std::array<sdl3::TextureId, size_t(ColorKey::Count)> m_textures{};
	sdl3::MeshId m_waterMesh = 0;
	sdl3::MeshId m_backdropMesh = 0;
	sdl3::MeshId m_auraMesh = 0;
	sdl3::MeshId m_shadowMesh = 0;
	sdl3::Material m_waterMaterial;
	sdl3::Material m_backdropMaterial;
	sdl3::Material m_auraMaterial;
	sdl3::Material m_attackMaterial;
	sdl3::Material m_shadowMaterial;

	Game m_game;
	Screen m_screen = Screen::Menu;
	Screen m_optionsReturn = Screen::Menu;
	Input m_input;

	struct CutsceneBeat {
		std::string text;
		std::string sceneTitle;
	};
	std::vector<CutsceneBeat> m_beats;
	size_t m_beat = 0;
	std::vector<const story::Scene *> m_cutsceneQueue;
	size_t m_cutsceneIndex = 0;
	int m_pendingLevel = -1;
	bool m_pendingVictory = false;
	int m_completedLevel = -1;

	std::size_t m_language = 0; ///< indice dans i18n::Languages()
	int m_quality = 2;
	bool m_stats = false;
	float m_time = 0.f;
	int m_levelStartScore = 0;
	int m_menuSelection = 0;
	float m_screenShake = 0.f;
	float m_flash = 0.f;
	SaveData m_save;

	std::vector<math::FVector3> m_frameTorches; ///< positions des torches proches (lumières)
};

/// Point d'entrée (arguments : --level=N, --play, --quality=N, --lang=N, --stats).
int Run(int argc, char **argv);

} // namespace asterix
