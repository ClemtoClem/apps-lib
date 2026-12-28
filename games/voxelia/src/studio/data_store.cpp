// Données des plugins ouvertes dans le Studio (voir data_store.hpp).
#include "voxelia/studio/data_store.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <regex>

#include <ui/i18n.hpp>

#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

using dataio::Node;
using dataio::NodePtr;

namespace {

std::string ReadText(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Problem ToProblem(const Definition &d, const SchemaIssue &issue) {
	Problem p;
	p.source = "data";
	p.message = issue.message;
	p.warning = issue.unknown;
	p.file = d.file;
	p.definition = d.Key();
	p.path = issue.path;
	return p;
}

} // namespace

PluginFolders DataStore::Folders() const {
	PluginFolders out;
	for (const voxel::PluginInfo &p : m_bench.app.content.plugins.Plugins())
		out.emplace_back(p.id, p.directory);
	return out;
}

std::shared_ptr<const DataStore::Scan> DataStore::Read(const PluginFolders &plugins, const fs::path &schemas, const std::stop_token &stop) {
	auto scan = std::make_shared<Scan>();
	scan->schemas.Load(schemas);
	for (const auto &[_, dir] : plugins)
		scan->schemas.Load(dir / "schemas");
	scan->schemas.Finish();
	scan->definitions = ScanDefinitions(scan->schemas, plugins, stop);

	// Défauts : chaque fichier n'est lu qu'une fois.
	std::map<fs::path, NodePtr> roots;
	for (const Definition &d : scan->definitions) {
		if (stop.stop_requested())
			return scan;
		NodePtr &root = roots[d.file];
		if (!root) {
			const auto parsed = dataio::LoadJsonFile(d.file.string());
			root = parsed ? parsed.Value() : Node::MakeNone();
		}
		const NodePtr def = d.index == Definition::kWholeFile ? root : d.index < root->items.size() ? root->items[d.index] : nullptr;
		if (const KindSchema *kind = scan->schemas.Find(d.kind); kind && def && def->IsObject())
			for (SchemaIssue &issue : Validate(*kind, def)) {
				scan->issues.emplace_back(d.Key(), std::move(issue));
				scan->issueFiles.push_back(d.file);
			}
	}

	static const std::regex kFunction(R"rx(\bFunction\s*\(\s*"([^"]+)")rx");
	for (const auto &[id, dir] : plugins) {
		std::error_code ec;
		std::vector<std::string> &files = scan->files[id];
		for (const std::string_view folder : {"models", "sounds", "textures"})
			for (const auto &e : fs::recursive_directory_iterator(dir / folder, fs::directory_options::skip_permission_denied, ec)) {
				if (stop.stop_requested())
					return scan;
				if (e.is_regular_file(ec) && e.path().extension() != ".json")
					files.push_back(e.path().lexically_relative(dir).generic_string());
			}
		std::ranges::sort(files);
		for (const auto &e : fs::recursive_directory_iterator(dir / "src", fs::directory_options::skip_permission_denied, ec)) {
			if (e.path().extension() != ".cpp" && e.path().extension() != ".hpp")
				continue;
			const std::string text = ReadText(e.path());
			for (std::sregex_iterator it(text.begin(), text.end(), kFunction), end; it != end; ++it)
				scan->functions.emplace_back((*it)[1].str(), std::pair{e.path(), 1 + int(std::count(text.begin(), text.begin() + it->position(), '\n'))});
		}
	}
	return scan;
}

void DataStore::Update() {
	ui::Signature stamp;
	for (const auto &[id, dir] : Folders())
		stamp.Add(id).Add(dir.string());
	if (stamp.value != m_stamp) {
		m_stamp = stamp.value;
		m_stale = true;
	}
	if (m_stale && !m_scan.Loading()) {
		m_stale = false;
		m_scan.Request(jobs::ThreadPool::Global(), [plugins = Folders(), schemas = m_bench.app.opt.plugins.parent_path() / "schemas"](std::stop_token stop) { return Read(plugins, schemas, stop); });
	}
	if (!m_scan.Poll())
		return;
	++m_version;
	const Scan &scan = **m_scan.Get();
	std::vector<Problem> problems;
	for (const std::string &error : scan.schemas.Errors())
		problems.push_back({.source = "data", .message = error, .file = {}, .definition = {}, .path = {}});
	for (size_t i = 0; i < scan.issues.size(); ++i) {
		Definition where;
		const std::string &key = scan.issues[i].first;
		where.kind = key.substr(0, key.find(' '));
		where.id = key.substr(key.find(' ') + 1);
		where.file = scan.issueFiles[i];
		problems.push_back(ToProblem(where, scan.issues[i].second));
	}
	m_bench.SetProblems("data", std::move(problems));
	if (!m_pending.empty()) {
		const std::string key = std::exchange(m_pending, {}), path = std::exchange(m_pendingPath, {});
		if (Find(key))
			Open(key, path);
		else
			m_bench.SetStatus(i18n::Msg("studio.data.not_found", key));
	}
}

void DataStore::FilesChanged() {
	m_stale = true;
	for (const auto &[_, doc] : m_documents)
		if (!doc->dirty)
			if (auto value = ReadDefinition(doc->definition)) {
				if (dataio::WriteJson(value.Value(), -1) == dataio::WriteJson(doc->value, -1))
					continue; // c'est notre propre enregistrement : l'historique reste
				doc->value = value.Value();
				doc->texts.clear();
				doc->undo.clear();
				doc->redo.clear();
				Changed(*doc);
			}
}

const SchemaRegistry &DataStore::Schemas() const noexcept {
	static const SchemaRegistry kNone;
	return m_scan.Get() ? (*m_scan.Get())->schemas : kNone;
}
const std::vector<Definition> &DataStore::Definitions() const noexcept {
	static const std::vector<Definition> kNone;
	return m_scan.Get() ? (*m_scan.Get())->definitions : kNone;
}
const Definition *DataStore::Find(std::string_view key) const noexcept {
	const size_t cut = key.find(' ');
	if (cut == std::string_view::npos)
		return nullptr;
	const std::string_view kind = key.substr(0, cut), id = key.substr(cut + 1);
	const auto &all = Definitions();
	const auto it = std::ranges::find_if(all, [&](const Definition &d) { return d.kind == kind && d.id == id; });
	return it == all.end() ? nullptr : &*it;
}

// ── Documents ──

void DataStore::Open(std::string_view key, std::string_view path) {
	if (const auto it = m_documents.find(key); it != m_documents.end()) {
		m_current = it->second.get();
		m_focus = std::string(path);
		return;
	}
	const Definition *known = Find(key);
	if (!known) {
		m_pending = std::string(key);
		m_pendingPath = std::string(path);
		m_stale = true;
		return;
	}
	auto doc = std::make_unique<DataDocument>();
	doc->definition = *known;
	auto value = ReadDefinition(doc->definition);
	if (!value) {
		m_bench.SetStatus(value.Error());
		return;
	}
	doc->value = value.Value();
	std::erase_if(m_documents, [&](const auto &entry) { return !entry.second->dirty && entry.second->undo.empty(); }); // rien à garder
	Changed(*doc);
	m_current = m_documents.insert_or_assign(std::string(key), std::move(doc)).first->second.get();
	m_focus = std::string(path);
}

std::vector<std::string> DataStore::Unsaved() const {
	std::vector<std::string> out;
	for (const auto &[_, doc] : m_documents)
		if (doc->dirty)
			out.push_back(doc->definition.id);
	return out;
}

void DataStore::Changed(DataDocument &doc) {
	++doc.version;
	const KindSchema *kind = Schemas().Find(doc.definition.kind);
	doc.issues = kind ? Validate(*kind, doc.value) : std::vector<SchemaIssue>{};
}

void DataStore::Edit(DataDocument &doc, std::string_view field, const std::function<void(const NodePtr &)> &change) {
	const uint64_t now = sdl3::GetTicksMS();
	if (doc.undo.empty() || doc.lastEdit != field || now - doc.lastTime > 1200) {
		doc.undo.push_back({doc.value->Clone(), doc.texts});
		if (doc.undo.size() > 200)
			doc.undo.erase(doc.undo.begin());
	}
	doc.lastEdit = std::string(field);
	doc.lastTime = now;
	doc.redo.clear();
	change(doc.value);
	doc.dirty = true;
	Changed(doc);
}

void DataStore::Undo(DataDocument &doc) {
	if (doc.undo.empty())
		return;
	doc.redo.push_back({std::move(doc.value), std::move(doc.texts)});
	doc.value = std::move(doc.undo.back().value);
	doc.texts = std::move(doc.undo.back().texts);
	doc.undo.pop_back();
	doc.lastEdit.clear();
	doc.dirty = true;
	Changed(doc);
}
void DataStore::Redo(DataDocument &doc) {
	if (doc.redo.empty())
		return;
	doc.undo.push_back({std::move(doc.value), std::move(doc.texts)});
	doc.value = std::move(doc.redo.back().value);
	doc.texts = std::move(doc.redo.back().texts);
	doc.redo.pop_back();
	doc.lastEdit.clear();
	doc.dirty = true;
	Changed(doc);
}

bool DataStore::Save(DataDocument &doc) {
	const std::string before = doc.definition.Key();
	if (auto error = WriteDefinition(doc.definition, doc.value)) {
		m_bench.SetStatus(std::move(*error));
		return false;
	}
	if (!WriteTexts(doc))
		return false;
	doc.dirty = false;
	doc.lastEdit.clear();
	m_stale = true;
	m_bench.SetStatus(i18n::Msg("studio.content.saved", doc.definition.id));
	if (const std::string key = doc.definition.Key(); key != before) // renommée
		if (auto node = m_documents.extract(before)) {
			node.key() = key;
			m_documents.insert(std::move(node));
		}
	return true;
}
void DataStore::SaveAll() {
	std::vector<DataDocument *> dirty; // `Save` peut déplacer les entrées de la table
	for (const auto &[_, doc] : m_documents)
		if (doc->dirty)
			dirty.push_back(doc.get());
	for (DataDocument *doc : dirty)
		(void)Save(*doc);
}
void DataStore::Revert(DataDocument &doc) {
	auto value = ReadDefinition(doc.definition);
	if (!value) {
		m_bench.SetStatus(value.Error());
		return;
	}
	Edit(doc, "revert", [](const NodePtr &) {});
	doc.value = value.Value();
	doc.texts.clear();
	doc.dirty = false;
	doc.lastEdit.clear();
	Changed(doc);
}

std::string DataStore::Text(const DataDocument &doc, const NodePtr &value) {
	const std::string_view written = value && value->IsString() ? std::string_view(value->AsString()) : std::string_view();
	if (const auto it = doc.texts.find(written); it != doc.texts.end())
		return it->second;
	if (const std::string *known = i18n::I18n().Find(written))
		return *known;
	return i18n::LooksLikeKey(written) ? std::string() : std::string(written); // clé que personne n'a encore traduite
}

bool DataStore::OwnsKey(const DataDocument &doc, std::string_view key) const {
	if (!i18n::I18n().Contains(key))
		return true;
	const voxel::PluginInfo *plugin = m_bench.app.content.plugins.Find(doc.definition.plugin);
	if (!plugin)
		return false;
	for (const i18n::LanguageInfo &language : i18n::Languages())
		if (const auto parsed = dataio::LoadJsonFile((plugin->directory / "i18n" / (language.code + ".json")).string()))
			if (const NodePtr strings = parsed.Value()->Get("strings"); strings && strings->IsObject() && strings->Has(String(std::string(key))))
				return true;
	return false;
}

void DataStore::SetText(DataDocument &doc, std::string_view path, std::string text) {
	const NodePtr now = ValueAt(doc.value, path);
	const std::string old = Text(doc, now);
	std::string key(now && now->IsString() ? std::string_view(now->AsString()) : std::string_view());
	if (!doc.texts.contains(key) && (!i18n::LooksLikeKey(key) || !OwnsKey(doc, key)))
		key = TextKey(doc.definition.kind, doc.definition.plugin, doc.value, path);
	if (doc.texts.empty())
		doc.language = i18n::CurrentLanguage();
	Edit(doc, path, [&](const NodePtr &root) { SetValueAt(root, path, Node::MakeString(key)); });
	doc.undo.back().texts.try_emplace(key, old); // annuler après un enregistrement rend aussi l'ancien texte
	doc.texts[key] = std::move(text);
}

bool DataStore::WriteTexts(const DataDocument &doc) {
	const voxel::PluginInfo *plugin = m_bench.app.content.plugins.Find(doc.definition.plugin);
	if (!plugin || doc.texts.empty())
		return true;
	if (auto error = studio::WriteTexts(plugin->directory, doc.language, doc.texts)) {
		m_bench.SetStatus(std::move(*error));
		return false;
	}
	m_bench.app.ApplyLanguage(); // le jeu montre aussitôt les nouveaux textes
	return true;
}

// ── Fichiers ──

bool DataStore::Create(std::string_view kindId, std::string_view plugin, std::string_view id, const NodePtr &value) {
	const KindSchema *kind = Schemas().Find(kindId);
	const voxel::PluginInfo *owner = m_bench.app.content.plugins.Find(std::string(plugin));
	const std::string clean = CleanId(id);
	if (!kind || !owner || (clean.empty() && kind->single.empty()))
		return false;
	NodePtr def = value ? value->Clone() : NewDefinition(*kind, clean);
	if (value && kind->single.empty())
		def->Set("id", Node::MakeString(clean));
	// Textes visibles : le fichier reçoit des clés, le catalogue de la langue en cours leurs textes.
	std::map<std::string, std::string, std::less<>> texts;
	for (const GroupSchema &group : kind->groups)
		for (const FieldSchema &field : group.fields)
			if (const NodePtr written = def->Get(field.key); field.type == ValueType::Message && written && written->IsString() && !written->AsString().empty()) {
				std::string key = TextKey(kindId, plugin, def, field.key);
				texts.emplace(key, std::string(i18n::Tr(written->AsString())));
				def->Set(field.key, Node::MakeString(std::move(key)));
			}
	const auto made = CreateDefinition(*kind, plugin, owner->directory, clean, def);
	if (!made) {
		m_bench.SetStatus(made.Error());
		return false;
	}
	if (auto error = texts.empty() ? std::nullopt : studio::WriteTexts(owner->directory, i18n::CurrentLanguage(), texts))
		m_bench.SetStatus(std::move(*error));
	else if (!texts.empty())
		m_bench.app.ApplyLanguage();
	// Sans règle, un biome n'apparaît nulle part : il en reçoit une, essayée d'abord.
	if (const KindSchema *rules = kindId == "biome" ? Schemas().Find("biome_rule") : nullptr) {
		const NodePtr rule = NewDefinition(*rules, clean + "_rule");
		rule->Set("biome", Node::MakeString(made.Value().id));
		if (const auto placed = CreateDefinition(*rules, plugin, owner->directory, clean + "_rule", rule); !placed)
			m_bench.SetStatus(placed.Error());
	}
	m_bench.SetStatus(i18n::Msg("studio.explorer.created", made.Value().id));
	m_bench.RefreshFiles();
	Open(made.Value().Key());
	return true;
}

void DataStore::Remove(const std::string &key) {
	const Definition *known = Find(key);
	if (!known)
		return;
	Definition d = *known;
	if (auto error = RemoveDefinition(d)) {
		m_bench.SetStatus(std::move(*error));
		return;
	}
	if (const auto it = m_documents.find(key); it != m_documents.end()) {
		if (m_current == it->second.get())
			m_current = nullptr;
		m_documents.erase(it);
	}
	m_bench.SetStatus(i18n::Msg("studio.status.deleted", d.id));
	m_bench.RefreshFiles();
	m_stale = true;
}

// ── Valeurs proposées ──

std::shared_ptr<const std::vector<std::string>> DataStore::Options(const FieldSchema &field, std::string_view plugin) {
	const Content &content = m_bench.app.content;
	if (m_choicesVersion != m_version || m_contentRevision != content.revision) {
		m_choices.clear();
		m_choicesVersion = m_version;
		m_contentRevision = content.revision;
	}
	std::string key = std::to_string(int(field.type));
	for (const std::string &arg : field.args)
		key += "|" + arg;
	if (field.type == ValueType::File)
		key += "@" + std::string(plugin);
	Choices &choices = m_choices[key];
	if (choices.list)
		return choices.list;
	std::set<std::string, std::less<>> names;
	const auto kinds = [&](std::span<const std::string> wanted) {
		for (const Definition &d : Definitions())
			if (std::ranges::contains(wanted, d.kind))
				names.insert(d.id);
	};
	const std::string kBlock[] = {"block"}, kTexture[] = {"texture"};
	switch (field.type) {
	case ValueType::Reference:
		kinds(field.args);
		break;
	case ValueType::Tag:
		kinds(kBlock);
		for (const voxel::BlockDef &b : content.blocks.All())
			names.insert(b.tags.begin(), b.tags.end());
		break;
	case ValueType::Texture:
		kinds(kTexture);
		for (const auto &e : content.layerOf)
			if (e.key.find_first_of("|^") == std::string::npos)
				names.insert(e.key);
		if (m_scan.Get())
			for (const auto &[id, files] : (*m_scan.Get())->files)
				for (const std::string &file : files)
					if (file.starts_with("textures/") && file.ends_with(".png") && !file.starts_with("textures/blocks/")) // images nommées par leur chemin
						names.insert(id + ":" + file.substr(9, file.size() - 13));
		break;
	case ValueType::Sound:
		names.insert(m_bench.app.audio.SoundIds().begin(), m_bench.app.audio.SoundIds().end());
		break;
	case ValueType::File:
		if (m_scan.Get())
			if (const auto it = (*m_scan.Get())->files.find(std::string(plugin)); it != (*m_scan.Get())->files.end())
				for (const std::string &file : it->second)
					if (field.args.empty() || file.starts_with(field.args.front() + "/"))
						names.insert(file);
		break;
	case ValueType::Function:
		if (m_scan.Get())
			for (const auto &[name, _] : (*m_scan.Get())->functions)
				names.insert(name);
		break;
	default: break;
	}
	choices.list = std::make_shared<const std::vector<std::string>>(names.begin(), names.end());
	choices.known = std::move(names);
	return choices.list;
}

bool DataStore::Known(const FieldSchema &field, std::string_view plugin, std::string_view value) {
	if (value.empty() || Options(field, plugin)->empty())
		return true;
	std::string key = std::to_string(int(field.type));
	for (const std::string &arg : field.args)
		key += "|" + arg;
	if (field.type == ValueType::File)
		key += "@" + std::string(plugin);
	const auto &known = m_choices[key].known;
	return known.contains(value) || known.contains(voxel::BlockRegistry::Qualify(value, std::string(plugin))) || value.find_first_of("^[") != std::string_view::npos;
}

std::optional<std::pair<fs::path, int>> DataStore::FindFunction(std::string_view name) const {
	if (!m_scan.Get())
		return std::nullopt;
	const std::string_view bare = name.substr(name.find(':') == std::string_view::npos ? 0 : name.find(':') + 1);
	for (const auto &[known, where] : (*m_scan.Get())->functions)
		if (known == name || known == bare)
			return where;
	return std::nullopt;
}

} // namespace voxelia::studio
