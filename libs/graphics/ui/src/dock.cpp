#include "ui/dock.hpp"

#include <algorithm>

#include "ui/ui.hpp"

#include <dataio/json.hpp>

namespace ui {

namespace {
constexpr float kSplitter = 8.f; // épaisseur des séparateurs (bordures doubles)
constexpr float kTabBarH = 30.f; // hauteur des barres d'onglets
constexpr float kStrip = 24.f;   // épaisseur d'une région repliée (bande de ré-expansion)
constexpr float kMinRegion = 120.f;

/// Séparateur : bande du fond du thème + deux filets = « bordure double ».
void DrawSplitter(sdl3::Canvas &c, const sdl3::FRect &r, bool horizontal, sdl3::Color line, sdl3::Color back) {
	c.FillRect(r, back);
	if (horizontal) {
		c.FillRect({r.x, r.y + 2, r.w, 1}, line);
		c.FillRect({r.x, r.y + 5, r.w, 1}, line);
	} else {
		c.FillRect({r.x + 2, r.y, 1, r.h}, line);
		c.FillRect({r.x + 5, r.y, 1, r.h}, line);
	}
}
} // namespace

void DockLayout::SetTabs(Side side, std::vector<DockTab> tabs) {
	Region &r = RegionOf(side);
	r.tabs = std::move(tabs);
	if (r.active < 0 || size_t(r.active) >= r.tabs.size())
		r.active = r.tabs.empty() ? -1 : 0;
}

const std::vector<DockTab> &DockLayout::Tabs(Side side) const { return RegionOf(side).tabs; }

DockState DockLayout::Capture() const {
	DockState out;
	for (size_t i = 0; i < 4; ++i) {
		const Region &r = m_regions[i];
		DockRegionState &o = out.regions[i];
		for (const DockTab &t : r.tabs)
			o.tabs.push_back(t.id);
		o.active = std::string(Active(Side(i)));
		o.visible = r.visible;
		o.size = r.size;
	}
	return out;
}

void DockLayout::Apply(const DockState &state, std::span<const DockTab> catalog) {
	for (size_t i = 0; i < 4; ++i) {
		const DockRegionState &src = state.regions[i];
		Region &r = m_regions[i];
		r.tabs.clear();
		for (const std::string &id : src.tabs)
			for (const DockTab &t : catalog)
				if (t.id == id) {
					r.tabs.push_back(t);
					break;
				}
		r.active = r.tabs.empty() ? -1 : 0;
		Activate(Side(i), src.active);
		r.visible = src.visible;
		r.size = std::max(kMinRegion, src.size);
	}
	m_dragIndex = -1;
	m_dragSplitter = -1;
}

DockLayout::Side DockLayout::Find(std::string_view id) const {
	for (size_t i = 0; i < 4; ++i)
		for (const DockTab &t : m_regions[i].tabs)
			if (t.id == id)
				return Side(i);
	return Side::Count;
}

void DockLayout::Activate(Side side, std::string_view id) {
	Region &r = RegionOf(side);
	for (int i = 0; i < int(r.tabs.size()); ++i)
		if (r.tabs[size_t(i)].id == id) {
			r.active = i;
			return;
		}
}

std::string_view DockLayout::Active(Side side) const {
	const Region &r = RegionOf(side);
	return r.active >= 0 && size_t(r.active) < r.tabs.size() ? std::string_view(r.tabs[size_t(r.active)].id) : std::string_view{};
}

void DockLayout::Show(Side side, bool visible) { RegionOf(side).visible = visible; }
bool DockLayout::Visible(Side side) const { return RegionOf(side).visible; }
void DockLayout::SetSize(Side side, float size) { RegionOf(side).size = std::max(kMinRegion, size); }
float DockLayout::Size(Side side) const { return RegionOf(side).size; }

void DockLayout::Draw(Context &ctx, const sdl3::FRect &area, std::function<void(Side, const sdl3::FRect &, std::string_view)> content) {
	sdl3::Canvas &c = ctx.Canvas();
	const Theme &th = ctx.Style();

	// ── 0. Redimensionnement en cours (avant le calcul des rectangles) ─────
	if (m_dragSplitter >= 0) {
		if (ctx.MouseDown(sdl3::MouseButton::Left)) {
			if (m_dragSplitter == 0)
				RegionOf(Side::Left).size = std::clamp(ctx.MouseX() - area.x, kMinRegion, area.w - RegionOf(Side::Right).size - 2 * kMinRegion);
			else if (m_dragSplitter == 1)
				RegionOf(Side::Right).size = std::clamp(area.Right() - ctx.MouseX(), kMinRegion, area.w - RegionOf(Side::Left).size - 2 * kMinRegion);
			else
				RegionOf(Side::Bottom).size = std::clamp(area.Bottom() - ctx.MouseY(), kMinRegion, area.h - 2 * kMinRegion);
		} else {
			m_dragSplitter = -1;
		}
	}

	// ── 1. Rectangles des régions ───────────────────────────────────────────
	const float lw = RegionOf(Side::Left).visible ? RegionOf(Side::Left).size : kStrip;
	const float rw = RegionOf(Side::Right).visible ? RegionOf(Side::Right).size : kStrip;
	const float bh = RegionOf(Side::Bottom).visible ? RegionOf(Side::Bottom).size : kStrip;
	const float topH = area.h - bh - kSplitter;

	sdl3::FRect left{area.x, area.y, lw, topH};
	sdl3::FRect right{area.Right() - rw, area.y, rw, topH};
	sdl3::FRect center{left.Right() + kSplitter, area.y, right.x - left.Right() - kSplitter * 2, topH};
	sdl3::FRect bottom{area.x, area.y + topH + kSplitter, area.w, bh};

	sdl3::FRect split[3] = {
		{left.Right(), area.y, kSplitter, topH},		 // 0 gauche|centre
		{right.x - kSplitter, area.y, kSplitter, topH}, // 1 centre|droite
		{area.x, area.y + topH, area.w, kSplitter},	 // 2 centre|bas
	};
	sdl3::FRect bars[4] = {
		{left.x, left.y, left.w, kTabBarH},
		{center.x, center.y, center.w, kTabBarH},
		{right.x, right.y, right.w, kTabBarH},
		{bottom.x, bottom.y, bottom.w, kTabBarH},
	};

	// ── 2. Nouvelles pressions sur un séparateur ────────────────────────────
	if (m_dragSplitter < 0 && m_dragIndex < 0) {
		for (int i = 0; i < 3; ++i)
			if (split[i].Contains(ctx.MouseX(), ctx.MouseY()) && ctx.MousePressed(sdl3::MouseButton::Left))
				m_dragSplitter = i;
	}

	for (int i = 0; i < 3; ++i)
		if (m_dragSplitter == i || (m_dragSplitter < 0 && m_dragIndex < 0 && ctx.MouseOver(split[i])))
			ctx.SetCursor(i == 2 ? sdl3::SystemCursor::SIZE_NS : sdl3::SystemCursor::SIZE_EW, m_dragSplitter == i);

	// ── 3. Dépôt d'un onglet glissé (au relâchement) ────────────────────────
	if (m_dragIndex >= 0 && !ctx.MouseDown(sdl3::MouseButton::Left)) {
		Side target = Side::Count;
		for (int i = 0; i < 4; ++i)
			if (bars[i].Contains(ctx.MouseX(), ctx.MouseY())) {
				target = Side(i);
				break;
			}
		if (target != Side::Count && target != m_dragFrom) {
			Region &from = RegionOf(m_dragFrom);
			if (size_t(m_dragIndex) < from.tabs.size()) {
				DockTab tab = std::move(from.tabs[size_t(m_dragIndex)]);
				from.tabs.erase(from.tabs.begin() + m_dragIndex);
				if (from.active == m_dragIndex)
					from.active = from.tabs.empty() ? -1 : std::min<int>(from.active, int(from.tabs.size()) - 1);
				else if (from.active > m_dragIndex)
					--from.active;
				Region &to = RegionOf(target);
				to.tabs.push_back(std::move(tab));
				to.active = int(to.tabs.size()) - 1;
			}
		}
		m_dragIndex = -1;
	}

	// ── 4. Dessin ───────────────────────────────────────────────────────────
	for (int i = 0; i < 3; ++i)
		DrawSplitter(c, split[i], i == 2, th.panelBorder, th.background);

	auto drawRegion = [&](Side side, const sdl3::FRect &r, const sdl3::FRect &bar, bool collapsible) {
		Region &reg = RegionOf(side);
		c.FillRect(r, th.panel);
		c.StrokeRect(r, th.panelBorder);

		if (!reg.visible) {
			const bool hover = ctx.MouseIn(r);
			if (hover)
				ctx.SetCursor(sdl3::SystemCursor::POINTER);
			c.FillRect(r, hover ? th.widgetHover : th.widget);
			const char32_t icon = side == Side::Left ? icons::Codepoint(icons::MaterialIcons::CHEVRON_RIGHT) : side == Side::Right ? icons::Codepoint(icons::MaterialIcons::CHEVRON_LEFT) : icons::Codepoint(icons::MaterialIcons::ARROW_DROP_UP);
			c.Icon(r, icon, th.textDim, 18);
			if (hover && ctx.MousePressed(sdl3::MouseButton::Left))
				reg.visible = true;
			return;
		}

		// Zone des onglets : la barre moins le bouton de réduction (jamais recouvert). Trop
		// étroite pour tous les onglets : barre de défilement fine *sous* les onglets, la barre
		// de titre de la région grandissant d'autant (le contenu commence dessous).
		constexpr float kCollapseW = 30.f, kStripBarH = 8.f;
		const sdl3::FRect strip{bar.x, bar.y, std::max(0.f, bar.w - (collapsible ? kCollapseW : 0.f)), kTabBarH};
		std::vector<float> widths(reg.tabs.size());
		float total = 8.f;
		for (size_t i = 0; i < reg.tabs.size(); ++i) {
			const DockTab &t = reg.tabs[i];
			widths[i] = c.MeasureText(t.title, 13) + (t.icon ? 26 : 18) + (t.dirty ? 12 : 0) + (t.closable ? 22 : 0);
			total += widths[i] + 2.f;
		}
		const bool overflow = total > strip.w + 0.5f;
		const float maxScroll = overflow ? total - strip.w : 0.f;
		const float barH = kTabBarH + (overflow ? kStripBarH : 0.f);
		const sdl3::FRect fullBar{bar.x, bar.y, bar.w, barH};
		// Onglet actif nouvellement choisi (clic, activation par l'application) : amené en vue.
		if (overflow && reg.active >= 0 && reg.active != reg.revealed && size_t(reg.active) < widths.size()) {
			float x0 = 4.f;
			for (int i = 0; i < reg.active; ++i)
				x0 += widths[size_t(i)] + 2.f;
			const float x1 = x0 + widths[size_t(reg.active)];
			if (x0 < reg.scrollX)
				reg.scrollX = x0 - 4.f;
			else if (x1 > reg.scrollX + strip.w)
				reg.scrollX = x1 - strip.w + 4.f;
		}
		reg.revealed = reg.active;
		if (overflow && ctx.MouseIn(strip)) { // molette sur les onglets : défilement horizontal
			const float wheel = ctx.WheelX() != 0.f ? ctx.WheelX() : ctx.WheelY();
			reg.scrollX -= wheel * 48.f;
		}
		reg.scrollX = std::clamp(reg.scrollX, 0.f, maxScroll);

		c.FillRect(fullBar, th.title);
		c.PushClip(strip);
		float tx = strip.x + 4 - reg.scrollX;
		for (int i = 0; i < int(reg.tabs.size()); ++i) {
			const DockTab &t = reg.tabs[size_t(i)];
			const float w = widths[size_t(i)];
			const sdl3::FRect tr{tx, bar.y + 3, w, kTabBarH - 6};
			tx += w + 2;
			if (tr.Right() < strip.x || tr.x > strip.Right())
				continue; // hors de la zone visible
			const bool active = i == reg.active;
			const bool hover = ctx.MouseIn(tr) && ctx.MouseIn(strip);
			if (hover)
				ctx.SetCursor(sdl3::SystemCursor::POINTER);
			if (active || hover)
				c.FillRoundRect(tr, 4, active ? th.widget : th.widgetHover);
			if (t.icon)
				c.Icon({tr.x + 6, tr.y, 16, tr.h}, t.icon, active ? th.accent : th.textDim, 15);
			// Titre teinté à la couleur d'avertissement du thème si le document n'est pas enregistré.
			const sdl3::Color titleColor = t.dirty ? th.warning : (active ? th.text : th.textDim);
			c.Text(tr.x + (t.icon ? 24 : 8), tr.y + (tr.h - c.LineHeight(13)) * 0.5f, t.title, titleColor, 13);
			const sdl3::FRect close{tr.Right() - 20, tr.y + 3, 17, tr.h - 6};
			if (t.closable) {
				const bool closeHover = hover && ctx.MouseIn(close);
				if (closeHover)
					c.FillRoundRect(close, 3, th.widgetActive);
				c.Icon(close, icons::Codepoint(icons::MaterialIcons::CLOSE), closeHover ? th.text : th.textDim, 14);
			}
			if (t.dirty) // point « non enregistré »
				c.FillCircle(tr.Right() - (t.closable ? 32 : 12), tr.y + tr.h / 2, 3, th.warning);
			if (active)
				c.FillRect({tr.x, tr.Bottom() - 1, tr.w, 2}, th.accent);
			if (hover && ctx.MousePressed(sdl3::MouseButton::Left)) {
				if (t.closable && ctx.MouseIn(close)) // fermeture demandée (traitée après Draw)
					m_closeRequested = t.id;
				else {
					reg.active = i;
					reg.revealed = i; // cliqué : déjà visible, pas de saut
					if (m_dragIndex < 0) {
						m_dragFrom = side;
						m_dragIndex = i;
					}
				}
			}
		}
		c.PopClip();
		if (overflow) { // barre de défilement sous les onglets (dessin et saisie communs)
			ScrollbarOptions bar8;
			bar8.thickness = kStripBarH;
			bar8.arrows = false;
			bar8.minThumb = 24.f;
			ctx.PushId(uint64_t(side) + 0xD0C);
			ctx.ScrollbarH("##tabs", {strip.x + 2.f, bar.y + kTabBarH, strip.w - 4.f, kStripBarH - 1.f}, reg.scrollX, total, strip.w, bar8);
			ctx.PopId();
		}
		if (collapsible) {
			const sdl3::FRect bt{bar.Right() - 26, bar.y + 3, 22, kTabBarH - 6};
			c.FillRect({bt.x - 3.f, bar.y + 5.f, 1.f, kTabBarH - 10.f}, th.panelBorder); // séparation onglets | bouton
			const bool hover = ctx.MouseIn(bt);
			if (hover)
				ctx.SetCursor(sdl3::SystemCursor::POINTER);
			c.FillRoundRect(bt, 4, hover ? th.widgetHover : th.title);
			const char32_t icon = side == Side::Left ? icons::Codepoint(icons::MaterialIcons::CHEVRON_LEFT) : side == Side::Right ? icons::Codepoint(icons::MaterialIcons::CHEVRON_RIGHT) : icons::Codepoint(icons::MaterialIcons::EXPAND_MORE);
			c.Icon(bt, icon, hover ? th.text : th.textDim, 16);
			if (hover && ctx.MousePressed(sdl3::MouseButton::Left))
				reg.visible = false;
		}
		if (content) {
			const sdl3::FRect body{r.x + 1, fullBar.Bottom() + 1, r.w - 2, std::max(0.f, r.h - barH - 2)};
			content(side, body, Active(side));
		}
	};

	drawRegion(Side::Left, left, bars[0], true);
	drawRegion(Side::Center, center, bars[1], false);
	drawRegion(Side::Right, right, bars[2], true);
	drawRegion(Side::Bottom, bottom, bars[3], true);

	// ── Fantôme de l'onglet en cours de glissement ──────────────────────────
	if (m_dragIndex >= 0 && ctx.MouseDown(sdl3::MouseButton::Left)) {
		const Region &from = RegionOf(m_dragFrom);
		if (size_t(m_dragIndex) < from.tabs.size()) {
			const std::string label = from.tabs[size_t(m_dragIndex)].title;
			const float w = c.MeasureText(label, 13) + 20;
			const sdl3::FRect g{ctx.MouseX() + 8, ctx.MouseY() + 8, w, kTabBarH - 6};
			// Encore sur son onglet : simple clic. Ailleurs : un dépôt n'est possible que sur une barre d'onglets.
			if (!bars[size_t(m_dragFrom)].Contains(ctx.MouseX(), ctx.MouseY()))
				ctx.SetCursor(std::ranges::any_of(bars, [&](const sdl3::FRect &b) { return b.Contains(ctx.MouseX(), ctx.MouseY()); }) ? sdl3::SystemCursor::MOVE : sdl3::SystemCursor::NOT_ALLOWED, true);
			c.FillRoundRect(g, 4, sdl3::WithAlpha(th.widgetActive, 235));
			c.StrokeRoundRect(g, 4, th.accent);
			c.Text(g.x + 10, g.y + (g.h - c.LineHeight(13)) * 0.5f, label, th.text, 13);
		}
	}
}

// ── Espaces de travail (dispositions enregistrées en JSON) ─────────────────────

DockRegionState DockRegion(std::vector<std::string> tabs, std::string active, float size, bool visible) {
	return {std::move(tabs), std::move(active), visible, size};
}

DockWorkspace MakeDockWorkspace(std::string id, std::string title, char32_t icon, std::string tooltip, DockState layout) {
	return {std::move(id), std::move(title), icon, std::move(tooltip), layout, layout};
}

namespace {

dataio::NodePtr ToJson(const DockState &state) {
	dataio::NodePtr regions = dataio::Node::MakeArray();
	for (const DockRegionState &r : state.regions) {
		dataio::NodePtr tabs = dataio::Node::MakeArray();
		for (const std::string &t : r.tabs)
			tabs->Push(dataio::Node::MakeString(t));
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("tabs", std::move(tabs));
		o->Set("active", dataio::Node::MakeString(r.active));
		o->Set("visible", dataio::Node::MakeBool(r.visible));
		o->Set("size", dataio::Node::MakeFloat(double(r.size)));
		regions->Push(std::move(o));
	}
	return regions;
}

bool FromJson(const dataio::NodePtr &regions, DockState &out) {
	if (!regions->IsArray() || regions->Size() != out.regions.size())
		return false;
	for (size_t i = 0; i < out.regions.size(); ++i) {
		const dataio::NodePtr &o = (*regions)[i];
		DockRegionState r;
		for (const dataio::NodePtr &t : (*o)["tabs"]->AsArray())
			r.tabs.emplace_back(t->AsString());
		r.active = std::string((*o)["active"]->AsString());
		r.visible = (*o)["visible"]->AsBool(true);
		r.size = (*o)["size"]->AsFloat(280.f);
		out.regions[i] = std::move(r);
	}
	return true;
}

} // namespace

bool LoadDockWorkspaces(const std::filesystem::path &file, std::vector<DockWorkspace> &workspaces, std::string &active, int version) {
	auto json = dataio::LoadJsonFile(file.string());
	if (!json)
		return false;
	const dataio::NodePtr &root = json.Value();
	if ((*root)["version"]->AsInt(1) < version) // dispositions d'une version antérieure : défauts
		return false;
	if (const std::string_view a = (*root)["active"]->AsString(); !a.empty())
		active = std::string(a);
	for (const dataio::NodePtr &w : (*root)["workspaces"]->AsArray()) {
		const std::string_view id = (*w)["id"]->AsString();
		for (DockWorkspace &ws : workspaces)
			if (ws.id == id) {
				DockState state;
				if (FromJson((*w)["regions"], state))
					ws.layout = std::move(state);
			}
	}
	return true;
}

bool SaveDockWorkspaces(const std::filesystem::path &file, const std::vector<DockWorkspace> &workspaces, std::string_view active, int version) {
	dataio::NodePtr list = dataio::Node::MakeArray();
	for (const DockWorkspace &ws : workspaces) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("id", dataio::Node::MakeString(ws.id));
		o->Set("regions", ToJson(ws.layout));
		list->Push(std::move(o));
	}
	dataio::NodePtr root = dataio::Node::MakeObject();
	root->Set("version", dataio::Node::MakeInt(int64_t(version)));
	root->Set("active", dataio::Node::MakeString(std::string(active)));
	root->Set("workspaces", std::move(list));
	std::error_code ec;
	std::filesystem::create_directories(file.parent_path(), ec);
	return dataio::SaveJsonFile(file.string(), root);
}

} // namespace ui
