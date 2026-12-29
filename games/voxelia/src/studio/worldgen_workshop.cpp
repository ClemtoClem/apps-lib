// Voxelia Studio — outils de génération du monde (phase 6). Cf. studio_worldgen.hpp.
#include "voxelia/studio/parameters.hpp"
#include "voxelia/ui/style.hpp"
#include "voxelia/studio/worldgen_workshop.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <sdl3/sdl3.hpp>

#include <core/hash.hpp>
#include <core/string.hpp>
#include <i18n/i18n.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/panels.hpp"

namespace voxelia::studio {

namespace icons = ui::icons;
using Rect = sdl3::FRect;
using sdl3::Rgba;

namespace {

constexpr int kMapSize = parameters::terrain::kMapSide; // pixels de la carte (calculée en arrière-plan)

/// Nom d'un biome du générateur, dans la langue courante.
std::string_view BiomeName(voxel::TerrainBiome b) {
	static constexpr std::string_view kKeys[] = {"studio.worldgen.biome.plains", "studio.worldgen.biome.forest", "studio.worldgen.biome.desert", "studio.worldgen.biome.snow",
												 "studio.worldgen.biome.taiga", "studio.worldgen.biome.beach", "studio.worldgen.biome.ocean", "studio.worldgen.biome.mountains"};
	static_assert(std::size(kKeys) == size_t(voxel::TerrainBiome::Count));
	return b < voxel::TerrainBiome::Count ? ui::Tr(kKeys[size_t(b)]) : std::string_view("?");
}

/// Libellé traduit dont l'identité reste stable d'une langue à l'autre (« texte##id »).
std::string Labelled(std::string_view key, std::string_view id) { return std::format("{}##{}", ui::Tr(key), id); }
std::string Labelled(std::string_view key) { return Labelled(key, key); }

/// Résultat de la carte : image RGBA, altitudes et biomes par pixel, structures.
struct MapImage {
	int size = kMapSize;
	float centerX = 0, centerZ = 0, scale = parameters::terrain::kMapScale.value;
	std::vector<uint8_t> rgba;
	std::vector<int> heights;
	std::vector<uint8_t> biomes;
	std::vector<voxel::StructurePlacement> structures;
	double ms = 0;
};

sdl3::Color BiomeColor(voxel::TerrainBiome b) {
	switch (b) {
	case voxel::TerrainBiome::Plains: return Rgba(118, 176, 72);
	case voxel::TerrainBiome::Forest: return Rgba(58, 128, 52);
	case voxel::TerrainBiome::Desert: return Rgba(222, 200, 130);
	case voxel::TerrainBiome::Snow: return Rgba(236, 242, 248);
	case voxel::TerrainBiome::Taiga: return Rgba(86, 128, 100);
	case voxel::TerrainBiome::Beach: return Rgba(232, 214, 160);
	case voxel::TerrainBiome::Ocean: return style::kSelection;
	case voxel::TerrainBiome::Mountains: return Rgba(132, 132, 138);
	default: return Rgba(200, 0, 200);
	}
}

/// Rendu de la carte (thread de chargement + pool global pour les lignes).
MapImage RenderMap(std::shared_ptr<const voxel::TerrainGenerator> gen, float cx, float cz, float scale, std::stop_token stop) {
	MapImage m;
	m.centerX = cx;
	m.centerZ = cz;
	m.scale = scale;
	const int n = m.size;
	m.rgba.assign(size_t(n * n * 4), 255);
	m.heights.assign(size_t(n * n), 0);
	m.biomes.assign(size_t(n * n), 0);
	const uint64_t t0 = sdl3::GetTicksMS();
	const float x0 = cx - float(n) * 0.5f * scale, z0 = cz - float(n) * 0.5f * scale;
	jobs::ParallelFor(0, size_t(n), 8, [&](size_t row) {
		if (stop.stop_requested())
			return;
		for (int col = 0; col < n; ++col) {
			const voxel::ColumnSample s = gen->Sample(int(std::floor(x0 + float(col) * scale)), int(std::floor(z0 + float(row) * scale)));
			m.heights[row * size_t(n) + size_t(col)] = s.height;
			m.biomes[row * size_t(n) + size_t(col)] = uint8_t(s.biome);
		}
	});
	// Couleurs : biome, profondeur de l'eau, neige des sommets, ombrage du relief.
	for (int row = 0; row < n; ++row)
		for (int col = 0; col < n; ++col) {
			const size_t i = size_t(row * n + col);
			const int h = m.heights[i];
			const auto biome = voxel::TerrainBiome(m.biomes[i]);
			sdl3::Color c = BiomeColor(biome);
			if (h < voxel::kSeaLevel) {
				const float depth = std::clamp(float(voxel::kSeaLevel - h) / 60.f, 0.f, 1.f);
				c = sdl3::MixColor(Rgba(70, 140, 210), Rgba(16, 36, 90), depth);
			} else if (h > 150) {
				c = sdl3::MixColor(c, Rgba(245, 248, 252), std::clamp(float(h - 150) / 40.f, 0.f, 1.f));
			}
			if (h >= voxel::kSeaLevel) { // ombrage (lumière du nord-ouest)
				const int hl = m.heights[size_t(row * n + std::max(0, col - 1))], hu = m.heights[size_t(std::max(0, row - 1) * n + col)];
				const float slope = (float(h - hl) + float(h - hu)) / scale;
				const float shade = std::clamp(1.f + slope * 0.06f, 0.6f, 1.35f);
				c = {uint8_t(std::min(255.f, float(c.r) * shade)), uint8_t(std::min(255.f, float(c.g) * shade)), uint8_t(std::min(255.f, float(c.b) * shade)),
					 255};
			}
			m.rgba[i * 4] = c.r;
			m.rgba[i * 4 + 1] = c.g;
			m.rgba[i * 4 + 2] = c.b;
		}
	const float half = float(n) * 0.5f * scale;
	gen->StructuresIn(int(cx - half), int(cz - half), int(cx + half), int(cz + half), m.structures);
	m.ms = double(sdl3::GetTicksMS() - t0);
	return m;
}

voxel::TerrainSettings Preset(int which) {
	voxel::TerrainSettings t;
	switch (which) {
	case 1: t.type = voxel::GeneratorType::Flat; break;
	case 2:
		t.type = voxel::GeneratorType::Amplified;
		t.shape.mountainAmplitude = 220.f;
		t.shape.hillsAmplitude = 18.f;
		break;
	case 3:
		t.type = voxel::GeneratorType::Archipelago;
		t.shape.continentScale = 600.f;
		break;
	case 4: // collines douces : peu de montagnes, beaucoup de forêts
		t.shape.mountainAmplitude = 30.f;
		t.shape.hillsAmplitude = 18.f;
		t.shape.hillsScale = 220.f;
		t.shape.humidityBias = 0.25f;
		t.shape.treeDensity = 1.6f;
		break;
	default: break;
	}
	return t;
}

} // namespace

struct WorldgenWorkshop::Impl {
	App &app;
	voxel::TerrainSettings settings;
	uint64_t seed = 587651579;
	std::string seedText = "587651579";
	std::string worldName{ui::Tr("studio.worldgen.world.default_name")};
	uint64_t version = 1, mapVersion = 0;
	uint64_t lastChange = 0;
	jobs::AsyncValue<MapImage> map;
	std::optional<sdl3::Texture> texture;
	bool textureStale = false;
	float viewX = 0, viewZ = 0, scale = parameters::terrain::kMapScale.value;
	bool dragging = false;
	float lastX = 0, lastY = 0;
	// Banc d'essai.
	int testKind = 0, structure = 0, environment = 0;
	std::string blockFilter, command = "/elevator build";
	int block = 0;
	bool pending = false;
	int pendingKind = 0;
	std::string pendingId;
	uint64_t launchTicks = 0;
	size_t consoleMark = 0;
	math::FVector3 testOrigin{};
	std::vector<ecs::Entity> before; // entités présentes avant l'action (pour le bilan)
	std::optional<math::FVector3> focus;
	std::string status, info; // info : ligne d'état de la carte
	sdl3::Renderer *renderer = nullptr;
	struct Report {
		bool valid = false;
		size_t placed = 0, entities = 0, joints = 0, active = 0, overlapping = 0, errors = 0;
		std::string what;
	} report;

