// Définitions des plugins sur le disque (voir definitions.hpp).
#include "voxelia/studio/definitions.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

#include <i18n/i18n.hpp>
#include <voxel/blocks.hpp>
#include <voxel/plugins.hpp>

namespace voxelia::studio {

namespace fs = std::filesystem;
using dataio::Node;
using dataio::NodePtr;

namespace {

std::string ReadText(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::optional<std::string> WriteText(const fs::path &file, std::string_view text) {
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out.write(text.data(), std::streamsize(text.size()));
	if (!out)
		return i18n::Msg("studio.content.error.write", file.string());
	return std::nullopt;
}

/// Contenu d'un fichier (racine) et rang de la définition dedans.
struct Located {
	std::string text;
	NodePtr root;
};

Result<Located, std::string> Locate(Definition &d) {
	Located out{ReadText(d.file), nullptr};
	auto parsed = dataio::ParseJson(StringView(out.text));
	if (!parsed)
		return Err(i18n::Msg("studio.content.error.read", d.file.string()));
	out.root = parsed.Value();
	if (!out.root->IsArray()) {
		d.index = Definition::kWholeFile;
		return Ok(std::move(out));
	}
	const auto same = [&](size_t i) {
		return i < out.root->items.size() && voxel::BlockRegistry::Qualify((*out.root->items[i])["id"]->AsString(), d.plugin) == d.id;
	};
	for (size_t i = 0; !same(d.index) && i < out.root->items.size(); ++i)
		if (same(i))
			d.index = i;
	if (!same(d.index))
		return Err(i18n::Msg("studio.content.error.missing", d.id, d.file.string()));
	return Ok(std::move(out));
}

std::optional<std::string> Store(const Definition &d, const Located &at, const NodePtr &root) {
	const auto text = dataio::UpdateJson(at.text, root);
	return text ? WriteText(d.file, std::string_view(*text)) : std::optional(i18n::Msg("studio.content.error.write", d.file.string()));
}

} // namespace

std::vector<Definition> ScanDefinitions(const SchemaRegistry &schemas, const PluginFolders &plugins, const std::stop_token &stop) {
	std::vector<Definition> out;
	for (const auto &[plugin, directory] : plugins) {
		// Un dossier peut servir à plusieurs genres (world/, recipes/, templates/) : lu une fois.
		std::vector<const KindSchema *> pending;
		for (const KindSchema &k : schemas.Kinds())
			pending.push_back(&k);
		while (!pending.empty()) {
			if (stop.stop_requested())
				return {};
			const KindSchema &lead = *pending.front();
			if (!lead.single.empty()) {
				std::error_code ec;
				if (fs::exists(directory / lead.single, ec))
					out.push_back({lead.id, plugin, plugin, {}, directory / lead.single, Definition::kWholeFile});
				pending.erase(pending.begin());
				continue;
			}
			std::vector<const KindSchema *> sharing;
			std::erase_if(pending, [&, folder = lead.folder](const KindSchema *k) {
				if (!k->single.empty() || k->folder != folder)
					return false;
				sharing.push_back(k);
				return true;
			});
			for (const fs::path &file : voxel::DefinitionFiles(directory, sharing.front()->folder, sharing.front()->recursive)) {
				const auto parsed = dataio::LoadJsonFile(file.string());
				if (!parsed)
					continue;
				const auto add = [&](const NodePtr &def, size_t index) {
					const std::string_view id = def && def->IsObject() ? std::string_view((*def)["id"]->AsString()) : std::string_view{};
					if (id.empty())
						return;
					const auto kind = std::ranges::find_if(sharing, [&](const KindSchema *k) { return k->Matches(def); });
					if (kind == sharing.end())
						return;
					const std::string_view name = (*def)["displayName"]->AsString((*def)["name"]->AsString());
					out.push_back({(*kind)->id, voxel::BlockRegistry::Qualify(id, plugin), plugin, std::string(name), file, index});
				};
				if (!parsed.Value()->IsArray())
					add(parsed.Value(), Definition::kWholeFile);
				else
					for (size_t i = 0; i < parsed.Value()->items.size(); ++i)
						add(parsed.Value()->items[i], i);
			}
		}
	}
	std::ranges::stable_sort(out, [&](const Definition &a, const Definition &b) { return a.kind != b.kind ? a.kind < b.kind : a.id < b.id; });
	return out;
}

Result<NodePtr, std::string> ReadDefinition(Definition &d) {
	auto at = Locate(d);
	if (!at)
		return Err(at.Error());
	return Ok(d.index == Definition::kWholeFile ? at.Value().root : at.Value().root->items[d.index]);
}

std::optional<std::string> WriteDefinition(Definition &d, const NodePtr &value) {
	auto at = Locate(d);
	if (!at)
		return at.Error();
	NodePtr root = value;
	if (d.index != Definition::kWholeFile) {
		root = Node::MakeArray();
		root->items = at.Value().root->items;
		root->items[d.index] = value;
	}
	if (auto done = Store(d, at.Value(), root))
		return done;
	if (const std::string_view id = (*value)["id"]->AsString(); !id.empty() && d.id != d.plugin) // renommée
		d.id = voxel::BlockRegistry::Qualify(id, d.plugin);
	return std::nullopt;
}

Result<Definition, std::string> CreateDefinition(const KindSchema &kind, std::string_view plugin, const fs::path &directory, std::string_view id, const NodePtr &value) {
	Definition d{kind.id, kind.single.empty() ? voxel::BlockRegistry::Qualify(id, std::string(plugin)) : std::string(plugin), std::string(plugin),
				 std::string((*value)["displayName"]->AsString()), {}, Definition::kWholeFile};
	std::string name = kind.single.empty() ? kind.newFile : kind.single;
	const size_t hole = name.find("{id}");
	if (hole != std::string::npos)
		name.replace(hole, 4, String(std::string(id)).Replace("/", "_"));
	d.file = directory / name;
	std::error_code ec;
	const bool exists = fs::exists(d.file, ec);
	if (hole != std::string::npos || !kind.single.empty()) {
		if (exists)
			return Err(i18n::Msg("studio.content.error.exists", d.file.string()));
		if (auto done = WriteText(d.file, std::string(dataio::WriteJson(value, 2)) + "\n"))
			return Err(std::move(*done));
		return Ok(std::move(d));
	}
	Located at{exists ? ReadText(d.file) : std::string("[\n]\n"), nullptr};
	const auto parsed = dataio::ParseJson(StringView(at.text));
	if (!parsed || !parsed.Value()->IsArray())
		return Err(i18n::Msg("studio.content.error.read", d.file.string()));
	at.root = parsed.Value();
	if (std::ranges::any_of(at.root->items, [&](const NodePtr &o) { return kind.Matches(o) && voxel::BlockRegistry::Qualify((*o)["id"]->AsString(), d.plugin) == d.id; }))
		return Err(i18n::Msg("studio.content.error.exists", d.id));
	if (at.root->items.empty()) {
		d.index = 0;
		const auto text = dataio::AppendJsonArrayElement(at.text, value);
		if (!text)
			return Err(i18n::Msg("studio.content.error.write", d.file.string()));
		if (auto done = WriteText(d.file, std::string_view(*text)))
			return Err(std::move(*done));
		return Ok(std::move(d));
	}
	NodePtr root = Node::MakeArray();
	root->items = at.root->items;
	d.index = kind.first ? 0 : root->items.size();
	root->items.insert(root->items.begin() + std::ptrdiff_t(d.index), value);
	if (auto done = Store(d, at, root))
		return Err(std::move(*done));
	return Ok(std::move(d));
}

std::optional<std::string> RemoveDefinition(Definition &d) {
	auto at = Locate(d);
	if (!at)
		return at.Error();
	NodePtr root = Node::MakeArray();
	if (d.index != Definition::kWholeFile) {
		root->items = at.Value().root->items;
		root->items.erase(root->items.begin() + std::ptrdiff_t(d.index));
	}
	if (root->items.empty()) {
		std::error_code ec;
		if (!fs::remove(d.file, ec) || ec)
			return i18n::Msg("studio.content.error.write", d.file.string());
		return std::nullopt;
	}
	return Store(d, at.Value(), root);
}

std::string TextKey(std::string_view kind, std::string_view plugin, const NodePtr &value, std::string_view path) {
	const auto owned = [&](std::string_view id) {
		std::string out = id.find(':') == std::string_view::npos ? std::format("{}.{}", plugin, id) : std::string(id);
		std::ranges::replace(out, ':', '.');
		return out;
	};
	const auto idOf = [](const NodePtr &node) { return node && node->IsObject() ? std::string((*node)["id"]->AsString()) : std::string(); };
	const bool single = kind == "plugin" || kind == "config"; // un seul fichier : le plugin suffit à le nommer
	std::string key = std::format("{}.{}", kind, single ? std::string(plugin) : owned(idOf(value)));
	for (size_t at = 0; at < path.size();) {
		const size_t end = std::min(path.find('/', at), path.size());
		std::string part(path.substr(at, end - at));
		const bool last = end == path.size();
		if (!part.empty() && std::ranges::all_of(part, [](unsigned char c) { return std::isdigit(c) != 0; })) {
			if (const std::string id = idOf(ValueAt(value, path.substr(0, end))); !id.empty())
				part = id;
			if (kind == "plugin" && path.starts_with("generators/")) { // un générateur a son propre genre
				key = "generator." + owned(part);
				part.clear();
			}
		} else if (last && part == "displayName") {
			part = "name";
		} else if (part == "settings" || part == "params") {
			part.pop_back();
		} else if (at == 0 && kind == "config" && part == "values") {
			part.clear();
		}
		std::ranges::replace(part, ':', '.');
		if (!part.empty())
			key += "." + part;
		at = end + 1;
	}
	return key;
}

std::optional<std::string> WriteTexts(const fs::path &directory, std::string_view language, const std::map<std::string, std::string, std::less<>> &texts) {
	const fs::path file = directory / "i18n" / (std::string(language) + ".json");
	std::error_code ec;
	const bool exists = fs::exists(file, ec);
	const std::string before = exists ? ReadText(file) : std::string();
	NodePtr root = Node::MakeObject();
	if (exists) {
		const auto parsed = dataio::ParseJson(StringView(before));
		if (!parsed || !parsed.Value()->IsObject())
			return i18n::Msg("studio.content.error.read", file.string());
		root = parsed.Value();
	} else {
		root->Set("locale", Node::MakeString(std::string(language)));
		root->Set("language", Node::MakeString(i18n::LanguageName(language)));
	}
	if (const NodePtr strings = root->Get("strings"); !strings || !strings->IsObject())
		root->Set("strings", Node::MakeObject());
	const NodePtr strings = root->Get("strings");
	for (const auto &[key, text] : texts)
		if (text.empty())
			strings->Remove(key);
		else
			strings->Set(key, Node::MakeString(text));
	fs::create_directories(file.parent_path(), ec);
	const auto next = exists ? dataio::UpdateJson(before, root) : std::nullopt;
	return WriteText(file, next ? std::string(std::string_view(*next)) : std::string(dataio::WriteJson(root, 2)) + "\n");
}

NodePtr NewDefinition(const KindSchema &kind, std::string_view id) {
	const NodePtr sample = kind.sample ? kind.sample : Node::MakeObject();
	NodePtr def = Node::MakeObject();
	if (const NodePtr type = sample->Get("type"))
		def->Set("type", type->Clone());
	if (kind.single.empty())
		def->Set("id", Node::MakeString(std::string(id)));
	for (const auto &[key, value] : sample->AsObject())
		if (key != "type") // un nom affiché vide prend l'identifiant
			def->Set(key, (key == "displayName" || key == "name") && value->AsString().empty() ? Node::MakeString(std::string(id)) : value->Clone());
	return def;
}

std::string CleanId(std::string_view text) {
	std::string id;
	for (const char c : text) {
		const auto u = static_cast<unsigned char>(c);
		id += std::isalnum(u) || c == '_' || c == '/' || c == '.' ? char(std::tolower(u)) : '_';
	}
	return id;
}

} // namespace voxelia::studio
