// Voxelia — réglages persistants et chargement du contenu des plugins.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <set>

#include <core/clock.hpp>
#include <core/hash.hpp>
#include <core/log.hpp>
#include <core/string.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/core/thread.hpp>
#include <sdl3/render/canvas.hpp>

#include "voxelia/avatar/voxel_io.hpp"
#include "voxelia/avatar/npc.hpp"
#include "voxelia/content/content.hpp"

namespace voxelia {

namespace {

constexpr int kTex = voxel::kTextureSize;				// résolution des textures de blocs
constexpr size_t kLayerBytes = size_t(kTex) * kTex * 4; // octets par couche (RGBA8)

/// Texture de remplacement : couleur dérivée du nom + léger motif (bloc sans image).
sdl3::Surface Placeholder(std::string_view name) {
	const uint64_t h = core::HashString(name);
	const auto r = uint8_t(70 + (h & 0x7f)), g = uint8_t(70 + ((h >> 8) & 0x7f)), b = uint8_t(70 + ((h >> 16) & 0x7f));
	sdl3::Surface img = sdl3::Surface::Solid(kTex, kTex, r, g, b).UnwrapOr(sdl3::Surface{});
	for (int y = 0; y < kTex; ++y)
		for (int x = 0; x < kTex; ++x)
			if (((x ^ y) & 3) == 0) {
				uint8_t *p = &img.Pixels()[size_t(y * kTex + x) * 4];
				p[0] = uint8_t(p[0] * 0.85f);
				p[1] = uint8_t(p[1] * 0.85f);
				p[2] = uint8_t(p[2] * 0.85f);
			}
	return img;
}

std::array<uint8_t, 3> BiomeTint(std::string_view kind) {
	if (kind == "foliage")
		return {96, 166, 64};
	if (kind == "water")
		return {63, 118, 228};
	return {125, 185, 85}; // herbe tempérée
}
/// Teinte de biome : l'image (grise ou sombre) est d'abord ramenée à une clarté moyenne, pour que
/// la teinte donne sa vraie couleur au lieu d'un vert presque noir.
void TintBiome(sdl3::Surface &img, std::string_view kind) {
	uint64_t sum = 0, n = 0;
	const size_t count = size_t(img.GetWidth()) * size_t(img.GetHeight());
	for (size_t i = 0; i < count; ++i) {
		const uint8_t *p = img.Pixels() + i * 4;
		if (p[3] < 32)
			continue;
		sum += uint64_t(p[0]) * 3 + uint64_t(p[1]) * 6 + p[2];
		++n;
	}
	const float mean = n ? float(sum) / float(n * 10) : 170.f;
	const float gain = std::clamp(165.f / std::max(mean, 1.f), 1.f, 2.4f);
	if (gain > 1.01f)
		for (size_t i = 0; i < count * 4; ++i)
			if (i % 4 != 3)
				img.Pixels()[i] = uint8_t(std::min(255.f, float(img.Pixels()[i]) * gain));
	const auto t = BiomeTint(kind);
	sdl3::Tint(img, t[0], t[1], t[2]);
}

/// Morceau `w` × `h` d'une image, à la ligne `y`.
std::optional<sdl3::Surface> Slice(const sdl3::Surface &src, int y, int w, int h) {
	std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
	std::memcpy(px.data(), src.Pixels() + size_t(y) * size_t(src.GetWidth()) * 4, px.size());
	if (auto r = sdl3::Surface::FromRgba8(px, w, h))
		return std::move(r.Value());
	return std::nullopt;
}

/// Une couche de texture : une image, ou plusieurs si elle est animée.
struct LayerImages {
	std::vector<sdl3::Surface> frames;
	float fps = 0.f;
};
constexpr int kMaxFrames = 32;

/// Images kTex×kTex d'une couche (`texture` ou `texture|teinte`) : procédurale, composée ou chargée.
LayerImages RasterizeLayer(const voxel::PluginManager &plugins, std::string_view key) {
	const size_t bar = key.find('|');
	const std::string_view texture = std::string_view(key).substr(0, bar);
	const std::string_view blockTint = bar == std::string::npos ? std::string_view{} : std::string_view(key).substr(bar + 1);

	LayerImages out;
	std::string_view tint = blockTint;
	std::string sourceTint;
	if (texture.find('^') != std::string_view::npos) {
		// Composition « a^b^op(...) » : les termes qualifiés (« vanilla:sand ») sont
		// résolus par le gestionnaire de plugins, les chemins relatifs par le composeur.
		sdl3::SurfaceResolver resolve = [&plugins](std::string_view term) -> Result<sdl3::Surface, StringView> {
			const auto src = plugins.ResolveTexture(term);
			if (!src)
				return Err(StringView("terme de texture inconnu")); // i18n: journal seulement
			if (src->procedural)
				return sdl3::Surface::Solid(kTex, kTex, src->color[0], src->color[1], src->color[2], 255);
			if (!src->compose.empty())
				return sdl3::ComposeSurface(src->compose, src->baseDir, kTex);
			return sdl3::LoadImageRgba(src->path); // pleine résolution (frame/resize s'appliquent ensuite)
		};
		if (auto r = sdl3::ComposeSurface(texture, {}, kTex, resolve))
			out.frames.push_back(std::move(r.Value()));
	} else if (auto src = plugins.ResolveTexture(texture)) {
		if (src->procedural) {
			if (auto r = sdl3::Surface::Solid(kTex, kTex, src->color[0], src->color[1], src->color[2], 255))
				out.frames.push_back(std::move(r.Value()));
		} else if (!src->compose.empty()) {
			// Termes relatifs au plugin, ou qualifiés (« vanilla:items/amethyst ») : textures de n'importe quel plugin.
			const sdl3::SurfaceResolver resolve = [&plugins, &src](std::string_view term) -> Result<sdl3::Surface, StringView> {
				const auto other = term.contains(':') ? plugins.ResolveTexture(term) : std::nullopt;
				return sdl3::LoadImageRgba(other && !other->path.empty() ? other->path : src->baseDir / term);
			};
			if (auto r = sdl3::ComposeSurface(src->compose, src->baseDir, kTex, resolve))
				out.frames.push_back(std::move(r.Value()));
		} else if (auto loaded = sdl3::LoadImageRgba(src->path)) {
			const sdl3::Surface &img = loaded.Value();
			const int w = img.GetWidth(), h = img.GetHeight();
			const voxel::TextureAnimation an = voxel::DetectAnimation(w, h, src->path.stem().string(), src->animFrames, src->animFps);
			if (an.frames >= 2) {
				// Bande animée : au plus kMaxFrames images, réparties sur la bande.
				const int kept = std::min(an.frames, kMaxFrames);
				out.fps = an.fps * float(kept) / float(an.frames);
				for (int k = 0; k < kept; ++k)
					if (auto f = Slice(img, (k * an.frames / kept) * an.frameHeight, w, an.frameHeight))
						if (auto r = sdl3::SquareThumbnail(*f, kTex))
							out.frames.push_back(std::move(r.Value()));
			} else if (auto r = sdl3::SquareThumbnail(img, kTex)) {
				out.frames.push_back(std::move(r.Value()));
			}
		}
		if (!src->biomeTint.empty()) {
			sourceTint = src->biomeTint;
			tint = sourceTint;
		}
	}
	if (!tint.empty())
		for (sdl3::Surface &img : out.frames)
			TintBiome(img, tint);
	return out;
}

} // namespace

voxel::PluginSelection Content::Selection(std::set<std::string> disabled, std::string game, bool server) {
	return {std::move(disabled), std::move(game), {"vanilla"}, server};
}

bool Content::FromAbsentOptional(std::string_view name) const {
	const size_t colon = name.find(':');
	if (colon == std::string_view::npos)
		return false;
	const std::string_view id = name.substr(0, colon);
	const voxel::PluginInfo *owner = plugins.Find(id);
	return !(owner && owner->enabled) && std::ranges::any_of(plugins.Plugins(), [&](const voxel::PluginInfo &p) {
		return p.enabled && std::ranges::find(p.optionalDependencies, id) != p.optionalDependencies.end();
	});
}

bool Content::Load(const fs::path &pluginsDir, voxel::PluginSelection selection, jobs::ThreadPool &pool) {
	DIAG_ZONE("Content::Load");
	core::Stopwatch sw;
	blocks = voxel::BlockRegistry();
	skins.clear();
	selection.required.insert("vanilla"); // contenu de base : le moteur en a besoin
	plugins.Discover(pluginsDir, selection);
	const size_t blockCount = plugins.LoadContent(blocks);

	// 0) Skins du joueur : chaque fichier `textures/skins/skin*.png` d'un plugin
	//    devient un skin (les masques, boutons et calques de transformation sont
	//    exclus). Les plugins peuvent en ajouter d'autres (voxel::Skin).
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::error_code ec;
		std::vector<fs::path> files;
		for (const auto &f : fs::directory_iterator(plugin.directory / "textures" / "skins", ec))
			if (f.path().extension() == ".png")
				files.push_back(f.path());
		std::ranges::sort(files);
		for (const fs::path &f : files) {
			const std::string stem = f.stem().string();
			if (!stem.starts_with("skin"))
				continue;
			const std::string lower = String(stem).ToLower();
			if (lower.find("mask") != std::string::npos || lower.find("button") != std::string::npos ||
				lower.find("transform") != std::string::npos)
				continue;
			const std::string id = plugin.id + ":skins/" + stem;
			RegisterSkin({id, SkinName(id), id, plugin.id});
		}
	}
	// Skins mis en avant par la configuration (« skins.featured »), y compris hors du
	// dossier skins (steve, alex) ; ils passent en tête, les numérotés suivent dans l'ordre.
	std::vector<std::string> featured;
	for (const dataio::NodePtr &f : plugins.Config()->At("skins.featured")->AsArray())
		featured.emplace_back(f->AsString());
	for (const std::string &id : featured)
		if (!FindSkin(id) && SkinTexturePath(id))
			RegisterSkin({id, SkinName(id), id, id.substr(0, id.find(':'))});
	auto rank = [&](const SkinDef &sk) -> std::pair<int64_t, std::string> {
		if (const auto it = std::ranges::find(featured, sk.id); it != featured.end())
			return {it - featured.begin() - 1'000'000, sk.id};
		const size_t dot = sk.id.rfind("skin.");
		if (dot != std::string::npos) {
			const char *num = sk.id.c_str() + dot + 5;
			if (std::isdigit(static_cast<unsigned char>(*num)))
				return {std::atoll(num), sk.id};
		}
		return {1'000'000'000, sk.id};
	};
	std::ranges::stable_sort(skins, [&](const SkinDef &a, const SkinDef &b) { return rank(a) < rank(b); });

	// Recettes de fabrication : fichiers de recettes, ou mêlées aux objets.
	recipes.clear();
	smelting.clear();
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		// « motor » : un objet de ce plugin ; « vanilla:stone », « #planks » : tels quels.
		const auto itemOf = [&plugin](std::string_view name) {
			return name.empty() || name.starts_with('#') || name.contains(':') ? std::string(name) : std::format("{}:{}", plugin.id, name);
		};
		for (const char *kind : {"recipes", "items"})
			for (const fs::path &file : voxel::DefinitionFiles(plugin.directory, kind)) {
				auto rd = dataio::LoadJsonFile(file.string());
				if (!rd)
					continue;
				for (const dataio::NodePtr &j : rd.Value()->AsArray()) {
					if ((*j)["type"]->AsString() == "smelting") {
						std::string input = itemOf((*j)["input"]->AsString()), result = itemOf((*j)["result"]->AsString());
						if (!FromAbsentOptional(input) && !FromAbsentOptional(result))
							smelting.emplace_back(std::move(input), std::move(result));
						continue;
					}
					if ((*j)["type"]->AsString() != "recipe")
						continue;
					Recipe rec;
					rec.id = std::string((*j)["id"]->AsString());
					for (const dataio::NodePtr &p : (*j)["pattern"]->AsArray())
						rec.pattern.emplace_back(p->AsString());
					for (const auto &[ch, name] : (*j)["key"]->AsObject())
						if (!ch.empty())
							rec.key[ch[0]] = itemOf(name->AsString());
					for (const dataio::NodePtr &ing : (*j)["ingredients"]->AsArray())
						rec.ingredients.push_back(itemOf(ing->AsString()));
					if (const dataio::NodePtr res = j->Get("result"); res && !res->IsNone()) {
						if (res->IsString())
							rec.result = itemOf(res->AsString());
						else {
							rec.result = itemOf((*res)["item"]->AsString());
							rec.count = int((*res)["count"]->AsInt(1));
						}
					}
					// Recette d'un plugin facultatif absent : sans objet ici.
					const bool absent = FromAbsentOptional(rec.result) || std::ranges::any_of(rec.key, [&](const auto &k) { return FromAbsentOptional(k.second); }) ||
										std::ranges::any_of(rec.ingredients, [&](const std::string &i) { return FromAbsentOptional(i); });
					if (!rec.result.empty() && !absent)
						recipes.push_back(std::move(rec));
				}
			}
	}
	core::log::Info("recettes : {} chargée(s)", recipes.size());
	LoadItems();
	LoadTemplates();
	LoadContentDefinitions();
	LoadEntityRigs();

