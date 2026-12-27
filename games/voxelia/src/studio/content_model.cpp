// Modèle de l'éditeur de contenu (voir content_model.hpp).
#include "voxelia/studio/content_model.hpp"

#include <algorithm>
#include <format>

namespace voxelia::studio {

using dataio::Node;
using dataio::NodePtr;

namespace {

constexpr std::string_view kGeneral = "studio.content.group.general", kLook = "studio.content.group.look", kPhysics = "studio.content.group.physics",
						   kGame = "studio.content.group.game", kLiquid = "studio.content.group.liquid", kClimate = "studio.content.group.climate",
						   kTerrain = "studio.content.group.terrain", kGround = "studio.content.group.ground", kColors = "studio.content.group.colors";

using T = FieldType;
constexpr FieldSpec kBlockFields[] = {
	{"displayName", kGeneral, "studio.content.name", T::Text, 0, 1, 0, 0, {}},
	{"description", kGeneral, "studio.content.description", T::Text, 0, 1, 0, 0, {}},
	{"tags", kGeneral, "studio.content.tags", T::List, 0, 1, 0, 0, {}},
	{"sounds", kGeneral, "studio.content.sounds", T::Text, 0, 1, 0, 0, {}},
	{"graphics.texture", kLook, "studio.content.texture", T::Text, 0, 1, 0, 0, {}},
	{"graphics.material", kLook, "studio.content.material", T::Choice, 0, 0, 0, 0, "OPAQUE,CUTOUT,TRANSLUCENT,TRANSPARENT"},
	{"graphics.light", kLook, "studio.content.light", T::Number, 0, 15, 1, 0, {}},
	{"graphics.reflectivity", kLook, "studio.content.reflectivity", T::Number, 0, 1, 0.05, 0, {}},
	{"graphics.roughness", kLook, "studio.content.visual_roughness", T::Number, 0, 1, 0.01, 0.44, {}},
	{"graphics.grain", kLook, "studio.content.grain", T::Number, 0, 1, 0.05, 0, {}},
	{"graphics.relief", kLook, "studio.content.relief", T::Number, 0, 4, 0.1, 1, {}},
	{"graphics.biomeTint", kLook, "studio.content.biome_tint", T::Choice, 0, 0, 0, 0, ",grass,foliage,water"},
	{"gameplay.solid", kPhysics, "studio.content.solid", T::Bool, 0, 1, 1, 1, {}},
	{"physics.surface.slipperiness", kPhysics, "studio.content.slipperiness", T::Number, 0, 1, 0.05, 0, {}},
	{"physics.surface.speed", kPhysics, "studio.content.surface_speed", T::Number, 0.1, 4, 0.05, 1, {}},
	{"simulation.falling.enabled", kPhysics, "studio.content.falling", T::Bool, 0, 1, 1, 0, {}},
	{"gameplay.hardness", kGame, "studio.content.hardness", T::Number, -1, 100, 0.1, 1, {}},
	{"gameplay.blastResistance", kGame, "studio.content.blast", T::Number, 0, 2000, 1, 1, {}},
	{"gameplay.tool", kGame, "studio.content.tool", T::Choice, 0, 0, 0, 0, ",pickaxe,axe,shovel,hoe,sword,shears"},
	{"liquid.range", kLiquid, "studio.content.liquid.range", T::Number, 0, 15, 1, 0, {}},
	{"liquid.tick", kLiquid, "studio.content.liquid.tick", T::Number, 0.05, 10, 0.05, 1, {}},
	{"liquid.current", kLiquid, "studio.content.liquid.current", T::Number, 0, 10, 0.1, 0, {}},
	{"liquid.renewable", kLiquid, "studio.content.liquid.renewable", T::Bool, 0, 1, 1, 0, {}},
	{"physics.viscosity", kLiquid, "studio.content.viscosity", T::Number, 0, 1, 0.05, 0, {}},
};
constexpr FieldSpec kBiomeFields[] = {
	{"displayName", kGeneral, "studio.content.name", T::Text, 0, 1, 0, 0, {}},
	{"climate.temperature", kClimate, "studio.content.temperature", T::Number, 0, 1, 0.01, 0.5, {}},
	{"climate.humidity", kClimate, "studio.content.humidity", T::Number, 0, 1, 0.01, 0.5, {}},
	{"terrain.height", kTerrain, "studio.content.height", T::Number, 0, 255, 1, 64, {}},
	{"terrain.variation", kTerrain, "studio.content.variation", T::Number, 0, 128, 1, 4, {}},
	{"terrain.roughness", kTerrain, "studio.content.roughness", T::Number, 0, 1, 0.05, 0.5, {}},
	{"blocks.surface", kGround, "studio.content.surface", T::Text, 0, 1, 0, 0, {}},
	{"blocks.subsurface", kGround, "studio.content.subsurface", T::Text, 0, 1, 0, 0, {}},
	{"blocks.subsurfaceDepth", kGround, "studio.content.subsurface_depth", T::Number, 0, 16, 1, 3, {}},
	{"blocks.filler", kGround, "studio.content.filler", T::Text, 0, 1, 0, 0, {}},
	{"blocks.underwater", kGround, "studio.content.underwater", T::Text, 0, 1, 0, 0, {}},
	{"sky", kColors, "studio.content.color.sky", T::Color, 0, 1, 0, 0, {}},
	{"fog", kColors, "studio.content.color.fog", T::Color, 0, 1, 0, 0, {}},
	{"colors.grass", kColors, "studio.content.color.grass", T::Color, 0, 1, 0, 0, {}},
	{"colors.foliage", kColors, "studio.content.color.foliage", T::Color, 0, 1, 0, 0, {}},
	{"colors.water", kColors, "studio.content.color.water", T::Color, 0, 1, 0, 0, {}},
};

NodePtr Strings(std::initializer_list<std::string_view> items) {
	NodePtr list = Node::MakeArray();
	for (const std::string_view s : items)
		list->Push(Node::MakeString(s));
	return list;
}

/// Ajoute ou retire une étiquette.
void SetTag(const NodePtr &block, std::string_view tag, bool on) {
	NodePtr list = Node::MakeArray();
	if (const NodePtr old = block->Get("tags"); old && old->IsArray())
		for (const NodePtr &t : old->AsArray())
			if (t->AsString() != tag)
				list->Push(t);
	if (on)
		list->Push(Node::MakeString(tag));
	block->Set("tags", std::move(list));
}

} // namespace

std::span<const FieldSpec> FieldsOf(ContentKind kind) noexcept {
	switch (kind) {
	case ContentKind::Block: return kBlockFields;
	case ContentKind::Biome: return kBiomeFields;
	default: return {};
	}
}

NodePtr GetField(const NodePtr &root, std::string_view path) {
	NodePtr at = root;
	while (at && !path.empty()) {
		if (!at->IsObject())
			return nullptr;
		const size_t dot = std::min(path.find('.'), path.size());
		at = at->Get(String(std::string(path.substr(0, dot))));
		path.remove_prefix(std::min(dot + 1, path.size()));
	}
	return at;
}

void SetField(const NodePtr &root, std::string_view path, NodePtr value) {
	NodePtr at = root;
	for (size_t dot = path.find('.'); dot != std::string_view::npos; dot = path.find('.')) {
		const String key(std::string(path.substr(0, dot)));
		NodePtr next = at->Get(key);
		if (!next || !next->IsObject()) {
			next = Node::MakeObject();
			at->Set(key, next);
		}
		at = next;
		path.remove_prefix(dot + 1);
	}
	at->Set(String(std::string(path)), std::move(value));
}

NodePtr CloneNode(const NodePtr &node) {
	auto copy = dataio::ParseJson(dataio::WriteJson(node, -1));
	return copy ? copy.Value() : Node::MakeObject();
}

void ApplyNature(const NodePtr &block, BlockNature nature) {
	const auto flag = [&](std::string_view path, bool on) { SetField(block, path, Node::MakeBool(on)); };
	const auto text = [&](std::string_view path, std::string_view v) { SetField(block, path, Node::MakeString(v)); };
	const bool liquid = nature == BlockNature::Liquid;
	if (!liquid) // l'écoulement suffit à faire un liquide
		block->Remove("liquid");
	SetTag(block, "fluid", liquid);
	flag("gameplay.solid", nature != BlockNature::Decor && !liquid);
	if (GetField(block, "physics.solid"))
		flag("physics.solid", nature != BlockNature::Decor && !liquid);
	if (GetField(block, "simulation.falling.enabled") || nature == BlockNature::Falling)
		flag("simulation.falling.enabled", nature == BlockNature::Falling);
	switch (nature) {
	case BlockNature::Decor: text("graphics.material", "CUTOUT"); break;
	case BlockNature::Liquid:
		text("graphics.material", "TRANSPARENT");
		SetField(block, "gameplay.hardness", Node::MakeInt(100));
		if (!GetField(block, "liquid.range")) {
			SetField(block, "liquid.range", Node::MakeInt(7));
			SetField(block, "liquid.tick", Node::MakeFloat(0.25));
		}
		if (!GetField(block, "physics.viscosity"))
			SetField(block, "physics.viscosity", Node::MakeFloat(0.5));
		break;
	case BlockNature::Light:
		text("graphics.material", "OPAQUE");
		SetField(block, "graphics.light", Node::MakeInt(14));
		break;
	case BlockNature::Slippery:
		text("graphics.material", "OPAQUE");
		SetField(block, "physics.surface.slipperiness", Node::MakeFloat(0.9));
		break;
	default: text("graphics.material", "OPAQUE"); break;
	}
}

NodePtr NewDefinition(ContentKind kind, std::string_view id) {
	NodePtr def = Node::MakeObject();
	if (kind != ContentKind::Block)
		def->Set("type", Node::MakeString(kind == ContentKind::Biome ? "biome" : "structure"));
	def->Set("id", Node::MakeString(id));
	switch (kind) {
	case ContentKind::Block:
		def->Set("displayName", Node::MakeString(id));
		SetField(def, "graphics.texture", Node::MakeString("core:stone"));
		SetField(def, "graphics.material", Node::MakeString("OPAQUE"));
		SetField(def, "gameplay.hardness", Node::MakeFloat(1.5));
		def->Set("sounds", Node::MakeString("core:stone"));
		break;
	case ContentKind::Biome: {
		def->Set("displayName", Node::MakeString(id));
		SetField(def, "climate.temperature", Node::MakeFloat(0.5));
		SetField(def, "climate.humidity", Node::MakeFloat(0.5));
		SetField(def, "terrain.height", Node::MakeInt(66));
		SetField(def, "terrain.variation", Node::MakeInt(6));
		SetField(def, "terrain.roughness", Node::MakeFloat(0.4));
		SetField(def, "blocks.surface", Node::MakeString("core:grass"));
		SetField(def, "blocks.subsurface", Node::MakeString("core:dirt"));
		SetField(def, "blocks.filler", Node::MakeString("core:stone"));
		SetField(def, "blocks.underwater", Node::MakeString("core:sand"));
		SetField(def, "blocks.subsurfaceDepth", Node::MakeInt(3));
		NodePtr tree = Node::MakeObject(), list = Node::MakeArray();
		tree->Set("structure", Node::MakeString("core:oak_tree"));
		tree->Set("chance", Node::MakeFloat(0.004));
		tree->Set("on", Strings({"core:grass"}));
		list->Push(std::move(tree));
		def->Set("decorations", std::move(list));
		break;
	}
	case ContentKind::Structure: {
		StructureGrid grid;
		grid.cells.assign(1, ' ');
		grid.Resize(5, 4, 5);
		grid.anchor = {2, 0, 2};
		const char floor = grid.LetterOf("core:oak_planks");
		for (int z = 0; z < 5; ++z)
			for (int x = 0; x < 5; ++x)
				grid.Set(x, 0, z, floor);
		grid.ToJson(def);
		break;
	}
	}
	return def;
}

// ── Structures ──────────────────────────────────────────────────────────────
void StructureGrid::Resize(int w, int h, int d) {
	w = std::clamp(w, 1, 64);
	h = std::clamp(h, 1, 64);
	d = std::clamp(d, 1, 64);
	StructureGrid next;
	next.width = w;
	next.height = h;
	next.depth = d;
	next.cells.assign(size_t(w) * size_t(h) * size_t(d), ' ');
	for (int y = 0; y < std::min(h, height); ++y)
		for (int z = 0; z < std::min(d, depth); ++z)
			for (int x = 0; x < std::min(w, width); ++x)
				next.Set(x, y, z, At(x, y, z));
	width = w;
	height = h;
	depth = d;
	cells = std::move(next.cells);
}

char StructureGrid::LetterOf(std::string_view block) {
	for (const auto &[c, name] : palette)
		if (name == block)
			return c;
	// D'abord l'initiale du bloc : le JSON reste lisible.
	const size_t colon = block.find(':');
	const char first = block.empty() ? 'A' : block[colon == std::string_view::npos ? 0 : std::min(colon + 1, block.size() - 1)];
	std::string candidates;
	if (first >= 'a' && first <= 'z')
		candidates = {char(first - 32), first};
	candidates += "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789#@%&*+=";
	for (const char c : candidates)
		if (!palette.contains(c)) {
			palette[c] = std::string(block);
			return c;
		}
	return 0;
}

std::optional<StructureGrid> StructureGrid::FromJson(const NodePtr &def) {
	const NodePtr layers = def ? def->Get("layers") : nullptr;
	if (!layers || !layers->IsArray() || layers->Size() == 0)
		return std::nullopt;
	StructureGrid g;
	if (const NodePtr p = def->Get("palette"); p && p->IsObject())
		for (const auto &[letter, block] : p->AsObject()) {
			const std::string_view l(letter);
			if (l.size() != 1)
				return std::nullopt; // lettre non ASCII : à éditer dans le JSON
			g.palette[l[0]] = std::string(block->AsString());
		}
	g.height = int(layers->Size());
	for (const NodePtr &layer : layers->AsArray()) {
		g.depth = std::max(g.depth, int(layer->Size()));
		for (const NodePtr &row : layer->AsArray())
			g.width = std::max(g.width, int(row->AsString().size()));
	}
	g.cells.assign(size_t(g.width) * size_t(g.height) * size_t(g.depth), ' ');
	for (int l = 0; l < g.height; ++l) {
		const auto &rows = layers->AsArray()[size_t(l)]->AsArray();
		for (size_t z = 0; z < rows.size(); ++z) {
			const std::string_view row = rows[z]->AsString();
			for (size_t x = 0; x < row.size(); ++x)
				g.Set(int(x), g.height - 1 - l, int(z), row[x]);
		}
	}
	if (const NodePtr a = def->Get("anchor"); a && a->IsArray())
		for (size_t k = 0; k < 3 && k < a->Size(); ++k)
			g.anchor[k] = int(a->AsArray()[k]->AsInt());
	return g;
}

void StructureGrid::ToJson(const NodePtr &def) const {
	NodePtr a = Node::MakeArray(), p = Node::MakeObject(), layers = Node::MakeArray();
	for (const int v : anchor)
		a->Push(Node::MakeInt(v));
	for (const auto &[letter, block] : palette)
		if (std::ranges::find(cells, letter) != cells.end()) // lettres encore employées
			p->Set(String(std::string(1, letter)), Node::MakeString(block));
	for (int y = height - 1; y >= 0; --y) {
		NodePtr layer = Node::MakeArray();
		for (int z = 0; z < depth; ++z) {
			std::string row;
			for (int x = 0; x < width; ++x)
				row += At(x, y, z);
			layer->Push(Node::MakeString(row));
		}
		layers->Push(std::move(layer));
	}
	def->Set("anchor", std::move(a));
	def->Set("palette", std::move(p));
	def->Set("layers", std::move(layers));
}

std::optional<std::string> ReplaceCatalogText(std::string_view json, std::string_view key, std::string_view value) {
	const std::string quoted = dataio::WriteJson(Node::MakeString(key), -1).CStr();
	size_t at = json.find(quoted + ":");
	if (at == std::string_view::npos)
		at = json.find(quoted + " :");
	if (at == std::string_view::npos)
		return std::nullopt;
	const size_t begin = json.find('"', json.find(':', at + quoted.size()));
	if (begin == std::string_view::npos)
		return std::nullopt;
	size_t end = begin + 1;
	while (end < json.size() && json[end] != '"')
		end += json[end] == '\\' ? 2u : 1u;
	if (end >= json.size())
		return std::nullopt;
	return std::string(json.substr(0, begin)) + dataio::WriteJson(Node::MakeString(value), -1).CStr() + std::string(json.substr(end + 1));
}

std::optional<std::string> InsertBiomeRule(std::string text, std::string_view biome) {
	if (text.empty())
		text = "[\n]\n";
	const auto parsed = dataio::ParseJson(text);
	if (!parsed || !parsed.Value()->IsArray())
		return std::nullopt;
	for (size_t line = 0; line < text.size();) { // premier « [ » en début de ligne : hors commentaire
		const size_t first = text.find_first_not_of(" \t", line);
		if (first != std::string::npos && text[first] == '[') {
			text.insert(first + 1, std::format("\n\t{{\"on\": \"plains\", \"biome\": \"{}\", \"temperature\": [0.45, 0.55], \"humidity\": [0.45, 0.55]}}{}", biome,
											   parsed.Value()->Size() == 0 ? "" : ","));
			return text;
		}
		const size_t next = text.find('\n', line);
		line = next == std::string::npos ? text.size() : next + 1;
	}
	return std::nullopt;
}

} // namespace voxelia::studio
