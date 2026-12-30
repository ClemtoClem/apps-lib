// Calque 2D du sandbox : dessin (mode Jeu et Vue 2D), édition à la souris, outils, propriétés.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>

#include <sdl3/render/image.hpp>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

sdl3::Color Ink(const modeling::Color &c) {
	const auto byte = [](float v) { return uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
	return sdl3::Rgba(byte(c.r), byte(c.g), byte(c.b), byte(c.a));
}

/// Mesure d'un texte par la police du canvas (sélection au point des textes).
float Measure(std::string_view text, float size, void *canvas) { return static_cast<sdl3::Canvas *>(canvas)->MeasureText(text, size); }

/// Rectangle d'écran d'une boîte du repère de référence.
sdl3::FRect ScreenRect(const Box2D &b, const OverlayView &v) {
	const math::FVector2 a = v.ToScreen(b.min), z = v.ToScreen(b.max);
	return {a.x, a.y, z.x - a.x, z.y - a.y};
}

/// Point de la poignée de redimensionnement (coin bas-droit, bout d'une ligne).
math::FVector2 HandleOf(const Item2D &i, const Box2D &box) {
	if (i.shape == Shape2D::Line)
		return i.position + i.size;
	return box.max;
}

/// Accroche le déplacement d'un élément aux bords et centres des autres éléments et de
/// l'écran de référence. Rend la position corrigée et pose `guideX`/`guideY` (−1e30 : aucun).
math::FVector2 AlignSnap(const Layer2D &layer, const Box2D &box, const math::FVector2 &pos, uint32_t self, float threshold,
						 float &guideX, float &guideY) {
	std::vector<float> xs = {0.f, layer.reference.x * 0.5f, layer.reference.x};
	std::vector<float> ys = {0.f, layer.reference.y * 0.5f, layer.reference.y};
	for (const Item2D &i : layer.items) {
		if (i.id == self || !i.visible)
			continue;
		const Box2D b = BoundsOf(i);
		xs.push_back(b.min.x);
		xs.push_back((b.min.x + b.max.x) * 0.5f);
		xs.push_back(b.max.x);
		ys.push_back(b.min.y);
		ys.push_back((b.min.y + b.max.y) * 0.5f);
		ys.push_back(b.max.y);
	}
	const float w = box.max.x - box.min.x, h = box.max.y - box.min.y;
	math::FVector2 result = pos;
	guideX = guideY = -1e30f;
	float best = threshold;
	for (float x : xs)
		for (float edge : {box.min.x, box.min.x + w * 0.5f, box.max.x}) {
			const float d = std::fabs(x - edge);
			if (d < best) {
				best = d;
				result.x = pos.x + (x - edge);
				guideX = x;
			}
		}
	best = threshold;
	for (float y : ys)
		for (float edge : {box.min.y, box.min.y + h * 0.5f, box.max.y}) {
			const float d = std::fabs(y - edge);
			if (d < best) {
				best = d;
				result.y = pos.y + (y - edge);
				guideY = y;
			}
		}
	return result;
}

} // namespace

// ── Dessin ───────────────────────────────────────────────────────────────────

sdl3::Texture *SandboxApp::OverlayImage(const String &file) {
	if (file.IsEmpty())
		return nullptr;
	const std::filesystem::path base = m_path.empty() ? std::filesystem::path() : std::filesystem::path(m_path).parent_path();
	const std::string path = (base / file.c_str()).string();
	auto [it, inserted] = m_images.try_emplace(path);
	if (inserted)
		if (auto tex = sdl3::ImgLoadTexture(Renderer(), String(path)); tex.IsOk())
			it->second.emplace(std::move(tex.Value()));
	return it->second ? &*it->second : nullptr;
}