	const size_t layerNames = BuildLayers(pool);
	loadSeconds = sw.Seconds();
	core::log::Info("contenu : {} plugin(s), {} bloc(s), {} texture(s) ({} manquante(s)) en {:.2f} s", plugins.Plugins().size(), blockCount,
					layerNames, missingTextures, loadSeconds);
	++revision;
	return true;
}

size_t Content::BuildLayers(jobs::ThreadPool &pool) {
	// 1) Noms de textures uniques → index de couche.
	layerOf.Clear();
	std::vector<std::string> names;
	for (size_t id = 1; id < blocks.Count(); ++id) {
		voxel::BlockDef &def = blocks.Mutable(voxel::BlockId(id));
		// Réflectance héritée de la texture principale si le bloc n'en définit pas.
		if (def.reflectivity <= 0.f)
			if (auto src = plugins.ResolveTexture(def.textures[0]))
				def.reflectivity = src->reflectivity;
		for (size_t f = 0; f < 6; ++f) {
			// Teinte de biome du bloc (feuillages, herbes) : une couche par (texture, teinte).
			const std::string key = def.biomeTint.empty() ? def.textures[f] : def.textures[f] + "|" + def.biomeTint;
			auto [slot, inserted] = layerOf.TryEmplace(key, uint16_t(names.size()));
			if (inserted)
				names.push_back(key);
			def.layers[f] = *slot;
		}
	}
	const std::string crack(plugins.Config()->At("mining.crackTexture")->AsString());
	for (int k = 0; k < int(crackLayers.size()); ++k) { // fissures du minage
		const std::string name = std::format("{}{}", crack, k);
		auto [slot, inserted] = layerOf.TryEmplace(name, uint16_t(names.size()));
		if (inserted)
			names.push_back(name);
		crackLayers[size_t(k)] = *slot;
	}
	// Textures d'environnement (ciel et météo) : déclarées par la configuration du plugin.
	auto envSlot = [&](const char *key, const char *fallback) -> uint16_t {
		std::string name(plugins.Config()->At(key)->AsString());
		if (name.empty())
			name = fallback;
		auto [slot, inserted] = layerOf.TryEmplace(name, uint16_t(names.size()));
		if (inserted)
			names.push_back(name);
		return *slot;
	};
	const uint16_t cloudSlot = envSlot("sky.clouds", "vanilla:environment/clouds");
	const uint16_t rainSlot = envSlot("sky.rain", "vanilla:environment/rain");
	const uint16_t snowSlot = envSlot("sky.snow", "vanilla:environment/snow");
	// Feuille et pétale : l'image est dessinée plus bas, le nom ne sert qu'à réserver la couche.
	const auto drawnSlot = [&](std::string name) {
		auto [slot, inserted] = layerOf.TryEmplace(name, uint16_t(names.size()));
		if (inserted)
			names.push_back(std::move(name));
		return *slot;
	};
	const uint16_t leafSlot = drawnSlot("vanilla:environment/snow^opacity(0.99)"), petalSlot = drawnSlot("vanilla:environment/snow^opacity(0.98)");
	// 2) Rastérisation parallèle (images de plugins parfois énormes : bandes animées).
	std::vector<LayerImages> images(names.size());
	std::atomic<size_t> missing{0};
	missingNames.assign(names.size(), {});
	sdl3::PrepareForThreads(); // un serveur n'initialise pas SDL
	jobs::ParallelFor(pool, 0, names.size(), 8, [&](size_t i) {
		images[i] = RasterizeLayer(plugins, names[i]);
		if (images[i].frames.empty()) {
			images[i].frames.push_back(Placeholder(names[i]));
			missingNames[i] = names[i];
			++missing;
		}
	});
	std::erase_if(missingNames, [](const std::string &n) { return n.empty(); });
	missingTextures = missing.load();
	// Pluie / neige : le shader de détail découpe l'alpha à 0,5 et échantillonne le premier carré 64×64.
	// On y dessine une goutte / un flocon net et opaque (les planches d'origine sont trop ténues et
	// disparaîtraient dans les mipmaps à distance).
	auto paintWeather = [&](uint16_t slot, bool rain) {
		if (images[slot].frames.empty())
			return;
		sdl3::Surface &img = images[slot].frames[0];
		uint8_t *px = img.Pixels();
		if (!px)
			return;
		const int w = std::min(64, img.GetWidth()), h = std::min(64, img.GetHeight());
		for (int y = 0; y < h; ++y) {
			uint8_t *row = px + size_t(y) * size_t(img.Pitch());
			for (int x = 0; x < w; ++x) {
				uint8_t *c = row + size_t(x) * 4;
				c[0] = rain ? 228 : 252;
				c[1] = rain ? 240 : 253;
				c[2] = 255;
				c[3] = 0;
			}
		}
		auto put = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
			if (x < 0 || y < 0 || x >= w || y >= h)
				return;
			uint8_t *c = px + size_t(y) * size_t(img.Pitch()) + size_t(x) * 4;
			c[0] = r;
			c[1] = g;
			c[2] = b;
			c[3] = a;
		};
		if (rain) { // longue traînée verticale effilée
			for (int y = 0; y < h; ++y) {
				const float cy = (float(y) + 0.5f) / float(h);
				const float taper = std::sin(cy * math::PI);
				const int half = std::max(2, int(2.2f + 3.2f * taper));
				for (int x = 32 - half; x <= 31 + half; ++x) {
					const bool core = std::abs(x - 31) <= 2;
					put(x, y, core ? 255 : 230, core ? 255 : 244, 255, core ? 255 : 225);
				}
			}
		} else { // flocon rond doux
			const float cx = 31.5f, cy = 31.5f;
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x) {
					const float d = std::hypot(float(x) - cx, float(y) - cy);
					if (d <= 13.f)
						put(x, y, 255, 255, 255, 255);
					else if (d <= 20.f)
						put(x, y, 245, 250, 255, uint8_t(255.f * (1.f - (d - 13.f) / 7.f)));
				}
		}
	};
	paintWeather(rainSlot, true);
	paintWeather(snowSlot, false);
	const auto paintLeaf = [&](uint16_t slot, std::array<int, 3> color, float width) {
		if (images[slot].frames.empty() || !images[slot].frames[0].Pixels())
			return;
		sdl3::Surface &img = images[slot].frames[0];
		const int w = img.GetWidth(), h = img.GetHeight();
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				const float u = (float(x) + 0.5f) / float(w) * 2.f - 1.f, v = (float(y) + 0.5f) / float(h) * 2.f - 1.f;
				const float edge = width * (1.f - v * v) * (1.f - 0.25f * v); // plus large vers la queue
				const bool stem = v > 0.8f && std::fabs(u) < 0.06f, vein = std::fabs(u) < 0.05f || std::fabs(std::fmod(v * 4.f + std::fabs(u) * 4.f + 8.f, 1.f)) < 0.10f;
				uint8_t *c = img.Pixels() + size_t(y) * size_t(img.Pitch()) + size_t(x) * 4;
				const float k = vein ? 0.78f : 1.f - 0.15f * std::fabs(u);
				for (size_t i = 0; i < 3; ++i)
					c[i] = uint8_t(float(color[i]) * k);
				c[3] = std::fabs(u) < edge || stem ? 255 : 0;
			}
	};
	paintLeaf(leafSlot, {120, 160, 70}, 0.62f);
	paintLeaf(petalSlot, {250, 190, 212}, 0.8f);
	// Une texture animée occupe plusieurs couches consécutives (le shader choisit l'image).
	constexpr size_t kMaxLayers = voxel::kMaxTextureLayers;
	size_t total = names.size() + items.size();
	std::vector<uint16_t> first(names.size());
	layerAnimations.clear();
	layerSurfaces.clear();
	for (size_t i = 0; i < names.size(); ++i) {
		size_t frames = images[i].frames.size();
		if (frames > 1 && total + frames - 1 > kMaxLayers)
			frames = 1; // plus de place : image fixe
		total += frames - 1;
		images[i].frames.resize(frames);
		first[i] = uint16_t(layerAnimations.size());
		for (size_t k = 0; k < frames; ++k)
			layerAnimations.push_back(k == 0 ? voxel::Renderer::LayerAnimation{uint32_t(frames), images[i].fps} : voxel::Renderer::LayerAnimation{});
	}
	layerCount = uint32_t(std::max<size_t>(layerAnimations.size(), 1));
	textureLayers.assign(size_t(layerCount) * kLayerBytes, 255);
	for (size_t i = 0; i < names.size(); ++i)
		for (size_t k = 0; k < images[i].frames.size(); ++k)
			std::memcpy(textureLayers.data() + (first[i] + k) * kLayerBytes, images[i].frames[k].Pixels(), kLayerBytes);
	// Rang du nom → première couche.
	for (auto &e : layerOf)
		e.value = first[e.value];
	for (uint16_t &c : crackLayers)
		c = first[c];
	for (size_t id = 1; id < blocks.Count(); ++id)
		for (uint16_t &l : blocks.Mutable(voxel::BlockId(id)).layers)
			l = first[l];
	auto firstOf = [&](uint16_t slot) { return slot < names.size() ? first[slot] : uint16_t(0xFFFF); };
	skyCloudLayer = firstOf(cloudSlot);
	weatherRainLayer = firstOf(rainSlot);
	weatherSnowLayer = firstOf(snowSlot);
	leafLayer = firstOf(leafSlot);
	petalLayer = firstOf(petalSlot);

	AppendItemLayers();
	m_connectedTiles.clear();
	BuildConnectedTiles();
	BuildSurfaces();
	// 3) Tables de maillage et barre d'outils par défaut (blocs pleins courants).
	meshContext = voxel::MeshContext::Build(blocks, connectedTextures);
	syncedBlocks = blocks.Count();
	hotbarCandidates.clear();
	for (const dataio::NodePtr &n : plugins.Config()->At("player.hotbar")->AsArray()) {
		if (const voxel::BlockId id = blocks.Find(n->AsString()); id != voxel::kAir)
			hotbarCandidates.push_back(id);
		if (hotbarCandidates.size() == 9)
			break;
	}
	return names.size();
}

