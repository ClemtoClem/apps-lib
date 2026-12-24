// Application d'Ambre & Airain : fenêtre SDL3, rendu 3D, effets, menus, HUD et sauvegarde.
#include "ambre/app.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include <core/log.hpp>
#include <sdl3/io/filesystem.hpp>
#include <ui/i18n.hpp>

#include "ambre/common.hpp"
#include "ambre/level.hpp"

namespace ambre {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

sdl3::Color Hex(uint32_t rgb, uint8_t alpha = 255) {
	return sdl3::Rgba(uint8_t((rgb >> 16) & 0xFF), uint8_t((rgb >> 8) & 0xFF), uint8_t(rgb & 0xFF), alpha);
}

uint32_t Hash(int x, int y, uint32_t seed) {
	uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed;
	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;
	return h;
}

float Hash01(int x, int y, uint32_t seed) { return float(Hash(x, y, seed) & 0xFFFFFF) / 16777215.f; }

/// Bruit de valeur périodique (période `period` cellules) : textures sans couture.
float Noise(float x, float y, uint32_t seed, int period) {
	const int xi = int(std::floor(x)), yi = int(std::floor(y));
	const float xf = x - float(xi), yf = y - float(yi);
	const float u = xf * xf * (3.f - 2.f * xf);
	const float v = yf * yf * (3.f - 2.f * yf);
	const auto h = [&](int a, int b) { return Hash01(((a % period) + period) % period, ((b % period) + period) % period, seed); };
	const float a = h(xi, yi), b = h(xi + 1, yi), c = h(xi, yi + 1), d = h(xi + 1, yi + 1);
	return (a + (b - a) * u) * (1.f - v) + (c + (d - c) * u) * v;
}

float Linearize(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }

struct SurfaceLook {
	uint32_t color;
	float roughness;
	float metallic;
	int style;
};

SurfaceLook LookOf(Surface surface) {
	switch (surface) {
	case Surface::Grass: return {0x6D9A46, 0.88f, 0.f, 0};
	case Surface::Dirt: return {0x7A5634, 0.90f, 0.f, 1};
	case Surface::Sand: return {0xD8C08A, 0.92f, 0.f, 1};
	case Surface::Plank: return {0x9A6B3E, 0.72f, 0.f, 3};
	case Surface::Stone: return {0xA39C90, 0.80f, 0.f, 2};
	case Surface::StoneDark: return {0x6E6A64, 0.82f, 0.f, 2};
	case Surface::Moss: return {0x5C7A3A, 0.90f, 0.f, 0};
	case Surface::Metal: return {0x7E6A52, 0.45f, 0.65f, 4};
	default: return {0x888888, 0.8f, 0.f, 2};
	}
}

/// Texture procédurale 64×64, répétable (1 répétition pour 2 m de terrain).
std::vector<uint8_t> MakeTexture(const SurfaceLook &look, uint32_t seed) {
	constexpr int kSize = 64;
	std::vector<uint8_t> pixels(size_t(kSize) * kSize * 4);
	const float br = float((look.color >> 16) & 0xFF) / 255.f;
	const float bg = float((look.color >> 8) & 0xFF) / 255.f;
	const float bb = float(look.color & 0xFF) / 255.f;
	for (int y = 0; y < kSize; ++y) {
		for (int x = 0; x < kSize; ++x) {
			const float n = Noise(float(x) * 0.25f, float(y) * 0.25f, seed, 16);
			float v = 0.80f + 0.32f * n + 0.06f * Hash01(x, y, seed + 17u);
			switch (look.style) {
			case 0: // herbe / mousse : brins sombres et clairs
				if (Hash01(x, y, seed + 3u) > 0.93f)
					v *= 0.72f;
				else if (Hash01(x, y, seed + 4u) > 0.96f)
					v *= 1.15f;
				break;
			case 1: // terre / sable : grains et cailloux
				if (Hash01(x, y, seed + 5u) > 0.95f)
					v *= 0.66f;
				break;
			case 2: { // pierre : dalles et joints
				const bool joint = (y % 32) < 2 || ((x + (y / 32) * 16) % 32) < 2;
				if (joint)
					v *= 0.62f;
				if (std::abs(Noise(float(x) * 0.12f, float(y) * 0.12f, seed + 7u, 8) - 0.5f) < 0.03f)
					v *= 0.75f;
				break;
			}
			case 3: { // planches : lames horizontales, nœuds, clous
				const int board = y / 16;
				v *= 0.92f + 0.12f * Hash01(board, 0, seed + 9u);
				v += 0.06f * std::sin(float(x) * 0.35f + float(board) * 2.f + n * 4.f);
				if ((y % 16) == 0)
					v *= 0.55f;
				if ((y % 16) == 8 && ((x + board * 21) % 64) < 2)
					v *= 0.5f;
				break;
			}
			case 4: { // métal : tôles rivetées
				v = 0.86f + 0.18f * n;
				if ((x % 32) < 1 || (y % 32) < 1)
					v *= 0.55f;
				const int rx = x % 32, ry = y % 32;
				if ((rx == 4 || rx == 28) && (ry == 4 || ry == 28))
					v *= 1.35f;
				break;
			}
			default: break;
			}
			uint8_t *p = &pixels[(size_t(y) * kSize + size_t(x)) * 4];
			p[0] = uint8_t(std::clamp(Linearize(br * v), 0.f, 1.f) * 255.f + 0.5f);
			p[1] = uint8_t(std::clamp(Linearize(bg * v), 0.f, 1.f) * 255.f + 0.5f);
			p[2] = uint8_t(std::clamp(Linearize(bb * v), 0.f, 1.f) * 255.f + 0.5f);
			p[3] = 255;
		}
	}
	return pixels;
}

math::FMatrix4 Rotation(const math::FVector3 &axis, float angle) {
	return sdl3::RotationMatrix(math::FQuaternion::AxisAngle(axis, angle));
}

math::FMatrix4 Place(const math::FVector3 &position, float yaw, float scale = 1.f) {
	return math::FMatrix4::Translation(position) * Rotation({0.f, 1.f, 0.f}, yaw) * math::FMatrix4::Scale({scale, scale, scale});
}

std::string FormatTime(float seconds) {
	const int total = std::max(0, int(seconds));
	return std::format("{:02d}:{:02d}", total / 60, total % 60);
}

int IntArg(std::string_view value, int fallback) {
	int result = fallback;
	const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
	return parsed.ec == std::errc{} ? result : fallback;
}

void AppendMesh(sdl3::MeshData &destination, const sdl3::MeshData &source, const math::FVector3 &offset) {
	const uint32_t base = uint32_t(destination.vertices.size());
	for (sdl3::MeshVertex vertex : source.vertices) {
		vertex.position += offset;
		destination.vertices.push_back(vertex);
	}
	for (const uint32_t index : source.indices)
		destination.indices.push_back(base + index);
}

sdl3::Material Glow(uint32_t color, float intensity, float opacity) {
	sdl3::Material m = sdl3::Material::Emissive(sdl3::Srgb(color), intensity);
	m.opacity = opacity;
	m.additive = true;
	m.doubleSided = true;
	m.castShadow = false;
	return m;
}

const char *EnemyModel(EnemyKind kind) {
	switch (kind) {
	case EnemyKind::Soldier: return "automate";
	case EnemyKind::Guard: return "gardien";
	default: return "colosse";
	}
}

} // namespace

// ── Ressources ──────────────────────────────────────────────────────────────

std::filesystem::path AmbreApp::SavePath() const {
	const std::string dir(sdl3::filesystem::AppDataDir(std::string(kGameName).c_str()).CStr());
	return std::filesystem::path(dir) / "save.txt";
}

