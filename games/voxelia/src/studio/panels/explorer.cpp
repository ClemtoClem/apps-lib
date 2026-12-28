// Voxelia Studio — explorateur : arborescence des plugins, création, renommage, copie, suppression.
#include <algorithm>
#include <fstream>

#include <ui/i18n.hpp>

#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

namespace {

class ExplorerPanel final : public BuilderPanel {
public:
	explicit ExplorerPanel(Workbench &b) : BuilderPanel(b, {"explorer", "ui.explorer", MI::FOLDER}) {}
	void FilesChanged(const FileChanges &) override { bench.RefreshFiles(); }

protected:
	uint64_t Key() const override { return bench.FilesVersion(); }

	ui::WidgetBuilder Build() override {
		ui::WidgetBuilder root = ui::Column().Grow();
		const auto tool = [](MI icon, std::string_view tip, std::function<void()> run) { return ui::ToolButton(Ico(icon)).Tooltip(ui::Tr(tip)).OnClick(std::move(run)); };
		root.Child(ui::Row().Class("form-bar").Shrink(0.f).Gap(3.f).Padding(math::Sides{8.f, 4.f, 8.f, 4.f}).AlignItems(ui::Align::Center).Children({
			tool(MI::NOTE_ADD, "studio.explorer.new_file", [this] { Begin(Task::File); }),
			tool(MI::CREATE_NEW_FOLDER, "studio.explorer.new_folder", [this] { Begin(Task::Folder); }),
			tool(MI::EXTENSION, "studio.newmod.title", [this] { bench.newPlugin(); }),
			ui::Spacer(),
			tool(MI::REFRESH, "studio.explorer.refresh", [this] { bench.RefreshFiles(); }),
		}));
		if (m_task != Task::None)
			root.Child(ui::Row().Shrink(0.f).Gap(4.f).Padding(math::Sides{8.f, 4.f, 8.f, 4.f}).AlignItems(ui::Align::Center).Children({
				ui::LineEdit().Id("explorer.name").Bind(m_name).Grow().AutoFocus()
					.Placeholder(ui::Tr(m_task == Task::Rename ? "studio.explorer.rename" : m_task == Task::File ? "studio.explorer.new_file" : "studio.explorer.new_folder"))
					.OnSubmit([this] { Later([this] { Commit(); }); })
					.OnKeyEvent([this](const ui::KeyEvent &e) {
						if (e.kind == ui::KeyEvent::Kind::Down && e.keycode == SDLK_ESCAPE)
							Later([this] { Finish(); });
					}),
				tool(MI::CHECK, "ui.action.save", [this] { Later([this] { Commit(); }); }),
				tool(MI::CLOSE, "ui.action.cancel", [this] { Later([this] { Finish(); }); }),
			}));
		const Workbench::FileIndex *index = bench.Files();
		if (!index) {
			root.Child(ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(MI::FOLDER), ui::Tr("studio.explorer.loading"))));
			return root;
		}
		std::vector<ui::MenuItem> menu;
		const auto entry = [&](std::string_view key, std::function<void()> run) {
			ui::MenuItem item;
			item.label = std::string(ui::Tr(key));
			item.action = std::move(run);
			menu.push_back(std::move(item));
		};
		const auto line = [&] {
			ui::MenuItem item;
			item.separator = true;
			menu.push_back(std::move(item));
		};
		entry("studio.explorer.open", [this] { OpenSelected(); });
		line();
		entry("studio.explorer.new_file", [this] { Begin(Task::File); });
		entry("studio.explorer.new_folder", [this] { Begin(Task::Folder); });
		line();
		entry("studio.explorer.rename", [this] { Begin(Task::Rename); });
		entry("studio.explorer.duplicate", [this] { Duplicate(); });
		entry("studio.explorer.delete", [this] { Delete(); });
		root.Child(ui::TreeView().Id("explorer.tree").Grow().MinHeight(0.f).Nodes(index->tree).OnSelectId([this](std::string id) { m_selected = std::move(id); })
					   .OnActivate([this](int) { OpenSelected(); }).ContextMenu(std::move(menu)));
		return root;
	}