	explicit Impl(App &a) : app(a) {}

	void Changed() {
		++version;
		lastChange = sdl3::GetTicksMS();
	}
};

WorldgenWorkshop::WorldgenWorkshop(App &app) : m_impl(std::make_unique<Impl>(app)) {}
WorldgenWorkshop::~WorldgenWorkshop() = default;

std::optional<math::FVector3> WorldgenWorkshop::TakeFocus() { return std::exchange(m_impl->focus, std::nullopt); }
std::string WorldgenWorkshop::TakeStatus() { return std::exchange(m_impl->status, {}); }

// ══════════════════════════════════════════════════════════════════════════
// Générateur
// ══════════════════════════════════════════════════════════════════════════

void WorldgenWorkshop::Settings(ui::Form &f) {
	Impl &s = *m_impl;
	voxel::TerrainSettings &t = s.settings;
	voxel::TerrainShape &sh = t.shape;
	f.PushId("worldgen");
	f.BeginScroll("body");
	f.Section(icons::Codepoint(icons::MaterialIcons::TERRAIN), ui::Tr("studio.worldgen.presets"));
	static constexpr std::string_view kPresets[] = {"studio.worldgen.type.normal", "studio.worldgen.type.flat", "studio.worldgen.type.amplified", "studio.worldgen.type.archipelago",
													 "studio.worldgen.preset.hills"};
	for (int p = 0; p < 5; ++p) {
		if (p % 3 == 0)
			f.Row({1, 1, 1});
		if (f.Button(Labelled(kPresets[p]))) {
			auto rules = t.structures;
			t = Preset(p);
			t.structures = std::move(rules);
			s.Changed();
		}
	}
	if (f.Button(Labelled("studio.worldgen.from_game"), s.app.game != nullptr)) { // reprendre les réglages de la partie
		t = s.app.game->World().Config().terrain;
		s.seed = s.app.game->World().Config().seed;
		s.seedText = std::to_string(s.seed);
		s.Changed();
	}
	f.Section(icons::Codepoint(icons::MaterialIcons::PUBLIC), ui::Tr("studio.worldgen.seed_type"));
	f.Row({3, 1});
	if (f.TextInput("##seed", s.seedText, nullptr, ui::Tr("world.seed"))) {
		const uint64_t v = std::strtoull(s.seedText.c_str(), nullptr, 10);
		if (v != s.seed) {
			s.seed = v;
			s.Changed();
		}
	}
	if (f.Button(Labelled("studio.worldgen.random"))) {
		s.seed = core::Mix64(sdl3::GetTicksMS() + s.seed) % 1'000'000'000;
		s.seedText = std::to_string(s.seed);
		s.Changed();
	}
	static constexpr std::string_view kTypes[] = {"studio.worldgen.type.normal", "studio.worldgen.type.flat", "studio.worldgen.type.amplified", "studio.worldgen.type.archipelago"};
	const ui::TrList types(kTypes);
	int type = int(t.type);
	if (f.Choice("##type", type, types.views)) {
		t.type = voxel::GeneratorType(type);
		s.Changed();
	}
	auto slider = [&](const std::string &label, float &v, const math::F32Parameter &p) {
		if (f.Slider(label, v, p))
			s.Changed();
	};
	slider(Labelled("studio.worldgen.relief"), t.relief, parameters::terrain::kRelief);
	f.Section(icons::Codepoint(icons::MaterialIcons::TERRAIN), ui::Tr("studio.worldgen.relief.section"));
	slider(Labelled("studio.worldgen.continents"), sh.continentScale, parameters::terrain::kContinentScale);
	slider(Labelled("studio.worldgen.amplitude", "continents.amplitude"), sh.continentAmplitude, parameters::terrain::kContinentAmplitude);
	slider(Labelled("studio.worldgen.hills"), sh.hillsScale, parameters::terrain::kHillsScale);
	slider(Labelled("studio.worldgen.amplitude", "hills.amplitude"), sh.hillsAmplitude, parameters::terrain::kHillsAmplitude);
	slider(Labelled("studio.worldgen.mountains"), sh.mountainScale, parameters::terrain::kMountainScale);
	slider(Labelled("studio.worldgen.amplitude", "mountains.amplitude"), sh.mountainAmplitude, parameters::terrain::kMountainAmplitude);
	slider(Labelled("studio.worldgen.massifs"), sh.mountainMaskScale, parameters::terrain::kMountainMaskScale);
	slider(Labelled("studio.worldgen.detail"), sh.detailAmplitude, parameters::terrain::kDetailAmplitude);
	if (f.Slider(Labelled("studio.worldgen.octaves"), sh.octaves, parameters::terrain::kOctaves))
		s.Changed();
	f.Section(icons::Codepoint(icons::MaterialIcons::WB_SUNNY), ui::Tr("studio.worldgen.climate.section"));
	slider(Labelled("studio.worldgen.climate_scale"), sh.climateScale, parameters::terrain::kClimateScale);
	slider(Labelled("studio.worldgen.temperature"), sh.temperatureBias, parameters::terrain::kTemperature);
	slider(Labelled("studio.worldgen.humidity"), sh.humidityBias, parameters::terrain::kHumidity);
	slider(Labelled("studio.worldgen.tree_density"), sh.treeDensity, parameters::terrain::kTreeDensity);
	// Chaque case est énoncée à toutes les images : pas de « || », qui sauterait les suivantes.
	const bool caves = f.Checkbox(Labelled("studio.worldgen.caves"), sh.caves), trenches = f.Checkbox(Labelled("studio.worldgen.trenches"), sh.trenches),
			   trees = f.Checkbox(Labelled("studio.worldgen.trees"), t.trees), creatures = f.Checkbox(Labelled("studio.worldgen.creatures"), t.creatures);
	if (caves || trenches || trees || creatures)
		s.Changed();

	// ── Structures placées par le générateur ──
	f.Section(icons::Codepoint(icons::MaterialIcons::CATEGORY), i18n::Fmt("studio.worldgen.structures", t.structures.size()) + "##structures");
	const auto &structs = s.app.content.plugins.Structures();
	std::vector<std::string_view> names;
	for (const voxel::Structure &st : structs)
		names.push_back(st.id);
	std::optional<size_t> removed;
	for (size_t i = 0; i < t.structures.size(); ++i) {
		voxel::StructureRule &rule = t.structures[i];
		f.PushId(uint64_t(i) + 400);
		int pick = 0;
		for (size_t k = 0; k < names.size(); ++k)
			if (names[k] == rule.structure)
				pick = int(k);
		if (!names.empty()) {
			f.Row({3, 1});
			if (f.Choice("##structure", pick, names)) {
				rule.structure = std::string(names[size_t(pick)]);
				s.Changed();
			}
		}
		if (f.Button(Labelled("studio.worldgen.rule.remove")))
			removed = i;
		float chance = rule.chance * 100.f;
		if (f.Slider(Labelled("studio.worldgen.rule.chance"), chance, parameters::terrain::kStructureChance)) {
			rule.chance = chance / 100.f;
			s.Changed();
		}
		if (f.Slider(Labelled("studio.worldgen.rule.spacing"), rule.spacing, parameters::terrain::kStructureSpacing))
			s.Changed();
		for (int b = 0; b < int(voxel::TerrainBiome::Count); ++b) { // biomes autorisés
			if (b % 2 == 0)
				f.Row({1, 1});
			bool on = (rule.biomes >> b) & 1u;
			if (f.Checkbox(std::format("{}##b{}", BiomeName(voxel::TerrainBiome(b)), b), on)) {
				rule.biomes ^= 1u << uint32_t(b);
				s.Changed();
			}
		}
		f.Separator();
		f.PopId();
	}
	if (removed) {
		t.structures.erase(t.structures.begin() + std::ptrdiff_t(*removed));
		s.Changed();
	}
	if (f.Button(Labelled("studio.worldgen.rule.add"), !structs.empty())) {
		t.structures.push_back({structs.front().id, parameters::terrain::kStructureChance.value / 100.f, parameters::terrain::kStructureSpacing.value, 0xFFu & ~(1u << uint32_t(voxel::TerrainBiome::Ocean))});
		s.Changed();
	}

	// ── Créer un monde ──
	f.Section(icons::Codepoint(icons::MaterialIcons::ADD), ui::Tr("ui.menu.new_world"));
	f.TextInput("##name", s.worldName, nullptr, ui::Tr("studio.worldgen.world.name"));
	if (f.Button(Labelled("studio.worldgen.world.create"), true, true)) {
		WorldSettings ws;
		ws.name = s.worldName;
		ws.seed = s.seed;
		ws.generator = int(t.type);
		ws.relief = t.relief;
		ws.creatures = t.creatures;
		ws.trees = t.trees;
		ws.terrain = dataio::WriteJson(voxel::TerrainToJson(t), -1);
		std::string folder = WorldFolderName(ws.name);
		for (int k = 2; fs::exists(s.app.WorldsDir() / folder); ++k)
			folder = std::format("{}_{}", WorldFolderName(ws.name), k);
		s.status = s.app.StartGame(folder, ws) ? i18n::Msg("studio.worldgen.world.created", ws.name, folder) : i18n::Msg("studio.worldgen.world.create_failed");
	}
	f.Wrapped(ui::Tr("studio.worldgen.world.hint"), f.Host().GetTheme().textDim, 12);
	f.EndScroll();
	f.PopId();
}

// ══════════════════════════════════════════════════════════════════════════
// Carte
// ══════════════════════════════════════════════════════════════════════════

void WorldgenWorkshop::Map(ui::Form &f, sdl3::Renderer &ren, jobs::ThreadPool &worker) {
	Impl &s = *m_impl;
	s.renderer = &ren;
	f.PushId("worldmap");
	f.BeginBar();
	float zoom = 0;
	if (f.ToolButton(icons::Codepoint(icons::MaterialIcons::ZOOM_IN), ui::Tr("studio.worldgen.map.zoom_in")))
		zoom = 0.5f;
	if (f.ToolButton(icons::Codepoint(icons::MaterialIcons::ZOOM_OUT), ui::Tr("studio.worldgen.map.zoom_out")))
		zoom = 2.f;
	if (zoom > 0) {
		s.scale = parameters::terrain::kMapScale.Clamp(s.scale * zoom);
		++s.version;
	}
	if (f.ToolButton(icons::Codepoint(icons::MaterialIcons::HOME), ui::Tr("studio.worldgen.map.origin"))) {
		s.viewX = s.viewZ = 0;
		++s.version;
	}
	const auto *player = s.app.game ? s.app.game->Ecs().Get<voxel::Transform>(s.app.game->Player()) : nullptr;
	if (f.ToolButton(icons::Codepoint(icons::MaterialIcons::MY_LOCATION), ui::Tr("studio.worldgen.map.player"), player != nullptr)) {
		s.viewX = player->position.x;
		s.viewZ = player->position.z;
		++s.version;
	}
	f.Fill();
	f.Label(s.info, f.Host().GetTheme().textDim, 12);
	f.EndBar();
	f.PopId();
	// Demande de rendu : après 0,3 s sans changement (curseurs), ou au déplacement.
	if (s.mapVersion != s.version && sdl3::GetTicksMS() - s.lastChange > 300) {
		s.mapVersion = s.version;
		voxel::BlockRegistry &reg = s.app.content.blocks;
		const auto *plugins = &s.app.content.plugins;
		auto gen = std::make_shared<const voxel::TerrainGenerator>(s.seed, voxel::TerrainPalette::Resolve(reg, plugins->Config()->Get("terrain")), s.settings, &reg,
																   [plugins](std::string_view id) { return plugins->FindStructure(id); });
		s.map.Request(worker, [gen, cx = s.viewX, cz = s.viewZ, sc = s.scale](std::stop_token stop) { return RenderMap(gen, cx, cz, sc, stop); });
	}
	if (s.map.Poll())
		s.textureStale = true;
	f.Canvas("worldmap.view", 0, [this](ui::Context &u) { DrawMap(u, u.Remaining()); });
}

void WorldgenWorkshop::DrawMap(ui::Context &u, const Rect &r) {
	Impl &s = *m_impl;
	sdl3::Canvas &c = u.Canvas();
	const ui::Theme &th = u.Style();
	u.PushId("worldmap");
	const MapImage *m = s.map.Get();
	c.FillRect(r, style::kCanvas);
	const float side = std::min(r.w, r.h - 104);
	const Rect pic{r.x + (r.w - side) * 0.5f, r.y + 8, side, side};
	if (!m) {
		u.BeginColumn({r.x, r.y + r.h * 0.3f, r.w, 120});
		u.Loader(ui::Tr("studio.worldgen.map.loading"));
		u.EndColumn();
		u.PopId();
		return;
	}
	if (s.textureStale || !s.texture) {
		if (!s.texture) {
			if (auto t = sdl3::Texture::Create(*s.renderer, m->size, m->size, sdl3::PixelFormat::RGBA32)) {
				s.texture.emplace(std::move(t.Value()));
				s.texture->SetScaleMode(sdl3::ScaleMode::NEAREST);
			}
		}
		if (s.texture)
			s.texture->Update(m->rgba.data(), m->size * 4);
		s.textureStale = false;
	}
	if (s.texture)
		c.Image(*s.texture, pic);
	if (s.map.Loading())
		u.Spinner({pic.Right() - 40, pic.y + 8, 32, 32}, 22);
	const float pxPerBlock = pic.w / (float(m->size) * m->scale);
	auto toScreen = [&](float wx, float wz) {
		return math::FVector2{pic.x + (wx - (m->centerX - float(m->size) * 0.5f * m->scale)) * pxPerBlock,
							  pic.y + (wz - (m->centerZ - float(m->size) * 0.5f * m->scale)) * pxPerBlock};
	};
	c.PushClip(pic);
	// Structures placées.
	for (const voxel::StructurePlacement &p : m->structures) {
		const math::FVector2 sp = toScreen(float(p.origin.x), float(p.origin.z));
		c.FillCircle(sp.x, sp.y, 4.5f, Rgba(255, 90, 60));
		c.StrokeRect({sp.x - 6, sp.y - 6, 12, 12}, Rgba(255, 255, 255, 200));
	}
	// Joueur de la partie ouverte (même graine).
	if (Game *g = s.app.game.get(); g && g->World().Config().seed == s.seed)
		if (const auto *t = g->Ecs().Get<voxel::Transform>(g->Player())) {
			const math::FVector2 sp = toScreen(t->position.x, t->position.z);
			c.FillCircle(sp.x, sp.y, 5, th.info);
		}
	// Origine du monde.
	const math::FVector2 o = toScreen(0, 0);
	c.Line(o.x - 8, o.y, o.x + 8, o.y, Rgba(255, 255, 255, 160));
	c.Line(o.x, o.y - 8, o.x, o.y + 8, Rgba(255, 255, 255, 160));
	c.PopClip();
	c.StrokeRect(pic, th.panelBorder);

	// Interaction : glisser = déplacer, molette = zoom (recalcul de la carte).
	const bool hover = pic.Contains(u.MouseX(), u.MouseY()) && u.MouseIn(pic);
	if (hover && u.MousePressed(sdl3::MouseButton::Left)) {
		s.dragging = true;
		s.lastX = u.MouseX();
		s.lastY = u.MouseY();
	}
	if (s.dragging) {
		if (u.MouseDown(sdl3::MouseButton::Left)) {
			s.viewX -= (u.MouseX() - s.lastX) / pxPerBlock;
			s.viewZ -= (u.MouseY() - s.lastY) / pxPerBlock;
			s.lastX = u.MouseX();
			s.lastY = u.MouseY();
		} else {
			s.dragging = false;
			++s.version; // recalcul au relâchement
		}
	}
	if (hover && u.WheelY() != 0) {
		s.scale = parameters::terrain::kMapScale.Clamp(s.scale * std::pow(parameters::terrain::kMapZoomPerNotch, u.WheelY()));
		s.Changed();
	}
	// Lecture du point survolé.
	std::string info = i18n::Fmt("studio.worldgen.map.info", m->centerX, m->centerZ,
								   m->scale, double(float(m->size) * m->scale) * double(float(m->size) * m->scale) / 1e6, m->ms, i18n::TrN("studio.worldgen.map.structures", int64_t(m->structures.size())));
	if (hover) {
		const int col = std::clamp(int((u.MouseX() - pic.x) / pic.w * float(m->size)), 0, m->size - 1);
		const int row = std::clamp(int((u.MouseY() - pic.y) / pic.h * float(m->size)), 0, m->size - 1);
		const size_t i = size_t(row * m->size + col);
		const float wx = m->centerX + (float(col) - float(m->size) * 0.5f) * m->scale, wz = m->centerZ + (float(row) - float(m->size) * 0.5f) * m->scale;
		info = i18n::Fmt("studio.worldgen.map.point", wx, wz, m->heights[i], BiomeName(voxel::TerrainBiome(m->biomes[i])));
		u.Tooltip(info);
	}
	s.info = std::move(info);
	// Profil d'altitude de la ligne centrale.
	std::vector<float> profile(size_t(m->size));
	for (int col = 0; col < m->size; ++col)
		profile[size_t(col)] = float(m->heights[size_t((m->size / 2) * m->size + col)]);
	u.BeginColumn({r.x + 10, pic.Bottom() + 8, r.w - 20, r.Bottom() - pic.Bottom() - 10});
	u.Plot(ui::Tr("studio.worldgen.map.profile"), profile, -60.f, 220.f, std::max(40.f, r.Bottom() - pic.Bottom() - 34), th.accent);
	u.EndColumn();
	// Légende des biomes.
	float lx = pic.Right() + 10;
	if (lx + 110 < r.Right())
		for (int b = 0; b < int(voxel::TerrainBiome::Count); ++b) {
			const float ly = pic.y + float(b) * 22;
			c.FillRect({lx, ly + 4, 14, 14}, BiomeColor(voxel::TerrainBiome(b)));
			c.Text(lx + 20, ly + 3, BiomeName(voxel::TerrainBiome(b)), th.textDim, 12);
		}
	u.PopId();
}

// ══════════════════════════════════════════════════════════════════════════
// Banc d'essai
// ══════════════════════════════════════════════════════════════════════════

void WorldgenWorkshop::Sandbox(ui::Form &f) {
	Impl &s = *m_impl;
	const ui::Theme &th = f.Host().GetTheme();
	f.PushId("sandbox");
	f.BeginScroll("body");
	f.Section(icons::Codepoint(icons::MaterialIcons::PLAY_ARROW), ui::Tr("ui.test.bench"));
	f.Wrapped(ui::Tr("studio.worldgen.bench.intro"), th.textDim, 12);
	static constexpr std::string_view kKinds[] = {"studio.worldgen.bench.kind.structure", "studio.worldgen.bench.kind.block", "studio.worldgen.bench.kind.elevator",
												   "studio.worldgen.bench.kind.door", "studio.worldgen.bench.kind.command"};
	const ui::TrList kinds(kKinds);
	(void)f.Choice("##kind", s.testKind, kinds.views);
	std::string id;
	if (s.testKind == 0) {
		const auto &structs = s.app.content.plugins.Structures();
		std::vector<std::string_view> names;
		for (const voxel::Structure &st : structs)
			names.push_back(st.id);
		if (!names.empty()) {
			s.structure = std::clamp(s.structure, 0, int(names.size()) - 1);
			(void)f.Choice("##structure", s.structure, names);
			id = std::string(names[size_t(s.structure)]);
		}
	} else if (s.testKind == 1) {
		f.TextInput("##blockfilter", s.blockFilter, nullptr, ui::Tr("studio.right.blocks.filter"), ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH));
		std::vector<std::string_view> names;
		const std::string filter = String(s.blockFilter).ToLower();
		for (const voxel::BlockDef &d : s.app.content.blocks.All())
			if (d.material != voxel::Material::Air && (filter.empty() || String(d.name).ToLower().find(filter) != std::string::npos) && names.size() < 400)
				names.push_back(d.name);
		if (!names.empty()) {
			s.block = std::clamp(s.block, 0, int(names.size()) - 1);
			(void)f.Choice("##block", s.block, names);
			id = std::string(names[size_t(s.block)]);
		}
	} else if (s.testKind == 4) {
		f.TextInput("##command", s.command, nullptr, "/elevator build 4");
		id = s.command;
	}
	static constexpr std::string_view kEnv[] = {"studio.worldgen.bench.env.flat", "studio.worldgen.bench.env.generator"};
	const ui::TrList environments(kEnv);
	(void)f.Choice("##env", s.environment, environments.views);
	bool launch = f.Button(Labelled(s.pending ? "studio.worldgen.bench.loading" : "studio.worldgen.bench.launch", "launch"), !s.pending, true);
	if (launch) {
		WorldSettings ws;
		ws.name = std::string(ui::Tr("ui.test.bench"));
		ws.seed = s.environment == 0 ? 1 : s.seed;
		ws.gameMode = 1;
		ws.cheats = true;
		ws.dayCycle = false;
		ws.startTime = 0.45f;
		ws.creatures = false;
		ws.trees = s.environment == 1 && s.settings.trees;
		voxel::TerrainSettings t = s.environment == 0 ? voxel::TerrainSettings{} : s.settings;
		if (s.environment == 0) {
			t.type = voxel::GeneratorType::Flat;
			t.structures.clear();
		}
		t.creatures = false;
		ws.generator = int(t.type);
		ws.terrain = dataio::WriteJson(voxel::TerrainToJson(t), -1);
		if (s.app.StartGame("banc_d_essai", ws)) { // monde recréé (dossier effacé)
			s.pending = true;
			s.pendingKind = s.testKind;
			s.pendingId = id;
			s.launchTicks = sdl3::GetTicksMS();
			s.report = {};
			s.status = i18n::Msg("studio.worldgen.bench.status.loading");
		} else {
			s.status = i18n::Msg("studio.worldgen.bench.status.failed");
		}
	}
	// Bilan de la dernière simulation.
	if (s.report.valid) {
		f.Section(icons::Codepoint(icons::MaterialIcons::CHECK), ui::Tr("studio.worldgen.bench.checks"));
		f.Label(i18n::Localize(s.report.what), th.text, 13);
		auto line = [&](bool ok, std::string text) {
			f.Item(text, {.icon = icons::Codepoint(ok ? icons::MaterialIcons::CHECK : icons::MaterialIcons::CLOSE), .iconColor = ok ? th.success : th.danger});
		};
		if (s.report.placed)
			line(true, i18n::TrN("studio.worldgen.bench.placed", int64_t(s.report.placed)));
		line(true, i18n::TrN("studio.worldgen.bench.created", int64_t(s.report.entities)));
		line(s.report.active == s.report.joints, i18n::Fmt("studio.worldgen.bench.joints", s.report.active, s.report.joints));
		line(s.report.overlapping == 0, i18n::Fmt("studio.worldgen.bench.overlapping", s.report.overlapping));
		line(s.report.errors == 0, i18n::Fmt("studio.worldgen.bench.errors", s.report.errors));
		if (Game *g = s.app.game.get())
			f.Label(i18n::Fmt(g->Paused() ? "studio.worldgen.bench.tick_paused" : "studio.worldgen.bench.tick", g->Tick()), th.textDim, 12);
		if (f.Button(Labelled("studio.worldgen.bench.again", "again")))
			s.report.valid = false, s.pending = false;
	}
	f.EndScroll();
	f.PopId();
}