bool AmbreApp::LoadModels() {
	std::filesystem::path directory = sdl3::filesystem::LocateResource("games/ambre-airain/assets/models");
	if (!std::filesystem::exists(directory))
		directory = sdl3::filesystem::LocateResource("assets/models");
	const std::vector<std::string> names = {
		"lio",	   "borka",	 "automate", "gardien", "colosse", "ambre",	  "braise",		"pain",		"phare",
		"caisse",  "caisse_fer", "maison", "olivier", "cedre",   "buisson", "rocher",	 "jarre",	"lanterne",
		"filet",   "barque",  "chevre",	  "ruine",	 "champignon", "cheminee", "enclume", "engrenage",
	};
	if (!m_library.Load(directory, names))
		return false;
	for (const std::string &name : names) {
		const Model *model = m_library.Find(name);
		if (!model)
			continue;
		GpuModel gpu;
		for (const ModelPart &part : model->parts) {
			const sdl3::MeshId id = m_r3d->Upload(part.mesh);
			if (id == 0)
				continue;
			gpu.meshes.push_back(id);
			gpu.materials.push_back(part.material);
		}
		if (!gpu.meshes.empty())
			m_gpuModels.emplace(name, std::move(gpu));
	}
	core::log::Info("ambre : {} modèles, {} triangles chargés", m_library.Count(), m_library.TriangleCount());
	return !m_gpuModels.empty();
}

bool AmbreApp::OnInit() {
	m_stats = m_options.stats;
	// Traductions : découvre games/ambre-airain/i18n (ou lang) automatiquement.
	i18n::SetupOptions setup;
	setup.appName = std::string(kGameName);
	setup.source = "fr";
	setup.fallback = "en";
	setup.preferred = ui::SystemLanguages();
	(void)i18n::Setup(setup);
	LoadProgress();
	if (m_options.quality >= 0 && m_options.quality <= 2)
		m_save.quality = m_options.quality;
	m_quality = std::clamp(m_save.quality, 0, 2);
	// Langue : option de lancement, sauvegarde, ou langue courante (système).
	std::string wanted = m_save.language;
	if (!m_options.languageCode.empty())
		wanted = m_options.languageCode;
	else if (m_options.language >= 0)
		wanted = m_options.language < int(i18n::Languages().size()) ? i18n::Languages()[size_t(m_options.language)].code : std::string();
	if (!wanted.empty() && wanted != i18n::CurrentLanguage())
		(void)i18n::LoadLanguage(wanted, i18n::LanguageDirectory(), "fr");
	m_language = i18n::LanguageIndex(i18n::Languages(), i18n::CurrentLanguage());
	if (m_options.zoom > 0.f)
		m_cameraDistance = std::clamp(m_options.zoom, 4.f, 18.f);
	SetTitle(std::string(i18n::Tr("window.title")));

	m_r3d = sdl3::Renderer3D::Create(Device());
	if (!m_r3d) {
		core::log::Error("ambre : Renderer3D indisponible");
		return false;
	}
	if (!LoadModels()) {
		core::log::Error("ambre : aucun modèle chargé (dossier assets/models)");
		return false;
	}

	m_sphereMesh = m_r3d->Upload(sdl3::MeshData::Sphere(1.f, 20, 12));
	m_cubeMesh = m_r3d->Upload(sdl3::MeshData::Box(1.f, 1.f, 1.f));
	m_auraMaterial = Glow(0xFF8A2A, 2.6f, 0.20f);
	m_swingMaterial = Glow(0xFFF1D0, 3.0f, 0.30f);
	m_flameMaterial = Glow(0xFFB347, 4.0f, 0.85f);
	m_sparkMaterial = Glow(0x7FF3FF, 4.0f, 0.9f);
	m_hitMaterial = Glow(0xFFE9A8, 4.5f, 0.9f);
	m_amberMaterial = Glow(0xFFA53A, 4.0f, 0.9f);
	m_emberMaterial = Glow(0xFF5A1E, 4.5f, 0.9f);
	m_slamMaterial = Glow(0xFFC27A, 2.2f, 0.35f);
	m_splinterMaterial = sdl3::Material::Plastic(sdl3::Srgb(0x8A5E36), 0.7f);
	m_shadowMaterial = sdl3::Material::Unlit(sdl3::Srgb(0x050403));
	m_shadowMaterial.opacity = 0.28f;
	m_shadowMaterial.castShadow = false;
	m_shadowMaterial.doubleSided = true;

	m_waterMaterial = sdl3::Material::Pbr(sdl3::Srgb(0x1F6E8C), 0.15f, 0.10f);
	m_waterMaterial.opacity = 0.74f;
	m_waterMaterial.doubleSided = true;
	m_waterMaterial.castShadow = false;
	m_lavaMaterial = sdl3::Material::Emissive(sdl3::Srgb(0xFF6A1A), 2.2f);
	m_lavaMaterial.castShadow = false;

	for (int i = 0; i < int(Surface::Count); ++i) {
		const std::vector<uint8_t> pixels = MakeTexture(LookOf(Surface(i)), uint32_t(211 + i * 53));
		m_textures[size_t(i)] = m_r3d->CreateTexture(pixels, 64, 64);
	}

	// Scène d'arrière-plan du menu : le niveau sauvegardé, ou le port.
	const int preview = m_save.progress ? std::clamp(m_save.level, 0, kLevelCount - 1) : 0;
	m_game.m_player.hero = m_options.borka ? Hero::Borka : Hero::Lio;
	m_game.Start(preview, m_save.progress ? m_save.score : 0, kMaxHearts);
	BuildLevelResources();
	m_cameraTarget = m_game.m_player.position;
	m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.6f, m_cameraDistance};

	if (m_options.play)
		StartLevel(std::clamp(m_options.level, 0, kLevelCount - 1), 0, kMaxHearts);
	if (m_options.at >= 0.f && m_screen == Screen::Playing) {
		m_game.Teleport(m_options.at);
		m_cameraTarget = m_game.m_player.position;
		m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.6f, m_cameraDistance};
	}
	return true;
}

void AmbreApp::BuildLevelResources() {
	ReleaseLevelResources();
	for (const TerrainLayer &layer : BuildTerrainLayers(m_game.GetLevel())) {
		const sdl3::MeshId id = m_r3d->Upload(layer.mesh);
		if (id != 0)
			m_terrain.push_back({id, TerrainMaterial(layer.surface)});
	}
	const Level &level = m_game.GetLevel();
	if (!level.liquidSpans.empty()) {
		sdl3::MeshData liquid;
		for (const math::FVector2 &span : level.liquidSpans)
			AppendMesh(liquid, sdl3::MeshData::Box(span.y - span.x, 0.08f, 13.5f), {(span.x + span.y) * 0.5f, 0.f, 0.f});
		m_liquidMesh = m_r3d->Upload(liquid);
	}
	m_backdropMesh = m_r3d->Upload(sdl3::MeshData::Box(level.maxX - level.minX + 90.f, 0.5f, 36.f));
	if (m_target.Ready())
		m_target.ResetHistory();
}

void AmbreApp::ReleaseLevelResources() {
	for (GpuTerrain &terrain : m_terrain)
		m_r3d->Release(terrain.mesh);
	m_terrain.clear();
	for (sdl3::MeshId *mesh : {&m_liquidMesh, &m_backdropMesh}) {
		if (*mesh != 0) {
			m_r3d->Release(*mesh);
			*mesh = 0;
		}
	}
}

sdl3::Material AmbreApp::TerrainMaterial(Surface surface) const {
	const SurfaceLook look = LookOf(surface);
	sdl3::Material material = sdl3::Material::Pbr(sdl3::Srgb(0xFFFFFF), look.metallic, look.roughness);
	const sdl3::TextureId texture = m_textures[std::min(size_t(surface), size_t(Surface::Count) - 1)];
	if (texture != 0)
		material.texture = texture;
	else
		material.color = sdl3::Srgb(look.color);
	return material;
}

// ── Progression ─────────────────────────────────────────────────────────────

void AmbreApp::LoadProgress() {
	m_save = {};
	std::ifstream file(SavePath());
	if (!file)
		return;
	m_save.exists = true;
	std::string line;
	while (std::getline(file, line)) {
		const size_t eq = line.find('=');
		if (eq == std::string::npos)
			continue;
		const std::string key = line.substr(0, eq);
		const int value = IntArg(std::string_view(line).substr(eq + 1), 0);
		if (key == "progress")
			m_save.progress = value != 0;
		else if (key == "level")
			m_save.level = std::clamp(value, 0, kLevelCount - 1);
		else if (key == "score")
			m_save.score = std::max(0, value);
		else if (key == "language") {
			// Ancien format : indice numérique dans l'ordre historique fr,en,de,es,it,nl.
			static constexpr std::string_view kLegacy[] = {"fr", "en", "de", "es", "it", "nl"};
			if (value >= 0 && value < int(std::size(kLegacy)))
				m_save.language = std::string(kLegacy[size_t(value)]);
			else {
				std::string code = line.substr(eq + 1);
				while (!code.empty() && code.front() == ' ')
					code.erase(code.begin());
				if (!code.empty())
					m_save.language = code;
			}
		}
		else if (key == "quality")
			m_save.quality = std::clamp(value, 0, 2);
	}
}