private:
	enum class Task : uint8_t { None, Rename, File, Folder };

	void Begin(Task task) {
		if (task == Task::Rename && m_selected.empty())
			return;
		m_task = task;
		m_name = task == Task::Rename ? m_selected.filename().string() : std::string();
		Refresh();
	}
	void Finish() {
		m_task = Task::None;
		Refresh();
	}
	/// Dossier où créer : celui de la sélection, sinon le premier plugin.
	[[nodiscard]] fs::path Folder() const {
		std::error_code ec;
		if (!m_selected.empty())
			return fs::is_directory(m_selected, ec) ? m_selected : m_selected.parent_path();
		const auto &plugins = bench.app.content.plugins.Plugins();
		return plugins.empty() ? fs::path() : plugins.front().directory;
	}
	void Commit() {
		const fs::path folder = m_task == Task::Rename ? m_selected.parent_path() : Folder(), target = folder / m_name;
		std::error_code ec;
		if (m_name.empty() || folder.empty()) {
			Finish();
			return;
		}
		if (m_task == Task::Rename && target == m_selected) {
			Finish();
			return;
		}
		if (fs::exists(target, ec)) {
			bench.SetStatus(i18n::Msg("studio.content.error.exists", m_name));
			return;
		}
		if (m_task == Task::Rename) {
			fs::rename(m_selected, target, ec);
			bench.SetStatus(ec ? i18n::Msg("studio.status.rename_failed", ec.message()) : i18n::Msg("studio.status.renamed", m_name));
		} else if (m_task == Task::Folder) {
			fs::create_directories(target, ec);
			bench.SetStatus(ec ? i18n::Msg("studio.content.error.write", target.string()) : i18n::Msg("studio.explorer.created", m_name));
		} else {
			fs::create_directories(target.parent_path(), ec);
			std::ofstream out(target, std::ios::binary);
			if (target.extension() == ".json")
				out << "[\n]\n";
			out.close();
			bench.SetStatus(!out ? i18n::Msg("studio.content.error.write", target.string()) : i18n::Msg("studio.explorer.created", m_name));
			if (out)
				bench.openFile(target, 0, 0);
		}
		bench.RefreshFiles();
		Finish();
	}
	void OpenSelected() {
		std::error_code ec;
		if (fs::is_regular_file(m_selected, ec))
			bench.openFile(m_selected, 0, 0);
	}
	void Duplicate() {
		if (m_selected.empty())
			return;
		const fs::path copy = m_selected.parent_path() / (i18n::Fmt("studio.explorer.copy_name", m_selected.stem().string()) + m_selected.extension().string());
		std::error_code ec;
		fs::copy(m_selected, copy, fs::copy_options::recursive, ec);
		bench.SetStatus(ec ? i18n::Msg("studio.status.duplicate_failed", ec.message()) : i18n::Msg("studio.status.duplicated", copy.filename().string()));
		bench.RefreshFiles();
	}
	void Delete() {
		if (m_selected.empty())
			return;
		bench.confirm(std::string(ui::Tr("studio.explorer.delete")), i18n::Fmt("studio.explorer.delete.confirm", m_selected.string()), std::string(ui::Tr("ui.action.delete")), [this, target = m_selected] {
			std::error_code ec;
			fs::remove_all(target, ec);
			bench.SetStatus(ec ? i18n::Msg("studio.status.delete_failed", ec.message()) : i18n::Msg("studio.status.deleted", target.filename().string()));
			m_selected.clear();
			bench.RefreshFiles();
		});
	}

	fs::path m_selected;
	Task m_task = Task::None;
	std::string m_name;
};

} // namespace

void AddFilePanels(Workbench &bench, PanelList &out) { out.push_back(std::make_unique<ExplorerPanel>(bench)); }

} // namespace voxelia::studio