void SandboxApp::DrawItem2D(const Item2D &i, const OverlayView &v) {
	sdl3::Canvas &c = Canvas();
	const float s = v.scale;
	const bool stroke = i.stroke.a > 0.f && i.strokeWidth > 0.f;
	switch (i.shape) {
	case Shape2D::Rect: {
		const sdl3::FRect r = ScreenRect(BoundsOf(i), v);
		if (i.fill.a > 0.f)
			c.FillRoundRect(r, i.cornerRadius * s, Ink(i.fill));
		if (stroke)
			c.StrokeRoundRect(r, i.cornerRadius * s, Ink(i.stroke), i.strokeWidth * s);
		break;
	}
	case Shape2D::Circle: {
		const math::FVector2 center = v.ToScreen(i.position);
		const float radius = std::abs(i.size.x) * 0.5f * s;
		if (i.fill.a > 0.f)
			c.FillCircle(center.x, center.y, radius, Ink(i.fill));
		if (stroke) {
			std::array<float, 2 * 49> ring{};
			for (size_t k = 0; k <= 48; ++k) {
				const float a = float(k) / 48.f * 2.f * math::PI;
				ring[2 * k] = center.x + std::cos(a) * radius;
				ring[2 * k + 1] = center.y + std::sin(a) * radius;
			}
			c.Polyline(ring.data(), 49, Ink(i.stroke), i.strokeWidth * s);
		}
		break;
	}
	case Shape2D::Line: {
		const math::FVector2 a = v.ToScreen(i.position), b = v.ToScreen(i.position + i.size);
		c.Line(a.x, a.y, b.x, b.y, Ink(i.stroke.a > 0.f ? i.stroke : i.fill), std::max(1.f, i.strokeWidth * s));
		break;
	}
	case Shape2D::Text: {
		const math::FVector2 p = v.ToScreen(i.position);
		c.Text(p.x, p.y, i.text, Ink(i.fill), std::max(4.f, i.fontSize * s));
		break;
	}
	case Shape2D::Image: {
		const sdl3::FRect r = ScreenRect(BoundsOf(i), v);
		if (sdl3::Texture *tex = OverlayImage(i.image))
			c.Image(*tex, r, Ink(i.fill));
		else { // fichier absent : cadre de remplacement
			c.FillRect(r, sdl3::Rgba(40, 44, 54, 160));
			c.StrokeRect(r, sdl3::Rgba(200, 200, 210, 200), 1.f);
			c.TextCentered(r, i.image.IsEmpty() ? std::string_view("image") : std::string_view(i.image), sdl3::Rgba(220, 220, 230), 12.f);
		}
		break;
	}
	}
}

void SandboxApp::DrawTilemap(const TilemapLayer &tm, const OverlayView &v) {
	if (tm.Empty())
		return;
	sdl3::Canvas &c = Canvas();
	for (int y = 0; y < tm.height; ++y)
		for (int x = 0; x < tm.width; ++x) {
			const int8_t t = tm.At(x, y);
			if (t == 0)
				continue;
			const math::FVector2 p = v.ToScreen(tm.origin + math::FVector2{float(x) * tm.tileSize, float(y) * tm.tileSize});
			c.FillRect({p.x, p.y, tm.tileSize * v.scale, tm.tileSize * v.scale}, Ink(tm.ColorOf(t)));
		}
}

void SandboxApp::DrawLayer2D(const Layer2D &layer, std::span<const Item2D> extra, const sdl3::FRect &view) {
	const OverlayView v = OverlayView::Fit(view.x, view.y, view.w, view.h, layer.reference);
	Canvas().PushClip(view);
	DrawTilemap(layer.tilemap, v); // calque de tuiles, sous les éléments
	for (const Item2D *i : layer.DrawOrder())
		if (i->visible)
			DrawItem2D(*i, v);
	for (const Item2D &i : extra) // dessins des scripts, par-dessus
		DrawItem2D(i, v);
	Canvas().PopClip();
}

// ── Vue 2D (édition) ─────────────────────────────────────────────────────────