void AmbreApp::SaveProgress() {
	const std::filesystem::path path = SavePath();
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	std::ofstream file(path, std::ios::trunc);
	if (!file) {
		core::log::Warn("ambre : sauvegarde impossible : {}", path.string());
		return;
	}
	file << "level=" << m_save.level << '\n';
	file << "score=" << m_save.score << '\n';
	file << "progress=" << (m_save.progress ? 1 : 0) << '\n';
	file << "language=" << i18n::CurrentLanguage() << '\n';
	file << "quality=" << m_quality << '\n';
	m_save.exists = true;
	m_save.language = std::string(i18n::CurrentLanguage());
	m_save.quality = m_quality;
}

void AmbreApp::StartLevel(int index, int score, int hearts) {
	m_game.Start(std::clamp(index, 0, kLevelCount - 1), score, hearts);
	m_levelStartScore = score;
	BuildLevelResources();
	m_screen = Screen::Playing;
	m_input = {};
	m_flash = 0.f;
	m_cameraTarget = m_game.m_player.position;
	m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.6f, m_cameraDistance};
}

void AmbreApp::StartNewGame() {
	m_save.level = 0;
	m_save.score = 0;
	m_save.progress = true;
	SaveProgress();
	StartLevel(0, 0, kMaxHearts);
}

void AmbreApp::ContinueGame() {
	if (!m_save.progress) {
		StartNewGame();
		return;
	}
	StartLevel(m_save.level, m_save.score, kMaxHearts);
}

void AmbreApp::RestartLevel() { StartLevel(m_game.LevelIndex(), m_levelStartScore, kMaxHearts); }

void AmbreApp::OnLevelComplete() {
	const int level = m_game.LevelIndex();
	m_save.exists = true;
	m_save.progress = true;
	if (level + 1 < kLevelCount) {
		m_save.level = level + 1;
		m_save.score = m_game.m_score;
		m_screen = Screen::LevelComplete;
	} else {
		m_save.level = 0;
		m_save.score = 0;
		m_screen = Screen::Victory;
	}
	SaveProgress();
}

void AmbreApp::ActivateMainMenu() {
	int selection = std::clamp(m_menuSelection, 0, 3);
	if (selection == 1 && !m_save.progress)
		selection = 0;
	switch (selection) {
	case 0: StartNewGame(); break;
	case 1: ContinueGame(); break;
	case 2:
		m_optionsReturn = Screen::Menu;
		m_screen = Screen::Options;
		break;
	default: RequestQuit(); break;
	}
}

void AmbreApp::CycleLanguage(int delta) {
	const auto &languages = i18n::Languages();
	if (languages.empty())
		return;
	const int count = int(languages.size());
	int value = (int(m_language) + delta) % count;
	if (value < 0)
		value += count;
	if (i18n::LoadLanguage(languages[size_t(value)].code, i18n::LanguageDirectory(), "fr"))
		m_language = size_t(value);
	SaveProgress();
}

void AmbreApp::CycleQuality(int delta) {
	m_quality = std::clamp(m_quality + delta, 0, 2);
	SaveProgress();
	if (m_target.Ready())
		m_target.ResetHistory();
}

// ── Boucle ──────────────────────────────────────────────────────────────────

void AmbreApp::OnFixedUpdate(double step) {
	if (m_screen != Screen::Playing)
		return;
	m_game.Update(m_input, float(step));
	m_input.jumpPressed = false;
	m_input.attackPressed = false;
	m_input.switchCharacter = false;
	if (m_game.State() == GameState::LevelComplete) {
		OnLevelComplete();
	} else if (m_game.State() == GameState::GameOver) {
		m_screen = Screen::GameOver;
		m_flash = 0.35f;
	}
}

void AmbreApp::OnUpdate(double frameSeconds) {
	m_time += std::clamp(float(frameSeconds), 0.f, 0.1f);
	m_flash = std::max(0.f, m_flash - float(frameSeconds));
	sdl3::EventsManager &ev = Events();

	if (ev.Key(SDLK_ESCAPE).IsJustPressed() && !Ui().WantsKeyboard()) {
		switch (m_screen) {
		case Screen::Playing: m_screen = Screen::Paused; break;
		case Screen::Paused: m_screen = Screen::Playing; break;
		case Screen::Options: m_screen = m_optionsReturn; break;
		default: break;
		}
	}

	// Les appuis « juste pressés » s'accumulent jusqu'au prochain pas fixe.
	const Input previous = m_input;
	m_input = {};
	m_input.jumpPressed = previous.jumpPressed;
	m_input.attackPressed = previous.attackPressed;
	m_input.switchCharacter = previous.switchCharacter;
	const auto pressed = [&](std::initializer_list<SDL_Keycode> keys) {
		return std::any_of(keys.begin(), keys.end(), [&](SDL_Keycode k) { return ev.Key(k).IsPressed(); });
	};
	const auto just = [&](std::initializer_list<SDL_Keycode> keys) {
		return std::any_of(keys.begin(), keys.end(), [&](SDL_Keycode k) { return ev.Key(k).IsJustPressed(); });
	};

	switch (m_screen) {
	case Screen::Playing:
		m_input.left = pressed({SDLK_A, SDLK_Q, SDLK_LEFT});
		m_input.right = pressed({SDLK_D, SDLK_RIGHT});
		m_input.jumpHeld = pressed({SDLK_SPACE, SDLK_W, SDLK_Z, SDLK_UP});
		m_input.jumpPressed |= just({SDLK_SPACE, SDLK_W, SDLK_Z, SDLK_UP});
		m_input.attackPressed |= just({SDLK_E, SDLK_X, SDLK_J}) || ev[sdl3::MouseButton::Left].IsJustPressed();
		m_input.switchCharacter |= just({SDLK_TAB, SDLK_C});
		if (ev.WheelY() != 0.f)
			m_cameraDistance = std::clamp(m_cameraDistance - ev.WheelY() * 0.7f, 7.f, 18.f);
		break;
	case Screen::Menu:
		if (just({SDLK_UP, SDLK_W}))
			m_menuSelection = (m_menuSelection + 3) % 4;
		if (just({SDLK_DOWN, SDLK_S}))
			m_menuSelection = (m_menuSelection + 1) % 4;
		if (just({SDLK_RETURN}))
			ActivateMainMenu();
		break;
	case Screen::Paused:
		if (just({SDLK_RETURN}))
			m_screen = Screen::Playing;
		break;
	case Screen::LevelComplete:
		if (just({SDLK_RETURN}))
			StartLevel(m_game.LevelIndex() + 1, m_game.m_score, std::max(1, m_game.m_player.hearts));
		break;
	case Screen::GameOver:
		if (just({SDLK_RETURN}))
			RestartLevel();
		break;
	case Screen::Victory:
		if (just({SDLK_RETURN}))
			m_screen = Screen::Menu;
		break;
	default: break;
	}
}

void AmbreApp::OnOffscreen() {
	if (Window().IsMinimized())
		return;
	const float logicalW = m_view.w > 0.f ? m_view.w : float(Width());
	const float logicalH = m_view.h > 0.f ? m_view.h : float(Height());
	const float scale = Canvas().Scale() > 0.f ? Canvas().Scale() : 1.f;
	const float renderScale = m_quality == 0 ? 0.75f : (m_quality == 1 ? 0.9f : 1.f);
	const int width = std::max(320, int(logicalW * scale * renderScale));
	const int height = std::max(180, int(logicalH * scale * renderScale));
	if (!m_target.Resize(*m_r3d, &Renderer(), width, height))
		return;

	const float dt = std::clamp(FrameSeconds(), 0.001f, 0.1f);
	CameraPosition(dt, m_screen == Screen::Menu);
	m_camera.position = m_cameraEye;
	m_camera.target = m_cameraTarget;
	// Secousse : décalage pseudo-aléatoire de la caméra (coups puissants, Colosse).
	if (m_screen == Screen::Playing && m_game.m_shake > 0.f) {
		const float s = m_game.m_shake * m_game.m_shake * 0.22f;
		const math::FVector3 jitter{std::sin(m_time * 71.f) * s, std::cos(m_time * 63.f) * s, 0.f};
		m_camera.position += jitter;
		m_camera.target += jitter * 0.6f;
	}
	m_camera.fovY = 50.f * math::DEG2RAD;
	m_camera.zNear = 0.1f;
	m_camera.zFar = 240.f;

	sdl3::Lighting lighting;
	BuildLighting(lighting);
	DrawScene();

	auto command = Device().AcquireCommandBuffer();
	m_r3d->Render(command, m_target, m_camera, lighting);
	(void)command.Submit();
}