void Content::AppendItemLayers() {
	for (ItemDef &d : items) {
		if (d.icon.size() < 16 * 16 * 4 || layerCount >= voxel::kMaxTextureLayers)
			continue;
		d.layer = uint16_t(layerCount++);
		layerAnimations.push_back({});
		const size_t at = textureLayers.size();
		textureLayers.resize(at + kLayerBytes);
		for (int y = 0; y < kTex; ++y)
			for (int x = 0; x < kTex; ++x)
				std::memcpy(textureLayers.data() + at + (size_t(y) * kTex + size_t(x)) * 4, d.icon.data() + (size_t(y * 16 / kTex) * 16 + size_t(x * 16 / kTex)) * 4, 4);
	}
}

void Content::BuildConnectedTiles() {
	std::map<std::pair<uint16_t, uint8_t>, uint16_t> &known = m_connectedTiles;
	const auto draw = [this](uint16_t base, uint8_t frame, uint16_t first) {
		const std::span<uint8_t> all(textureLayers);
		for (int tile = 1; tile < voxel::kConnectedTiles; ++tile)
			voxel::ConnectTile(all.subspan(base * kLayerBytes, kLayerBytes), all.subspan((size_t(first) + size_t(tile) - 1) * kLayerBytes, kLayerBytes), kTex, frame * kTex / 16, voxel::kConnected.mask[size_t(tile)]);
	};
	for (const auto &[key, first] : known) // images rechargées
		draw(key.first, key.second, first);
	for (size_t id = 1; id < blocks.Count(); ++id) {
		voxel::BlockDef &def = blocks.Mutable(voxel::BlockId(id));
		if (def.connectedFrame == 0)
			continue;
		for (size_t f = 0; f < 6; ++f) {
			const std::pair key{def.layers[f], def.connectedFrame};
			auto it = known.find(key);
			if (it == known.end()) {
				if (layerCount + voxel::kConnectedTiles - 1 > voxel::kMaxTextureLayers) {
					core::log::Warn("texture unifiée ignorée ({} couches au plus) : {}", voxel::kMaxTextureLayers, def.name);
					def.connectedTiles = {};
					break;
				}
				it = known.emplace(key, uint16_t(layerCount)).first;
				layerCount += uint32_t(voxel::kConnectedTiles - 1);
				layerAnimations.resize(layerCount);
				textureLayers.resize(size_t(layerCount) * kLayerBytes);
				draw(key.first, key.second, it->second);
			}
			def.connectedTiles[f] = it->second;
		}
	}
}

