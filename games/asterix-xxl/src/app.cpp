// Application du remake : fenêtre SDL3, rendu 3D, menus, HUD et sauvegarde.
#include "asterix/app.hpp"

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

#include "asterix/common.hpp"
#include "asterix/level.hpp"

namespace asterix {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

sdl3::Color Hex(uint32_t rgb, uint8_t alpha = 255) {
	return sdl3::Rgba(uint8_t((rgb >> 16) & 0xFF), uint8_t((rgb >> 8) & 0xFF), uint8_t(rgb & 0xFF), alpha);
}

uint32_t Hash01(int x, int y, uint32_t seed) {
	uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed;
	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;
	return h;
}

float Noise(float x, float y, uint32_t seed) {
	const int xi = int(std::floor(x)), yi = int(std::floor(y));
	const float xf = x - float(xi), yf = y - float(yi);
	const float u = xf * xf * (3.f - 2.f * xf);
	const float v = yf * yf * (3.f - 2.f * yf);
	const auto h = [&](int a, int b) { return float(Hash01(a, b, seed) & 0xFFFFFF) / 16777215.f; };
	const float a = h(xi, yi), b = h(xi + 1, yi), c = h(xi, yi + 1), d = h(xi + 1, yi + 1);
	return (a + (b - a) * u) * (1.f - v) + (c + (d - c) * u) * v;
}

float Linearize(float v) {
	return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

std::vector<uint8_t> MakeTexture(uint32_t base, uint32_t seed, int style) {
	constexpr int kSize = 64;
	std::vector<uint8_t> pixels(size_t(kSize) * kSize * 4);
	const float br = float((base >> 16) & 0xFF) / 255.f;
	const float bg = float((base >> 8) & 0xFF) / 255.f;
	const float bb = float(base & 0xFF) / 255.f;
	for (int y = 0; y < kSize; ++y) {
		for (int x = 0; x < kSize; ++x) {
			float n = Noise(float(x) * 0.22f, float(y) * 0.22f, seed);
			float v = 0.80f + 0.34f * n + 0.06f * float(Hash01(x, y, seed + 17u) & 0xFF) / 255.f;
			if (style == 0) { // herbe : brins plus sombres
				if ((Hash01(x, y, seed + 3u) & 0xFF) > 238)
					v *= 0.74f;
			} else if (style == 1) { // terre : petits cailloux
				if ((Hash01(x, y, seed + 5u) & 0xFF) > 242)
					v *= 0.62f;
			} else if (style == 2) { // pierre : fissures
				const float crack = Noise(float(x) * 0.12f, float(y) * 0.12f, seed + 7u);
				if (std::abs(crack - 0.5f) < 0.035f)
					v *= 0.66f;
			} else if (style == 3) { // bois : veines verticales
				v += 0.07f * std::sin(float(x) * 0.65f + n * 5.f);
				if ((Hash01(x / 3, y, seed + 11u) & 0x3F) == 0)
					v *= 0.82f;
			} else if (style == 4) { // chaume : tuiles obliques
				if (((x / 5 + y / 9) % 2) == 0)
					v *= 0.90f;
			} else if (style == 5) { // neige : variations douces et éclats
				v = 0.94f + 0.10f * n;
				if ((Hash01(x, y, seed + 13u) & 0xFF) > 248)
					v = 1.08f;
			} else if (style == 6) { // marbre : veines fines
				const float vein = Noise(float(x) * 0.09f, float(y) * 0.09f, seed + 23u);
				v = 0.92f + 0.07f * n + 0.05f * std::sin((float(x) + float(y)) * 0.16f + vein * 5.f);
				if (std::abs(vein - 0.5f) < 0.028f)
					v *= 0.88f;
			}
			const uint8_t r = uint8_t(std::clamp(Linearize(br * v), 0.f, 1.f) * 255.f + 0.5f);
			const uint8_t g = uint8_t(std::clamp(Linearize(bg * v), 0.f, 1.f) * 255.f + 0.5f);
			const uint8_t b = uint8_t(std::clamp(Linearize(bb * v), 0.f, 1.f) * 255.f + 0.5f);
			uint8_t *p = &pixels[(size_t(y) * kSize + size_t(x)) * 4];
			p[0] = r;
			p[1] = g;
			p[2] = b;
			p[3] = 255;
		}
	}
	return pixels;
}

uint32_t BaseColor(ColorKey key) {
	switch (key) {
	case ColorKey::Grass: return 0x6D9A46;
	case ColorKey::Dirt: return 0x7A5634;
	case ColorKey::Stone: return 0x9AA0A4;
	case ColorKey::StoneDark: return 0x777E84;
	case ColorKey::Wood: return 0x8A5E36;
	case ColorKey::Sand: return 0xC9B27A;
	case ColorKey::Rock: return 0x8C9196;
	case ColorKey::Roof: return 0xC9A44C;
	case ColorKey::Snow: return 0xE8F2F8;
	case ColorKey::Marble: return 0xE6DFD0;
	case ColorKey::Sandstone: return 0xC6A26A;
	default: return 0x888888;
	}
}

int TextureStyle(ColorKey key) {
	switch (key) {
	case ColorKey::Grass: return 0;
	case ColorKey::Dirt: return 1;
	case ColorKey::Stone:
	case ColorKey::StoneDark:
	case ColorKey::Rock: return 2;
	case ColorKey::Wood: return 3;
	case ColorKey::Roof: return 4;
	case ColorKey::Sand: return 1;
	case ColorKey::Snow: return 5;
	case ColorKey::Marble: return 6;
	case ColorKey::Sandstone: return 1;
	default: return 2;
	}
}

float TerrainRoughness(ColorKey key) {
	switch (key) {
	case ColorKey::Stone:
	case ColorKey::StoneDark:
	case ColorKey::Rock: return 0.8f;
	case ColorKey::Wood: return 0.7f;
	case ColorKey::Roof: return 0.9f;
	case ColorKey::Snow: return 0.55f;
	case ColorKey::Marble: return 0.35f;
	case ColorKey::Sandstone: return 0.8f;
	default: return 0.85f;
	}
}

math::FMatrix4 Place(const math::FVector3 &position, float yaw, float scale = 1.f) {
	return math::FMatrix4::Translation(position) * sdl3::RotationMatrix(math::FQuaternion::AxisAngle({0.f, 1.f, 0.f}, yaw)) *
		   math::FMatrix4::Scale({scale, scale, scale});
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

const story::Scene *FindScene(std::string_view id) {
	for (size_t i = 0; i < story::kSceneCount; ++i)
		if (id == story::kScenes[i].id)
			return &story::kScenes[i];
	return nullptr;
}

std::vector<std::string> SplitPages(std::string_view text) {
	std::vector<std::string> pages;
	size_t start = 0;
	while (start <= text.size()) {
		const size_t nl = text.find('\n', start);
		const std::string_view page = text.substr(start, nl == std::string_view::npos ? text.size() - start : nl - start);
		if (!page.empty())
			pages.emplace_back(page);
		if (nl == std::string_view::npos)
			break;
		start = nl + 1;
	}
	return pages;
}

std::vector<std::string> WrapText(sdl3::Canvas &canvas, std::string_view text, float maxWidth, float size, sdl3::CanvasFont font) {
	std::vector<std::string> lines;
	std::string current;
	size_t i = 0;
	while (i < text.size()) {
		while (i < text.size() && text[i] == ' ')
			++i;
		if (i >= text.size())
			break;
		size_t end = text.find(' ', i);
		const std::string word(text.substr(i, end == std::string_view::npos ? text.size() - i : end - i));
		const std::string candidate = current.empty() ? word : current + " " + word;
		if (!current.empty() && canvas.MeasureText(candidate, size, font) > maxWidth) {
			lines.push_back(current);
			current = word;
		} else {
			current = candidate;
		}
		i = end == std::string_view::npos ? text.size() : end;
	}
	if (!current.empty())
		lines.push_back(current);
	return lines;
}

} // namespace

std::filesystem::path AsterixApp::SavePath() const {
	const std::string dir(sdl3::filesystem::AppDataDir("asterix-xxl").CStr());
	return std::filesystem::path(dir) / "save.txt";
}

bool AsterixApp::LoadModels() {
	std::filesystem::path directory = sdl3::filesystem::LocateResource("games/asterix-xxl/assets/models");
	if (!std::filesystem::exists(directory))
		directory = sdl3::filesystem::LocateResource("assets/models");
	const std::vector<std::string> names = {
		"asterix", "obelix", "idefix", "romain", "centurion", "sanglier", "menhir", "arbre", "pin",
		"buisson", "hutte", "tonneau", "potion", "os", "jambon", "etendard", "tente", "torche",
		"rocher", "casque", "colonne", "obelisque", "pyramide", "statue", "cesar", "palmier", "temple",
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
	core::log::Info("asterix : {} modèles, {} triangles chargés", m_library.Count(), m_library.TriangleCount());
	return !m_gpuModels.empty();
}

bool AsterixApp::OnInit() {
	m_stats = m_options.stats;
	// Traductions : découvre games/asterix-xxl/i18n (ou lang) automatiquement.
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
	std::string wanted = m_save.language;
	if (!m_options.languageCode.empty())
		wanted = m_options.languageCode;
	else if (m_options.language >= 0)
		wanted = m_options.language < int(i18n::Languages().size()) ? i18n::Languages()[size_t(m_options.language)].code : std::string();
	if (!wanted.empty() && wanted != i18n::CurrentLanguage())
		(void)i18n::LoadLanguage(wanted, i18n::LanguageDirectory(), "fr");
	m_language = i18n::LanguageIndex(i18n::Languages(), i18n::CurrentLanguage());
	if (m_options.zoom > 0.f)
		m_cameraDistance = std::clamp(m_options.zoom, 4.f, 16.f);
	SetTitle(std::string(i18n::Tr("window.title")));

	m_r3d = sdl3::Renderer3D::Create(Device());
	if (!m_r3d) {
		core::log::Error("asterix : Renderer3D indisponible");
		return false;
	}
	if (!LoadModels()) {
		core::log::Error("asterix : aucun modèle chargé (dossier assets/models)");
		return false;
	}

	m_auraMesh = m_r3d->Upload(sdl3::MeshData::Sphere(1.f, 24, 16));
	m_shadowMesh = m_r3d->Upload(sdl3::MeshData::Sphere(1.f, 16, 9));
	m_auraMaterial = sdl3::Material::Emissive(sdl3::Srgb(0xFFC247), 2.6f);
	m_auraMaterial.opacity = 0.20f;
	m_auraMaterial.additive = true;
	m_auraMaterial.doubleSided = true;
	m_attackMaterial = sdl3::Material::Emissive(sdl3::Srgb(0xFFF1D0), 3.2f);
	m_attackMaterial.opacity = 0.32f;
	m_attackMaterial.additive = true;
	m_attackMaterial.doubleSided = true;
	m_shadowMaterial = sdl3::Material::Unlit(sdl3::Srgb(0x050403));
	m_shadowMaterial.opacity = 0.26f;
	m_shadowMaterial.castShadow = false;
	m_shadowMaterial.doubleSided = true;

	for (int i = 0; i < int(ColorKey::Count); ++i) {
		const ColorKey key = ColorKey(i);
		const std::vector<uint8_t> pixels = MakeTexture(BaseColor(key), uint32_t(101 + i * 37), TextureStyle(key));
		m_textures[size_t(i)] = m_r3d->CreateTexture(pixels, 64, 64);
	}

	// Scène d'arrière-plan du menu (le niveau sauvegardé, ou le village).
	const int preview = m_save.progress ? std::clamp(m_save.level, 0, kLevelCount - 1) : 0;
	m_game.Start(preview, m_save.progress ? m_save.score : 0, kMaxHearts);
	BuildLevelResources();
	m_cameraTarget = m_game.m_player.position;
	m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.45f, m_cameraDistance};

	if (m_options.play)
		StartLevel(std::clamp(m_options.level, 0, kLevelCount - 1), 0, kMaxHearts);
	else
		m_screen = Screen::Menu;
	if (m_options.intro) {
		StartNewGame();
	} else if (!m_options.cutscene.empty()) {
		if (const story::Scene *scene = FindScene(m_options.cutscene))
			StartCutsceneQueue({scene}, -1, false);
	}
	if (m_options.beat > 0 && m_screen == Screen::Cutscene && !m_beats.empty())
		m_beat = std::min<size_t>(size_t(m_options.beat), m_beats.size() - 1);
	if (m_options.at >= 0.f && m_screen == Screen::Playing) {
		m_game.Teleport(m_options.at);
		m_cameraTarget = m_game.m_player.position;
		m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.45f, m_cameraDistance};
	}
	return true;
}

void AsterixApp::BuildLevelResources() {
	ReleaseLevelResources();
	m_terrain.clear();
	for (const TerrainLayer &layer : BuildTerrainLayers(m_game.GetLevel())) {
		const sdl3::MeshId id = m_r3d->Upload(layer.mesh);
		if (id != 0)
			m_terrain.push_back({id, TerrainMaterial(layer.color)});
	}
	const Level &level = m_game.GetLevel();
	if (!level.waterSpans.empty()) {
		sdl3::MeshData water;
		for (const math::FVector2 &span : level.waterSpans) {
			const sdl3::MeshData box = sdl3::MeshData::Box(span.y - span.x, 0.08f, 13.5f);
			AppendMesh(water, box, {(span.x + span.y) * 0.5f, level.waterY, 0.f});
		}
		m_waterMesh = m_r3d->Upload(water);
	}
	m_waterMaterial = sdl3::Material::Pbr(sdl3::Srgb(0x2F6F9A), 0.15f, 0.12f);
	m_waterMaterial.opacity = 0.72f;
	m_waterMaterial.doubleSided = true;
	m_waterMaterial.castShadow = false;

	// Prairie d'arrière-plan (visuelle) : les collines et la forêt lointaine ont un sol.
	sdl3::MeshData backdrop = sdl3::MeshData::Box(level.maxX - level.minX + 90.f, 0.5f, 36.f);
	m_backdropMesh = m_r3d->Upload(backdrop);
	m_backdropMaterial = TerrainMaterial(level.backdropColor);
	if (m_target.Ready())
		m_target.ResetHistory();
}

void AsterixApp::ReleaseLevelResources() {
	for (GpuTerrain &terrain : m_terrain)
		m_r3d->Release(terrain.mesh);
	m_terrain.clear();
	if (m_waterMesh != 0) {
		m_r3d->Release(m_waterMesh);
		m_waterMesh = 0;
	}
	if (m_backdropMesh != 0) {
		m_r3d->Release(m_backdropMesh);
		m_backdropMesh = 0;
	}
}

sdl3::TextureId AsterixApp::TextureFor(ColorKey key) {
	const size_t index = std::min(size_t(key), size_t(ColorKey::Count) - 1);
	return m_textures[index];
}

sdl3::Material AsterixApp::TerrainMaterial(ColorKey key) {
	sdl3::Material material = sdl3::Material::Plastic(sdl3::Srgb(0xFFFFFF), TerrainRoughness(key));
	if (const sdl3::TextureId texture = TextureFor(key); texture != 0)
		material.texture = texture;
	else
		material.color = sdl3::Srgb(BaseColor(key));
	return material;
}

void AsterixApp::LoadProgress() {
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

void AsterixApp::SaveProgress() {
	const std::filesystem::path path = SavePath();
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	std::ofstream file(path, std::ios::trunc);
	if (!file) {
		core::log::Warn("asterix : sauvegarde impossible : {}", path.string());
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

void AsterixApp::StartLevel(int index, int score, int hearts) {
	m_game.Start(std::clamp(index, 0, kLevelCount - 1), score, hearts);
	m_levelStartScore = score;
	BuildLevelResources();
	m_screen = Screen::Playing;
	m_completedLevel = -1;
	m_cutsceneQueue.clear();
	m_beats.clear();
	m_beat = 0;
	m_cutsceneIndex = 0;
	m_input = {};
	m_screenShake = 0.f;
	m_flash = 0.f;
	if (m_options.zoom > 0.f)
		m_cameraDistance = std::clamp(m_options.zoom, 4.f, 16.f);
	m_cameraTarget = m_game.m_player.position;
	m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.45f, m_cameraDistance};
}

void AsterixApp::StartNewGame() {
	m_save.level = 0;
	m_save.score = 0;
	m_save.progress = true;
	SaveProgress();
	// Charge le village pour servir de décor à l'introduction.
	m_game.Start(0, 0, kMaxHearts);
	BuildLevelResources();
	m_levelStartScore = 0;
	m_cameraTarget = m_game.m_player.position;
	m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.45f, m_cameraDistance};
	BeginIntro();
}

void AsterixApp::ContinueGame() {
	if (!m_save.progress) {
		StartNewGame();
		return;
	}
	StartLevel(m_save.level, m_save.score, kMaxHearts);
}

void AsterixApp::RestartLevel() {
	StartLevel(m_game.LevelIndex(), m_levelStartScore, kMaxHearts);
}

void AsterixApp::OnLevelComplete() {
	const int level = m_game.LevelIndex();
	m_completedLevel = level;
	m_save.exists = true;
	m_save.progress = true;
	if (level + 1 < kLevelCount) {
		m_save.level = level + 1;
		m_save.score = m_game.m_score;
	} else {
		m_save.level = 0;
		m_save.score = 0;
	}
	SaveProgress();
	m_screen = Screen::LevelComplete;
}

const story::Scene *AsterixApp::CutsceneAfterLevel(int level) const {
	switch (level) {
	case 3: return FindScene("normandie");
	case 5: return FindScene("grece");
	case 7: return FindScene("helvetie");
	case 9: return FindScene("egypte");
	default: return nullptr;
	}
}

std::string AsterixApp::SceneTitle(const story::Scene &scene) const {
	const std::string_view id(scene.id);
	int level = 0;
	if (id == "normandie")
		level = 3;
	else if (id == "grece")
		level = 5;
	else if (id == "helvetie")
		level = 7;
	else if (id == "egypte")
		level = 9;
	else if (id == "victoire")
		level = 11;
	return std::string(LevelName(level));
}

void AsterixApp::BeginIntro() {
	StartCutsceneQueue({FindScene("intro_chasse"), FindScene("intro_panoramix")}, 0, false);
}

void AsterixApp::StartCutsceneQueue(std::vector<const story::Scene *> scenes, int pendingLevel, bool victory) {
	m_cutsceneQueue = std::move(scenes);
	std::erase(m_cutsceneQueue, nullptr);
	m_cutsceneIndex = 0;
	m_pendingLevel = pendingLevel;
	m_pendingVictory = victory;
	m_beats.clear();
	m_beat = 0;
	m_screen = Screen::Cutscene;
	if (!m_cutsceneQueue.empty())
		BeginCutsceneScene(*m_cutsceneQueue[0]);
	else
		FinishCutsceneQueue();
}

void AsterixApp::BeginCutsceneScene(const story::Scene &scene) {
	// L'épilogue se déroule au village : on recharge la Gaule comme décor.
	if (std::string_view(scene.id) == "epilogue" && m_game.LevelIndex() != 0) {
		const int score = m_game.m_score;
			m_game.Start(0, score, kMaxHearts);
		BuildLevelResources();
		m_cameraTarget = m_game.m_player.position;
		m_cameraEye = m_cameraTarget + math::FVector3{0.f, 2.45f, m_cameraDistance};
	}
	m_beats.clear();
	m_beat = 0;
	const std::string title = SceneTitle(scene);
	for (size_t i = 0; i < scene.count; ++i) {
		for (std::string &page : SplitPages(i18n::Tr(story::LineKey(scene.id, i))))
			m_beats.push_back({std::move(page), title});
	}
	if (m_beats.empty())
		AdvanceCutscene();
}

void AsterixApp::AdvanceCutscene() {
	if (m_beat + 1 < m_beats.size()) {
		++m_beat;
		return;
	}
	if (m_cutsceneIndex + 1 < m_cutsceneQueue.size()) {
		++m_cutsceneIndex;
		BeginCutsceneScene(*m_cutsceneQueue[m_cutsceneIndex]);
		return;
	}
	FinishCutsceneQueue();
}

void AsterixApp::SkipCutsceneQueue() {
	m_cutsceneQueue.clear();
	m_beats.clear();
	m_beat = 0;
	FinishCutsceneQueue();
}

void AsterixApp::FinishCutsceneQueue() {
	const int pendingLevel = m_pendingLevel;
	const bool victory = m_pendingVictory;
	m_cutsceneQueue.clear();
	m_beats.clear();
	m_beat = 0;
	m_pendingLevel = -1;
	m_pendingVictory = false;
	if (victory) {
		m_screen = Screen::Victory;
		return;
	}
	if (pendingLevel >= 0) {
		StartLevel(pendingLevel, m_game.m_score, std::max(1, m_game.m_player.hearts));
		return;
	}
	m_screen = Screen::Menu;
}

void AsterixApp::AfterLevelNext() {
	const int level = m_completedLevel;
	if (level < 0) {
		m_screen = Screen::Menu;
		return;
	}
	if (level >= kLevelCount - 1) {
		StartCutsceneQueue({FindScene("victoire"), FindScene("epilogue")}, -1, true);
		return;
	}
	const story::Scene *scene = CutsceneAfterLevel(level);
	const int next = level + 1;
	if (scene)
		StartCutsceneQueue({scene}, next, false);
	else
		StartLevel(next, m_game.m_score, std::max(1, m_game.m_player.hearts));
}

void AsterixApp::ActivateMainMenu() {
	int selection = std::clamp(m_menuSelection, 0, 3);
	if (selection == 1 && !m_save.progress)
		selection = 0;
	switch (selection) {
	case 0: StartNewGame(); break;
	case 1: ContinueGame(); break;
	case 2: m_optionsReturn = Screen::Menu; m_screen = Screen::Options; break;
	default: RequestQuit(); break;
	}
}

void AsterixApp::BackFromOptions() {
	m_screen = m_optionsReturn;
}

void AsterixApp::CycleLanguage(int delta) {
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

void AsterixApp::CycleQuality(int delta) {
	m_quality = std::clamp(m_quality + delta, 0, 2);
	SaveProgress();
	if (m_target.Ready())
		m_target.ResetHistory();
}

void AsterixApp::OnFixedUpdate(double step) {
	if (m_screen != Screen::Playing)
		return;
	m_game.Update(m_input, float(step));
	m_input.jumpPressed = false;
	m_input.attackPressed = false;
	m_input.switchCharacter = false;
	if (m_game.State() == GameState::LevelComplete)
		OnLevelComplete();
	else if (m_game.State() == GameState::GameOver) {
		m_screen = Screen::GameOver;
		m_flash = 0.35f;
	}
}

void AsterixApp::OnUpdate(double frameSeconds) {
	m_time += std::clamp(float(frameSeconds), 0.f, 0.1f);
	m_flash = std::max(0.f, m_flash - float(frameSeconds));
	sdl3::EventsManager &ev = Events();
	const bool escape = ev.Key(SDLK_ESCAPE).IsJustPressed();

	if (escape && !Ui().WantsKeyboard()) {
		switch (m_screen) {
		case Screen::Cutscene: SkipCutsceneQueue(); break;
		case Screen::Playing: m_screen = Screen::Paused; break;
		case Screen::Paused: m_screen = Screen::Playing; break;
		case Screen::Options: BackFromOptions(); break;
		default: break;
		}
	}

	if (m_screen == Screen::Cutscene) {
		if (ev.Key(SDLK_SPACE).IsJustPressed() || ev.Key(SDLK_RETURN).IsJustPressed() || ev.Key(SDLK_E).IsJustPressed() ||
			ev.Key(SDLK_X).IsJustPressed() || ev[sdl3::MouseButton::Left].IsJustPressed())
			AdvanceCutscene();
		return;
	}

	m_input = {};
	if (m_screen == Screen::Playing) {
		m_input.left = ev.Key(SDLK_A).IsPressed() || ev.Key(SDLK_Q).IsPressed() || ev.Key(SDLK_LEFT).IsPressed();
		m_input.right = ev.Key(SDLK_D).IsPressed() || ev.Key(SDLK_RIGHT).IsPressed();
		m_input.jumpHeld = ev.Key(SDLK_SPACE).IsPressed() || ev.Key(SDLK_W).IsPressed() || ev.Key(SDLK_Z).IsPressed() || ev.Key(SDLK_UP).IsPressed();
		m_input.jumpPressed = ev.Key(SDLK_SPACE).IsJustPressed() || ev.Key(SDLK_W).IsJustPressed() || ev.Key(SDLK_Z).IsJustPressed() ||
							  ev.Key(SDLK_UP).IsJustPressed();
		m_input.attackPressed = ev.Key(SDLK_E).IsJustPressed() || ev.Key(SDLK_X).IsJustPressed() || ev[SDL_SCANCODE_E].IsJustPressed() ||
								ev[sdl3::MouseButton::Left].IsJustPressed();
		m_input.switchCharacter = ev.Key(SDLK_TAB).IsJustPressed();
		if (ev.WheelY() != 0.f)
			m_cameraDistance = std::clamp(m_cameraDistance - ev.WheelY() * 0.7f, 7.f, 16.f);
	} else if (m_screen == Screen::Menu) {
		if (ev.Key(SDLK_UP).IsJustPressed() || ev.Key(SDLK_W).IsJustPressed())
			m_menuSelection = (m_menuSelection + 3) % 4;
		if (ev.Key(SDLK_DOWN).IsJustPressed() || ev.Key(SDLK_S).IsJustPressed())
			m_menuSelection = (m_menuSelection + 1) % 4;
		if (ev.Key(SDLK_RETURN).IsJustPressed())
			ActivateMainMenu();
	} else if (m_screen == Screen::Paused) {
		if (ev.Key(SDLK_RETURN).IsJustPressed())
			m_screen = Screen::Playing;
	} else if (m_screen == Screen::LevelComplete) {
		if (ev.Key(SDLK_RETURN).IsJustPressed())
			AfterLevelNext();
	} else if (m_screen == Screen::GameOver) {
		if (ev.Key(SDLK_RETURN).IsJustPressed())
			RestartLevel();
	} else if (m_screen == Screen::Victory) {
		if (ev.Key(SDLK_RETURN).IsJustPressed())
			m_screen = Screen::Menu;
	}
}

void AsterixApp::OnOffscreen() {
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
	CameraPosition(dt, m_screen == Screen::Menu || m_screen == Screen::Cutscene);
	m_camera.position = m_cameraEye;
	m_camera.target = m_cameraTarget;
	m_camera.fovY = 52.f * math::DEG2RAD;
	m_camera.zNear = 0.1f;
	m_camera.zFar = 220.f;

	sdl3::Lighting lighting;
	BuildLighting(lighting);
	DrawScene();

	auto command = Device().AcquireCommandBuffer();
	m_r3d->Render(command, m_target, m_camera, lighting);
	(void)command.Submit();
}

void AsterixApp::CameraPosition(float dt, bool menu) {
	const float smooth = 1.f - std::exp(-dt * 6.f);
	if (menu) {
		const float angle = m_time * 0.11f;
		const float radius = 13.5f;
		m_cameraTarget = math::FVector3{7.f + std::sin(angle * 0.7f) * 2.f, 0.95f, 0.f};
		const math::FVector3 desired = m_cameraTarget + math::FVector3{std::sin(angle) * radius, 3.6f, std::cos(angle) * radius};
		m_cameraEye = m_cameraEye + (desired - m_cameraEye) * smooth;
		return;
	}
	const PlayerState &player = m_game.m_player;
	const math::FVector3 desiredTarget = player.position + math::FVector3{player.facing * 0.8f, 0.78f, 0.f};
	const math::FVector3 desiredEye = desiredTarget + math::FVector3{0.f, 2.45f, m_cameraDistance};
	m_cameraTarget = m_cameraTarget + (desiredTarget - m_cameraTarget) * smooth;
	m_cameraEye = m_cameraEye + (desiredEye - m_cameraEye) * smooth;
}

void AsterixApp::BuildLighting(sdl3::Lighting &lighting) {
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
	lighting.environment.intensity = level.index == 1 ? 0.40f : 0.50f;
	lighting.environment.drawSky = true;
	lighting.environment.showSun = true;
	lighting.exposure = level.exposure;
	lighting.time = m_time;
	lighting.post.bloomStrength = m_quality >= 1 ? 0.34f : 0.f;
	lighting.post.bloomThreshold = 1.1f;
	lighting.post.raysStrength = m_quality >= 2 ? 0.42f : 0.f;
	lighting.post.saturation = 1.10f;
	lighting.post.vignette = 0.34f;
	lighting.post.fxaa = true;
	lighting.post.dither = true;
	lighting.post.taa.enabled = m_quality >= 2;
	lighting.post.taa.feedback = 0.86f;
	lighting.post.taa.jitter = 1.f;
	lighting.post.taa.sharpness = 0.22f;

	// Torches les plus proches : au plus quatre lumières ponctuelles.
	m_frameTorches.clear();
	std::vector<std::pair<float, size_t>> nearest;
	nearest.reserve(level.torches.size());
	for (size_t i = 0; i < level.torches.size(); ++i)
		nearest.emplace_back(level.torches[i].DistanceSq(m_game.m_player.position), i);
	std::sort(nearest.begin(), nearest.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	const size_t count = std::min<size_t>(4, nearest.size());
	for (size_t i = 0; i < count; ++i) {
		const math::FVector3 &base = level.torches[nearest[i].second];
		m_frameTorches.push_back(base);
		sdl3::PointLight light;
		light.position = base + math::FVector3{0.f, 1.55f, 0.f};
		light.color = sdl3::Srgb(0xFFA54A);
		light.intensity = 4.2f + std::sin(m_time * 7.3f + float(i) * 1.7f) * 0.8f;
		light.range = 8.5f;
		lighting.points.push_back(light);
	}
	if (m_game.Powered()) {
		sdl3::PointLight light;
		light.position = m_game.m_player.position + math::FVector3{0.f, 0.6f, 0.f};
		light.color = sdl3::Srgb(0xFFD36A);
		light.intensity = 9.f;
		light.range = 7.f;
		lighting.points.push_back(light);
	}
}

void AsterixApp::DrawModel(std::string_view name, const math::FMatrix4 &transform, const math::FVector4 &tint) {
	const auto it = m_gpuModels.find(std::string(name));
	if (it == m_gpuModels.end())
		return;
	const GpuModel &model = it->second;
	for (size_t i = 0; i < model.meshes.size(); ++i)
		m_r3d->Draw(model.meshes[i], transform, model.materials[i], tint);
}

void AsterixApp::DrawScene() {
	const Level &level = m_game.GetLevel();

	// Prairie lointaine (visuelle), puis terrain de jeu.
	if (m_backdropMesh != 0) {
		const math::FMatrix4 backdrop = math::FMatrix4::Translation({(level.minX + level.maxX) * 0.5f, -0.30f, -19.f});
		m_r3d->Draw(m_backdropMesh, backdrop, m_backdropMaterial);
	}

	// Terrain (une passe par couleur, texture procédurale).
	for (const GpuTerrain &terrain : m_terrain)
		m_r3d->Draw(terrain.mesh, math::FMatrix4::Identity(), terrain.material);

	// Eau des fossés.
	if (level.water && m_waterMesh != 0) {
		const math::FMatrix4 water = math::FMatrix4::Translation({(level.minX + level.maxX) * 0.5f, level.waterY, 0.f});
		m_r3d->Draw(m_waterMesh, water, m_waterMaterial);
	}

	// Décor lointain puis proche.
	for (const Decor &decor : level.backdrop)
		DrawModel(decor.model, Place(decor.position, decor.yaw, decor.scale));
	for (const Decor &decor : level.decorations)
		DrawModel(decor.model, Place(decor.position, decor.yaw, decor.scale));

	// Étendard romain (objectif) : léger balancement.
	const float sway = std::sin(m_time * 1.3f) * 0.035f;
	DrawModel("etendard", math::FMatrix4::Translation(level.goal) * sdl3::RotationMatrix(math::FQuaternion::AxisAngle({0.f, 1.f, 0.f}, sway)));

	// Torches procédurales (positions de lumière).
	for (const math::FVector3 &torch : level.torches)
		DrawModel("torche", math::FMatrix4::Translation(torch));

	DrawActors();
}

void AsterixApp::DrawActors() {
	const PlayerState &player = m_game.m_player;
	const bool flash = player.invulnerable > 0.f && std::fmod(m_time * 18.f, 2.f) < 1.f;
	const math::FVector4 tint = flash ? math::FVector4{1.7f, 1.7f, 1.7f, 1.f} : math::FVector4{1.f, 1.f, 1.f, 1.f};

	// Ombres de contact (lisibilité quand les ombres du soleil sont coupées).
	auto shadow = [&](const math::FVector3 &feet, float radius) {
		if (m_shadowMesh != 0)
			m_r3d->Draw(m_shadowMesh, math::FMatrix4::Translation(feet + math::FVector3{0.f, 0.02f, 0.f}) * math::FMatrix4::Scale({radius, 0.015f, radius * 0.6f}),
						m_shadowMaterial);
	};

	if (m_screen != Screen::Cutscene) {
	// Collectibles.
	for (const PickupState &pickup : m_game.m_pickups) {
		if (pickup.taken)
			continue;
		const float bob = std::sin(m_time * 2.2f + pickup.phase) * 0.10f;
		const float yaw = m_time * 0.9f + pickup.phase;
		if (pickup.type == PickupType::Helmet) {
			DrawModel("casque", Place(pickup.position + math::FVector3{0.f, 0.26f + bob, 0.f}, yaw, 0.9f));
			shadow(pickup.position, 0.24f);
		} else if (pickup.type == PickupType::Potion) {
			DrawModel("potion", Place(pickup.position + math::FVector3{0.f, 0.16f + bob * 0.8f, 0.f}, yaw, 0.95f));
			shadow(pickup.position, 0.22f);
		} else {
			DrawModel("jambon", Place(pickup.position + math::FVector3{0.f, 0.08f + bob * 0.5f, 0.f}, yaw, 0.9f));
			shadow(pickup.position, 0.24f);
		}
	}

	}

	if (m_screen != Screen::Cutscene) {
	// Ennemis romains : légionnaires et centurions dans les régions avancées.
	const bool advanced = m_game.GetLevel().region >= 2;
	size_t enemyIndex = 0;
	for (const EnemyState &enemy : m_game.m_enemies) {
		const size_t index = enemyIndex++;
		if (!enemy.alive)
			continue;
		const float bob = std::sin(enemy.anim) * 0.045f;
		const float yaw = enemy.direction >= 0.f ? 0.f : kPi;
		const char *model = advanced && index % 2 == 1 ? "centurion" : "romain";
		DrawModel(model, Place(enemy.position + math::FVector3{0.f, bob, 0.f}, yaw, 1.f));
		shadow(enemy.position, 0.38f);
	}

	}

	// Joueur : Astérix ou Obélix, inclinaison de course, saut.
	const math::FVector3 feet = player.position - math::FVector3{0.f, kPlayerHalfHeight, 0.f};
	const float yaw = player.facing >= 0.f ? 0.f : kPi;
	float bob = 0.f;
	float lean = 0.f;
	if (player.moving && player.grounded)
		bob = std::abs(std::sin(player.anim)) * 0.06f;
	if (!player.grounded)
		lean = std::clamp(-player.velocity.y * 0.018f, -0.18f, 0.18f);
	else if (player.moving)
		lean = 0.07f;
	if (player.attacking > 0.f)
		lean += std::sin((0.24f - player.attacking) / 0.24f * kPi) * 0.16f;
	const math::FMatrix4 body = math::FMatrix4::Translation(feet + math::FVector3{0.f, bob, 0.f}) *
							   sdl3::RotationMatrix(math::FQuaternion::AxisAngle({0.f, 1.f, 0.f}, yaw)) *
							   sdl3::RotationMatrix(math::FQuaternion::AxisAngle({0.f, 0.f, 1.f}, -lean));
	DrawModel(player.obelix ? "obelix" : "asterix", body, tint);
	shadow(feet, player.obelix ? 0.46f : 0.34f);

	// Aura de potion magique (additive).
	if (m_game.Powered() && m_auraMesh != 0) {
		const float pulse = 1.f + std::sin(m_time * 5.f) * 0.06f;
		const math::FMatrix4 aura = math::FMatrix4::Translation(player.position) * math::FMatrix4::Scale({1.02f * pulse, 1.25f * pulse, 1.02f * pulse});
		m_r3d->Draw(m_auraMesh, aura, m_auraMaterial);
	}
	// Coup d'attaque : éclat devant le personnage.
	if (player.attacking > 0.f && m_auraMesh != 0) {
		const float t = 1.f - player.attacking / 0.24f;
		const float reach = (player.obelix ? 2.15f : 1.65f) * (0.55f + t * 0.55f);
		const math::FMatrix4 hit = math::FMatrix4::Translation(player.position + math::FVector3{player.facing * reach, -0.05f, 0.f}) *
								   math::FMatrix4::Scale({0.42f, 0.32f, 0.42f});
		m_r3d->Draw(m_auraMesh, hit, m_attackMaterial);
	}
}

void AsterixApp::Card(const sdl3::FRect &rect) {
	sdl3::Canvas &c = Canvas();
	c.FillRoundRect(rect, 14.f, Hex(0xF3E7C9, 244));
	c.StrokeRoundRect(rect, 14.f, Hex(kGold), 3.f);
	c.StrokeRoundRect(rect.Inset(7.f), 10.f, Hex(0xB08A3E, 140), 1.f);
}

float AsterixApp::MenuCardWidth(const sdl3::FRect &area) const {
	return std::min(390.f, std::max(280.f, area.w - 56.f));
}

bool AsterixApp::Button(const sdl3::FRect &rect, std::string_view label, bool primary, bool enabled) {
	sdl3::Canvas &c = Canvas();
	ui::Context &u = Ui();
	const bool hover = enabled && u.MouseOver(rect);
	sdl3::Color fill = enabled ? (primary ? Hex(kGold) : Hex(0x6E2A20)) : Hex(0x4A443C, 210);
	if (hover)
		fill = primary ? Hex(0xF6DEA0) : Hex(0x8E3A2A);
	c.FillRoundRect(rect, 8.f, fill);
	c.StrokeRoundRect(rect, 8.f, enabled ? Hex(0xE9C46A) : Hex(0x6B6357), 2.f);
	c.TextCentered(rect, label, enabled ? (primary ? Hex(kInk) : Hex(kParchment)) : Hex(0x9A9284), primary ? 20.f : 18.f,
				   sdl3::CanvasFont::Bold);
	return enabled && hover && u.MousePressed();
}

void AsterixApp::DrawMenu(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x0A0806, 120));
	const float w = MenuCardWidth(area);
	const float h = std::min(500.f, area.h - 48.f);
	const float x = area.x + 42.f;
	const float y = area.y + (area.h - h) * 0.5f;
	const sdl3::FRect card{x, y, w, h};
	Card(card);

	c.TextCentered({x + 12.f, y + 30.f, w - 24.f, 46.f}, i18n::Tr("menu.title"), Hex(0x8E2A1E), 40.f, sdl3::CanvasFont::Bold);
	c.TextCentered({x + 12.f, y + 72.f, w - 24.f, 32.f}, i18n::Tr("menu.titleAccent"), Hex(0x5B3A1E), 24.f, sdl3::CanvasFont::Bold);
	c.TextCentered({x + 18.f, y + 106.f, w - 36.f, 34.f}, i18n::Tr("menu.subtitle"), Hex(0x6B5638), 13.f);

	const std::string_view labels[4] = {i18n::Tr("menu.newGame"), i18n::Tr("menu.continue"), i18n::Tr("menu.options"), i18n::Tr("menu.quit")};
	const bool enabled[4] = {true, m_save.progress, true, true};
	const float buttonH = 46.f;
	const float startY = y + 152.f;
	for (int i = 0; i < 4; ++i) {
		const sdl3::FRect rect{x + 34.f, startY + float(i) * (buttonH + 12.f), w - 68.f, buttonH};
		const bool primary = i == m_menuSelection;
		if (Button(rect, labels[i], primary, enabled[i])) {
			m_menuSelection = i;
			ActivateMainMenu();
			return;
		}
	}
	const std::string saveText = m_save.progress ? i18n::Fmt("menu.saveInfo", m_save.level + 1, m_save.score) : std::string(i18n::Tr("menu.noSave"));
	c.TextCentered({x + 20.f, card.Bottom() - 62.f, w - 40.f, 22.f}, saveText, Hex(0x6B5638), 13.f);
	c.TextCentered({x + 16.f, card.Bottom() - 38.f, w - 32.f, 20.f}, i18n::Tr("menu.navigation"), Hex(0x8A7350), 12.f);

	c.TextCentered({area.x + 8.f, area.Bottom() - 52.f, area.w - 16.f, 20.f}, i18n::Tr("controls.runJump"), Hex(0xF3E7C9, 210), 13.f);
	c.TextCentered({area.x + 8.f, area.Bottom() - 30.f, area.w - 16.f, 20.f}, i18n::Tr("controls.attack"), Hex(0xF3E7C9, 180), 12.f);
}

void AsterixApp::DrawOptions(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x0A0806, 165));
	const float w = std::min(540.f, area.w - 48.f);
	const float h = 340.f;
	const sdl3::FRect card{area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
	Card(card);
	c.TextCentered({card.x, card.y + 22.f, card.w, 36.f}, i18n::Tr("menu.options"), Hex(0x8E2A1E), 28.f, sdl3::CanvasFont::Bold);

	const float rowY = card.y + 88.f;
	const float rowH = 52.f;
	const float labelX = card.x + 28.f;
	const float arrowW = 44.f;
	c.Text(labelX, rowY + 15.f, i18n::Tr("options.language"), Hex(0x4A3824), 17.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x + card.w * 0.38f, rowY + 8.f, card.w * 0.32f, 28.f}, m_language < i18n::Languages().size() ? i18n::Languages()[m_language].name : std::string(), Hex(0x4A3824), 17.f);
	if (Button({card.Right() - 126.f, rowY + 4.f, arrowW, 40.f}, "<", false, true))
		CycleLanguage(-1);
	if (Button({card.Right() - 72.f, rowY + 4.f, arrowW, 40.f}, ">", false, true))
		CycleLanguage(1);