void SandboxApp::DrawOverlayEditor(const sdl3::FRect &area) {
	ui::Context &u = Ui();
	sdl3::Canvas &c = Canvas();
	const ui::Theme &th = u.Style();
	Editor &ed = m_editor;
	Layer2D &layer = ed.Doc().Overlay();
	// Fond : la scène 3D, rendue aux proportions de l'écran de référence.
	c.FillRect(area, th.background);
	const sdl3::FRect inner{area.x + 16.f, area.y + 16.f, area.w - 32.f, area.h - 32.f};
	const OverlayView v = OverlayView::Fit(inner.x, inner.y, inner.w, inner.h, layer.reference);
	const math::FVector2 a = v.ToScreen({0.f, 0.f}), b = v.ToScreen(layer.reference);
	const sdl3::FRect frame{a.x, a.y, b.x - a.x, b.y - a.y};
	m_view = frame; // taille du rendu hors écran de l'image suivante
	m_viewShown = true;
	if (sdl3::Texture *tex = m_viewport.View())
		c.Image(*tex, frame, sdl3::Rgba(255, 255, 255, 150));
	c.PushClip(area);
	DrawTilemap(layer.tilemap, v); // calque de tuiles, sous les éléments
	for (const Item2D *i : layer.DrawOrder())
		if (i->visible)
			DrawItem2D(*i, v);
	c.StrokeRect(frame, th.accent, 1.f);
	c.Text(frame.x, frame.Bottom() + 2.f, std::format("{:.0f} × {:.0f}", layer.reference.x, layer.reference.y), th.textDim, 11.f);
	// Sélection : cadres et poignée.
	const Item2D *sel = layer.Find(m_item2D);
	if (!sel)
		m_item2D = 0;
	// Sélection multiple : cadres bleus sur les autres éléments.
	for (uint32_t id : m_items2D)
		if (const Item2D *i = layer.Find(id); i && i->id != m_item2D)
			c.StrokeRect(ScreenRect(BoundsOf(*i, Measure, &c), v), sdl3::Rgba(120, 200, 255), 1.5f);
	if (sel) {
		const Box2D box = BoundsOf(*sel, Measure, &c);
		c.StrokeRect(ScreenRect(box, v), sdl3::Rgba(255, 210, 80), 1.5f);
		const math::FVector2 h = v.ToScreen(HandleOf(*sel, box));
		c.FillRect({h.x - 5.f, h.y - 5.f, 10.f, 10.f}, sdl3::Rgba(255, 210, 80));
	}
	c.PopClip();
	if (Covered())
		return; // un dialogue est devant : la scène ne bouge pas
	// Souris : appui = sélection (poignée : redimensionner), glissé = déplacer, au pixel près
	// (Maj : pas de 10). Un seul pas d'annulation par glissé, créé au premier mouvement.
	const math::FVector2 mouse = v.ToReference({u.MouseX(), u.MouseY()});
	const bool over = area.Contains(u.MouseX(), u.MouseY()) && !u.MenuOpen();
	// Peinture de tuiles : outil « terrain » actif (m_paintTerrain > 0). Clic gauche pose le
	// terrain choisi, clic droit efface. Les cellules d'un même trait fusionnent en un seul
	// pas d'annulation (Change avec fusion).
	if (m_paintTerrain > 0 && !layer.tilemap.Empty() && over &&
		(u.MouseDown(sdl3::MouseButton::Left) || u.MouseDown(sdl3::MouseButton::Right))) {
		const TilemapLayer &tm = layer.tilemap;
		const math::FVector2 rel = mouse - tm.origin;
		const int cx = int(std::floor(rel.x / tm.tileSize));
		const int cy = int(std::floor(rel.y / tm.tileSize));
		const int8_t target = u.MouseDown(sdl3::MouseButton::Right) ? int8_t(0) : m_paintTerrain;
		if (cx >= 0 && cy >= 0 && cx < tm.width && cy < tm.height && tm.At(cx, cy) != target) {
			ed.Change("sandbox.paint.tile", true);
			layer.tilemap.Set(cx, cy, target);
		}
		return;
	}
	if (over && u.MousePressed()) {
		m_drag2D = Drag2D::None;
		m_guide2DX = m_guide2DY = -1e30f;
		if (sel) {
			const math::FVector2 h = v.ToScreen(HandleOf(*sel, BoundsOf(*sel, Measure, &c)));
			if (std::abs(u.MouseX() - h.x) <= 7.f && std::abs(u.MouseY() - h.y) <= 7.f)
				m_drag2D = Drag2D::Resize;
		}
		if (m_drag2D == Drag2D::None) {
			const uint32_t picked = Pick(layer, mouse, 4.f / v.scale, Measure, &c);
			if (picked && u.Ctrl()) { // Ctrl+clic : bascule dans la sélection multiple (sans glisser)
				if (!m_items2D.erase(picked))
					m_items2D.insert(picked);
				m_item2D = picked;
				return;
			}
			m_item2D = picked;
			m_items2D.clear();
			if (picked)
				m_items2D.insert(picked);
			m_drag2D = picked ? Drag2D::Move : Drag2D::None;
		}
		if (const Item2D *i = layer.Find(m_item2D)) {
			m_dragStart = *i;
			m_dragFrom = mouse;
			m_dragDirty = false;
		}
	}
	if (m_drag2D != Drag2D::None && u.MouseDown()) {
		math::FVector2 d = mouse - m_dragFrom;
		m_guide2DX = m_guide2DY = -1e30f;
		if (m_drag2D == Drag2D::Move) {
			if (u.Shift()) { // aimantation à la grille (pas configurable)
				const float step = std::max(1.f, m_overlaySnap);
				d = {std::round(d.x / step) * step, std::round(d.y / step) * step};
			} else { // guides d'alignement : bords et centres des autres éléments et de l'écran
				const Box2D base = BoundsOf(m_dragStart, Measure, &c);
				const Box2D box{base.min + d, base.max + d};
				const math::FVector2 pos = AlignSnap(layer, box, m_dragStart.position + d, m_item2D, 6.f / v.scale, m_guide2DX, m_guide2DY);
				d = pos - m_dragStart.position;
			}
		}
		Item2D next = m_dragStart;
		if (m_drag2D == Drag2D::Move)
			next.position = m_dragStart.position + d;
		else if (next.shape == Shape2D::Circle)
			next.size.x = next.size.y = std::max(4.f, m_dragStart.size.x + 2.f * std::max(d.x, d.y));
		else if (next.shape == Shape2D::Text)
			next.fontSize = std::max(6.f, m_dragStart.fontSize + d.y);
		else if (next.shape == Shape2D::Line)
			next.size = m_dragStart.size + d;
		else
			next.size = {std::max(4.f, m_dragStart.size.x + d.x), std::max(4.f, m_dragStart.size.y + d.y)};
		if (Item2D *i = layer.Find(m_item2D); i && !(next == *i)) {
			if (!m_dragDirty) {
				ed.Checkpoint(m_drag2D == Drag2D::Move ? "sandbox.undo.move" : "sandbox.undo.resize");
				m_dragDirty = true;
			}
			*ed.Doc().Overlay().Find(m_item2D) = next;
		}
	} else if (!u.MouseDown()) {
		m_drag2D = Drag2D::None;
		m_guide2DX = m_guide2DY = -1e30f;
	}
	// Guides d'alignement (pendant un déplacement).
	if (m_drag2D == Drag2D::Move && (m_guide2DX > -1e29f || m_guide2DY > -1e29f)) {
		c.PushClip(area);
		if (m_guide2DX > -1e29f) {
			const float sx = v.ToScreen({m_guide2DX, 0.f}).x;
			c.Line(sx, area.y, sx, area.Bottom(), sdl3::Rgba(255, 80, 180), 1.f);
		}
		if (m_guide2DY > -1e29f) {
			const float sy = v.ToScreen({0.f, m_guide2DY}).y;
			c.Line(area.x, sy, area.Right(), sy, sdl3::Rgba(255, 80, 180), 1.f);
		}
		c.PopClip();
	}
	HandleOverlayKeys();
}