void AmbreApp::CameraPosition(float dt, bool menu) {
	const float smooth = 1.f - std::exp(-dt * 6.f);
	if (menu) {
		const float angle = m_time * 0.11f;
		const float radius = 13.5f;
		m_cameraTarget = math::FVector3{7.f + std::sin(angle * 0.7f) * 2.f, 1.0f, 0.f};
		const math::FVector3 desired = m_cameraTarget + math::FVector3{std::sin(angle) * radius, 3.6f, std::cos(angle) * radius};
		m_cameraEye = m_cameraEye + (desired - m_cameraEye) * smooth;
		return;
	}
	const PlayerState &player = m_game.m_player;
	// Dans l'arène, la caméra recule et se centre entre le héros et le Colosse.
	math::FVector3 focus = player.position + math::FVector3{player.facing * 0.9f, 0.8f, 0.f};
	float distance = m_cameraDistance;
	if (const EnemyState *boss = m_game.Boss(); boss && m_game.BossEngaged() && boss->Visible()) {
		focus.x = (player.position.x + boss->position.x) * 0.5f;
		focus.y = std::max(focus.y, 1.8f);
		distance = std::max(distance, 12.5f + std::abs(player.position.x - boss->position.x) * 0.25f);
	}
	const math::FVector3 desiredEye = focus + math::FVector3{0.f, 2.6f + distance * 0.04f, distance};
	m_cameraTarget = m_cameraTarget + (focus - m_cameraTarget) * smooth;
	m_cameraEye = m_cameraEye + (desiredEye - m_cameraEye) * smooth;
}

void AmbreApp::BuildLighting(sdl3::Lighting &lighting) {
	lighting = {};
	const Level &level = m_game.GetLevel();
	lighting.sun.direction = level.sunDirection.Normalized();
	lighting.sun.color = level.sunColor;
	lighting.sun.intensity = level.sunIntensity;
	lighting.sun.castShadow = m_quality > 0;
	lighting.sun.shadowCenter = {m_game.m_player.position.x, 0.f, 0.f};
	lighting.sun.shadowExtent = level.shadowExtent;
	lighting.environment.zenith = level.skyZenith;
	lighting.environment.horizon = level.skyHorizon;
	lighting.environment.ground = level.groundColor;
	lighting.environment.fogColor = level.fogColor;
	lighting.environment.fogDensity = level.fogDensity;
	lighting.environment.intensity = level.ambient;
	lighting.environment.drawSky = true;
	lighting.environment.showSun = true;
	lighting.exposure = level.exposure;
	lighting.time = m_time;
	lighting.post.bloomStrength = m_quality >= 1 ? 0.38f : 0.f;
	lighting.post.bloomThreshold = 1.05f;
	lighting.post.raysStrength = m_quality >= 2 ? (level.liquid == Liquid::Lava ? 0.16f : 0.40f) : 0.f;
	lighting.post.saturation = 1.08f;
	lighting.post.vignette = 0.32f;
	lighting.post.fxaa = true;
	lighting.post.dither = true;
	lighting.post.taa.enabled = m_quality >= 2;
	lighting.post.taa.feedback = 0.86f;
	lighting.post.taa.jitter = 1.f;
	lighting.post.taa.sharpness = 0.22f;

	// Les quatre lanternes les plus proches deviennent des lumières ponctuelles.
	const math::FVector3 &player = m_game.m_player.position;
	std::vector<std::pair<float, size_t>> nearest;
	for (size_t i = 0; i < level.lanterns.size(); ++i)
		nearest.emplace_back(level.lanterns[i].DistanceSq(player), i);
	std::sort(nearest.begin(), nearest.end());
	for (size_t i = 0; i < std::min<size_t>(4, nearest.size()); ++i) {
		sdl3::PointLight light;
		light.position = level.lanterns[nearest[i].second] + math::FVector3{0.28f, 1.25f, 0.f};
		light.color = sdl3::Srgb(level.lanternColor);
		light.intensity = 4.f + std::sin(m_time * 7.3f + float(i) * 1.7f) * 0.6f;
		light.range = 8.5f;
		lighting.points.push_back(light);
	}
	if (m_game.Powered()) {
		sdl3::PointLight light;
		light.position = player + math::FVector3{0.f, 0.6f, 0.f};
		light.color = sdl3::Srgb(0xFF8A3A);
		light.intensity = 8.f;
		light.range = 7.f;
		lighting.points.push_back(light);
	}
	if (m_game.GoalReady()) {
		sdl3::PointLight light;
		light.position = level.goal + math::FVector3{0.f, 3.6f, 0.f};
		light.color = sdl3::Srgb(0xFFB347);
		light.intensity = 10.f + std::sin(m_time * 9.f) * 1.5f;
		light.range = 12.f;
		lighting.points.push_back(light);
	}
	// Lueur du métal en fusion sous le joueur.
	if (level.liquid == Liquid::Lava) {
		for (const math::FVector2 &span : level.liquidSpans) {
			const float cx = (span.x + span.y) * 0.5f;
			if (std::abs(cx - player.x) > 14.f)
				continue;
			sdl3::PointLight light;
			light.position = {cx, level.liquidY + 0.8f, 0.5f};
			light.color = sdl3::Srgb(0xFF5A1E);
			light.intensity = 6.f + std::sin(m_time * 3.f + cx) * 1.f;
			light.range = 6.f;
			lighting.points.push_back(light);
		}
	}
}

// ── Scène ───────────────────────────────────────────────────────────────────

void AmbreApp::DrawModel(std::string_view name, const math::FMatrix4 &transform, const math::FVector4 &tint) {
	const auto it = m_gpuModels.find(std::string(name));
	if (it == m_gpuModels.end())
		return;
	const GpuModel &model = it->second;
	for (size_t i = 0; i < model.meshes.size(); ++i)
		m_r3d->Draw(model.meshes[i], transform, model.materials[i], tint);
}

void AmbreApp::DrawShadow(const math::FVector3 &feet, float radius) {
	if (m_sphereMesh != 0)
		m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(feet + math::FVector3{0.f, 0.02f, 0.f}) * math::FMatrix4::Scale({radius, 0.015f, radius * 0.6f}),
					m_shadowMaterial);
}

void AmbreApp::DrawScene() {
	const Level &level = m_game.GetLevel();
	if (m_backdropMesh != 0)
		m_r3d->Draw(m_backdropMesh, math::FMatrix4::Translation({(level.minX + level.maxX) * 0.5f, -0.30f, -19.f}), TerrainMaterial(level.backdropSurface));
	for (const GpuTerrain &terrain : m_terrain)
		m_r3d->Draw(terrain.mesh, math::FMatrix4::Identity(), terrain.material);

	// Mer (légère houle) ou métal en fusion (pulsation).
	if (m_liquidMesh != 0) {
		const bool lava = level.liquid == Liquid::Lava;
		const float swell = lava ? std::sin(m_time * 1.6f) * 0.04f : std::sin(m_time * 1.1f) * 0.06f;
		m_r3d->Draw(m_liquidMesh, math::FMatrix4::Translation({0.f, level.liquidY + swell, 0.f}), lava ? m_lavaMaterial : m_waterMaterial);
	}

	for (const Decor &decor : level.backdrop)
		DrawModel(decor.model, Place(decor.position, decor.yaw, decor.scale));
	for (const Decor &decor : level.decorations)
		DrawModel(decor.model, Place(decor.position, decor.yaw, decor.scale));

	// Phare : la flamme s'allume dès que l'objectif est rempli.
	DrawModel("phare", Place(level.goal, 0.f));
	if (m_game.GoalReady() && m_sphereMesh != 0) {
		for (int i = 0; i < 3; ++i) {
			const float t = m_time * (2.4f + float(i) * 0.7f) + float(i) * 2.1f;
			const float s = 0.55f - float(i) * 0.13f + std::sin(t) * 0.05f;
			const math::FVector3 p = level.goal + math::FVector3{std::sin(t * 0.7f) * 0.06f, 3.35f + float(i) * 0.32f, 0.f};
			m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(p) * math::FMatrix4::Scale({s, s * 1.5f, s}), m_flameMaterial);
		}
	}

	// Caisses (secousse quand un coup ne suffit pas à les briser).
	for (const CrateState &crate : m_game.m_crates) {
		if (crate.broken)
			continue;
		const float wobble = crate.shake > 0.f ? std::sin(crate.shake * 60.f) * 0.06f * crate.shake / 0.3f : 0.f;
		const math::FVector3 base = crate.center - math::FVector3{0.f, kCrateSize * 0.5f, 0.f};
		DrawModel(crate.heavy ? "caisse_fer" : "caisse", math::FMatrix4::Translation(base) * Rotation({0.f, 0.f, 1.f}, wobble));
	}

	DrawActors();
	DrawBursts();
}