void Content::BuildSurfaces() {
	const std::vector<voxel::Renderer::LayerSurface> before = std::move(layerSurfaces);
	layerSurfaces.assign(layerAnimations.size(), {});
	const auto frames = [&](size_t layer) { return std::max<size_t>(layerAnimations[layer].frames, 1); };
	for (size_t id = 1; id < blocks.Count(); ++id) {
		const voxel::BlockDef &def = blocks.Get(voxel::BlockId(id));
		const uint32_t look = def.IsLiquid() && def.light == 0 ? voxel::Renderer::LayerSurface::kWaterLook : uint32_t(def.season);
		if (look) // le dessous d'un bloc d'herbe est de la terre, partagée avec d'autres blocs
			for (size_t f = 0; f < 6; ++f)
				if (const uint16_t layer = def.layers[f]; f != size_t(voxel::Face::NegY) || def.layers[f] == def.layers[0])
					for (size_t k = layer; k < layer + frames(layer) && k < layerSurfaces.size(); ++k)
						layerSurfaces[k].look = look;
		if (def.roughness == voxel::BlockDef::kDefaultRoughness && def.grain == 0.f && def.relief == 1.f)
			continue;
		for (const uint16_t layer : def.layers)
			for (size_t k = layer; k < layer + frames(layer) && k < layerSurfaces.size(); ++k) {
				layerSurfaces[k].shininess = def.roughness == voxel::BlockDef::kDefaultRoughness ? 48.f : std::exp2(10.f * (1.f - def.roughness));
				layerSurfaces[k].grain = def.grain;
				layerSurfaces[k].relief = def.relief;
			}
	}
	if (leafLayer < layerSurfaces.size())
		layerSurfaces[leafLayer].look = uint32_t(voxel::BlockDef::SeasonLook::Fallen);
	for (const auto &e : layerOf) {
		const auto src = plugins.ResolveTexture(std::string_view(e.key).substr(0, e.key.find('|')));
		if (!src || src->path.empty())
			continue;
		std::error_code ec;
		const fs::path file = src->path.parent_path() / (src->path.stem().string() + "_n.png");
		if (!fs::exists(file, ec))
			continue;
		uint32_t layer = e.value < before.size() ? before[e.value].normalLayer : UINT32_MAX; // rechargement : même couche
		if (layer == UINT32_MAX && layerCount >= voxel::kMaxTextureLayers) {
			core::log::Warn("carte de normales ignorée ({} couches au plus) : {}", voxel::kMaxTextureLayers, file.string());
			continue;
		}
		auto loaded = sdl3::LoadImageRgba(file);
		if (!loaded)
			continue;
		auto image = sdl3::SquareThumbnail(loaded.Value(), kTex);
		if (!image)
			continue;
		if (layer == UINT32_MAX) {
			layer = layerCount++;
			layerAnimations.push_back({});
			textureLayers.resize(size_t(layerCount) * kLayerBytes);
		}
		std::memcpy(textureLayers.data() + size_t(layer) * kLayerBytes, image.Value().Pixels(), kLayerBytes);
		for (size_t k = e.value; k < e.value + frames(e.value) && k < layerSurfaces.size(); ++k)
			layerSurfaces[k].normalLayer = layer;
	}
	// Une image sans cadre a la matière de l'image d'origine ; sa carte de normales dessinerait le cadre.
	for (const auto &[key, first] : m_connectedTiles)
		for (int tile = 0; tile < voxel::kConnectedTiles - 1; ++tile) {
			voxel::Renderer::LayerSurface surface = layerSurfaces[key.first];
			surface.normalLayer = UINT32_MAX;
			layerSurfaces[size_t(first) + size_t(tile)] = surface;
		}
}

bool Content::ReloadDefinitions(jobs::ThreadPool &pool) {
	DIAG_ZONE("Content::ReloadDefinitions");
	// Même registre : un bloc redéfini garde son identifiant (les chunks restent valides),
	// un nouveau bloc est ajouté à la fin.
	const size_t before = blocks.Count();
	sourceTexts.clear();
	plugins.LoadContent(blocks);
	LoadItems();
	LoadTemplates();
	BuildLayers(pool);
	LoadContentDefinitions();
	LoadEntityRigs();
	core::log::Info("contenu rechargé : {} bloc(s) ({} nouveau(x)), {} couche(s) de texture", blocks.Count(), blocks.Count() - before, layerCount);
	++revision;
	return true;
}

bool Content::SyncNewBlocks() {
	if (blocks.Count() == syncedBlocks)
		return false;
	bool newLayers = false;
	for (size_t id = syncedBlocks; id < blocks.Count(); ++id) {
		voxel::BlockDef &def = blocks.Mutable(voxel::BlockId(id));
		for (size_t f = 0; f < 6; ++f) {
			auto [slot, inserted] = layerOf.TryEmplace(def.textures[f], uint16_t(layerCount));
			if (inserted) {
				std::optional<sdl3::Surface> img;
				if (auto src = plugins.ResolveTexture(def.textures[f]); src && !src->path.empty())
					if (auto loaded = sdl3::LoadImageRgba(src->path))
						if (auto r = sdl3::SquareThumbnail(*loaded, kTex))
							img = std::move(r.Value());
				if (!img)
					img = Placeholder(def.textures[f]);
				const std::vector<uint8_t> rgba = img->ToRgba8();
				textureLayers.insert(textureLayers.end(), rgba.begin(), rgba.end());
				layerAnimations.push_back({});
				++layerCount;
				newLayers = true;
			}
			def.layers[f] = *slot;
		}
	}
	BuildConnectedTiles();
	const bool added = blocks.Count() != syncedBlocks;
	syncedBlocks = blocks.Count();
	if (newLayers)
		BuildSurfaces();
	meshContext = voxel::MeshContext::Build(blocks, connectedTextures);
	if (added)
		++revision;
	return newLayers;
}

void Content::RegisterSkin(SkinDef skin) {
	for (SkinDef &s : skins) {
		if (s.id == skin.id) {
			s = std::move(skin);
			return;
		}
	}
	skins.push_back(std::move(skin));
}

const SkinDef *Content::FindSkin(std::string_view id) const noexcept {
	for (const SkinDef &s : skins)
		if (s.id == id)
			return &s;
	return nullptr;
}

std::optional<fs::path> Content::SkinTexturePath(std::string_view texture) const {
	if (auto src = plugins.ResolveTexture(texture); src && !src->path.empty())
		return src->path;
	return std::nullopt;
}

std::optional<fs::path> Content::PlayerSkinPath(std::string_view id) const {
	if (!id.empty()) {
		if (const SkinDef *skin = FindSkin(id))
			if (auto p = SkinTexturePath(skin->texture))
				return p;
		if (auto p = SkinTexturePath(id))
			return p;
	}
	for (const SkinDef &skin : skins)
		if (auto p = SkinTexturePath(skin.texture))
			return p;
	return std::nullopt;
}

std::vector<uint8_t> Content::PlayerSkinPixels(std::string_view id) const {
	const auto path = PlayerSkinPath(id);
	if (!path)
		return {};
	const auto img = sdl3::LoadImageRgba(*path);
	return img ? avatar::NormalizeSkin(img.Value().ToRgba8(), img.Value().GetWidth(), img.Value().GetHeight()) : std::vector<uint8_t>{};
}

const EntityRig *Content::FindEntityRig(std::string_view kind) const noexcept {
	const auto it = entityRigs.find(kind);
	return it == entityRigs.end() ? nullptr : &it->second;
}

/// Qualifie un identifiant (« ghast » → « vanilla:ghast ») sans toucher aux déjà qualifiés.
static std::string Qualify(std::string_view plugin, std::string_view id) {
	return id.find(':') == std::string_view::npos ? std::string(plugin) + ":" + std::string(id) : std::string(id);
}