	c.Text(labelX, rowY + rowH + 15.f, i18n::Tr("options.quality"), Hex(0x4A3824), 17.f, sdl3::CanvasFont::Bold);
	const char *qualityKey = m_quality == 0 ? "options.quality.low" : (m_quality == 1 ? "options.quality.medium" : "options.quality.high");
	c.TextCentered({card.x + card.w * 0.38f, rowY + rowH + 8.f, card.w * 0.32f, 28.f}, i18n::Tr(qualityKey), Hex(0x4A3824), 17.f);
	if (Button({card.Right() - 126.f, rowY + rowH + 4.f, arrowW, 40.f}, "<", false, true))
		CycleQuality(-1);
	if (Button({card.Right() - 72.f, rowY + rowH + 4.f, arrowW, 40.f}, ">", false, true))
		CycleQuality(1);

	if (Button({card.x + card.w * 0.5f - 90.f, card.Bottom() - 70.f, 180.f, 44.f}, i18n::Tr("common.back"), true))
		BackFromOptions();
}

void AsterixApp::DrawCutscene(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x080604, 95));
	const float bar = std::max(26.f, area.h * 0.055f);
	c.FillRect({area.x, area.y, area.w, bar}, Hex(0x050403, 210));
	c.FillRect({area.x, area.Bottom() - bar, area.w, bar}, Hex(0x050403, 210));
	c.TextCentered({area.x, area.y + 2.f, area.w, bar - 4.f}, i18n::Tr("cutscene.title"), Hex(kGold, 210), 15.f, sdl3::CanvasFont::Bold);
	c.Text(area.Right() - c.MeasureText(i18n::Tr("cutscene.skipHint"), 12.f) - 18.f, area.y + bar + 8.f, i18n::Tr("cutscene.skipHint"),
		   Hex(kParchment, 170), 12.f);

	if (m_beats.empty())
		return;
	const CutsceneBeat &beat = m_beats[m_beat];

	const float margin = std::max(28.f, area.w * 0.05f);
	const float panelW = std::min(1120.f, area.w - 2.f * margin);
	const float textW = panelW - 52.f;
	float size = 19.f;
	std::vector<std::string> lines = WrapText(c, beat.text, textW, size, sdl3::CanvasFont::Regular);
	while (lines.size() > 7 && size > 13.f) {
		size -= 1.f;
		lines = WrapText(c, beat.text, textW, size, sdl3::CanvasFont::Regular);
	}
	const float lineH = size * 1.38f;
	const float panelH = std::clamp(96.f + float(lines.size()) * lineH + 46.f, 160.f, std::min(330.f, area.h * 0.55f));
	const sdl3::FRect panel{area.x + (area.w - panelW) * 0.5f, area.Bottom() - panelH - bar - 20.f, panelW, panelH};
	c.FillRoundRect(panel, 14.f, Hex(0x120F0B, 244));
	c.StrokeRoundRect(panel, 14.f, Hex(kGold), 3.f);
	c.StrokeRoundRect(panel.Inset(7.f), 10.f, Hex(0xB08A3E, 110), 1.f);

	c.Text(panel.x + 26.f, panel.y + 17.f, beat.sceneTitle, Hex(kGold), 14.f, sdl3::CanvasFont::Bold);
	float y = panel.y + 46.f;
	for (const std::string &line : lines) {
		c.Text(panel.x + 26.f, y, line, Hex(kParchment), size, sdl3::CanvasFont::Regular);
		y += lineH;
	}

	const std::string progress = std::format("{} / {}", m_beat + 1, m_beats.size());
	const float progressW = c.MeasureText(progress, 12.f);
	c.Text(panel.Right() - progressW - 24.f, panel.Bottom() - 23.f, progress, Hex(0x9A8A6A), 12.f);
	c.Text(panel.x + 26.f, panel.Bottom() - 23.f, i18n::Tr("cutscene.continueHint"), Hex(0x9A8A6A), 12.f);

	if (std::fmod(m_time, 1.f) < 0.62f) {
		const float ax = panel.Right() - 44.f, ay = panel.Bottom() - 44.f;
		c.FillTriangle(ax - 8.f, ay - 5.f, ax + 8.f, ay - 5.f, ax, ay + 7.f, Hex(kGold, 230));
	}
}