void AmbreApp::DrawEnemies() {
	for (const EnemyState &enemy : m_game.m_enemies) {
		if (!enemy.Visible())
			continue;
		const char *model = EnemyModel(enemy.kind);
		const float yaw = enemy.direction >= 0.f ? 0.f : kPi;
		const math::FVector4 tint = enemy.flash > 0.f ? math::FVector4{2.2f, 2.0f, 1.8f, 1.f} : math::FVector4{1.f, 1.f, 1.f, 1.f};

		if (enemy.mode == EnemyMode::Launched) {
			// Projeté : vrille autour de son centre.
			const float height = enemy.kind == EnemyKind::Colossus ? 1.8f : 0.85f;
			const math::FMatrix4 m = math::FMatrix4::Translation(enemy.position + math::FVector3{0.f, height, 0.f}) * Rotation({0.f, 0.f, 1.f}, enemy.spin) *
									 Rotation({1.f, 0.f, 0.f}, enemy.spin * 0.35f) * math::FMatrix4::Translation({0.f, -height, 0.f}) *
									 Rotation({0.f, 1.f, 0.f}, yaw);
			DrawModel(model, m, tint);
			continue;
		}

		float lean = 0.f;
		float bob = 0.f;
		switch (enemy.mode) {
		case EnemyMode::Patrol:
		case EnemyMode::Chase: bob = std::abs(std::sin(enemy.anim)) * 0.05f; break;
		case EnemyMode::Windup: lean = -0.28f; break; // armé, penché en arrière (lisible)
		case EnemyMode::Strike: lean = 0.38f; break;
		case EnemyMode::Stunned: lean = std::sin(m_time * 30.f) * 0.12f - 0.1f; break;
		default: break;
		}
		const math::FMatrix4 m = math::FMatrix4::Translation(enemy.position + math::FVector3{0.f, bob, 0.f}) * Rotation({0.f, 1.f, 0.f}, yaw) *
								 Rotation({0.f, 0.f, 1.f}, -lean);
		DrawModel(model, m, tint);
		DrawShadow(enemy.position, enemy.kind == EnemyKind::Colossus ? 1.2f : 0.42f);

		// Signal de préparation : l'œil de l'automate s'embrase.
		if (enemy.mode == EnemyMode::Windup && m_sphereMesh != 0) {
			const float eyeY = enemy.kind == EnemyKind::Colossus ? 3.34f : (enemy.kind == EnemyKind::Guard ? 1.61f : 1.47f);
			const float eyeX = enemy.kind == EnemyKind::Colossus ? 0.32f : 0.19f;
			const math::FVector3 eye = enemy.position + math::FVector3{eyeX * enemy.direction, eyeY, 0.f};
			const float s = (enemy.kind == EnemyKind::Colossus ? 0.35f : 0.13f) * (1.f + std::sin(m_time * 40.f) * 0.2f);
			m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(eye) * math::FMatrix4::Scale({s, s, s}), m_sparkMaterial);
		}
	}
}

void AmbreApp::DrawActors() {
	// Collectibles (rotation, flottement, saut à la sortie d'une caisse).
	for (const PickupState &pickup : m_game.m_pickups) {
		if (pickup.taken)
			continue;
		const float bob = std::sin(m_time * 2.2f + pickup.phase) * 0.10f;
		const float jump = pickup.pop > 0.f ? std::sin(pickup.pop / 0.6f * kPi) * 0.9f : 0.f;
		const float yaw = m_time * 1.1f + pickup.phase;
		const math::FVector3 base = pickup.position + math::FVector3{0.f, 0.15f + bob + jump, 0.f};
		switch (pickup.type) {
		case PickupType::Amber: DrawModel("ambre", Place(base, yaw, 0.85f)); break;
		case PickupType::Ember: DrawModel("braise", Place(base, yaw, 1.0f)); break;
		case PickupType::Bread: DrawModel("pain", Place(base, yaw, 1.1f)); break;
		}
		DrawShadow(pickup.position, 0.26f);
	}

	DrawEnemies();

	// Héros : inclinaison de course, saut, coups du combo.
	const PlayerState &player = m_game.m_player;
	const bool blink = player.invulnerable > 0.f && std::fmod(m_time * 18.f, 2.f) < 1.f;
	math::FVector4 tint{1.f, 1.f, 1.f, 1.f};
	if (blink)
		tint = {1.8f, 1.8f, 1.8f, 1.f};
	else if (player.switchFlash > 0.f)
		tint = {1.f + player.switchFlash * 3.f, 1.f + player.switchFlash * 3.f, 1.f + player.switchFlash * 3.f, 1.f};

	const math::FVector3 feet = player.position - math::FVector3{0.f, kPlayerHalfHeight, 0.f};
	const float yaw = player.facing >= 0.f ? 0.f : kPi;
	float bob = 0.f;
	float lean = 0.f;
	float twist = 0.f;
	if (player.moving && player.grounded)
		bob = std::abs(std::sin(player.anim)) * 0.06f;
	if (!player.grounded)
		lean = std::clamp(-player.velocity.y * 0.018f, -0.18f, 0.18f);
	else if (player.moving)
		lean = 0.08f;
	float flip = 0.f;
	if (!player.grounded && player.airJumpUsed && player.velocity.y > 0.f)
		flip = (1.f - std::clamp(player.velocity.y / 9.f, 0.f, 1.f)) * 2.f * kPi; // salto du double saut
	if (player.attacking > 0.f) {
		const float total = player.combo == 2 ? 0.30f : 0.22f;
		const float t = 1.f - player.attacking / total;
		const float swing = std::sin(t * kPi);
		switch (player.combo) {
		case 0: lean += swing * 0.18f; break;
		case 1: twist = swing * 0.6f; break;
		default: lean += swing * 0.32f; break;
		}
	}
	const float scale = m_game.Powered() ? 1.06f : 1.f;
	const math::FMatrix4 body = math::FMatrix4::Translation(feet + math::FVector3{0.f, bob, 0.f}) * Rotation({0.f, 1.f, 0.f}, yaw + twist) *
								math::FMatrix4::Translation({0.f, 0.8f, 0.f}) * Rotation({0.f, 0.f, 1.f}, -lean - flip) *
								math::FMatrix4::Translation({0.f, -0.8f, 0.f}) * math::FMatrix4::Scale({scale, scale, scale});
	DrawModel(player.hero == Hero::Lio ? "lio" : "borka", body, tint);
	DrawShadow(feet, player.hero == Hero::Borka ? 0.48f : 0.34f);

	if (m_game.Powered() && m_sphereMesh != 0) {
		const float pulse = 1.f + std::sin(m_time * 5.f) * 0.06f;
		const float h = player.hero == Hero::Borka ? 1.35f : 1.15f;
		m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(player.position + math::FVector3{0.f, 0.15f, 0.f}) * math::FMatrix4::Scale({0.95f * pulse, h * pulse, 0.95f * pulse}),
					m_auraMaterial);
	}
	// Arc du coup : un éclat qui balaie devant le héros, plus grand au coup final.
	if (player.attacking > 0.f && m_sphereMesh != 0) {
		const HeroStats &stats = StatsOf(player.hero);
		const float total = player.combo == 2 ? 0.30f : 0.22f;
		const float t = 1.f - player.attacking / total;
		const float reach = stats.reach * (player.combo == 2 ? 1.2f : 1.f) * (0.5f + t * 0.6f);
		const float arc = (player.combo == 1 ? -0.5f : 0.6f) * (1.f - 2.f * t);
		const float s = player.combo == 2 ? 0.55f : 0.38f;
		const math::FVector3 hit = player.position + math::FVector3{player.facing * reach, arc, 0.f};
		m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(hit) * math::FMatrix4::Scale({s, s * 0.7f, s}), m_swingMaterial);
	}
}

