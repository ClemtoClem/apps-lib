// Voxelia Studio — panneaux du personnage : bibliothèque, contenu, vue 3D, corps, propriétés, animation.
#include <cmath>

#include <ui/i18n.hpp>

#include "voxelia/studio/avatar_workshop.hpp"
#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

namespace {

/// Tous partagent le même document : le personnage du joueur.
template <typename Base> class AvatarPanel : public Base {
public:
	using Base::Base;
	bool HasDocument() const override { return this->bench.avatar->Opened(); }
	bool Dirty() const override { return HasDocument() && Doc().Dirty(); }
	bool Marked() const override { return this->About().id == "avatar_view" && Dirty(); }
	bool CanUndo() const override { return HasDocument() && Doc().CanUndo(); }
	bool CanRedo() const override { return HasDocument() && Doc().CanRedo(); }
	void Save() override { Doc().Do([this] { (void)Doc().Apply(this->bench.app); }); }
	void Undo() override { Doc().Do([this] { Doc().Undo(); }); }
	void Redo() override { Doc().Do([this] { Doc().Redo(); }); }
	std::string Where() const override { return this->bench.avatar->Where(); }

protected:
	avatar::AvatarStudio &Doc() const { return this->bench.avatar->Doc(); }
};

class AvatarFormPanel final : public AvatarPanel<FormPanel> {
public:
	using Draw = void (AvatarWorkshop::*)(ui::Form &);
	AvatarFormPanel(Workbench &b, Info info, Draw draw) : AvatarPanel(b, std::move(info)), m_draw(draw) {}

protected:
	void Describe(ui::Form &f) override { ((*bench.avatar).*m_draw)(f); }

private:
	Draw m_draw;
};

/// Morphologie, visage, vêtements du catalogue, couleurs, voxels et garde-robe ; répond des changements non validés.
class AvatarBodyPanel final : public AvatarPanel<BuilderPanel> {
public:
	explicit AvatarBodyPanel(Workbench &b) : AvatarPanel(b, {"avatar_body", "studio.avatar.panel.body", MI::FACE}) {}
	std::vector<std::string> Unsaved() const override { return Dirty() ? std::vector{std::string(ui::Tr("studio.workspace.avatar"))} : std::vector<std::string>{}; }
	void SaveAll() override {
		if (Dirty()) // tout de suite : le Studio se ferme peut-être
			(void)Doc().Apply(bench.app);
	}

	void Present(const sdl3::FRect &area, float dt) override {
		m_width = std::round(area.w / 20.f) * 20.f; // par paliers : pas de reconstruction à chaque pixel
		BuilderPanel::Present(area, dt);
	}

protected:
	uint64_t Key() const override { return HasDocument() ? ui::Signature{}.Add(Doc().Revision()).Add(m_width).value : 0; }
	ui::WidgetBuilder Build() override { return HasDocument() ? avatar::BuildAvatarInspector(bench.app, m_width) : ui::Column(); }

private:
	float m_width = 460.f;
};

} // namespace

void AddAvatarPanels(Workbench &bench, PanelList &out) {
	const auto form = [&](std::string id, std::string title, MI icon, AvatarFormPanel::Draw draw) { out.push_back(std::make_unique<AvatarFormPanel>(bench, Panel::Info{std::move(id), std::move(title), icon, false}, draw)); };
	form("avatar_library", "studio.avatar.panel.library", MI::CHECKROOM, &AvatarWorkshop::Library);
	form("avatar_parts", "studio.avatar.panel.parts", MI::ACCOUNT_TREE, &AvatarWorkshop::Parts);
	form("avatar_view", "studio.workspace.avatar", MI::PERSON, &AvatarWorkshop::View);
	form("avatar_piece", "studio.avatar.panel.piece", MI::TUNE, &AvatarWorkshop::Properties);
	form("avatar_timeline", "studio.avatar.panel.timeline", MI::ANIMATION, &AvatarWorkshop::Timeline);
	out.push_back(std::make_unique<AvatarBodyPanel>(bench));
	bench.avatar->revealPiece = [b = &bench] { b->revealPanel("avatar_piece"); };
	bench.avatar->paintImage = [b = &bench](const fs::path &file, const std::string &name) {
		if (b->models->OpenImage(file, name))
			b->showPanel("paint");
	};
}

} // namespace voxelia::studio