namespace {
using dataio::Node;
using dataio::NodePtr;

NodePtr CloneJson(const NodePtr &n) {
	if (!n || n->IsNone())
		return Node::MakeObject();
	auto parsed = dataio::ParseJson(dataio::WriteJson(n, -1));
	return parsed ? parsed.Value() : Node::MakeObject();
}

/// Fusion profonde : les objets se complètent, les scalaires et tableaux de `over` remplacent ceux de `base`.
NodePtr MergeJson(const NodePtr &base, const NodePtr &over) {
	if (base && over && base->IsObject() && over->IsObject()) {
		NodePtr out = Node::MakeObject();
		for (const auto &[k, v] : base->AsObject())
			out->Set(k, CloneJson(v));
		for (const auto &[k, v] : over->AsObject()) {
			if (const NodePtr existing = out->Get(k); existing && existing->IsObject() && v && v->IsObject())
				out->Set(k, MergeJson(existing, v));
			else if (v)
				out->Set(k, CloneJson(v));
		}
		return out;
	}
	return CloneJson(over);
}

const NodePtr *FindTemplate(const std::map<std::string, NodePtr, std::less<>> &table, const voxel::PluginManager &plugins, std::string_view pluginCtx,
							std::string_view name) {
	if (name.empty())
		return nullptr;
	const std::string q = Qualify(pluginCtx, name);
	if (const auto it = table.find(q); it != table.end())
		return &it->second;
	if (const auto it = table.find(std::string(name)); it != table.end())
		return &it->second;
	// Un plugin peut référencer un template d'un autre plugin par son nom court.
	for (const voxel::PluginInfo &m : plugins.Plugins()) {
		const std::string k = m.id + ":" + std::string(name);
		if (const auto it = table.find(k); it != table.end())
			return &it->second;
	}
	return nullptr;
}

NodePtr ResolveTemplate(const NodePtr &raw, const std::map<std::string, NodePtr, std::less<>> &table, const voxel::PluginManager &plugins,
						std::string_view pluginCtx, std::set<std::string> &seen) {
	if (!raw || !raw->IsObject())
		return Node::MakeObject();
	NodePtr own = CloneJson(raw);
	const std::string ref((*own)["template"]->AsString());
	own->Remove("template");
	if (ref.empty())
		return own;
	const std::string key = Qualify(pluginCtx, ref);
	if (!seen.insert(key).second) {
		core::log::Warn("template cyclique : {}", key);
		return own;
	}
	NodePtr out = own;
	if (const NodePtr *base = FindTemplate(table, plugins, pluginCtx, ref)) {
		const std::string_view basePlugin = key.find(':') == std::string_view::npos ? pluginCtx : std::string_view(key).substr(0, key.find(':'));
		NodePtr inherited = ResolveTemplate(*base, table, plugins, basePlugin, seen);
		out = MergeJson(inherited, own);
	}
	out->Set("template", Node::MakeString(ref));
	seen.erase(key);
	return out;
}

std::string QualifyModel(std::string_view plugin, std::string_view id) {
	if (id.empty())
		return {};
	return id.find(':') == std::string_view::npos ? std::string(plugin) + ":" + std::string(id) : std::string(id);
}

}

void Content::LoadTemplates() {
	entityTemplates.clear();
	rigTemplates.clear();
	animationTemplates.clear();
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::error_code ec;
		const fs::path root = plugin.directory / "templates";
		if (!fs::is_directory(root, ec))
			continue;
		std::vector<fs::path> files;
		for (fs::recursive_directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec))
			if (it->is_regular_file() && it->path().extension() == ".json")
				files.push_back(it->path());
		std::ranges::sort(files);
		for (const fs::path &file : files) {
			auto parsed = dataio::LoadJsonFile(file.string());
			if (!parsed)
				continue;
			auto add = [&](const NodePtr &d) {
				if (!d || !d->IsObject())
					return;
				const std::string_view type = (*d)["type"]->AsString();
				const std::string_view id = (*d)["id"]->AsString();
				if (id.empty())
					return;
				const std::string key = Qualify(plugin.id, id);
				if (type == "entity_template")
					entityTemplates[key] = d;
				else if (type == "rig_template" || type == "animation_template") {
					if (type == "rig_template")
						rigTemplates[key] = d;
					else
						animationTemplates[key] = d;
				}
			};
			if (parsed.Value()->IsArray()) {
				for (const NodePtr &d : parsed.Value()->AsArray())
					add(d);
			} else {
				add(parsed.Value());
			}
		}
	}
}

void Content::LoadEntityDefinitions() {
	auto loadFile = [&](const fs::path &file, std::string_view pluginId) {
		auto parsed = dataio::LoadJsonFile(file.string());
		if (!parsed)
			return;
		auto add = [&](const NodePtr &raw) {
			if (!raw || !raw->IsObject())
				return;
			const std::string_view rawId = (*raw)["id"]->AsString();
			if (rawId.empty())
				return;
			const std::string id = Qualify(pluginId, rawId);
			std::set<std::string> seen;
			NodePtr def = ResolveTemplate(raw, entityTemplates, plugins, pluginId, seen);
			// ── Normalisation du nouveau format ───────────────────────────
			const std::string_view type = (*def)["type"]->AsString("creature");
			if ((*def)["type"]->IsNone())
				def->Set("type", Node::MakeString(type));
			// Forme 3D / rig.
			NodePtr shape = (*def)["shape"];
			if (!shape || !shape->IsObject())
				shape = Node::MakeObject();
			const std::string_view shapeType = (*shape)["type"]->AsString("rig");
			if ((*shape)["type"]->IsNone())
				shape->Set("type", Node::MakeString(shapeType));
			const std::string_view modelRaw = (*shape)["template"]->AsString((*shape)["model"]->AsString());
			const std::string model = QualifyModel(pluginId, modelRaw);
			const std::string rigTemplate = QualifyModel(pluginId, (*shape)["template"]->AsString(modelRaw));
			if (!model.empty() && (*shape)["model"]->IsNone())
				shape->Set("model", Node::MakeString(model));
			def->Set("shape", shape);
			// Assets.
			NodePtr assets = (*def)["assets"];
			if (!assets || !assets->IsObject())
				assets = Node::MakeObject();
			const NodePtr oldSkins = (*(*def)["rig"])["skins"];
			NodePtr skinNodes = (*assets)["skins"];
			if (!skinNodes || !skinNodes->IsArray()) {
				skinNodes = Node::MakeArray();
				if (const std::string_view single = (*assets)["skin"]->AsString(); !single.empty())
					skinNodes->Push(Node::MakeString(QualifyModel(pluginId, single)));
				else if (oldSkins && oldSkins->IsArray())
					skinNodes = CloneJson(oldSkins);
			}
			assets->Set("skins", CloneJson(skinNodes));
			def->Set("assets", assets);
			// Rig normalisé (compatibilité rendu + schéma lisible).
			NodePtr rig = Node::MakeObject();
			rig->Set("model", Node::MakeString(model));
			rig->Set("scale", Node::MakeFloat((*shape)["scale"]->AsFloat((*(*def)["rig"])["scale"]->AsFloat(1.f))));
			rig->Set("yaw", Node::MakeFloat((*shape)["yaw"]->AsFloat((*(*def)["rig"])["yaw"]->AsFloat(0.f))));
			rig->Set("skins", CloneJson(skinNodes));
			if (const NodePtr more = (*assets)["materials"]; more && more->IsArray()) {
				NodePtr list = Node::MakeArray();
				for (const NodePtr &m : more->AsArray())
					list->Push(Node::MakeString(QualifyModel(pluginId, m->AsString())));
				rig->Set("materials", list);
			}
			if (const NodePtr offset = (*shape)["offset"]; offset && offset->IsArray())
				rig->Set("offset", CloneJson(offset));
			if (!rigTemplate.empty())
				rig->Set("template", Node::MakeString(rigTemplate));
			def->Set("rig", rig);
			// Collision.
			NodePtr collision = (*def)["collision"];
			if (!collision || !collision->IsObject())
				collision = Node::MakeObject();
			auto vec3 = [](const NodePtr &n, math::FVector3 defv) {
				if (n && n->IsObject())
					return math::FVector3{(*n)["x"]->AsFloat(defv.x), (*n)["y"]->AsFloat(defv.y), (*n)["z"]->AsFloat(defv.z)};
				if (n && n->IsArray() && n->Size() >= 3)
					return math::FVector3{(*n)[size_t(0)]->AsFloat(defv.x), (*n)[size_t(1)]->AsFloat(defv.y), (*n)[size_t(2)]->AsFloat(defv.z)};
				return defv;
			};
			const math::FVector3 sizeV = vec3((*collision)["size"], vec3((*def)["size"], vec3((*(*def)["physics"])["collider"], {0.6f, 0.9f, 0.6f})));
			const math::FVector3 collV = vec3((*collision)["collider"], vec3((*def)["size"], vec3((*(*def)["physics"])["collider"], sizeV)));
			NodePtr sizeObj = Node::MakeObject();
			sizeObj->Set("x", Node::MakeFloat(double(sizeV.x)));
			sizeObj->Set("y", Node::MakeFloat(double(sizeV.y)));
			sizeObj->Set("z", Node::MakeFloat(double(sizeV.z)));
			NodePtr collArr = Node::MakeArray();
			collArr->Push(Node::MakeFloat(double(collV.x)));
			collArr->Push(Node::MakeFloat(double(collV.y)));
			collArr->Push(Node::MakeFloat(double(collV.z)));
			collision->Set("size", sizeObj);
			collision->Set("collider", collArr);
			def->Set("collision", collision);
			def->Set("size", CloneJson(sizeObj));
			NodePtr physics = (*def)["physics"];
			if (!physics || !physics->IsObject())
				physics = Node::MakeObject();
			physics->Set("collider", CloneJson(collArr));
			def->Set("physics", physics);
			// Shaders / lumière / caméra / propriétés.
			NodePtr shaders = (*def)["shaders"];
			if (!shaders || !shaders->IsObject())
				shaders = Node::MakeObject();
			if (!(*shaders)["rim"]->IsNumber()) shaders->Set("rim", Node::MakeFloat(0.18));
			if (!(*shaders)["emissive"]->IsNumber()) shaders->Set("emissive", Node::MakeFloat(0.0));
			if (!(*shaders)["opacity"]->IsNumber()) shaders->Set("opacity", Node::MakeFloat(1.0));
			if (!(*shaders)["pulse"]->IsNumber()) shaders->Set("pulse", Node::MakeFloat(0.0));
			def->Set("shaders", shaders);
			NodePtr camera = (*def)["camera"];
			if (!camera || !camera->IsObject())
				camera = Node::MakeObject();
			if (!(*camera)["distance"]->IsNumber()) camera->Set("distance", Node::MakeFloat(4.0));
			if (!(*camera)["height"]->IsNumber()) camera->Set("height", Node::MakeFloat(1.0));
			if (!(*camera)["offset"]->IsArray()) {
				NodePtr off = Node::MakeArray();
				off->Push(Node::MakeFloat(0.0)); off->Push(Node::MakeFloat(0.0)); off->Push(Node::MakeFloat(0.0));
				camera->Set("offset", off);
			}
			if (!(*camera)["fov"]->IsNumber()) camera->Set("fov", Node::MakeFloat(70.0));
			if (!(*camera)["follow"]->IsString()) camera->Set("follow", Node::MakeString("body"));
			def->Set("camera", camera);
			NodePtr props = (*def)["properties"];
			if (!props || !props->IsObject())
				props = Node::MakeObject();
			def->Set("properties", props);
			if ((*def)["persistent"]->IsNone())
				def->Set("persistent", Node::MakeBool(true));
			// Animations : référence de template (les clips sont dans templates/animations).
			NodePtr anims = (*def)["animations"];
			if (!anims || !anims->IsObject())
				anims = Node::MakeObject();
			std::string animRef((*anims)["template"]->AsString());
			if (animRef.empty()) {
				if (const NodePtr *rt = rigTemplate.empty() ? nullptr : FindTemplate(rigTemplates, plugins, pluginId, rigTemplate)) {
					const NodePtr rtNode = *rt;
					const NodePtr animsNode = (*rtNode)["animations"];
					const std::string_view fallback = animsNode && animsNode->IsObject() ? (*animsNode)["template"]->AsString() : std::string_view{};
					animRef = std::string((*rtNode)["animationTemplate"]->AsString(fallback));
				}
			}
			if (!animRef.empty()) {
				const std::string aq = QualifyModel(pluginId, animRef);
				anims->Set("template", Node::MakeString(aq));
				if (const NodePtr *at = FindTemplate(animationTemplates, plugins, pluginId, aq)) {
					const NodePtr atNode = *at;
					NodePtr clips = Node::MakeArray();
					if (const NodePtr list = (*atNode)["animations"]; list && list->IsArray())
						for (const NodePtr &clip : list->AsArray())
							clips->Push(Node::MakeString((*clip)["name"]->AsString()));
					anims->Set("clips", clips);
				}
			}
			def->Set("animations", anims);
			// Ancien champ sounds : reflété depuis assets.sounds pour les plugins et les évènements du jeu.
			if (const NodePtr snd = (*assets)["sounds"]; snd && snd->IsObject())
				def->Set("sounds", CloneJson(snd));
			contentDefs["entity:" + id] = def;
		};
		if (parsed.Value()->IsArray()) {
			for (const NodePtr &d : parsed.Value()->AsArray())
				add(d);
		} else {
			add(parsed.Value());
		}
	};
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::error_code ec;
		for (const fs::path &f : voxel::DefinitionFiles(plugin.directory, "entities"))
			loadFile(f, plugin.id);
	}
}