void AsterixApp::DrawPause(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x0A0806, 155));
	const float w = std::min(420.f, area.w - 48.f);
	const float h = 390.f;
	const sdl3::FRect card{area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
	Card(card);
	c.TextCentered({card.x, card.y + 24.f, card.w, 38.f}, i18n::Tr("pause.title"), Hex(0x8E2A1E), 30.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x + 20.f, card.y + 72.f, card.w - 40.f, 24.f}, i18n::Tr("pause.hint"), Hex(0x6B5638), 14.f);

	const std::string_view labels[4] = {i18n::Tr("pause.resume"), i18n::Tr("pause.restart"), i18n::Tr("menu.options"), i18n::Tr("menu.main")};
	const float startY = card.y + 118.f;
	for (int i = 0; i < 4; ++i) {
		if (Button({card.x + 38.f, startY + float(i) * 58.f, card.w - 76.f, 46.f}, labels[i], i == 0)) {
			switch (i) {
			case 0: m_screen = Screen::Playing; break;
			case 1: RestartLevel(); break;
			case 2: m_optionsReturn = Screen::Paused; m_screen = Screen::Options; break;
			default: m_screen = Screen::Menu; break;
			}
			return;
		}
	}
}

void AsterixApp::DrawLevelComplete(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x0A0806, 150));
	const float w = std::min(500.f, area.w - 48.f);
	const float h = 360.f;
	const sdl3::FRect card{area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
	Card(card);
	c.TextCentered({card.x, card.y + 26.f, card.w, 40.f}, i18n::Tr("levelcomplete.title"), Hex(0x2E6B2E), 30.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x, card.y + 76.f, card.w, 28.f}, LevelName(m_completedLevel), Hex(0x6B5638), 18.f);
	const std::string stats = std::format("{} : {}   ·   {} : {}   ·   {} : {}", i18n::Tr("hud.score"), m_game.m_score, i18n::Tr("hud.helmets"),
										  m_game.m_helmets, i18n::Tr("hud.time"), FormatTime(m_game.m_elapsed));
	c.TextCentered({card.x + 16.f, card.y + 112.f, card.w - 32.f, 24.f}, stats, Hex(0x4A3824), 15.f);

	const bool last = m_completedLevel >= kLevelCount - 1;
	if (Button({card.x + 46.f, card.y + 164.f, card.w - 92.f, 48.f}, i18n::Tr(last ? "menu.continue" : "levelcomplete.nextLevel"), true)) {
		AfterLevelNext();
		return;
	}
	if (Button({card.x + 46.f, card.y + 224.f, card.w - 92.f, 44.f}, i18n::Tr("pause.restart"), false)) {
		RestartLevel();
		return;
	}
	if (Button({card.x + 46.f, card.y + 280.f, card.w - 92.f, 40.f}, i18n::Tr("menu.main"), false)) {
		m_screen = Screen::Menu;
		return;
	}
}