void WorldgenWorkshop::Update(Game *game) {
	Impl &s = *m_impl;
	if (!s.pending || !game || !game->WorldLoaded())
		return;
	s.pending = false;
	ecs::World &w = game->Ecs();
	const auto *pt = w.Get<voxel::Transform>(game->Player());
	if (!pt)
		return;
	// Devant le joueur, au sol.
	const math::FVector3 fwd{std::sin(pt->yaw), 0, -std::cos(pt->yaw)};
	const math::FVector3 front = pt->position + fwd * 7.f;
	const int fx = int(std::floor(front.x)), fz = int(std::floor(front.z));
	const int ground = game->World().SurfaceHeight(fx, fz);
	s.testOrigin = {float(fx) + 0.5f, float(ground + 1), float(fz) + 0.5f};
	const size_t entitiesBefore = w.EntityCount();
	const size_t consoleBefore = game->ConsoleLines().size();
	size_t placed = 0;
	std::string what;
	switch (s.pendingKind) {
	case 0:
		if (const voxel::Structure *st = s.app.content.plugins.FindStructure(s.pendingId)) {
			placed = game->World().PlaceStructure(*st, fx, ground + 1, fz);
			what = i18n::Msg("studio.worldgen.bench.what.structure", s.pendingId);
		}
		break;
	case 1:
		if (const voxel::BlockId id = s.app.content.blocks.Find(s.pendingId); id != voxel::kAir) {
			placed = game->World().SetBlock(fx, ground + 1, fz, id) ? 1 : 0;
			what = i18n::Msg("studio.worldgen.bench.what.block", s.pendingId);
		}
		break;
	case 2:
		BuildDemoElevator(*game, front, {});
		what = i18n::Msg("studio.worldgen.bench.what.elevator");
		break;
	case 3:
		BuildDemoDoor(*game, front);
		what = i18n::Msg("studio.worldgen.bench.what.door");
		break;
	default:
		what = i18n::Msg("studio.worldgen.bench.what.command", s.pendingId);
		game->ExecuteConsole(s.pendingId);
		break;
	}
	// Bilan : entités créées, joints, chevauchements avec les blocs, erreurs de script.
	game->Update(PlayerInput{}, 0.05f); // un pas : les joints s'initialisent
	Impl::Report rep;
	rep.valid = true;
	rep.what = what.empty() ? i18n::Msg("studio.worldgen.bench.what.nothing") : what;
	rep.placed = placed;
	rep.entities = w.EntityCount() > entitiesBefore ? w.EntityCount() - entitiesBefore : 0;
	rep.joints = game->Mechanics().joints;
	rep.active = game->Mechanics().active;
	w.MakeQuery<const voxel::Transform, const voxel::Body>().Each([&](ecs::Entity e, const voxel::Transform &t, const voxel::Body &b) {
		if (e != game->Player() && b.collide && (t.position - s.testOrigin).Length() < 24.f &&
			game->World().BoxIntersectsSolid({t.position - b.halfExtents * 0.9f, t.position + b.halfExtents * 0.9f}))
			++rep.overlapping;
	});
	const auto &lines = game->ConsoleLines();
	for (size_t i = consoleBefore; i < lines.size(); ++i) {
		const std::string low = String(lines[i]).ToLower();
		if (IsErrorMessage(lines[i]) || low.find("erreur") != std::string::npos || low.find("échec") != std::string::npos)  // i18n: mot cherché, jamais affiché
			++rep.errors;
	}
	s.report = rep;
	s.focus = s.testOrigin + math::FVector3{0, 2, 0};
	s.status = i18n::Msg("studio.worldgen.bench.summary", rep.what, i18n::Msg("ui.count.blocks", rep.placed), i18n::Msg("studio.worldgen.bench.entities", rep.entities), rep.active, rep.joints);
}

} // namespace voxelia::studio