/// Maillage `.obj` ou `.b3d` d'un plugin ; vide (et signalé) s'il manque ou se lit mal.
static std::optional<voxel::Model> ReadMesh(const fs::path &root, std::string_view path, std::string_view id) {
	std::ifstream in(root / std::string(path), std::ios::binary);
	const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	auto m = path.ends_with(".obj") ? voxel::ParseObj(bytes) : voxel::ParseB3d(std::span(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()));
	if (!in.is_open() || !m) {
		core::log::Warn("modèle {} : {} ({})", id, in.is_open() ? i18n::Localize(m.Error()) : std::string("fichier introuvable"), path);
		return std::nullopt;
	}
	return std::move(m.Value());
}

void Content::LoadEntityRigs() {
	entityRigs.clear();
	rigModels.clear();
	rigTextures.clear();
	// 1) Templates de rigs (`templates/rigs/*.json`) : squelette + animations JSON.
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::error_code ec;
		const fs::path dir = plugin.directory / "templates" / "rigs";
		if (!fs::is_directory(dir, ec))
			continue;
		std::vector<fs::path> files;
		for (const auto &f : fs::directory_iterator(dir, ec))
			if (f.path().extension() == ".json")
				files.push_back(f.path());
		std::ranges::sort(files);
		for (const fs::path &f : files) {
			auto parsed = dataio::LoadJsonFile(f.string());
			if (!parsed || !parsed.Value()->IsObject())
				continue;
			NodePtr def = CloneJson(parsed.Value());
			const std::string id = Qualify(plugin.id, (*def)["id"]->AsString());
			// Animations : le template d'animation fournit les clips si le rig n'en a pas déjà.
			const NodePtr existingAnims = (*def)["animations"];
			const std::string_view fallback = existingAnims && existingAnims->IsObject() ? (*existingAnims)["template"]->AsString() : std::string_view{};
			const std::string animRef((*def)["animationTemplate"]->AsString(fallback));
			if (!animRef.empty() && (!existingAnims || !existingAnims->IsArray() || existingAnims->Size() == 0)) {
				if (const NodePtr *at = FindTemplate(animationTemplates, plugins, plugin.id, animRef)) {
					const NodePtr atNode = *at;
					if (const NodePtr list = (*atNode)["animations"]; list && list->IsArray())
						def->Set("animations", CloneJson(list));
				}
			}
			def->Remove("template");
			if (auto m = voxel::ParseRig(def)) {
				m.Value().id = id;
				rigModels[id] = std::move(m.Value());
			}
		}
	}
	// 2) Anciens modèles (`models/*.json`) : rigs, maillages .obj/.b3d, pièces jointes.
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::error_code ec;
		if (!fs::is_directory(plugin.directory / "models", ec))
			continue;
		std::vector<fs::path> files;
		for (const auto &f : fs::directory_iterator(plugin.directory / "models", ec))
			if (f.path().extension() == ".json")
				files.push_back(f.path());
		std::ranges::sort(files);
		for (const fs::path &f : files) {
			auto parsed = dataio::LoadJsonFile(f.string());
			if (!parsed)
				continue;
			auto visit = [&](const NodePtr &def) {
				if (!def || !def->IsObject())
					return;
				const std::string_view format = (*def)["format"]->AsString();
				const std::string id = Qualify(plugin.id, (*def)["id"]->AsString());
				if (format == "rig") {
					if (rigModels.contains(id))
						return;
					if (auto m = voxel::ParseRig(def)) {
						m.Value().id = id;
						rigModels[id] = std::move(m.Value());
					}
				} else if (format == "assembly") {
					voxel::Model whole;
					whole.format = voxel::ModelFormat::B3d;
					whole.id = id;
					whole.unitsPerBlock = std::max((*def)["unitsPerBlock"]->AsFloat(1.f), 0.01f);
					for (const NodePtr &piece : (*def)["pieces"]->AsArray())
						if (const auto mesh = ReadMesh(plugin.directory, (*piece)["path"]->AsString(), id))
							voxel::AddPiece(whole, *mesh, voxel::ParsePiece(piece));
					if (!whole.parts.empty())
						rigModels[id] = std::move(whole);
				} else if (format == "obj" || format == "b3d") {
					const fs::path file = plugin.directory / std::string((*def)["path"]->AsString());
					auto m = ReadMesh(plugin.directory, (*def)["path"]->AsString(), id);
					if (!m)
						return;
					voxel::Model &model = *m;
					if (model.skeleton)
						model.animations = voxel::ParseClips((*def)["clips"], *model.skeleton);
					if (const float units = (*def)["unitsPerBlock"]->AsFloat(0.f); units > 0.f) // taille et origine du fichier
						model.unitsPerBlock = units;
					else
						model = voxel::MeshCreature(std::move(model));
					rigModels[id] = std::move(model);
					rigModels[id].id = id;
					for (const char *ext : {".png", ".jpg"})
						if (fs::path tex = fs::path(file).replace_extension(ext); fs::exists(tex, ec))
							rigTextures[id] = tex;
				}
			};
			if (parsed.Value()->IsArray()) {
				for (const NodePtr &d : parsed.Value()->AsArray())
					visit(d);
			} else {
				visit(parsed.Value());
			}
		}
	}
	// 3) Définitions résolues (`contentDefs`) : kind → rig + skin + shaders.
	for (const auto &[key, def] : contentDefs) {
		if (!key.starts_with("entity:") || !def)
			continue;
		const NodePtr rig = (*def)["rig"];
		if (!rig || !rig->IsObject())
			continue;
		const std::string_view pluginCtx = key.find(':', 8) == std::string::npos ? std::string_view("vanilla") : std::string_view(key).substr(8, key.find(':', 8) - 8);
		EntityRig er;
		er.model = std::string((*rig)["model"]->AsString());
		if (!er.model.empty())
			er.model = QualifyModel(pluginCtx, er.model);
		er.scale = (*rig)["scale"]->AsFloat(1.f);
		er.yaw = (*rig)["yaw"]->AsFloat(0.f);
		er.height = (*(*(*def)["collision"])["size"])["y"]->AsFloat(1.f);
		if (const NodePtr skinNodes = (*rig)["skins"]; skinNodes->IsArray() && skinNodes->Size() > 0)
			for (const NodePtr &s : skinNodes->AsArray())
				er.skins.emplace_back(s->AsString());
		if (!er.skins.empty())
			er.skin = er.skins.front();
		for (const NodePtr &m : (*rig)["materials"]->AsArray())
			er.materials.emplace_back(m->AsString());
		if (const NodePtr o = (*rig)["offset"]; o->IsArray() && o->Size() >= 3)
			er.offset = {(*o)[size_t(0)]->AsFloat(), (*o)[size_t(1)]->AsFloat(), (*o)[size_t(2)]->AsFloat()};
		if (const NodePtr sh = (*def)["shaders"]; sh && sh->IsObject()) {
			er.rim = (*sh)["rim"]->AsFloat(0.18f);
			er.emissive = (*sh)["emissive"]->AsFloat(0.f);
			er.opacity = (*sh)["opacity"]->AsFloat(1.f);
			er.pulse = (*sh)["pulse"]->AsFloat(0.f);
		}
		if (const NodePtr an = (*def)["animations"]; an && an->IsObject())
			er.animationTemplate = std::string((*an)["template"]->AsString());
		if (const NodePtr look = (*def)["appearance"]; look && look->IsObject())
			er.appearance = look;
		if (const NodePtr worn = (*def)["accessories"]; worn && worn->IsObject())
			er.accessories = worn;
		er.variants = std::max(avatar::NpcVariants(er.appearance), avatar::NpcVariants(er.accessories));
		if (er.model.empty() && er.skin.empty() && !er.appearance)
			continue;
		entityRigs[key.substr(7)] = std::move(er);
	}
	core::log::Info("rigs : {} entité(s), {} modèle(s)", entityRigs.size(), rigModels.size());
}

