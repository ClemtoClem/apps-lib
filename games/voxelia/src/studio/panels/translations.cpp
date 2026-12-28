// Voxelia Studio — traductions du jeu et des plugins : avancement par langue, nouvelle langue, textes à traduire.
#include <algorithm>

#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/translation_store.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

namespace {

std::string Lower(std::string_view text) { return std::string(String(std::string(text)).ToLower()); }

class TranslationPanel final : public FormPanel {
public:
	explicit TranslationPanel(Workbench &b) : FormPanel(b, {"translations", "studio.translations", MI::TRANSLATE}) {
		b.openTranslation = [this](std::string_view plugin, std::string_view key) {
			bench.showPanel("translations");
			if (Dirty() && plugin != m_origin) {
				bench.SetStatus(i18n::Msg("studio.translations.save_first"));
				return;
			}
			if (plugin != m_origin)
				m_open = false;
			m_origin = std::string(plugin);
			m_search = m_selected = std::string(key);
			m_missingOnly = false;
			m_stale = true;
		};
	}

	bool HasDocument() const override { return m_open; }
	bool Dirty() const override { return m_store.Dirty(); }
	std::vector<std::string> Unsaved() const override {
		std::vector<std::string> out;
		for (const TranslationStore::Catalog &c : m_store.Catalogs())
			if (c.dirty)
				out.push_back((m_origin.empty() ? std::string() : m_origin + "/") + "i18n/" + c.file.filename().string());
		return out;
	}
	void SaveAll() override {
		if (Dirty())
			Save();
	}
	void Save() override {
		if (std::string error = m_store.Save(); !error.empty()) {
			bench.SetStatus(std::move(error));
			return;
		}
		bench.app.ApplyLanguage(); // le jeu montre aussitôt les textes enregistrés
		bench.SetStatus(i18n::Msg("studio.content.saved", (m_origin.empty() ? std::string() : m_origin + "/") + "i18n"));
	}
	void FilesChanged(const FileChanges &) override {
		if (!Dirty())
			m_open = false; // relu à la prochaine image
	}

protected:
	void Describe(ui::Form &f) override {
		const auto &plugins = bench.app.content.plugins.Plugins();
		if (!m_open)
			Load();
		// Origine : le jeu lui-même, puis chaque plugin.
		std::vector<std::string_view> origins{ui::Tr("studio.translations.game")};
		int origin = 0;
		for (const voxel::PluginInfo &p : plugins) {
			if (p.id == m_origin)
				origin = int(origins.size());
			origins.push_back(p.id);
		}
		std::vector<std::string> labels;
		std::vector<std::string_view> languages;
		int target = 0;
		for (const TranslationStore::Catalog &c : m_store.Catalogs()) {
			if (c.code == m_target)
				target = int(labels.size());
			labels.push_back(std::format("{} ({})", c.language, c.code));
		}
		languages.assign(labels.begin(), labels.end());

		f.BeginBar();
		if (int index = origin; f.Choice("##origin", index, origins) && index != origin) {
			if (Dirty()) {
				bench.SetStatus(i18n::Msg("studio.translations.save_first"));
			} else {
				m_origin = index == 0 ? std::string() : plugins[size_t(index - 1)].id;
				m_selected.clear();
				Load();
			}
		}
		if (!languages.empty() && f.Choice("##target", target, languages)) {
			m_target = m_store.Catalogs()[size_t(target)].code;
			m_stale = true;
		}
		if (f.TextInput("##search", m_search, nullptr, ui::Tr("studio.data.search"), Ico(MI::SEARCH)))
			m_stale = true;
		if (f.Checkbox(ui::Tr("studio.translations.missing_only"), m_missingOnly))
			m_stale = true;
		f.Separator();
		if (f.ToolButton(Ico(MI::ADD), ui::Tr("studio.translations.add_language"), true, m_adding))
			m_adding = !m_adding;
		if (f.ToolButton(Ico(MI::SKIP_NEXT), ui::Tr("studio.translations.next"), m_store.Missing(m_target) > 0))
			Next();
		if (f.ToolButton(Ico(MI::SAVE), ui::Tr("ui.action.save"), Dirty()))
			Save();
		f.EndBar();
		if (std::exchange(m_stale, false))
			Filter();
		const ui::Theme &th = f.Host().GetTheme();
		f.BeginColumns();
		f.BeginColumn();
		f.Widget("keys", ui::Signature{}.Add(m_version).value, [this, th] { return List(th); });
		f.EndColumn();
		f.BeginColumn(380.f);
		f.BeginScroll("texts");
		if (m_adding)
			NewLanguage(f);
		Languages(f);
		if (!m_selected.empty())
			Selected(f, th);
		f.Section(Ico(MI::ADD), ui::Tr("studio.translations.new"), false);
		bool submitted = false;
		f.Row({1.f, 0.f});
		(void)f.TextInput("##new", m_new, &submitted, ui::Tr("studio.translations.new_key"));
		if ((f.ToolButton(Ico(MI::ADD), ui::Tr("studio.data.add"), !m_new.empty()) || submitted) && !m_new.empty()) {
			m_selected = std::exchange(m_new, {});
			m_store.Add(m_selected);
			m_stale = true;
		}
		f.EndScroll();
		f.EndColumn();
		f.EndColumns();
	}

private:
	// ── Langues ──