void SandboxApp::HandleOverlayKeys() {
	ui::Context &u = Ui();
	if (u.WantsKeyboard() || u.MenuOpen() || m_ui->HasKeyboardFocus() || m_ui->PopupOpen() || !m_item2D)
		return;
	const sdl3::EventsManager &ev = Events();
	if (ev.KeycodePressed(SDLK_DELETE) || ev.KeycodePressed(SDLK_BACKSPACE))
		return DeleteItem2D();
	const float step = u.Shift() ? std::max(1.f, m_overlaySnap) : 1.f;
	const auto pressed = [&](SDL_Keycode key) { return ev.KeycodePressed(key) ? step : 0.f; };
	const math::FVector2 d{pressed(SDLK_RIGHT) - pressed(SDLK_LEFT), pressed(SDLK_DOWN) - pressed(SDLK_UP)};
	if (d.x != 0.f || d.y != 0.f)
		EditItem2D(m_item2D, "sandbox.undo.move", true, [d](Item2D &i) { i.position += d; });
}

void SandboxApp::EditItem2D(uint32_t id, std::string_view undo, bool merge, const std::function<void(Item2D &)> &edit) {
	if (!m_editor.Doc().Overlay().Find(id))
		return;
	m_editor.Change(String(undo), merge);
	edit(*m_editor.Doc().Overlay().Find(id)); // relu : le pas d'annulation a pu déplacer le document
	m_editor.Doc().Touch();
}

void SandboxApp::DeleteItem2D() {
	if (!m_editor.Doc().Overlay().Find(m_item2D))
		return;
	m_editor.Checkpoint("sandbox.delete.element");
	for (const uint32_t id : m_items2D)
		(void)m_editor.Doc().Overlay().Remove(id);
	(void)m_editor.Doc().Overlay().Remove(m_item2D);
	m_items2D.clear();
	m_item2D = 0;
	m_editor.Doc().Touch();
}

