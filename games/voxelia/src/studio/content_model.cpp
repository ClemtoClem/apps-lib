// Outils propres à certains genres de définitions (voir content_model.hpp).
#include "voxelia/studio/content_model.hpp"

#include <algorithm>

#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/schema.hpp"

namespace voxelia::studio {

using dataio::Node;
using dataio::NodePtr;

namespace {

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

void ApplyNature(const NodePtr &block, BlockNature nature) {
	const auto flag = [&](std::string_view path, bool on) { SetValueAt(block, path, Node::MakeBool(on)); };
	const auto text = [&](std::string_view path, std::string_view v) { SetValueAt(block, path, Node::MakeString(v)); };
	const bool liquid = nature == BlockNature::Liquid;
	if (!liquid) // l'écoulement suffit à faire un liquide
		block->Remove("liquid");
	SetTag(block, "fluid", liquid);
	flag("gameplay/solid", nature != BlockNature::Decor && !liquid);
	if (ValueAt(block, "physics/solid"))
		flag("physics/solid", nature != BlockNature::Decor && !liquid);
	if (ValueAt(block, "simulation/falling/enabled") || nature == BlockNature::Falling)
		flag("simulation/falling/enabled", nature == BlockNature::Falling);
	switch (nature) {
	case BlockNature::Decor: text("graphics/material", "CUTOUT"); break;
	case BlockNature::Liquid:
		text("graphics/material", "TRANSPARENT");
		SetValueAt(block, "gameplay/hardness", Node::MakeInt(100));
		if (!ValueAt(block, "liquid/range")) {
			SetValueAt(block, "liquid/range", Node::MakeInt(7));
			SetValueAt(block, "liquid/tick", Node::MakeFloat(0.25));
		}
		if (!ValueAt(block, "physics/viscosity"))
			SetValueAt(block, "physics/viscosity", Node::MakeFloat(0.5));
		break;
	case BlockNature::Light:
		text("graphics/material", "OPAQUE");
		SetValueAt(block, "graphics/light", Node::MakeInt(14));
		break;
	case BlockNature::Slippery:
		text("graphics/material", "OPAQUE");
		SetValueAt(block, "physics/surface/slipperiness", Node::MakeFloat(0.9));
		break;
	default: text("graphics/material", "OPAQUE"); break;
	}
}

// ── Structures ──────────────────────────────────────────────────────────────
void StructureGrid::Resize(int w, int h, int d) {
	w = parameters::structure::kSide.Clamp(w);
	h = parameters::structure::kSide.Clamp(h);
	d = parameters::structure::kSide.Clamp(d);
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

} // namespace voxelia::studio