void AsterixApp::DrawGameOver(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x0A0806, 165));
	const float w = std::min(440.f, area.w - 48.f);
	const float h = 320.f;
	const sdl3::FRect card{area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
	Card(card);
	c.TextCentered({card.x, card.y + 30.f, card.w, 40.f}, i18n::Tr("gameover.title"), Hex(0x8E2A1E), 32.f, sdl3::CanvasFont::Bold);
	const std::string stats = std::format("{} : {}   ·   {} : {}", i18n::Tr("hud.score"), m_game.m_score, i18n::Tr("hud.helmets"), m_game.m_helmets);
	c.TextCentered({card.x + 16.f, card.y + 92.f, card.w - 32.f, 24.f}, stats, Hex(0x4A3824), 15.f);
	if (Button({card.x + 46.f, card.y + 150.f, card.w - 92.f, 48.f}, i18n::Tr("gameover.tryAgain"), true)) {
		RestartLevel();
		return;
	}
	if (Button({card.x + 46.f, card.y + 212.f, card.w - 92.f, 42.f}, i18n::Tr("menu.main"), false))
		m_screen = Screen::Menu;
}

void AsterixApp::DrawVictory(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, Hex(0x0A0806, 150));
	const float w = std::min(520.f, area.w - 48.f);
	const float h = 340.f;
	const sdl3::FRect card{area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
	Card(card);
	c.TextCentered({card.x, card.y + 28.f, card.w, 44.f}, i18n::Tr("victory.title"), Hex(0x2E6B2E), 34.f, sdl3::CanvasFont::Bold);
	c.TextCentered({card.x + 20.f, card.y + 84.f, card.w - 40.f, 26.f}, LevelName(kLevelCount - 1), Hex(0x6B5638), 18.f);
	c.TextCentered({card.x + 20.f, card.y + 122.f, card.w - 40.f, 30.f}, std::format("{} : {}", i18n::Tr("hud.score"), m_game.m_score), Hex(0x4A3824), 20.f,
				   sdl3::CanvasFont::Bold);
	if (Button({card.x + 52.f, card.y + 186.f, card.w - 104.f, 48.f}, i18n::Tr("menu.newGame"), true)) {
		StartNewGame();
		return;
	}
	if (Button({card.x + 52.f, card.y + 246.f, card.w - 104.f, 42.f}, i18n::Tr("menu.main"), false))
		m_screen = Screen::Menu;
}

