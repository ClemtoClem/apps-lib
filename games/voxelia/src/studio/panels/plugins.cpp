// Voxelia Studio — plugins : liste, activation, fichiers ; dossier surveillé en arrière-plan.
#include <ui/i18n.hpp>

#include "voxelia/studio/panels.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

namespace {

class PluginsPanel final : public Panel {
public:
	explicit PluginsPanel(Workbench &b) : Panel(b, {"plugins", "ui.menu.plugins", MI::EXTENSION}) {}
	~PluginsPanel() override { m_watcher.Wait(); }

	void Update(float) override {
		if (!m_watcher.Update(bench.worker, bench.app.opt.plugins, bench.app.PluginChoice(), sdl3::GetTicksMS()))
			return;
		bench.RefreshFiles();
		if (std::string message = ApplyPluginsSnapshot(bench.app, *m_watcher.Latest()); !message.empty())
			bench.SetStatus(std::move(message));
	}
	void Present(const sdl3::FRect &area, float dt) override {
		if (const auto request = PresentPlugins(Host(), area, m_state, bench.app, m_watcher, dt))
			bench.openFile(request->file, 0, 0);
		if (std::exchange(m_state.createPlugin, false))
			bench.newPlugin();
	}

private:
	PluginWatcher m_watcher;
	PluginsPanelState m_state;
};

} // namespace

void AddPluginPanels(Workbench &bench, PanelList &out) { out.push_back(std::make_unique<PluginsPanel>(bench)); }

} // namespace voxelia::studio