void AmbreApp::DrawBursts() {
	if (m_sphereMesh == 0)
		return;
	for (const Burst &burst : m_game.m_bursts) {
		const float t = 1.f - burst.life / burst.total; // 0 → 1
		if (burst.kind == BurstKind::Slam) {
			// Onde de choc : anneau aplati qui s'élargit.
			const float r = (0.6f + t * 4.4f) * burst.size * 0.45f;
			m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(burst.position) * math::FMatrix4::Scale({r, 0.08f + (1.f - t) * 0.25f, r * 0.4f}), m_slamMaterial,
						{1.f, 1.f, 1.f, 1.f - t});
			continue;
		}
		const sdl3::Material *material = &m_hitMaterial;
		int count = 8;
		float speed = 2.6f;
		float gravity = 0.f;
		float size = 0.07f;
		switch (burst.kind) {
		case BurstKind::Spark: material = &m_sparkMaterial; count = 10; speed = 3.2f; gravity = 4.f; size = 0.05f; break;
		case BurstKind::Amber: material = &m_amberMaterial; count = 10; speed = 2.2f; gravity = -1.f; size = 0.06f; break;
		case BurstKind::Ember: material = &m_emberMaterial; count = 12; speed = 2.8f; gravity = -2.f; size = 0.07f; break;
		case BurstKind::Splinter: material = &m_splinterMaterial; count = 10; speed = 3.6f; gravity = 12.f; size = 0.09f; break;
		default: break;
		}
		const uint32_t seed = uint32_t(std::abs(burst.position.x) * 97.f) + uint32_t(burst.kind) * 131u;
		const float elapsed = t * burst.total;
		for (int i = 0; i < count; ++i) {
			const float a = Hash01(i, 0, seed) * 2.f * kPi;
			const float e = (Hash01(i, 1, seed) - 0.3f) * kPi * 0.8f;
			const math::FVector3 dir{std::cos(a) * std::cos(e), std::sin(e) + 0.4f, std::sin(a) * std::cos(e) * 0.6f};
			const float v = speed * (0.6f + Hash01(i, 2, seed) * 0.6f) * burst.size;
			const math::FVector3 p = burst.position + dir * (v * elapsed) - math::FVector3{0.f, 0.5f * gravity * elapsed * elapsed, 0.f};
			const float s = size * (1.f - t * 0.7f) * std::sqrt(burst.size);
			if (burst.kind == BurstKind::Splinter && m_cubeMesh != 0)
				m_r3d->Draw(m_cubeMesh, math::FMatrix4::Translation(p) * Rotation({0.3f, 1.f, 0.5f}, elapsed * 9.f + float(i)) * math::FMatrix4::Scale({s * 2.2f, s, s}),
							*material);
			else
				m_r3d->Draw(m_sphereMesh, math::FMatrix4::Translation(p) * math::FMatrix4::Scale({s, s, s}), *material, {1.f, 1.f, 1.f, 1.f - t});
		}
	}
}

// ── Interface ───────────────────────────────────────────────────────────────

void AmbreApp::Card(const sdl3::FRect &rect) {
	sdl3::Canvas &c = Canvas();
	c.FillRoundRect(rect, 14.f, Hex(kBronze, 236));
	c.StrokeRoundRect(rect, 14.f, Hex(kAmber), 2.5f);
	c.StrokeRoundRect(rect.Inset(7.f), 10.f, Hex(kAmber, 70), 1.f);
}

sdl3::FRect AmbreApp::CenteredCard(const sdl3::FRect &area, float width, float height) const {
	const float w = std::min(width, area.w - 48.f);
	const float h = std::min(height, area.h - 48.f);
	return {area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
}

bool AmbreApp::Button(const sdl3::FRect &rect, std::string_view label, bool primary, bool enabled) {
	sdl3::Canvas &c = Canvas();
	ui::Context &u = Ui();
	const bool hover = enabled && u.MouseOver(rect);
	sdl3::Color fill = enabled ? (primary ? Hex(kAmber) : Hex(0x3C3026)) : Hex(0x2A2520, 210);
	if (hover)
		fill = primary ? Hex(kAmberLight) : Hex(0x55432F);
	c.FillRoundRect(rect, 8.f, fill);
	c.StrokeRoundRect(rect, 8.f, enabled ? Hex(kAmber, 200) : Hex(0x5A5045), 1.5f);
	c.TextCentered(rect, label, enabled ? (primary ? Hex(kInk) : Hex(kSand)) : Hex(0x857A6C), primary ? 19.f : 17.f, sdl3::CanvasFont::Bold);
	return enabled && hover && u.MousePressed();
}

void AmbreApp::DrawMenu(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x07060A, 110));
	const float w = std::min(400.f, std::max(290.f, area.w - 56.f));
	const float h = std::min(520.f, area.h - 48.f);
	const float x = area.x + 42.f;
	const float y = area.y + (area.h - h) * 0.5f;
	const sdl3::FRect card{x, y, w, h};
	Card(card);

	c.TextCentered({x + 12.f, y + 28.f, w - 24.f, 46.f}, i18n::Tr("menu.title"), Hex(kAmber), 44.f, sdl3::CanvasFont::Bold);
	c.TextCentered({x + 12.f, y + 76.f, w - 24.f, 30.f}, i18n::Tr("menu.titleAccent"), Hex(0xC9A27A), 24.f, sdl3::CanvasFont::Bold);
	c.TextCentered({x + 18.f, y + 110.f, w - 36.f, 30.f}, i18n::Tr("menu.subtitle"), Hex(0xBFAE94), 13.f);

	const std::string_view labels[4] = {i18n::Tr("menu.newGame"), i18n::Tr("menu.continue"), i18n::Tr("menu.options"), i18n::Tr("menu.quit")};
	const bool enabled[4] = {true, m_save.progress, true, true};
	const float buttonH = 46.f;
	const float startY = y + 158.f;
	for (int i = 0; i < 4; ++i) {
		const sdl3::FRect rect{x + 34.f, startY + float(i) * (buttonH + 12.f), w - 68.f, buttonH};
		if (Button(rect, labels[i], i == m_menuSelection, enabled[i])) {
			m_menuSelection = i;
			ActivateMainMenu();
			return;
		}
	}
	const std::string saveText = m_save.progress ? i18n::Fmt("menu.saveInfo", m_save.level + 1, m_save.score) : std::string(i18n::Tr("menu.noSave"));
	c.TextCentered({x + 20.f, card.Bottom() - 62.f, w - 40.f, 22.f}, saveText, Hex(0xBFAE94), 13.f);
	c.TextCentered({x + 16.f, card.Bottom() - 38.f, w - 32.f, 20.f}, i18n::Tr("menu.navigation"), Hex(0x8F7F68), 12.f);

	c.TextCentered({area.x + 8.f, area.Bottom() - 52.f, area.w - 16.f, 20.f}, i18n::Tr("controls.runJump"), Hex(kSand, 210), 13.f);
	c.TextCentered({area.x + 8.f, area.Bottom() - 30.f, area.w - 16.f, 20.f}, i18n::Tr("controls.combo"), Hex(kSand, 180), 12.f);
}

