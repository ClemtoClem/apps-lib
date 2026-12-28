// Textes des plugins (noms, descriptions, réglages) : clés i18n et traduction à chaud.
#include <algorithm>

#include <core/log.hpp>
#include <i18n/i18n.hpp>
#include <ui/i18n.hpp>

#include "voxelia/content/content.hpp"

namespace voxelia {

namespace {
/// « vanilla:stone » → « vanilla.stone ».
std::string Dotted(std::string_view id) {
	std::string out(id);
	std::ranges::replace(out, ':', '.');
	return out;
}

using Visitor = std::function<void(const std::string &key, std::string &text)>;

void VisitPluginTexts(voxel::PluginInfo &plugin, const Visitor &visit) {
	const auto field = [&](const std::string &key, std::string &text) {
		if (!text.empty())
			visit(key, text);
	};
	const std::string base = "plugin." + plugin.id;
	field(base + ".name", plugin.name);
	field(base + ".description", plugin.description);
	field(base + ".category", plugin.category);
	for (voxel::PluginGenerator &g : plugin.generators) {
		field("generator." + Dotted(g.id) + ".name", g.name);
		field("generator." + Dotted(g.id) + ".description", g.description);
	}
	for (voxel::PluginSetting &s : plugin.settings) {
		const std::string at = base + ".setting." + s.id;
		field(at + ".label", s.label);
		field(at + ".description", s.description);
		if (s.group == "general") // groupe que le plugin n'a pas précisé
			s.group = "feature.category.general";
		field(at + ".group", s.group);
		field(at + ".unit", s.unit);
	}
}

/// Le JSON écrit une clé i18n : elle est traduite. Un texte écrit en clair cède la place à la clé `key`, déduite
/// de l'endroit où il figure, et ne sert que si aucun catalogue ne l'a.
std::string Translated(const std::string &key, const std::string &source) {
	if (const std::string *written = i18n::I18n().Find(source))
		return *written;
	const std::string *found = i18n::I18n().Find(key);
	if (found)
		return *found;
	return source;
}
} // namespace

void Content::VisitTexts(const std::function<void(const std::string &key, std::string &text)> &visit) {
	const auto field = [&](const std::string &key, std::string &text) {
		if (!text.empty())
			visit(key, text);
	};
	for (voxel::PluginInfo &plugin : plugins.Plugins())
		VisitPluginTexts(plugin, visit);
	for (size_t id = 1; id < blocks.Count(); ++id) {
		voxel::BlockDef &def = blocks.Mutable(voxel::BlockId(id));
		if (def.displayName != def.name)
			field("block." + Dotted(def.name) + ".name", def.displayName);
	}
	for (ItemDef &def : items)
		if (def.displayName != def.name)
			field("item." + Dotted(def.name) + ".name", def.displayName);
	for (auto &[key, def] : contentDefs) {
		if (!def || !def->IsObject() || key.starts_with("feature:") || key.starts_with("recipe:"))
			continue;
		for (const auto &[name, suffix] : {std::pair{"displayName", ".name"}, std::pair{"description", ".description"}, std::pair{"profession", ".profession"}})
			if (const dataio::NodePtr node = def->Get(name); node && node->IsString()) {
				std::string text(node->AsString());
				const std::string before = text;
				field(Dotted(key) + suffix, text);
				if (text != before)
					def->Set(name, dataio::Node::MakeString(text));
			}
	}
	biomes.VisitLabels([&](const std::string &id, std::string &text) { field("biome." + Dotted(id) + ".name", text); });
	features.VisitTexts([&](const std::string &key, std::string &text) { field("feature." + Dotted(key), text); });
}

void Content::ApplyLanguage(std::string_view code) {
	if (i18n::LanguageDirectory().empty()) {
		i18n::SetupOptions setup;
		setup.appName = "voxelia";
		setup.source = "fr";
		setup.fallback = "en";
		setup.preferred = ui::SystemLanguages();
		(void)i18n::Setup(setup);
	}
	// Catalogues des plugins installés : superposés à celui de l'application (qui prime).
	std::vector<fs::path> overlays;
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		std::error_code ec;
		if (const fs::path dir = plugin.directory / "i18n"; fs::is_directory(dir, ec))
			overlays.push_back(dir);
	}
	i18n::SetOverlayDirectories(std::move(overlays));
	if (code.empty())
		code = ui::PickLanguage(ui::SystemLanguages(), i18n::Languages(), "en");
	if (!i18n::LoadLanguage(code, i18n::LanguageDirectory(), "fr"))
		core::log::Warn("langue « {} » indisponible", code);
	LocalizeTexts();
}

void Content::LocalizeTexts() {
	VisitTexts([&](const std::string &key, std::string &text) {
		// Le texte du JSON est gardé : il revient si la langue choisie n'a pas la clé.
		const auto it = sourceTexts.try_emplace(key, text).first;
		text = Translated(key, it->second);
	});
}

void Content::LocalizePlugins(std::vector<voxel::PluginInfo> &list) {
	for (voxel::PluginInfo &plugin : list)
		VisitPluginTexts(plugin, [&](const std::string &key, std::string &text) {
			sourceTexts[key] = text; // lu à l'instant dans plugin.json
			text = Translated(key, text);
		});
}

std::string Content::ItemMessage(ItemId id) const {
	const std::string key = (IsBlockItem(id) ? "block." : "item.") + Dotted(ItemName(id)) + ".name";
	return i18n::I18n().Contains(key) ? i18n::Msg(key) : ItemLabel(id);
}

} // namespace voxelia
