// Palette de commandes (command_palette.hpp).
#include "ui/command_palette.hpp"

#include <algorithm>

#include <core/string.hpp>

#include "ui/icons.hpp"
#include "ui/ui.hpp"

namespace ui {

int FuzzyScore(std::string_view original, std::string_view searched) {
	if (searched.empty())
		return 0;
	const auto lower = [](std::string_view s) { return std::string(String(std::string(s)).ToLower()); };
	const std::string text = lower(original), query = lower(searched);
	if (const size_t at = text.find(query); at != std::string::npos)
		return 1000 - int(std::min<size_t>(at, 400)) - int(std::min<size_t>(text.size(), 200));
	size_t found = 0, last = 0;
	int gaps = 0;
	for (size_t i = 0; i < text.size() && found < query.size(); ++i)
		if (text[i] == query[found]) {
			gaps += found ? int(i - last - 1) : 0;
			last = i;
			++found;
		}
	return found == query.size() ? std::max(1, 300 - gaps * 4) : -1;
}

void CommandPalette::Open(std::vector<Entry> entries) {
	m_entries = std::move(entries);
	m_query.clear();
	m_open = true;
	Filter();
}

void CommandPalette::Close() {
	m_open = false;
	m_entries.clear();
	m_matches.clear();
	++m_version;
}

void CommandPalette::SetQuery(std::string query) {
	m_query = std::move(query);
	Filter();
}

void CommandPalette::Filter() {
	std::vector<std::pair<int, size_t>> found;
	for (size_t i = 0; i < m_entries.size(); ++i)
		if (const int score = FuzzyScore(m_entries[i].title, m_query); score >= 0)
			found.emplace_back(score, i);
	std::ranges::stable_sort(found, std::greater{}, &std::pair<int, size_t>::first);
	m_matches.clear();
	for (const auto &[_, i] : found)
		m_matches.push_back(i);
	m_selected = 0;
	++m_version;
}

bool CommandPalette::Choose(size_t rank) {
	if (rank >= m_matches.size() || !Match(rank).enabled)
		return false;
	m_chosen = Match(rank).run;
	Close();
	return true;
}

WidgetBuilder CommandPalette::Build(const Theme &theme, float width, float height, std::string_view placeholder, std::string_view empty) {
	const char32_t search = icons::Codepoint(icons::MaterialIcons::SEARCH);
	CellGridOptions grid;
	grid.count = m_matches.size();
	grid.cellHeight = 32.f;
	grid.gap = 0.f;
	grid.paint = [this, th = theme](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
		if (i >= m_matches.size())
			return;
		const Entry &e = Match(i);
		if (hovered || i == m_selected)
			c.FillRoundRect(r, 6, i == m_selected ? sdl3::WithAlpha(th.accent, 80) : th.widgetHover);
		const Color color = e.enabled ? th.text : th.textDim;
		if (e.icon)
			c.Icon({r.x + 10, r.y + 7, 18, 18}, e.icon, color, 17);
		const float detail = std::min(c.MeasureText(e.detail, 12), r.w * 0.5f);
		c.Text(r.x + 38, r.y + 7, c.Ellipsize(e.title, r.w - detail - 62, 14), color, 14);
		c.Text(r.Right() - detail - 12, r.y + 9, c.Ellipsize(e.detail, detail + 2, 12), th.textDim, 12);
	};
	grid.onClick = [this](size_t i, const PointerEvent &) { (void)Choose(i); };
	const float w = std::min(680.f, width - 40.f), h = std::min(440.f, height - 120.f);
	WidgetBuilder box = Column().Id("palette").Class("palette").Width(w).Height(h).Gap(8.f).Padding(10.f).Children({
		LineEdit().Icon(search).Id("palette.query").Bind(m_query).AutoFocus().Height(34.f).Shrink(0.f).Placeholder(placeholder)
			.OnEdited([this] { Filter(); })
			.OnSubmit([this] { (void)Choose(m_selected); })
			.OnKeyEvent([this](const KeyEvent &e) {
				if (e.kind == KeyEvent::Kind::Up)
					return;
				if (e.keycode == SDLK_ESCAPE)
					Close();
				else if (e.keycode == SDLK_DOWN && m_selected + 1 < m_matches.size())
					++m_selected;
				else if (e.keycode == SDLK_UP && m_selected > 0)
					--m_selected;
			}),
		m_matches.empty() ? Column().Grow().Justify(Justify::Center).Child(EmptyState(search, empty))
						  : Scroll().Id("palette.list").Grow().MinHeight(0.f).Child(CellGrid(std::move(grid))),
	});
	return Box().Display(Display::Stack).Width(Length::Pct(100.f)).Height(Length::Pct(100.f)).Children({
		Box().Id("palette.scrim").Class("scrim").Width(Length::Pct(100.f)).Height(Length::Pct(100.f)).OnClick([this] { Close(); }),
		Column().Width(Length::Pct(100.f)).Padding(math::Sides{0.f, 60.f, 0.f, 0.f}).AlignItems(Align::Center).PassThrough().Child(std::move(box)),
	});
}

} // namespace ui