void AmbreApp::DrawOptions(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x07060A, 160));
	const sdl3::FRect card = CenteredCard(area, 540.f, 340.f);
	Card(card);
	c.TextCentered({card.x, card.y + 22.f, card.w, 36.f}, i18n::Tr("menu.options"), Hex(kAmber), 28.f, sdl3::CanvasFont::Bold);

	const float rowY = card.y + 88.f;
	const float rowH = 52.f;
	const float labelX = card.x + 28.f;
	const float arrowW = 44.f;
	c.Text(labelX, rowY + 15.f, i18n::Tr("options.language"), Hex(kSand), 17.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x + card.w * 0.38f, rowY + 8.f, card.w * 0.32f, 28.f}, m_language < i18n::Languages().size() ? i18n::Languages()[m_language].name : std::string(), Hex(kSand), 17.f);
	if (Button({card.Right() - 126.f, rowY + 4.f, arrowW, 40.f}, "<"))
		CycleLanguage(-1);
	if (Button({card.Right() - 72.f, rowY + 4.f, arrowW, 40.f}, ">"))
		CycleLanguage(1);

	c.Text(labelX, rowY + rowH + 15.f, i18n::Tr("options.quality"), Hex(kSand), 17.f, sdl3::CanvasFont::Bold);
	const char *qualityKey = m_quality == 0 ? "options.quality.low" : (m_quality == 1 ? "options.quality.medium" : "options.quality.high");
	c.TextCentered({card.x + card.w * 0.38f, rowY + rowH + 8.f, card.w * 0.32f, 28.f}, i18n::Tr(qualityKey), Hex(kSand), 17.f);
	if (Button({card.Right() - 126.f, rowY + rowH + 4.f, arrowW, 40.f}, "<"))
		CycleQuality(-1);
	if (Button({card.Right() - 72.f, rowY + rowH + 4.f, arrowW, 40.f}, ">"))
		CycleQuality(1);

	if (Button({card.x + card.w * 0.5f - 90.f, card.Bottom() - 70.f, 180.f, 44.f}, i18n::Tr("common.back"), true))
		m_screen = m_optionsReturn;
}

void AmbreApp::DrawPause(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x07060A, 150));
	const sdl3::FRect card = CenteredCard(area, 420.f, 390.f);
	Card(card);
	c.TextCentered({card.x, card.y + 24.f, card.w, 38.f}, i18n::Tr("pause.title"), Hex(kAmber), 30.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x + 20.f, card.y + 72.f, card.w - 40.f, 24.f}, i18n::Tr("pause.hint"), Hex(0xBFAE94), 14.f);
	const std::string_view labels[4] = {i18n::Tr("pause.resume"), i18n::Tr("pause.restart"), i18n::Tr("menu.options"), i18n::Tr("menu.main")};
	for (int i = 0; i < 4; ++i) {
		if (Button({card.x + 38.f, card.y + 118.f + float(i) * 58.f, card.w - 76.f, 46.f}, labels[i], i == 0)) {
			switch (i) {
			case 0: m_screen = Screen::Playing; break;
			case 1: RestartLevel(); break;
			case 2:
				m_optionsReturn = Screen::Paused;
				m_screen = Screen::Options;
				break;
			default: m_screen = Screen::Menu; break;
			}
			return;
		}
	}
}

void AmbreApp::DrawLevelComplete(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x07060A, 140));
	const sdl3::FRect card = CenteredCard(area, 520.f, 370.f);
	Card(card);
	c.TextCentered({card.x, card.y + 26.f, card.w, 40.f}, i18n::Tr("levelcomplete.title"), Hex(kAmber), 30.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x, card.y + 76.f, card.w, 28.f}, LevelName(m_game.LevelIndex()), Hex(0xBFAE94), 18.f);
	const std::string stats = std::format("{} : {}  ·  {} : {}  ·  {} : {}", i18n::Tr("hud.score"), m_game.m_score, i18n::Tr("hud.amber"), m_game.m_amber,
										  i18n::Tr("hud.time"), FormatTime(m_game.m_elapsed));
	c.TextCentered({card.x + 16.f, card.y + 110.f, card.w - 32.f, 24.f}, stats, Hex(kSand), 15.f);
	c.TextCentered({card.x + 16.f, card.y + 134.f, card.w - 32.f, 22.f}, i18n::Fmt("hud.combo", m_game.m_bestCombo), Hex(kAmberLight), 14.f);

	if (Button({card.x + 46.f, card.y + 172.f, card.w - 92.f, 48.f}, i18n::Tr("levelcomplete.nextLevel"), true)) {
		StartLevel(m_game.LevelIndex() + 1, m_game.m_score, std::max(1, m_game.m_player.hearts));
		return;
	}
	if (Button({card.x + 46.f, card.y + 232.f, card.w - 92.f, 44.f}, i18n::Tr("pause.restart"))) {
		RestartLevel();
		return;
	}
	if (Button({card.x + 46.f, card.y + 288.f, card.w - 92.f, 40.f}, i18n::Tr("menu.main")))
		m_screen = Screen::Menu;
}

void AmbreApp::DrawGameOver(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x07060A, 160));
	const sdl3::FRect card = CenteredCard(area, 440.f, 320.f);
	Card(card);
	c.TextCentered({card.x, card.y + 30.f, card.w, 40.f}, i18n::Tr("gameover.title"), Hex(kRed), 32.f, sdl3::CanvasFont::Bold);
	const std::string stats = std::format("{} : {}  ·  {} : {}", i18n::Tr("hud.score"), m_game.m_score, i18n::Tr("hud.amber"), m_game.m_amber);
	c.TextCentered({card.x + 16.f, card.y + 92.f, card.w - 32.f, 24.f}, stats, Hex(kSand), 15.f);
	if (Button({card.x + 46.f, card.y + 150.f, card.w - 92.f, 48.f}, i18n::Tr("gameover.tryAgain"), true)) {
		RestartLevel();
		return;
	}
	if (Button({card.x + 46.f, card.y + 212.f, card.w - 92.f, 42.f}, i18n::Tr("menu.main")))
		m_screen = Screen::Menu;
}

void AmbreApp::DrawVictory(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x07060A, 140));
	const sdl3::FRect card = CenteredCard(area, 540.f, 360.f);
	Card(card);
	c.TextCentered({card.x, card.y + 28.f, card.w, 44.f}, i18n::Tr("victory.title"), Hex(kAmber), 34.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x + 20.f, card.y + 82.f, card.w - 40.f, 40.f}, i18n::Tr("victory.text"), Hex(0xBFAE94), 15.f);
	c.TextCentered({card.x + 20.f, card.y + 130.f, card.w - 40.f, 30.f}, std::format("{} : {}", i18n::Tr("hud.score"), m_game.m_score), Hex(kSand), 20.f,
				   sdl3::CanvasFont::Bold);
	if (Button({card.x + 52.f, card.y + 196.f, card.w - 104.f, 48.f}, i18n::Tr("menu.newGame"), true)) {
		StartNewGame();
		return;
	}
	if (Button({card.x + 52.f, card.y + 256.f, card.w - 104.f, 42.f}, i18n::Tr("menu.main")))
		m_screen = Screen::Menu;
}

void AmbreApp::DrawBossBar(const sdl3::FRect &area) {
	const EnemyState *boss = m_game.Boss();
	if (!boss || !m_game.BossEngaged() || !boss->Alive())
		return;
	sdl3::Canvas &c = Canvas();
	const float w = std::min(520.f, area.w - 80.f);
	// En bas de l'écran : ne recouvre ni le panneau du HUD ni le message contextuel.
	const sdl3::FRect frame{area.x + (area.w - w) * 0.5f, area.Bottom() - 74.f, w, 18.f};
	c.TextCentered({frame.x, frame.y - 2.f, frame.w, 0.f}, i18n::Tr("hud.bossName"), Hex(kSand), 15.f, sdl3::CanvasFont::Bold);
	const sdl3::FRect bar{frame.x, frame.y + 14.f, frame.w, frame.h};
	c.FillRoundRect(bar, 6.f, Hex(0x14100C, 210));
	const float ratio = std::clamp(float(boss->health) / float(std::max(1, boss->maxHealth)), 0.f, 1.f);
	c.FillRoundRect({bar.x + 2.f, bar.y + 2.f, (bar.w - 4.f) * ratio, bar.h - 4.f}, 5.f, Hex(boss->flash > 0.f ? 0xFFE9A8 : 0xD9662A));
	c.StrokeRoundRect(bar, 6.f, Hex(kAmber, 200), 1.5f);
}