EntityCamera Content::EntityCameraOf(std::string_view kind) const {
	EntityCamera c;
	const std::string key = std::string("entity:") + std::string(kind.find(':') == std::string_view::npos ? "vanilla:" + std::string(kind) : std::string(kind));
	if (const auto it = contentDefs.find(key); it != contentDefs.end() && it->second)
		if (const NodePtr cam = (*it->second)["camera"]; cam && cam->IsObject()) {
			c.distance = (*cam)["distance"]->AsFloat(4.f);
			c.height = (*cam)["height"]->AsFloat(1.f);
			c.fov = (*cam)["fov"]->AsFloat(70.f);
			c.follow = std::string((*cam)["follow"]->AsString("body"));
			if (const NodePtr o = (*cam)["offset"]; o && o->IsArray() && o->Size() >= 3)
				c.offset = {(*o)[size_t(0)]->AsFloat(), (*o)[size_t(1)]->AsFloat(), (*o)[size_t(2)]->AsFloat()};
		}
	return c;
}

void Content::LoadContentDefinitions() {
	contentDefs.clear();
	biomes.Load(plugins);
	features.Clear(); // les réglages du monde courant sont gardés en attente
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::error_code ec;
		auto load = [&](const fs::path &file, std::string_view category) {
			auto parsed = dataio::LoadJsonFile(file.string());
			if (!parsed)
				return;
			for (const NodePtr &def : parsed.Value()->AsArray()) {
				const std::string_view id = (*def)["id"]->AsString();
				if (id.empty())
					continue;
				const bool recipe = category == "item" && (*def)["type"]->AsString() == "recipe"; // mêlée aux objets
				contentDefs[(recipe ? "recipe:" : std::string(category) + ":") + voxel::BlockRegistry::Qualify(id, plugin.id)] = def;
			}
		};
		for (const auto &[kind, category] : {std::pair{"blocks", "block"}, std::pair{"items", "item"}, std::pair{"recipes", "recipe"}})
			for (const fs::path &file : voxel::DefinitionFiles(plugin.directory, kind))
				load(file, category);
		// Mondes : dimensions, générateurs, biomes (world/, rangés par leur « type »).
		for (const fs::path &file : voxel::DefinitionFiles(plugin.directory, "world"))
			for (const NodePtr &def : voxel::LoadDefinitions(file))
				for (const char *type : {"dimension", "generator", "biome"})
					if (const std::string_view id = (*def)["id"]->AsString(); !id.empty() && (*def)["type"]->AsString() == type)
						contentDefs[std::string(type) + ":" + voxel::BlockRegistry::Qualify(id, plugin.id)] = def;
		// Fonctionnalités (features.json, features/*.json) : déclarées dans l'ordre des plugins,
		// un plugin plus tardif peut redéfinir celles d'un autre (id qualifié).
		for (const fs::path &file : voxel::DefinitionFiles(plugin.directory, "features")) {
			for (const NodePtr &def : voxel::LoadDefinitions(file)) {
				if (auto r = features.Declare(def, plugin.id); !r)
					core::log::Warn("fonctionnalités : {} : {}", file.filename().string(), i18n::Localize(r.Error()));
				else
					contentDefs["feature:" + r.Value()] = def;
			}
		}
	}
	LoadEntityDefinitions();
	core::log::Info("fonctionnalités : {} déclarée(s) par les plugins", features.All().size());
	core::log::Info("définitions : {} (bloc/objet/recette/entité)", contentDefs.size());
}

std::optional<sdl3::Surface> Content::EntitySkinImage(const EntityRig &rig) const {
	if (rig.skin.empty()) { // maillage : image du même nom à côté du fichier
		if (const auto it = rigTextures.find(rig.model); it != rigTextures.end())
			if (auto r = sdl3::LoadImageRgba(it->second))
				return std::move(r.Value());
		return std::nullopt;
	}
	// Découpe « base^op(...)^fichier… » en termes séparés par « ^ ».
	std::vector<std::string_view> parts;
	std::string_view s(rig.skin);
	size_t start = 0;
	for (size_t i = 0; i <= s.size(); ++i)
		if (i == s.size() || s[i] == '^') {
			if (i > start)
				parts.push_back(s.substr(start, i - start));
			start = i + 1;
		}
	if (parts.empty())
		return std::nullopt;
	// Base (terme qualifié ou chemin relatif).
	auto src = plugins.ResolveTexture(parts[0]);
	std::optional<sdl3::Surface> img;
	if (src && !src->path.empty()) {
		if (auto r = sdl3::LoadImageRgba(src->path))
			img = std::move(r.Value());
	} else if (src && !src->compose.empty()) {
		if (auto r = sdl3::ComposeSurface(src->compose, src->baseDir, 64))
			img = std::move(r.Value());
	}
	if (!img)
		return std::nullopt;
	// Opérations et superpositions.
	for (size_t i = 1; i < parts.size(); ++i) {
		const std::string_view p = parts[i];
		const size_t open = p.find('(');
		if (open != std::string_view::npos && p.ends_with(')')) { // op « nom(args) »
			const std::string_view op = p.substr(0, open);
			std::vector<float> args;
			std::string_view body = p.substr(open + 1, p.size() - open - 2);
			size_t j = 0;
			while (j < body.size()) {
				while (j < body.size() && (body[j] == ' ' || body[j] == ','))
					++j;
				char *end = nullptr;
				const std::string token(body.substr(j));
				const float v = std::strtof(token.c_str(), &end);
				if (end == token.c_str())
					break;
				args.push_back(v);
				j += size_t(end - token.c_str());
			}
			if (op == "colorize" && args.size() >= 4)
				sdl3::Colorize(*img, uint8_t(std::clamp(args[0], 0.f, 255.f)), uint8_t(std::clamp(args[1], 0.f, 255.f)),
							   uint8_t(std::clamp(args[2], 0.f, 255.f)), args[3]);
			else if (op == "tint" && args.size() >= 3)
				sdl3::Tint(*img, uint8_t(std::clamp(args[0], 0.f, 255.f)), uint8_t(std::clamp(args[1], 0.f, 255.f)),
						  uint8_t(std::clamp(args[2], 0.f, 255.f)));
			else if (op == "grayscale")
				sdl3::Grayscale(*img);
		} else { // superposition d'un terme (fichier relatif ou qualifié), même taille
			if (auto topSrc = plugins.ResolveTexture(p); topSrc && !topSrc->path.empty())
				if (auto top = sdl3::LoadImageRgba(topSrc->path); top && top->GetWidth() == img->GetWidth() && top->GetHeight() == img->GetHeight())
					sdl3::Overlay(*img, *top);
		}
	}
	return img;
}

} // namespace voxelia

