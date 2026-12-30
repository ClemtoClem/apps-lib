#include "ui/dock_view.hpp"

#include <algorithm>

namespace ui {

void DockView::Reset(const DockState &state) {
	layout.Apply(state, catalog);
	const auto ratio = [&](Side side, float fallback) {
		const float stored = state.regions[size_t(side)].size;
		return stored >= 100.f && stored <= 900.f ? stored / 1000.f : fallback;
	};
	left = ratio(Side::Left, left);
	right = ratio(Side::Right, right);
	bottom = ratio(Side::Bottom, bottom);
	m_changed = true;
}

void DockView::Move(std::string_view id, Side to) {
	const Side from = layout.Find(id);
	if (from == Side::Count || from == to)
		return;
	std::vector<DockTab> source = layout.Tabs(from), target = layout.Tabs(to);
	const auto it = std::ranges::find(source, id, &DockTab::id);
	if (from == Side::Center && source.size() == 1) // le centre garde toujours un onglet
		return;
	target.push_back(std::move(*it));
	const std::string moved = target.back().id;
	source.erase(it);
	layout.SetTabs(from, std::move(source));
	layout.SetTabs(to, std::move(target));
	if (layout.Tabs(from).empty() && from != Side::Center)
		layout.Show(from, false);
	layout.Show(to, true);
	layout.Activate(to, moved);
	m_changed = true;
}

bool DockView::Reveal(std::string_view id) {
	const Side side = layout.Find(id);
	if (side == Side::Count)
		return false;
	if (!Shown(id)) {
		layout.Show(side, true);
		layout.Activate(side, id);
		m_changed = true;
	}
	return true;
}

bool DockView::Shown(std::string_view id) const {
	const Side side = layout.Find(id);
	return side != Side::Count && layout.Visible(side) && layout.Active(side) == id;
}

void DockView::Toggle(std::string_view id) {
	const Side side = layout.Find(id);
	if (side == Side::Count)
		return;
	if (!Shown(id)) {
		(void)Reveal(id);
	} else if (side != Side::Center) {
		layout.Show(side, false);
		m_changed = true;
	}
}

WidgetBuilder DockView::Region(Side side, const std::function<WidgetBuilder(std::string_view)> &panel) {
	const std::string active(layout.Active(side));
	WidgetBuilder strip = Row().Class("dock-tabs").Gap(1.f).Padding(math::Sides{4.f, 2.f, 4.f, 0.f}).AlignItems(Align::End);
	for (const DockTab &t : layout.Tabs(side))
		strip.Child(ToggleButton(t.title)
						.Id("dock.tab." + t.id)
						.Class("docktab")
						.Icon(t.icon)
						.Selected(t.id == active)
						.Height(26.f)
						.FontSize(12.f)
						.Shrink(1.f)
						.Draggable(t.id)
						.OnClick([this, side, id = t.id] {
							layout.Activate(side, id);
							m_changed = true;
						}));
	strip.Child(Spacer());
	return Column()
		.Grow()
		.OverflowX(Overflow::Hidden)
		.OverflowY(Overflow::Hidden)
		.DropTarget([this, side](const std::string &payload) { Move(payload, side); })
		.Children({std::move(strip), Box().Class("dock-body").Grow().OverflowX(Overflow::Hidden).OverflowY(Overflow::Hidden).Child(active.empty() ? Box() : panel(active).Grow())});
}

WidgetBuilder DockView::Build(const std::function<WidgetBuilder(std::string_view)> &panel) {
	const auto split = [](const char *id, FlexDirection direction, float &ratio, WidgetBuilder a, WidgetBuilder b) {
		return Splitter().Id(id).FlexDirection(direction).Bind(ratio).Grow().Children({std::move(a), std::move(b)});
	};
	WidgetBuilder area = Region(Side::Center, panel);
	if (layout.Visible(Side::Bottom))
		area = split("dock.split.bottom", FlexDirection::Column, bottom, std::move(area), Region(Side::Bottom, panel));
	if (layout.Visible(Side::Right))
		area = split("dock.split.right", FlexDirection::Row, right, std::move(area), Region(Side::Right, panel));
	if (layout.Visible(Side::Left))
		area = split("dock.split.left", FlexDirection::Row, left, Region(Side::Left, panel), std::move(area));
	return area;
}

bool DockView::Load(const std::filesystem::path &file, int version) {
	std::vector<DockWorkspace> one = {MakeDockWorkspace("main", "main", 0, {}, layout.Capture())};
	std::string active = "main";
	if (!LoadDockWorkspaces(file, one, active, version))
		return false;
	// Onglets apparus depuis : ajoutés au centre plutôt que perdus.
	DockState merged = one.front().layout;
	for (const DockTab &t : catalog)
		if (std::ranges::none_of(merged.regions, [&](const DockRegionState &r) { return std::ranges::contains(r.tabs, t.id); }))
			merged.regions[1].tabs.push_back(t.id);
	Reset(merged);
	return true;
}

bool DockView::Save(const std::filesystem::path &file, int version) const {
	DockState s = layout.Capture();
	s.regions[0].size = left * 1000.f;
	s.regions[2].size = right * 1000.f;
	s.regions[3].size = bottom * 1000.f;
	const std::vector<DockWorkspace> one = {MakeDockWorkspace("main", "main", 0, {}, std::move(s))};
	return SaveDockWorkspaces(file, one, "main", version);
}

} // namespace ui
