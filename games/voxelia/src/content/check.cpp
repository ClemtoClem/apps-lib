// Contrôle des mods : tout ce qu'ils nomment doit exister, sous la forme attendue par le moteur.
// Le moteur ne devine rien : une erreur listée ici se corrige dans le mod.
#include <format>
#include <set>
#include <string>
#include <vector>

#include "voxelia/content/content.hpp"

namespace voxelia {

std::vector<std::string> Content::Check(const std::function<bool(std::string_view)> &hasSound) const {
	std::vector<std::string> out;
	auto report = [&](std::string_view where, std::string_view what, std::string_view name) {
		out.push_back(std::format("{} : {} « {} »", where, what, name));
	};
	for (const std::string &name : missingNames)
		report("texture", "image introuvable", name);

	// Objet, bloc ou étiquette (« #planks ») portée par au moins un objet.
	auto knownItem = [&](std::string_view name) {
		if (!name.starts_with('#'))
			return name == "core:air" || FindItem(name) != 0;
		const std::string_view tag = name.substr(1);
		for (const voxel::BlockDef &b : blocks.All())
			if (b.HasTag(tag))
				return true;
		for (const ItemDef &i : items)
			if (i.HasTag(tag))
				return true;
		return false;
	};
	for (const Recipe &r : recipes) {
		const std::string where = "recette " + r.id;
		if (!knownItem(r.result))
			report(where, "résultat inconnu", r.result);
		for (const auto &[c, name] : r.key)
			if (!knownItem(name))
				report(where, "ingrédient inconnu", name);
		for (const std::string &name : r.ingredients)
			if (!knownItem(name))
				report(where, "ingrédient inconnu", name);
		for (const std::string &line : r.pattern)
			for (const char c : line)
				if (c != ' ' && !r.key.contains(c))
					report(where, "lettre du motif sans ingrédient", std::string(1, c));
	}

	for (const voxel::BlockDef &b : blocks.All()) {
		const std::string where = "bloc " + b.name;
		auto block = [&](std::string_view what, const std::string &name) {
			if (!name.empty() && name != "core:air" && blocks.Find(name) == voxel::kAir)
				report(where, what, name);
		};
		block("bascule vers un bloc inconnu", b.interact.toggle);
		for (const voxel::BlockPart &p : b.parts)
			block("partie inconnue", p.block);
		for (const auto &mix : b.liquidMix) {
			block("mélange avec un bloc inconnu", mix.with);
			block("mélange vers un bloc inconnu", mix.source);
			block("mélange vers un bloc inconnu", mix.flowing);
		}
		if (!b.icon.empty() && !mods.ResolveTexture(b.icon))
			report(where, "icône introuvable", b.icon);
		if (!b.interact.sound.empty() && hasSound && !hasSound(b.interact.sound))
			report(where, "son introuvable", b.interact.sound);
	}

	for (const auto &[input, result] : smelting) {
		if (!knownItem(input))
			report("four", "objet inconnu", input);
		if (!knownItem(result))
			report("four", "résultat inconnu", result);
	}
	if (const dataio::NodePtr terrain = mods.Config()->Get("terrain")) {
		for (const auto &[role, names] : (*terrain)["blocks"]->AsObject()) {
			if (names->IsString() && blocks.Find(names->AsString()) == voxel::kAir)
				report("terrain", "bloc inconnu", names->AsString());
			for (const dataio::NodePtr &n : names->AsArray())
				if (blocks.Find(n->AsString()) == voxel::kAir)
					report("terrain", "bloc inconnu", n->AsString());
		}
		for (const auto &[biome, kind] : (*terrain)["creatures"]->AsObject())
			if (!contentDefs.contains("entity:" + std::string(kind->AsString())))
				report("terrain", "créature inconnue", kind->AsString());
	}
	if (hasSound)
		for (const auto &[event, sound] : (*mods.Config())["sounds"]->AsObject())
			if (!hasSound(sound->AsString()))
				report("son d'évènement", "son introuvable", sound->AsString());

	// Matières : le moteur joue « <matière>_place », « _hit », « _dug » et « _footstep ».
	if (hasSound) {
		std::set<std::string> groups;
		for (const voxel::BlockDef &b : blocks.All())
			if (!b.soundGroup.empty())
				groups.insert(b.soundGroup);
		for (const std::string &g : groups)
			for (const char *event : {"place", "hit", "dug", "footstep"})
				if (!g.ends_with(":water") && !g.ends_with(":lava") && !hasSound(std::format("{}_{}", g, event))) // un liquide ne se frappe pas
					report("matière " + g, "son introuvable", std::format("{}_{}", g, event));
	}

	for (const BiomeRule &r : biomes.Rules())
		if (!biomes.Known(r.biome))
			report("règle de biome", "biome inconnu", r.biome);

	for (const voxel::Structure &st : mods.Structures())
		for (const auto &[c, block] : st.palette)
			if (block != "core:air" && blocks.Find(block) == voxel::kAir)
				report("structure " + st.id, "bloc inconnu", block);
	// Mondes : générateur d'une dimension, biomes et minerais d'un générateur, blocs d'un biome.
	for (const auto &[key, def] : contentDefs) {
		const size_t first = key.find(':'), second = key.find(':', first + 1);
		if (second == std::string::npos)
			continue;
		const std::string type = key.substr(0, first), mod = key.substr(first + 1, second - first - 1);
		auto qualified = [&](std::string_view name) { return voxel::BlockRegistry::Qualify(name, mod); };
		auto known = [&](std::string_view category, std::string_view what, std::string_view name) {
			if (!name.empty() && !contentDefs.contains(std::string(category) + ":" + qualified(name)))
				report(key, what, name);
		};
		auto block = [&](std::string_view name) {
			if (!name.empty() && blocks.Find(qualified(name)) == voxel::kAir)
				report(key, "bloc inconnu", name);
		};
		if (type == "dimension") {
			known("generator", "générateur inconnu", (*def)["generator"]->AsString());
			block((*(*def)["arrival"])["portal"]->AsString());
			block((*(*def)["arrival"])["frame"]->AsString());
		} else if (type == "generator") {
			for (const dataio::NodePtr &b : (*def)["biomes"]->AsArray())
				known("biome", "biome inconnu", b->AsString());
			for (const dataio::NodePtr &o : (*def)["ores"]->AsArray()) {
				block((*o)["block"]->AsString());
				block((*o)["in"]->AsString());
			}
		} else if (type == "biome") {
			for (const char *part : {"surface", "subsurface", "filler", "underwater"})
				block((*(*def)["blocks"])[part]->AsString());
			for (const dataio::NodePtr &d : (*def)["decorations"]->AsArray()) {
				for (const char *part : {"block", "accent", "crown", "tip", "trunk", "leaves", "sap", "fruit", "floor", "climb", "core"})
					block((*d)[part]->AsString());
				if (const std::string_view st = (*d)["structure"]->AsString(); !st.empty() && !mods.FindStructure(qualified(st)))
					report(key, "structure inconnue", st);
			}
		} else if (type == "block") {
			if (const std::string_view to = (*(*def)["portal"])["dimension"]->AsString(); !to.starts_with('@'))
				known("dimension", "dimension inconnue", to);
		}
	}

	// Définitions brutes : butins, échanges, apparition et apparence des créatures.
	for (const auto &[key, def] : contentDefs) {
		auto loot = [&](const dataio::NodePtr &drops, std::string_view what) {
			auto one = [&](const dataio::NodePtr &d) {
				const std::string_view name = d->IsString() ? d->AsString() : d->IsArray() && d->Size() > 0 ? (*d)[size_t(0)]->AsString() : (*d)["item"]->AsString();
				if (!name.empty() && !knownItem(name))
					report(key, what, name);
			};
			if (!drops)
				return;
			const bool list = drops->IsArray();
			if (!list)
				return one(drops);
			for (const dataio::NodePtr &d : drops->AsArray())
				one(d);
		};
		loot(def->Get("drops"), "butin inconnu");
		if (const dataio::NodePtr g = def->Get("gameplay"); g && g->IsObject())
			loot(g->Get("drops"), "butin inconnu");
		if (!key.starts_with("entity:"))
			continue;
		for (const dataio::NodePtr &t : (*def)["trades"]->AsArray())
			for (const char *side : {"give", "get"})
				if (const std::string_view name = (*(*t)[side])[size_t(0)]->AsString(); !name.empty() && !knownItem(name))
					report(key, "échange d'un objet inconnu", name);
		for (const dataio::NodePtr &b : (*(*def)["spawn"])["onBlocks"]->AsArray())
			if (!knownItem(b->AsString()))
				report(key, "apparition sur un bloc inconnu", b->AsString());
		for (const dataio::NodePtr &b : (*(*def)["spawn"])["biomes"]->AsArray())
			if (!biomes.Known(b->AsString()))
				report(key, "biome inconnu", b->AsString());
		const dataio::NodePtr &rig = (*def)["rig"];
		if (const std::string_view model = (*rig)["model"]->AsString(); !model.empty() && !rigModels.contains(model))
			report(key, "modèle introuvable", model);
		for (const dataio::NodePtr &s : (*rig)["skins"]->AsArray()) {
			const std::string_view skin = s->AsString();
			if (!mods.ResolveTexture(skin.substr(0, skin.find('^'))))
				report(key, "image de peau introuvable", skin);
		}
		if (hasSound && (*def)["sounds"]->IsObject())
			for (const auto &[kind, s] : (*def)["sounds"]->AsObject())
				if (s->IsString() && !hasSound(s->AsString()))
					report(key, "son introuvable", s->AsString());
	}
	return out;
}

} // namespace voxelia