	/// Avancement de chaque langue ; un clic la choisit comme langue à traduire.
	void Languages(ui::Form &f) {
		f.Section(Ico(MI::LANGUAGE), ui::Tr("studio.translations.languages"));
		const size_t total = m_store.Keys().size();
		for (const TranslationStore::Catalog &c : m_store.Catalogs()) {
			const size_t missing = m_store.Missing(c.code);
			const double done = total == 0 ? 1. : double(total - missing) / double(total);
			// 99,9 % ne s'affiche pas « 100 % » tant qu'il reste un texte.
			const std::string progress = i18n::FormatPercent(missing > 0 ? std::min(done, 0.99) : 1.);
			const std::string label = missing == 0 ? std::format("{}   {}", c.language, progress) : std::format("{}   {}   {}", c.language, progress, i18n::TrN("studio.translations.missing", int64_t(missing)));
			if (f.Item(label + "##" + c.code, {.icon = Ico(missing == 0 ? MI::CHECK_CIRCLE : MI::TRANSLATE), .selected = c.code == m_target}).clicked) {
				m_target = c.code;
				m_stale = true;
			}
		}
		if (!m_adding && f.Button(ui::Tr("studio.translations.add_language")))
			m_adding = true;
		if (m_target != i18n::CurrentLanguage() && f.Button(ui::Tr("studio.translations.preview"))) {
			bench.app.opt.language.clear();
			bench.app.settings.language = m_target;
			bench.app.ApplyLanguage();
		}
	}

	void NewLanguage(ui::Form &f) {
		f.Section(Ico(MI::ADD), ui::Tr("studio.translations.add_language"));
		// Langues courantes que le jeu n'a pas encore ; un autre code se tape.
		std::vector<std::string> labels{std::string(ui::Tr("studio.translations.other_language"))};
		std::vector<const i18n::KnownLanguage *> known{nullptr};
		int index = 0;
		for (const i18n::KnownLanguage &k : i18n::KnownLanguages()) {
			if (m_store.Find(k.code))
				continue;
			if (k.code == m_code)
				index = int(known.size());
			known.push_back(&k);
			labels.push_back(std::format("{} ({})", k.name, k.code));
		}
		const std::vector<std::string_view> options(labels.begin(), labels.end());
		if (f.Choice(ui::Tr("studio.translations.language"), index, options)) {
			m_code = index > 0 ? std::string(known[size_t(index)]->code) : std::string();
			m_name = index > 0 ? std::string(known[size_t(index)]->name) : std::string();
		}
		if (index == 0) {
			(void)f.TextInput("##code", m_code, nullptr, ui::Tr("studio.translations.code"));
			(void)f.TextInput("##name", m_name, nullptr, ui::Tr("studio.translations.name"));
		}
		(void)f.Checkbox(ui::Tr("studio.translations.everywhere"), m_everywhere, ui::Tr("studio.translations.everywhere.hint"));
		if (m_store.Find(m_code))
			f.Wrapped(ui::Tr("studio.translations.exists"), f.Host().GetTheme().warning);
		if (f.Button(ui::Tr("studio.translations.create"), i18n::ValidLanguageCode(m_code) && !m_store.Find(m_code), true))
			Create();
	}