// ── Alignement (sélection multiple) ──────────────────────────────────────────

void SandboxApp::AlignItems2D(int axis, int mode) {
	Layer2D &layer = m_editor.Doc().Overlay();
	sdl3::Canvas &c = Canvas();
	const auto coord = [&](const Item2D &i, int m) {
		const Box2D b = BoundsOf(i, Measure, &c);
		if (axis == 0)
			return m == 0 ? b.min.x : (m == 2 ? b.max.x : (b.min.x + b.max.x) * 0.5f);
		return m == 0 ? b.min.y : (m == 2 ? b.max.y : (b.min.y + b.max.y) * 0.5f);
	};
	std::vector<uint32_t> ids;
	for (uint32_t id : m_items2D)
		if (layer.Find(id))
			ids.push_back(id);
	if (ids.size() < 2)
		return;
	// Cible : bord bas = min des bords bas, centre = centre de l'union, bord haut = max des bords hauts.
	float lo = 1e30f, hi = -1e30f;
	for (uint32_t id : ids) {
		const Box2D b = BoundsOf(*layer.Find(id), Measure, &c);
		lo = std::min(lo, axis == 0 ? b.min.x : b.min.y);
		hi = std::max(hi, axis == 0 ? b.max.x : b.max.y);
	}
	const float target = mode == 0 ? lo : (mode == 2 ? hi : (lo + hi) * 0.5f);
	m_editor.Checkpoint("sandbox.align");
	for (uint32_t id : ids) {
		Item2D *it = layer.Find(id);
		const float delta = target - coord(*it, mode);
		if (axis == 0)
			it->position.x += delta;
		else
			it->position.y += delta;
	}
	m_editor.Doc().Touch();
}

// ── Onglet Vue 2D ───────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildOverlayPanel() {
	static constexpr std::array<std::tuple<std::string_view, std::string_view, MI, Shape2D>, 5> kShapes = {{
		{"rectangle", "sandbox.rectangle", MI::CROP_SQUARE, Shape2D::Rect},
		{"circle", "sandbox.circle", MI::RADIO_BUTTON_UNCHECKED, Shape2D::Circle},
		{"line", "sandbox.line", MI::HORIZONTAL_RULE, Shape2D::Line},
		{"text", "sandbox.text", MI::TEXT_FIELDS, Shape2D::Text},
		{"image", "sandbox.image", MI::IMAGE, Shape2D::Image},
	}};
	const auto button = [](std::string id, MI icon, std::string tip, std::function<void()> run) {
		return ui::ToolButton(Ico(icon)).Id("overlay." + std::move(id)).Width(30.f).Height(30.f).Shrink(0.f).Tooltip(tip).OnClick(std::move(run));
	};
	const auto chosen = [this] { return m_item2D != 0; };
	const auto several = [this] { return m_items2D.size() >= 2; };
	ui::WidgetBuilder bar = PanelBar().Children({CommandButton("edit.undo"), CommandButton("edit.redo"), BarLine()});
	for (const auto &[id, title, icon, shape] : kShapes)
		bar.Child(button("add." + std::string(id), icon, std::format("{} : {}", ui::Tr("sandbox.add"), ui::Tr(title)), [this, s = shape] {
			m_editor.Checkpoint("sandbox.add.element");
			Layer2D &layer = m_editor.Doc().Overlay();
			m_item2D = layer.Add(s, layer.reference * 0.5f - math::FVector2{100.f, 30.f}).id;
			m_items2D = {m_item2D};
			m_editor.Doc().Touch();
		}));
	bar.Child(BarLine());
	bar.Child(button("front", MI::FLIP_TO_FRONT, std::string(ui::Tr("sandbox.bring.front")), [this] { EditItem2D(m_item2D, "sandbox.order.z", false, [](Item2D &i) { ++i.z; }); }).BindActive(chosen));
	bar.Child(button("back", MI::FLIP_TO_BACK, std::string(ui::Tr("sandbox.send.back")), [this] { EditItem2D(m_item2D, "sandbox.order.z", false, [](Item2D &i) { --i.z; }); }).BindActive(chosen));
	bar.Child(button("delete", MI::DELETE, std::string(ui::Tr("sandbox.delete.element")), [this] { DeleteItem2D(); }).BindActive(chosen));
	bar.Child(BarLine());
	static constexpr std::array<std::tuple<std::string_view, MI, int, int>, 6> kAligns = {{
		{"sandbox.align.left", MI::ALIGN_HORIZONTAL_LEFT, 0, 0}, {"sandbox.center.x", MI::ALIGN_HORIZONTAL_CENTER, 0, 1}, {"sandbox.align.right", MI::ALIGN_HORIZONTAL_RIGHT, 0, 2},
		{"sandbox.align.top", MI::ALIGN_VERTICAL_TOP, 1, 0}, {"sandbox.center.y", MI::ALIGN_VERTICAL_CENTER, 1, 1}, {"sandbox.align.bottom", MI::ALIGN_VERTICAL_BOTTOM, 1, 2},
	}};
	for (const auto &[title, icon, axis, mode] : kAligns)
		bar.Child(button(std::format("align.{}.{}", axis, mode), icon, std::string(ui::Tr(title)), [this, a = axis, m = mode] { AlignItems2D(a, m); }).BindActive(several));
	return ui::Column().Grow().MinHeight(0.f).Children({
		std::move(bar),
		ui::Custom([this](ui::Context &u) { DrawOverlayEditor(u.Remaining()); }).Id("overlay.canvas").Grow(),
	});
}