void AsterixApp::DrawHud(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	const Level &level = m_game.GetLevel();
	const PlayerState &player = m_game.m_player;
	const sdl3::FRect panel{area.x + 16.f, area.y + 16.f, std::min(430.f, area.w - 32.f), 96.f};
	c.FillRoundRect(panel, 12.f, Hex(0x14100C, 195));
	c.StrokeRoundRect(panel, 12.f, Hex(kGold, 190), 2.f);

	// Cœurs.
	for (int i = 0; i < kMaxHearts; ++i) {
		const float cx = panel.x + 28.f + float(i) * 30.f;
		const float cy = panel.y + 28.f;
		const sdl3::Color color = i < player.hearts ? Hex(0xD93B32) : Hex(0x4A3A34);
		c.FillCircle(cx - 6.f, cy - 3.f, 6.5f, color);
		c.FillCircle(cx + 6.f, cy - 3.f, 6.5f, color);
		c.FillTriangle(cx - 12.5f, cy + 1.f, cx + 12.5f, cy + 1.f, cx, cy + 14.f, color);
	}
	c.Text(panel.x + 134.f, panel.y + 16.f, std::format("{}  {}", i18n::Tr("hud.level"), m_game.LevelIndex() + 1), Hex(0xF3E7C9), 16.f,
		   sdl3::CanvasFont::Bold);
	c.Text(panel.x + 134.f, panel.y + 38.f, LevelName(level.index), Hex(0xE9C46A), 14.f);
	c.Text(panel.x + 134.f, panel.y + 60.f,
		   std::format("{} : {}   ·   {} : {}", i18n::Tr("hud.score"), m_game.m_score, i18n::Tr("hud.helmets"), m_game.m_helmets),
		   Hex(0xD8CDB8), 14.f);

	// Barre de potion.
	if (m_game.Powered()) {
		const float ratio = m_game.PowerRatio();
		const sdl3::FRect bar{panel.x + 16.f, panel.Bottom() + 8.f, panel.w - 32.f, 10.f};
		c.FillRoundRect(bar, 5.f, Hex(0x1A1410, 190));
		c.FillRoundRect({bar.x, bar.y, bar.w * ratio, bar.h}, 5.f, Hex(0x58C96A));
	}

	// Indication contextuelle (objectif, potion, point de contrôle…).
	if (m_game.m_hintTimer > 0.f && !m_game.m_hint.empty()) {
		const float alpha = std::clamp(m_game.m_hintTimer / 0.8f, 0.f, 1.f);
		const float tw = c.MeasureText(m_game.m_hint, 16.f, sdl3::CanvasFont::Bold);
		const sdl3::FRect toast{area.x + (area.w - std::min(tw + 48.f, area.w - 40.f)) * 0.5f, area.Bottom() - 118.f,
								std::min(tw + 48.f, area.w - 40.f), 42.f};
		c.FillRoundRect(toast, 10.f, Hex(0x14100C, uint8_t(210.f * alpha)));
		c.StrokeRoundRect(toast, 10.f, Hex(kGold, uint8_t(220.f * alpha)), 2.f);
		c.TextCentered(toast, m_game.m_hint, Hex(0xF3E7C9, uint8_t(255.f * alpha)), 16.f, sdl3::CanvasFont::Bold);
	}

	// Gains flottants projetés depuis le monde.
	const float aspect = m_target.Ready() ? m_target.Aspect() : (area.w > 0.f ? area.w / area.h : 1.f);
	const math::FMatrix4 viewProj = m_camera.Projection(aspect) * m_camera.View();
	for (const ScorePopup &popup : m_game.m_popups) {
		const math::FVector3 ndc = viewProj.ProjectPoint(popup.position);
		if (ndc.z < 0.f || ndc.z > 1.f || std::abs(ndc.x) > 1.2f || std::abs(ndc.y) > 1.2f)
			continue;
		const float sx = area.x + (ndc.x * 0.5f + 0.5f) * area.w;
		const float sy = area.y + (0.5f - ndc.y * 0.5f) * area.h;
		const uint8_t alpha = uint8_t(std::clamp(popup.life / popup.total, 0.f, 1.f) * 255.f);
		c.TextCentered({sx - 80.f, sy - 14.f, 160.f, 28.f}, popup.text, Hex(kGold, alpha), 18.f, sdl3::CanvasFont::Bold);
	}

	c.Text(area.x + 18.f, area.Bottom() - 28.f, i18n::Tr("controls.attack"), Hex(0xF3E7C9, 155), 12.f);

	if (m_stats) {
		const std::string stats = i18n::Fmt("debug.stats", Fps(), m_r3d->Stats().drawCalls,
											   double(m_r3d->Stats().triangles) / 1000.0);
		c.Text(area.Right() - c.MeasureText(stats, 12.f) - 14.f, area.y + 18.f, stats, Hex(0xF3E7C9, 190), 12.f);
	}
}