	void Create() {
		std::vector<fs::path> directories;
		if (m_everywhere) {
			directories.push_back(i18n::LanguageDirectory());
			for (const voxel::PluginInfo &p : bench.app.content.plugins.Plugins())
				directories.push_back(p.directory / "i18n");
		} else {
			directories.push_back(Directory());
		}
		const auto made = CreateLanguage(m_code, m_name, directories);
		if (made.IsError()) {
			bench.SetStatus(made.Error());
			return;
		}
		if (std::string error = m_store.Save(); !error.empty()) { // le relevé va être relu
			bench.SetStatus(std::move(error));
			return;
		}
		m_target = std::exchange(m_code, {});
		m_name.clear();
		m_adding = false;
		m_missingOnly = true;
		bench.app.ApplyLanguage(); // la langue rejoint aussitôt les réglages du jeu
		bench.SetStatus(i18n::Msg("studio.translations.created", i18n::LanguageName(m_target), made.Value()));
		Load();
		Next();
	}

	// ── Texte choisi ──

	void Selected(ui::Form &f, const ui::Theme &th) {
		f.Section(Ico(MI::TRANSLATE), m_selected + "##selected");
		f.PushId(m_selected);
		if (const std::string_view json = m_store.JsonText(m_selected); !json.empty())
			f.Wrapped(i18n::Fmt("studio.translations.json", json), th.textDim, 12.f);
		// La langue à traduire d'abord, les autres servent de référence.
		for (const bool first : {true, false})
			for (const TranslationStore::Catalog &c : m_store.Catalogs()) {
				if ((c.code == m_target) != first)
					continue;
				std::string text(c.Text(m_selected));
				if (f.TextBox(std::format("{}  ({})##{}", c.language, c.code, c.code), text, 64.f)) {
					m_store.Set(m_selected, c.code, std::move(text));
					m_stale = true;
				}
				if (m_store.WrongFields(m_selected, c.code, "fr"))
					f.Wrapped(i18n::Fmt("studio.translations.wrong_fields"), th.warning, 12.f);
			}
		if (f.Button(ui::Tr("studio.translations.delete"))) {
			m_store.Erase(m_selected);
			m_selected.clear();
			m_stale = true;
		}
		f.PopId();
	}

	void Next() {
		if (std::string key = m_store.NextMissing(m_target, m_selected); !key.empty()) {
			m_selected = std::move(key);
			++m_version;
		}
	}

	// ── Données ──

	fs::path Directory() const {
		const voxel::PluginInfo *plugin = m_origin.empty() ? nullptr : bench.app.content.plugins.Find(m_origin);
		return plugin ? plugin->directory / "i18n" : i18n::LanguageDirectory();
	}