// ── Inspecteur de la Vue 2D ─────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::OverlayPage() {
	const Layer2D &layer = m_editor.Doc().Overlay();
	static constexpr std::array<std::pair<std::string_view, MI>, 5> kShapes = {{{"sandbox.rectangle", MI::CROP_SQUARE}, {"sandbox.circle", MI::RADIO_BUTTON_UNCHECKED}, {"sandbox.line", MI::HORIZONTAL_RULE}, {"sandbox.text", MI::TEXT_FIELDS}, {"sandbox.image", MI::IMAGE}}};
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.items2d", "sandbox.2d.layer", MI::LAYERS, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(1.f);
		for (const Item2D *i : layer.DrawOrder()) {
			const uint32_t id = i->id;
			const auto &[title, icon] = kShapes[std::min(size_t(i->shape), kShapes.size() - 1)];
			ui::WidgetBuilder row = ListRow(Ico(icon), i->name);
			if (id == m_item2D)
				row.Class("selected");
			else if (m_items2D.contains(id))
				row.Class("active");
			row.Id(std::format("item2d.{}", id)).Tooltip(ui::Tr(title)).Opacity(i->visible ? 1.f : 0.6f).OnMouseEvent([this, id](const ui::PointerEvent &e) {
				if (e.kind != ui::PointerEvent::Kind::Click || e.button != sdl3::MouseButton::Left)
					return;
				if (!e.Ctrl())
					m_items2D = {id};
				else if (!m_items2D.erase(id))
					m_items2D.insert(id);
				m_item2D = id;
			});
			row.Child(ui::Text(std::format("z {}", i->z)).Class("muted").FontSize(11.f).Shrink(0.f).PassThrough());
			row.Child(MiniButton(i->visible ? MI::VISIBILITY : MI::VISIBILITY_OFF, ui::Tr("sandbox.visible.at.start"), [this, id] { EditItem2D(id, "sandbox.visible", false, [](Item2D &t) { t.visible = !t.visible; }); }));
			col.Child(std::move(row));
		}
		if (layer.items.empty())
			col.Child(Hint(ui::Tr("sandbox.no.2d.item")));
		return col;
	}, std::to_string(layer.items.size())));

	const Item2D *selected = layer.Find(m_item2D);
	if (!selected) {
		page.Child(TilesCard());
		page.Child(Card("card.screen2d", "sandbox.reference.screen", MI::ASPECT_RATIO, [&] {
			const auto field = [&](std::string_view label, int axis) {
				return AxisField(ui::Tr(label), kAxisInk[axis], 1.f, 0, " px", 64.f, 16384.f, [this, axis] { return m_editor.Doc().Overlay().reference[axis]; }, [this, axis](float v) {
					m_editor.Change("sandbox.reference.screen", true);
					m_editor.Doc().Overlay().reference[axis] = std::max(64.f, v);
					m_editor.Doc().Touch();
				});
			};
			return ui::Column().Gap(8.f).Children({
				ui::Row().Gap(6.f).Children({field("sandbox.width", 0), field("sandbox.height", 1)}),
				SliderOf(ui::Tr("sandbox.snap.step.shift"), {}, [this] { return &m_overlaySnap; }, 1.f, 100.f, 0, " px"),
				Hint(ui::Tr("sandbox.2d.layer.help")),
			});
		}));
		return page;
	}

	const uint32_t id = selected->id;
	const Shape2D shape = selected->shape;
	constexpr std::string_view kUndo = "sandbox.edit.element";
	const auto value = [&](std::string_view label, float Item2D::*field, float lo, float hi, int decimals, std::string_view suffix = {}) {
		return SliderOf(ui::Tr(label), std::string(kUndo), [this, id, field]() -> float * {
			Item2D *i = m_editor.Doc().Overlay().Find(id);
			return i ? &(i->*field) : nullptr;
		}, lo, hi, decimals, suffix);
	};
	const auto text = [&](std::string name, String Item2D::*field, bool live = true) {
		return TextField("item2d." + std::move(name), id, [this, id, field] {
			const Item2D *i = m_editor.Doc().Overlay().Find(id);
			return i ? std::string(i->*field) : std::string();
		}, [this, id, field](const std::string &v) { EditItem2D(id, "sandbox.edit.element", true, [&](Item2D &i) { i.*field = String(v); }); }, live);
	};
	const auto axes = [&](std::string_view label, int axis, math::FVector2 Item2D::*field, float lo, bool square = false) {
		return AxisField(ui::Tr(label), kAxisInk[axis], 1.f, 0, " px", lo, 1e5f, [this, id, field, axis] {
			const Item2D *i = m_editor.Doc().Overlay().Find(id);
			return i ? (i->*field)[axis] : 0.f;
		}, [this, id, field, axis, square](float v) {
			EditItem2D(id, "sandbox.edit.element", true, [&](Item2D &i) {
				(i.*field)[axis] = v;
				if (square)
					(i.*field)[1 - axis] = v;
			});
		});
	};
	const auto color = [&](std::string name, std::string_view label, modeling::Color Item2D::*field) {
		return ui::Column().Gap(6.f).Children({
			ColorField("item2d." + std::move(name), ui::Tr(label), id, [this, id, field] {
				const Item2D *i = m_editor.Doc().Overlay().Find(id);
				return i ? i->*field : modeling::Color{};
			}, [this, id, field](modeling::Color c) { EditItem2D(id, "sandbox.edit.element", true, [&](Item2D &i) { i.*field = {c.r, c.g, c.b, (i.*field).a}; }); }),
			SliderOf(ui::Tr("sandbox.opacity"), std::string(kUndo), [this, id, field]() -> float * {
				Item2D *i = m_editor.Doc().Overlay().Find(id);
				return i ? &(i->*field).a : nullptr;
			}, 0.f, 1.f, 2),
		});
	};
	page.Child(Card("card.item2d", kShapes[std::min(size_t(shape), kShapes.size() - 1)].first, kShapes[std::min(size_t(shape), kShapes.size() - 1)].second, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(7.f);
		col.Child(text("name", &Item2D::name).Placeholder(ui::Tr("sandbox.name.for.hud")));
		if (shape == Shape2D::Text)
			col.Child(text("text", &Item2D::text).Placeholder(ui::Tr("sandbox.text")));
		if (shape == Shape2D::Image)
			col.Child(text("image", &Item2D::image, false).Placeholder(ui::Tr("sandbox.image.file.relative")));
		col.Child(ui::Row().Gap(6.f).Children({axes("sandbox.x", 0, &Item2D::position, -1e5f), axes("sandbox.y", 1, &Item2D::position, -1e5f)}));
		if (shape == Shape2D::Text)
			col.Child(value("sandbox.size", &Item2D::fontSize, 6.f, 160.f, 0, " px"));
		else if (shape == Shape2D::Circle)
			col.Child(axes("sandbox.diameter", 0, &Item2D::size, 1.f, true));
		else
			col.Child(ui::Row().Gap(6.f).Children({axes("sandbox.width", 0, &Item2D::size, shape == Shape2D::Line ? -1e5f : 1.f), axes("sandbox.height", 1, &Item2D::size, shape == Shape2D::Line ? -1e5f : 1.f)}));
		if (shape == Shape2D::Rect)
			col.Child(value("sandbox.corner.radius", &Item2D::cornerRadius, 0.f, 60.f, 0, " px"));
		return col;
	}));
	page.Child(Card("card.style2d", "sandbox.appearance", MI::PALETTE, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(7.f);
		if (shape != Shape2D::Line)
			col.Child(color("fill", shape == Shape2D::Image ? "sandbox.tint" : "sandbox.fill", &Item2D::fill));
		if (shape != Shape2D::Text && shape != Shape2D::Image) {
			col.Child(color("stroke", "sandbox.outline", &Item2D::stroke));
			col.Child(value("sandbox.thickness", &Item2D::strokeWidth, 0.f, 20.f, 1, " px"));
		}
		return col.Child(ui::PropertyRow(ui::Tr("sandbox.order.z"), ui::SpinBox(-100.f, 100.f, 1.f).ShowValue(0).Width(kControlWidth).Height(26.f).BindValue([this, id] {
			const Item2D *i = m_editor.Doc().Overlay().Find(id);
			return i ? float(i->z) : 0.f;
		}, [this, id](float v) { EditItem2D(id, "sandbox.order.z", true, [v](Item2D &i) { i.z = int(std::lround(v)); }); })));
	}));
	return page;
}

