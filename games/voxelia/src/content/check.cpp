// Contrôle des plugins : tout ce qu'ils nomment doit exister, sous la forme attendue par le moteur.
// Le moteur ne devine rien : une erreur listée ici se corrige dans le plugin.
#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <i18n/i18n.hpp>

#include "voxelia/avatar/npc.hpp"
#include "voxelia/content/content.hpp"

namespace voxelia {

std::vector<Content::PluginProblem> Content::CheckPlugins(const std::vector<voxel::PluginInfo> &list) {
	std::vector<PluginProblem> out;
	using State = voxel::PluginState;
	const auto find = [&](std::string_view id) {
		const auto it = std::ranges::find(list, id, &voxel::PluginInfo::id);
		return it == list.end() ? nullptr : &*it;
	};
	for (const voxel::PluginInfo &p : list) {
		const auto report = [&](std::string_view what, std::string_view name) { out.push_back({p.id, i18n::Msg(what, p.id, name)}); };
		// Jamais satisfaites, quels que soient les choix du joueur.
		const size_t before = out.size();
		for (const std::string &name : p.dependencies)
			if (const voxel::PluginInfo *d = find(name)) {
				if (d->serverOnly && !p.serverOnly)
					report("plugin.problem.needs_server", name);
				if (d->kind == voxel::PluginKind::Game && p.kind == voxel::PluginKind::Game)
					report("plugin.problem.two_games", name);
			}
		if (out.size() == before) {
			if (p.state == State::Cycle)
				report("plugin.problem.cycle", p.blockedBy);
			else if (const voxel::PluginInfo *d = find(p.blockedBy); p.state == State::InactiveDependency && !(d && d->kind == voxel::PluginKind::Game)) // un jeu non choisi est un choix du joueur
				report("studio.analysis.problem.dependency_disabled", p.blockedBy);
			else if (p.state == State::MissingDependency)
				report("studio.analysis.problem.dependency_missing", p.blockedBy);
		}
		// Un joueur connecté n'a pas les plugins du serveur : il ne verrait ni leurs blocs ni leurs objets.
		if (p.serverOnly)
			for (const char *folder : {"blocks", "items"})
				if (!voxel::DefinitionFiles(p.directory, folder).empty())
					report("plugin.problem.server_content", folder);
	}
	return out;
}

std::vector<std::string> Content::Check(const std::function<bool(std::string_view)> &hasSound) const {
	std::vector<std::string> out;
	// `what` : clé i18n de la phrase, qui reçoit l'endroit et le nom fautif.
	auto report = [&](std::string_view where, std::string_view what, std::string_view name) {
		if (!FromAbsentOptional(name)) // ce plugin peut manquer
			out.push_back(i18n::Msg(what, where, name));
	};
	for (const std::string &name : missingNames)
		report(i18n::Msg("check.where.texture"), "check.image_missing", name);

	// Texte visible absent de tous les catalogues : personne ne pourrait le traduire. Un compte par plugin.
	std::map<std::string, std::pair<size_t, std::string>> untranslated;
	for (const auto &[key, text] : sourceTexts)
		if (!i18n::I18n().Contains(text) && !i18n::I18n().Contains(key)) {
			const size_t from = key.find('.') + 1;
			auto &[count, first] = untranslated[key.substr(from, key.find('.', from) - from)];
			if (count++ == 0)
				first = key;
		}
	for (const auto &[plugin, found] : untranslated)
		if (const voxel::PluginInfo *p = plugins.Find(plugin); p && fs::exists(p->directory / "i18n")) // sans catalogue : plugin en une langue
			out.push_back(i18n::Msg("check.untranslated", plugin, found.first, found.second));

	// Objet, bloc ou étiquette (« #planks ») portée par au moins un objet.
	auto knownItem = [&](std::string_view name) {
		if (!name.starts_with('#'))
			return name == "vanilla:air" || FindItem(name) != 0;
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
		const std::string where = i18n::Msg("check.where.recipe", r.id);
		if (!knownItem(r.result))
			report(where, "check.unknown_result", r.result);
		for (const auto &[c, name] : r.key)
			if (!knownItem(name))
				report(where, "check.unknown_ingredient", name);
		for (const std::string &name : r.ingredients)
			if (!knownItem(name))
				report(where, "check.unknown_ingredient", name);
		for (const std::string &line : r.pattern)
			for (const char c : line)
				if (c != ' ' && !r.key.contains(c))
					report(where, "check.pattern_letter", std::string(1, c));
	}

	for (const voxel::BlockDef &b : blocks.All()) {
		const std::string where = i18n::Msg("check.where.block", b.name);
		auto block = [&](std::string_view what, const std::string &name) {
			if (!name.empty() && name != "vanilla:air" && blocks.Find(name) == voxel::kAir)
				report(where, what, name);
		};
		block("check.unknown_toggle", b.interact.toggle);
		for (const voxel::BlockPart &p : b.parts)
			block("check.unknown_part", p.block);
		for (const auto &mix : b.liquidMix) {
			block("check.unknown_mix_with", mix.with);
			block("check.unknown_mix_result", mix.source);
			block("check.unknown_mix_result", mix.flowing);
		}
		if (!b.icon.empty() && !plugins.ResolveTexture(b.icon))
			report(where, "check.icon_missing", b.icon);
		if (!b.interact.sound.empty() && hasSound && !hasSound(b.interact.sound))
			report(where, "check.sound_missing", b.interact.sound);
	}

	for (const auto &[input, result] : smelting) {
		if (!knownItem(input))
			report(i18n::Msg("check.where.furnace"), "check.unknown_item", input);
		if (!knownItem(result))
			report(i18n::Msg("check.where.furnace"), "check.unknown_result", result);
	}
	if (const dataio::NodePtr terrain = plugins.Config()->Get("terrain")) {
		for (const auto &[role, names] : (*terrain)["blocks"]->AsObject()) {
			if (names->IsString() && blocks.Find(names->AsString()) == voxel::kAir)
				report(i18n::Msg("check.where.terrain"), "check.unknown_block", names->AsString());
			for (const dataio::NodePtr &n : names->AsArray())
				if (blocks.Find(n->AsString()) == voxel::kAir)
					report(i18n::Msg("check.where.terrain"), "check.unknown_block", n->AsString());
		}
		for (const auto &[biome, kind] : (*terrain)["creatures"]->AsObject())
			if (!contentDefs.contains("entity:" + std::string(kind->AsString())))
				report(i18n::Msg("check.where.terrain"), "check.unknown_creature", kind->AsString());
	}
	if (hasSound)
		for (const auto &[event, sound] : (*plugins.Config())["sounds"]->AsObject())
			if (!hasSound(sound->AsString()))
				report(i18n::Msg("check.where.event_sound"), "check.sound_missing", sound->AsString());

	// Matières : le moteur joue « <matière>_place », « _hit », « _dug » et « _footstep ».
	if (hasSound) {
		std::set<std::string> groups;
		for (const voxel::BlockDef &b : blocks.All())
			if (!b.soundGroup.empty())
				groups.insert(b.soundGroup);
		for (const std::string &g : groups)
			for (const char *event : {"place", "hit", "dug", "footstep"})
				if (!g.ends_with(":water") && !g.ends_with(":lava") && !hasSound(std::format("{}_{}", g, event))) // un liquide ne se frappe pas
					report(i18n::Msg("check.where.material", g), "check.sound_missing", std::format("{}_{}", g, event));
	}

	for (const BiomeRule &r : biomes.Rules())
		if (!biomes.Known(r.biome))
			report(i18n::Msg("check.where.biome_rule"), "check.unknown_biome", r.biome);

	for (const voxel::Structure &st : plugins.Structures())
		for (const auto &[c, block] : st.palette)
			if (block != "vanilla:air" && blocks.Find(block) == voxel::kAir)
				report(i18n::Msg("check.where.structure", st.id), "check.unknown_block", block);
	// Mondes : générateur d'une dimension, biomes et minerais d'un générateur, blocs d'un biome.
	for (const auto &[key, def] : contentDefs) {
		const size_t first = key.find(':'), second = key.find(':', first + 1);
		if (second == std::string::npos)
			continue;
		const std::string type = key.substr(0, first), plugin = key.substr(first + 1, second - first - 1);
		auto qualified = [&](std::string_view name) { return voxel::BlockRegistry::Qualify(name, plugin); };
		auto known = [&](std::string_view category, std::string_view what, std::string_view name) {
			if (!name.empty() && !contentDefs.contains(std::string(category) + ":" + qualified(name)))
				report(key, what, name);
		};
		auto block = [&](std::string_view name) {
			if (!name.empty() && blocks.Find(qualified(name)) == voxel::kAir)
				report(key, "check.unknown_block", name);
		};
		if (type == "dimension") {
			// Défini en JSON, ou écrit en C++ et déclaré dans plugin.json.
			const std::string_view generator = (*def)["generator"]->AsString();
			if (std::ranges::none_of(plugins.Plugins(), [&](const voxel::PluginInfo &p) { return std::ranges::contains(p.generators, qualified(generator), &voxel::PluginGenerator::id); }))
				known("generator", "check.unknown_generator", generator);
			block((*(*def)["arrival"])["portal"]->AsString());
			block((*(*def)["arrival"])["frame"]->AsString());
		} else if (type == "generator") {
			for (const dataio::NodePtr &b : (*def)["biomes"]->AsArray())
				known("biome", "check.unknown_biome", b->AsString());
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
				if (const std::string_view st = (*d)["structure"]->AsString(); !st.empty() && !plugins.FindStructure(qualified(st)))
					report(key, "check.unknown_structure", st);
			}
		} else if (type == "block") {
			if (const std::string_view to = (*(*def)["portal"])["dimension"]->AsString(); !to.starts_with('@'))
				known("dimension", "check.unknown_dimension", to);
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
		loot(def->Get("drops"), "check.unknown_loot");
		if (const dataio::NodePtr g = def->Get("gameplay"); g && g->IsObject())
			loot(g->Get("drops"), "check.unknown_loot");
		if (!key.starts_with("entity:"))
			continue;
		for (const dataio::NodePtr &t : (*def)["trades"]->AsArray())
			for (const char *side : {"give", "get"})
				if (const std::string_view name = (*(*t)[side])[size_t(0)]->AsString(); !name.empty() && !knownItem(name))
					report(key, "check.unknown_trade", name);
		for (const dataio::NodePtr &b : (*(*def)["spawn"])["onBlocks"]->AsArray())
			if (!knownItem(b->AsString()))
				report(key, "check.unknown_spawn_block", b->AsString());
		for (const dataio::NodePtr &b : (*(*def)["spawn"])["biomes"]->AsArray())
			if (!biomes.Known(b->AsString()))
				report(key, "check.unknown_biome", b->AsString());
		const dataio::NodePtr &rig = (*def)["rig"];
		bool projectile = false;
		if (const dataio::NodePtr tags = (*def)["tags"]; tags && tags->IsArray())
			for (const dataio::NodePtr &t : tags->AsArray())
				projectile = projectile || t->AsString() == "projectile";
		const std::string_view model = (*rig)["model"]->AsString();
		if (!projectile && model.empty())
			report(key, "check.model_missing", std::string_view("(shape)"));
		if (!model.empty() && !rigModels.contains(model) && !projectile)
			report(key, "check.model_missing", model);
		for (const dataio::NodePtr &s : (*(*def)["assets"])["skins"]->AsArray()) {
			const std::string_view skin = s->AsString();
			if (!skin.empty() && !plugins.ResolveTexture(skin.substr(0, skin.find('^'))))
				report(key, "check.skin_missing", skin);
		}
		for (const char *field : {"appearance", "accessories"})
			for (const std::string &id : avatar::UnknownNpcPieces((*def)[field]))
				report(key, "check.avatar_piece_missing", id);
		if (const dataio::NodePtr col = (*def)["collision"]; col && col->IsObject()) {
			const dataio::NodePtr size = (*col)["size"];
			if (!size || !size->IsObject() || (*size)["x"]->AsFloat() <= 0.f || (*size)["y"]->AsFloat() <= 0.f || (*size)["z"]->AsFloat() <= 0.f)
				report(key, "check.entity_collision", key);
		}
		if (const dataio::NodePtr an = (*def)["animations"]; an && an->IsObject()) {
			const std::string_view tmpl = (*an)["template"]->AsString();
			if (!tmpl.empty() && !animationTemplates.contains(std::string(tmpl)))
				report(key, "check.animation_missing", tmpl);
		}
		if (hasSound && (*def)["sounds"]->IsObject())
			for (const auto &[kind, s] : (*def)["sounds"]->AsObject())
				if (s->IsString() && !hasSound(s->AsString()))
					report(key, "check.sound_missing", s->AsString());
	}
	return out;
}

} // namespace voxelia