namespace voxelia {

size_t Content::ReloadTextureFiles(std::span<const fs::path> files) {
	size_t updated = 0;
	for (const auto &e : layerOf) {
		const std::string_view texture = std::string_view(e.key).substr(0, e.key.find('|'));
		const auto src = plugins.ResolveTexture(texture);
		if (!src)
			continue;
		const bool touched = std::ranges::any_of(files, [&](const fs::path &f) {
			std::error_code ec;
			return (!src->path.empty() && fs::equivalent(src->path, f, ec)) ||
				   (!src->compose.empty() && src->compose.find(f.filename().string()) != std::string::npos);
		});
		if (!touched)
			continue;
		const LayerImages img = RasterizeLayer(plugins, e.key);
		if (img.frames.empty())
			continue;
		// Images déjà allouées pour cette texture ; un nouveau nombre d'images demande un
		// rechargement complet des définitions.
		const size_t frames = std::max<size_t>(layerAnimations[e.value].frames, 1);
		for (size_t k = 0; k < frames; ++k)
			std::memcpy(textureLayers.data() + (size_t(e.value) + k) * kLayerBytes, img.frames[std::min(k, img.frames.size() - 1)].Pixels(), kLayerBytes);
		layerAnimations[e.value].fps = img.fps;
		++updated;
	}
	if (updated > 0)
		BuildConnectedTiles();
	if (std::ranges::any_of(files, [](const fs::path &f) { return f.stem().string().ends_with("_n"); })) {
		BuildSurfaces();
		++updated;
	}
	return updated;
}

// ── Objets des plugins (items/*.json) ──────────────────────────────────────────

bool ItemDef::HasTag(std::string_view t) const noexcept { return std::ranges::find(tags, t) != tags.end(); }

float ItemDef::MiningSpeed(std::string_view bestTool) const noexcept {
	if (!tool)
		return 1.f;					// main nue
	if (bestTool.empty())			// le bloc se mine à la main : tout outil aide
		return tool->speed;
	if (bestTool == tool->kind)		// bon outil
		return tool->speed;
	return 1.f;						// mauvais outil : comme à la main
}

std::optional<ArmorSlot> ParseArmorSlot(std::string_view id) noexcept {
	if (id == "head")
		return ArmorSlot::Head;
	if (id == "chest")
		return ArmorSlot::Chest;
	if (id == "legs")
		return ArmorSlot::Legs;
	if (id == "feet")
		return ArmorSlot::Feet;
	return std::nullopt;
}

void Content::LoadItems() {
	DIAG_ZONE("Content::LoadItems");
	// Les identifiants restent stables au rechargement : un objet existant garde son indice.
	size_t loaded = 0;
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		for (const fs::path &file : voxel::DefinitionFiles(plugin.directory, "items")) {
			auto doc = dataio::LoadJsonFile(file.string());
			if (!doc)
				continue;
			for (const dataio::NodePtr &j : doc.Value()->AsArray()) {
				const std::string_view type = (*j)["type"]->AsString();
				if ((type != "item" && type != "tool") || (*j)["id"]->AsString().empty())
					continue;
				ItemDef def;
				def.name = voxel::BlockRegistry::Qualify((*j)["id"]->AsString(), plugin.id);
				def.displayName = std::string((*j)["displayName"]->AsString(def.name));
				def.plugin = plugin.id;
				for (const dataio::NodePtr &t : (*j)["tags"]->AsArray())
					def.tags.emplace_back(t->AsString());
				def.maxStack = int(std::clamp<int64_t>((*j)["maxStack"]->AsInt(type == "tool" ? 1 : 64), 1, 999));
				if (const dataio::NodePtr tool = j->Get("tool"); tool && tool->IsObject()) {
					ToolDef td;
					td.kind = std::string((*tool)["kind"]->AsString());
					td.speed = std::max(0.1f, (*tool)["speed"]->AsFloat(1.f));
					td.damage = int(std::max<int64_t>(0, (*tool)["damage"]->AsInt(1)));
					td.level = int((*tool)["level"]->AsInt(0));
					def.tool = std::move(td);
				}
				if (const dataio::NodePtr armor = j->Get("armor"); armor && armor->IsObject()) {
					def.armorSlot = std::string((*armor)["slot"]->AsString());
					def.armorPoints = int((*armor)["points"]->AsInt(0));
				}
				// Icône : « vanilla:items/leather_helmet » (ou nom de texture du plugin).
				const std::string icon = std::string((*j)["icon"]->AsString(def.name));
				std::optional<sdl3::Surface> img;
				for (std::string candidate : {icon, voxel::BlockRegistry::Qualify(icon, plugin.id)}) {
					if (auto src = plugins.ResolveTexture(candidate); src && !src->path.empty()) {
						if (auto r = sdl3::LoadImageRgba(src->path))
							img = std::move(r.Value());
					} else if (src && !src->compose.empty()) { // icône composée de plusieurs images
						if (LayerImages layer = RasterizeLayer(plugins, candidate); !layer.frames.empty())
							img = std::move(layer.frames.front());
					}
					if (!img)
						if (const size_t colon = candidate.find(':'); colon != std::string::npos) {
							const fs::path p = plugin.directory / "textures" / (candidate.substr(colon + 1) + ".png");
							if (fs::exists(p))
								if (auto r = sdl3::LoadImageRgba(p))
									img = std::move(r.Value());
						}
					if (img)
						break;
				}
				if (img) {
					const sdl3::Surface small = sdl3::SquareThumbnail(*img, 16).UnwrapOr(sdl3::Surface{});
					def.icon = small.ToRgba8();
					uint64_t acc[3] = {}, n = 0;
					for (size_t p = 0; p + 3 < def.icon.size(); p += 4)
						if (def.icon[p + 3] > 128) {
							for (size_t k = 0; k < 3; ++k)
								acc[k] += def.icon[p + k];
							++n;
						}
					if (n)
						def.color = sdl3::Rgba(uint8_t(acc[0] / n), uint8_t(acc[1] / n), uint8_t(acc[2] / n));
				}
				if (auto it = itemIds.find(def.name); it != itemIds.end())
					items[it->second - kItemBase] = std::move(def);
				else {
					itemIds.emplace(def.name, ItemId(kItemBase + items.size()));
					items.push_back(std::move(def));
				}
				++loaded;
			}
		}
	}
	core::log::Info("objets : {} chargé(s)", loaded);
}

std::string Content::SoundFor(std::string_view event) const {
	return std::string((*(*plugins.Config())["sounds"])[StringView(event.data(), event.size())]->AsString());
}

ItemId Content::FindItem(std::string_view name) const {
	if (name.empty())
		return 0;
	if (const voxel::BlockId b = blocks.Find(name); b != voxel::kAir)
		return ItemId(b);
	if (auto it = itemIds.find(name); it != itemIds.end())
		return it->second;
	if (name.find(':') == std::string_view::npos)
		if (auto it = itemIds.find("vanilla:" + std::string(name)); it != itemIds.end())
			return it->second;
	return 0;
}

const ItemDef *Content::Item(ItemId id) const noexcept {
	if (id < kItemBase || id - kItemBase >= items.size())
		return nullptr;
	return &items[id - kItemBase];
}

std::string Content::ItemName(ItemId id) const {
	if (IsBlockItem(id))
		return id < blocks.Count() ? blocks.Get(voxel::BlockId(id)).name : std::string();
	const ItemDef *d = Item(id);
	return d ? d->name : std::string();
}

std::string Content::ItemLabel(ItemId id) const {
	if (IsBlockItem(id))
		return id < blocks.Count() ? blocks.Get(voxel::BlockId(id)).displayName : std::string();
	const ItemDef *d = Item(id);
	return d ? d->displayName : std::string();
}

int Content::MaxStack(ItemId id) const noexcept {
	if (const ItemDef *d = Item(id))
		return d->maxStack;
	return 64;
}

} // namespace voxelia