	void Load() {
		m_open = m_stale = true;
		const voxel::PluginInfo *plugin = m_origin.empty() ? nullptr : bench.app.content.plugins.Find(m_origin);
		if (!plugin)
			m_origin.clear();
		std::map<std::string, std::string, std::less<>> json;
		std::set<std::string> code;
		if (plugin) {
			for (const auto &[key, text] : bench.app.content.sourceTexts) // « block.<plugin>.pierre.name »
				if (const size_t dot = key.find('.'); dot != std::string::npos && std::string_view(key).substr(dot + 1).starts_with(m_origin + ".")) {
					if (!i18n::LooksLikeKey(text))
						json.emplace(key, text);
					else if (text == key || !i18n::I18n().Contains(text)) // une clé du jeu se traduit dans le jeu
						json.emplace(text, std::string());
				}
			for (const char *folder : {"src", "include"})
				code.merge(CodeTextKeys(plugin->directory / folder));
		} else {
			for (const char *folder : {"src", "include"})
				code.merge(CodeTextKeys(i18n::LanguageDirectory().parent_path() / folder));
		}
		// Un plugin peut employer une clé du jeu ou d'un autre plugin : elle est traduite là-bas.
		std::erase_if(code, [](const std::string &key) { return i18n::I18n().Contains(key) || i18n::I18n().Contains(key + ".other"); });
		for (const std::string &file : m_store.Open(Directory(), i18n::Languages(), std::move(json), code))
			bench.SetStatus(i18n::Msg("studio.content.error.read", file));
		if (!m_store.Find(m_target))
			m_target = i18n::CurrentLanguage();
		if (!m_store.Find(m_target) && !m_store.Catalogs().empty())
			m_target = m_store.Catalogs().front().code;
	}

	struct Row {
		std::string key, text;
		bool missing = false;
	};

	void Filter() {
		auto rows = std::make_shared<std::vector<Row>>();
		const std::string query = Lower(m_search);
		const TranslationStore::Catalog *target = m_store.Find(m_target);
		for (const std::string &key : m_store.Keys()) {
			const std::string_view mine = target ? target->Text(key) : std::string_view();
			if (m_missingOnly && !mine.empty())
				continue;
			if (!query.empty() && !Lower(key).contains(query) && !Lower(m_store.JsonText(key)).contains(query) &&
				std::ranges::none_of(m_store.Catalogs(), [&](const TranslationStore::Catalog &c) { return Lower(c.Text(key)).contains(query); }))
				continue;
			rows->push_back({key, std::string(mine.empty() ? m_store.Reference(key, "en") : mine), mine.empty()});
		}
		m_rows = std::move(rows);
		++m_version;
	}

	ui::WidgetBuilder List(const ui::Theme &th) {
		if (m_rows->empty()) {
			const bool complete = m_missingOnly && m_search.empty();
			return ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(complete ? MI::CHECK_CIRCLE : MI::TRANSLATE), ui::Tr(complete ? "studio.translations.complete" : "studio.data.empty")));
		}
		ui::CellGridOptions grid;
		grid.count = m_rows->size();
		grid.cellHeight = 40.f;
		grid.gap = 1.f;
		grid.paint = [this, rows = m_rows, th](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			const Row &row = (*rows)[i];
			if (hovered || row.key == m_selected)
				c.FillRoundRect(r, 5, row.key == m_selected ? sdl3::WithAlpha(th.accent, 70) : th.widgetHover);
			c.Text(r.x + 10, r.y + 4, c.Ellipsize(row.text, r.w - 40, 13), row.missing ? th.textDim : th.text, 13);
			c.Text(r.x + 10, r.y + 21, c.Ellipsize(row.key, r.w - 40, 11), th.textDim, 11);
			if (row.missing)
				c.FillCircle(r.Right() - 14, r.y + r.h * 0.5f, 4, th.warning);
		};
		grid.onClick = [this, rows = m_rows](size_t i, const ui::PointerEvent &) {
			if (i < rows->size())
				m_selected = (*rows)[i].key;
		};
		return ui::Scroll().Grow().MinHeight(0.f).Child(ui::CellGrid(std::move(grid)));
	}

	TranslationStore m_store;
	std::string m_origin; ///< plugin ; vide : le jeu
	std::string m_target, m_search, m_selected, m_new;
	std::string m_code, m_name; ///< langue à créer
	bool m_open = false, m_stale = true, m_missingOnly = false, m_adding = false, m_everywhere = true;
	std::shared_ptr<const std::vector<Row>> m_rows = std::make_shared<std::vector<Row>>();
	uint64_t m_version = 0;
};

} // namespace

void AddTextPanels(Workbench &bench, PanelList &out) { out.push_back(std::make_unique<TranslationPanel>(bench)); }

} // namespace voxelia::studio