/// Tuiles : décor en damier sous les éléments.
ui::WidgetBuilder SandboxApp::TilesCard() {
	const TilemapLayer &tiles = m_editor.Doc().Overlay().tilemap;
	return Card("card.tiles", "sandbox.tiles", MI::GRID_ON, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(7.f);
		if (tiles.Empty()) {
			const auto count = [this](std::string_view label, int TileGrid::*field) {
				return ui::PropertyRow(ui::Tr(label), ui::SpinBox(2.f, 256.f, 1.f).ShowValue(0).Width(kControlWidth).Height(26.f).BindValue([this, field] { return float(m_newTiles.*field); }, [this, field](float v) { m_newTiles.*field = std::clamp(int(std::lround(v)), 2, 256); }));
			};
			return col.Children({
				Hint(ui::Tr("sandbox.tiles.help")),
				count("sandbox.tiles.width", &TileGrid::columns),
				count("sandbox.tiles.height", &TileGrid::rows),
				SliderOf(ui::Tr("sandbox.tile.size"), {}, [this] { return &m_newTiles.size; }, 4.f, 256.f, 0, " px"),
				ui::Button(ui::Tr("sandbox.create.tile.grid")).Id("tiles.create").Icon(Ico(MI::ADD)).Class("small").Class("primary").OnClick([this] {
					m_editor.Checkpoint("sandbox.create.tile.grid");
					Layer2D &layer = m_editor.Doc().Overlay();
					TilemapLayer &t = layer.tilemap;
					t.width = m_newTiles.columns;
					t.height = m_newTiles.rows;
					t.tileSize = m_newTiles.size;
					t.origin = layer.reference * 0.5f - math::FVector2{float(t.width), float(t.height)} * (t.tileSize * 0.5f);
					t.terrain.assign(size_t(t.width) * size_t(t.height), int8_t(0));
					t.palette = {{0.f, 0.f, 0.f, 0.f}, {0.36f, 0.72f, 0.32f, 1.f}, {0.62f, 0.45f, 0.28f, 1.f}, {0.55f, 0.55f, 0.58f, 1.f}, {0.25f, 0.45f, 0.75f, 1.f}};
					m_editor.Doc().Touch();
				}),
			});
		}
		col.Child(Hint(ui::TrF("sandbox.tile.grid.info", tiles.width, tiles.height, tiles.tileSize)));
		ui::WidgetBuilder flow = ui::Flow().Gap(5.f);
		for (size_t k = 1; k < tiles.palette.size(); ++k)
			flow.Child(ui::ToolButton(Ico(MI::CIRCLE)).Id(std::format("tiles.{}", k)).Width(34.f).Height(34.f).Swatch(Ink(tiles.palette[k])).Selected(m_paintTerrain == int8_t(k)).OnClick([this, k] { m_paintTerrain = m_paintTerrain == int8_t(k) ? int8_t(0) : int8_t(k); }));
		return col.Child(std::move(flow)).Child(ui::Row().Gap(6.f).Children({
			SmallButton(ui::Tr("sandbox.erase.tiles"), [this] {
				m_editor.Checkpoint("sandbox.erase.tiles");
				std::ranges::fill(m_editor.Doc().Overlay().tilemap.terrain, int8_t(0));
				m_editor.Doc().Touch();
			}).Grow(),
			SmallButton(ui::Tr("sandbox.delete.grid"), [this] {
				m_editor.Checkpoint("sandbox.delete.grid");
				m_editor.Doc().Overlay().tilemap = TilemapLayer{};
				m_paintTerrain = 0;
				m_editor.Doc().Touch();
			}).Class("danger").Grow(),
		}));
	});
}

} // namespace sandbox