void AsterixApp::OnRender(const sdl3::FRect &area, double) {
	m_view = area;
	if (sdl3::Texture *view = m_target.View())
		Canvas().Image(*view, area);

	switch (m_screen) {
	case Screen::Menu: DrawMenu(area); break;
	case Screen::Cutscene: DrawCutscene(area); break;
	case Screen::Playing: DrawHud(area); break;
	case Screen::Paused: DrawHud(area); DrawPause(area); break;
	case Screen::Options: DrawOptions(area); break;
	case Screen::LevelComplete: DrawHud(area); DrawLevelComplete(area); break;
	case Screen::Victory: DrawVictory(area); break;
	case Screen::GameOver: DrawHud(area); DrawGameOver(area); break;
	}
}

void AsterixApp::OnShutdown() {
	if (!m_save.exists)
		return;
	m_save.language = std::string(i18n::CurrentLanguage());
	m_save.quality = m_quality;
	SaveProgress();
}

int Run(int argc, char **argv) {
	app::AppConfig config;
	config.title = "Astérix & Obélix XXL — Remake 3D";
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
		else if (arg == "--intro")
			options.intro = true;
		else if (arg.starts_with("--cutscene="))
			options.cutscene = arg.substr(11);
		else if (arg.starts_with("--beat="))
			options.beat = std::clamp(IntArg(std::string_view(arg).substr(7), 0), 0, 999);
	}
	options.level = std::clamp(options.level, 0, kLevelCount - 1);
	return AsterixApp(options).Run(config);
}

} // namespace asterix