void AmbreApp::DrawHud(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	const PlayerState &player = m_game.m_player;
	const sdl3::FRect panel{area.x + 16.f, area.y + 16.f, std::min(450.f, area.w - 32.f), 100.f};
	c.FillRoundRect(panel, 12.f, Hex(0x14100C, 195));
	c.StrokeRoundRect(panel, 12.f, Hex(kAmber, 170), 1.5f);

	// Cœurs.
	for (int i = 0; i < kMaxHearts; ++i) {
		const float cx = panel.x + 26.f + float(i) * 28.f;
		const float cy = panel.y + 26.f;
		const sdl3::Color color = i < player.hearts ? Hex(0xE0533C) : Hex(0x4A3A34);
		c.FillCircle(cx - 5.5f, cy - 3.f, 6.f, color);
		c.FillCircle(cx + 5.5f, cy - 3.f, 6.f, color);
		c.FillTriangle(cx - 11.5f, cy + 0.5f, cx + 11.5f, cy + 0.5f, cx, cy + 13.f, color);
	}
	// Héros actif (pastille) et capacité propre.
	const bool lio = player.hero == Hero::Lio;
	const sdl3::FRect badge{panel.x + 14.f, panel.y + 50.f, 112.f, 34.f};
	c.FillRoundRect(badge, 8.f, Hex(lio ? kTeal : 0x6B4426, 230));
	c.TextCentered(badge, HeroName(player.hero), Hex(kSand), 16.f, sdl3::CanvasFont::Bold);

	c.Text(panel.x + 140.f, panel.y + 14.f, std::format("{}  {}  ·  {}", i18n::Tr("hud.level"), m_game.LevelIndex() + 1, LevelName(m_game.LevelIndex())), Hex(kSand), 15.f,
		   sdl3::CanvasFont::Bold);
	c.Text(panel.x + 140.f, panel.y + 40.f, std::format("{} : {}", i18n::Tr("hud.score"), m_game.m_score), Hex(0xD8CDB8), 14.f);
	const bool enough = m_game.m_amber >= m_game.m_required;
	c.Text(panel.x + 140.f, panel.y + 64.f, std::format("{} : {} / {}", i18n::Tr("hud.amber"), m_game.m_amber, m_game.m_required),
		   enough ? Hex(kAmberLight) : Hex(kAmber), 15.f, sdl3::CanvasFont::Bold);
	c.Text(panel.Right() - 70.f, panel.y + 40.f, FormatTime(m_game.m_elapsed), Hex(0xBFAE94), 14.f);

	// Jauge de braise.
	if (m_game.Powered()) {
		const sdl3::FRect bar{panel.x + 16.f, panel.Bottom() + 8.f, panel.w - 32.f, 10.f};
		c.FillRoundRect(bar, 5.f, Hex(0x1A1410, 190));
		c.FillRoundRect({bar.x, bar.y, bar.w * m_game.PowerRatio(), bar.h}, 5.f, Hex(0xFF7A2A));
	}

	// Compteur de chaîne.
	if (m_game.m_chain >= 2) {
		const float pulse = 1.f + std::max(0.f, m_game.m_chainTimer - 1.9f) * 1.5f;
		const std::string text = i18n::Fmt("hud.combo", m_game.m_chain);
		c.Text(area.Right() - 200.f, area.y + 70.f, text, Hex(kAmberLight, uint8_t(std::clamp(m_game.m_chainTimer, 0.f, 1.f) * 255.f)), 24.f * pulse,
			   sdl3::CanvasFont::Bold);
	}

	DrawBossBar(area);

	// Message contextuel.
	if (m_game.m_hintTimer > 0.f && !m_game.m_hint.empty()) {
		const float alpha = std::clamp(m_game.m_hintTimer / 0.8f, 0.f, 1.f);
		const float tw = c.MeasureText(m_game.m_hint, 16.f, sdl3::CanvasFont::Bold);
		const float w = std::min(tw + 48.f, area.w - 40.f);
		const sdl3::FRect toast{area.x + (area.w - w) * 0.5f, area.Bottom() - 118.f, w, 42.f};
		c.FillRoundRect(toast, 10.f, Hex(0x14100C, uint8_t(210.f * alpha)));
		c.StrokeRoundRect(toast, 10.f, Hex(kAmber, uint8_t(220.f * alpha)), 1.5f);
		c.TextCentered(toast, m_game.m_hint, Hex(kSand, uint8_t(255.f * alpha)), 16.f, sdl3::CanvasFont::Bold);
	}

	// Gains flottants projetés depuis le monde.
	const float aspect = m_target.Ready() ? m_target.Aspect() : (area.h > 0.f ? area.w / area.h : 1.f);
	const math::FMatrix4 viewProj = m_camera.Projection(aspect) * m_camera.View();
	for (const ScorePopup &popup : m_game.m_popups) {
		const math::FVector3 ndc = viewProj.ProjectPoint(popup.position);
		if (ndc.z < 0.f || ndc.z > 1.f || std::abs(ndc.x) > 1.2f || std::abs(ndc.y) > 1.2f)
			continue;
		const float sx = area.x + (ndc.x * 0.5f + 0.5f) * area.w;
		const float sy = area.y + (0.5f - ndc.y * 0.5f) * area.h;
		const uint8_t alpha = uint8_t(std::clamp(popup.life / popup.total, 0.f, 1.f) * 255.f);
		c.TextCentered({sx - 90.f, sy - 14.f, 180.f, 28.f}, popup.text, Hex(kAmberLight, alpha), 18.f, sdl3::CanvasFont::Bold);
	}

	c.Text(area.x + 18.f, area.Bottom() - 28.f, i18n::Tr("controls.combo"), Hex(kSand, 150), 12.f);
	if (m_stats) {
		const std::string stats = i18n::Fmt("debug.stats", Fps(), m_r3d->Stats().drawCalls, double(m_r3d->Stats().triangles) / 1000.0);
		c.Text(area.Right() - c.MeasureText(stats, 12.f) - 14.f, area.Bottom() - 28.f, stats, Hex(kSand, 190), 12.f);
	}
}

void AmbreApp::OnRender(const sdl3::FRect &area, double) {
	m_view = area;
	if (sdl3::Texture *view = m_target.View())
		Canvas().Image(*view, area);
	if (m_flash > 0.f)
		Canvas().FillRect(area, Hex(0xC4412F, uint8_t(std::clamp(m_flash / 0.35f, 0.f, 1.f) * 90.f)));

	switch (m_screen) {
	case Screen::Menu: DrawMenu(area); break;
	case Screen::Playing: DrawHud(area); break;
	case Screen::Paused:
		DrawHud(area);
		DrawPause(area);
		break;
	case Screen::Options: DrawOptions(area); break;
	case Screen::LevelComplete:
		DrawHud(area);
		DrawLevelComplete(area);
		break;
	case Screen::Victory: DrawVictory(area); break;
	case Screen::GameOver:
		DrawHud(area);
		DrawGameOver(area);
		break;
	}
}

void AmbreApp::OnShutdown() {
	if (!m_save.exists)
		return;
	SaveProgress();
}

int Run(int argc, char **argv) {
	app::AppConfig config;
	config.title = "Ambre & Airain";
	config.width = 1280;
	config.height = 720;
	config.minWidth = 960;
	config.minHeight = 540;
	config.gpu = true;
	config.vsync = true;
	config.audio = false;

	AppOptions options;
	for (const std::string &arg : config.ParseArgs(argc, argv)) {
		if (arg.starts_with("--level="))
			options.level = IntArg(std::string_view(arg).substr(8), 0);
		else if (arg == "--play")
			options.play = true;
		else if (arg == "--borka")
			options.borka = true;
		else if (arg.starts_with("--quality="))
			options.quality = std::clamp(IntArg(std::string_view(arg).substr(10), 2), 0, 2);
		else if (arg.starts_with("--lang=")) {
			const std::string_view value = std::string_view(arg).substr(7);
			int number = 0;
			const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
			if (parsed.ec == std::errc() && parsed.ptr == value.data() + value.size())
				options.language = number;
			else
				options.languageCode = std::string(value);
		}
		else if (arg == "--stats")
			options.stats = true;
		else if (arg.starts_with("--zoom="))
			options.zoom = std::strtof(arg.c_str() + 7, nullptr);
		else if (arg.starts_with("--at="))
			options.at = std::strtof(arg.c_str() + 5, nullptr);
	}
	options.level = std::clamp(options.level, 0, kLevelCount - 1);
	return AmbreApp(options).Run(config);
}

} // namespace ambre
