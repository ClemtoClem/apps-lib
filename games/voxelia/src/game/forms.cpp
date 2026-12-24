// Voxelia — formulaires déclaratifs des mods (`game.open_ui(p, "form", spec)`) : fenêtre
// modale dessinée en interface immédiate ; la validation émet `form_submit(p, form, v)`.
#include <algorithm>
#include <cmath>
#include <format>

#include <ui/layout.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

namespace {

std::string Text(const script::Value &v) {
	if (v.IsNil())
		return {};
	if (v.IsString())
		return std::string(v.AsString());
	if (v.IsNumber()) {
		const double d = v.AsNumber();
		return d == std::floor(d) && std::fabs(d) < 1e15 ? std::format("{}", int64_t(d)) : std::format("{}", d);
	}
	return v.ToString();
}

std::vector<std::string> Strings(const script::Value &v) {
	std::vector<std::string> out;
	if (v.IsList())
		for (const script::Value &x : *v.AsList())
			out.push_back(Text(x));
	return out;
}

} // namespace

void Game::OpenForm(const script::Value &spec) {
	if (!spec.IsMap())
		return;
	if (m_options.sink)
		m_options.sink->OpenUi(m_player, "form", spec);
	Form f;
	f.id = Text(spec.Get("id"));
	f.title = Text(spec.Get("title"));
	f.description = Text(spec.Get("description"));
	f.submit = spec.Get("submit").IsNil() ? std::string("Valider") : Text(spec.Get("submit"));
	f.cancel = spec.Get("cancel").IsNil() ? std::string("Annuler") : Text(spec.Get("cancel"));
	f.width = std::clamp(float(spec.Get("width").AsNumber(620)), 320.f, 1400.f);
	if (const script::Value fields = spec.Get("fields"); fields.IsList())
		for (const script::Value &d : *fields.AsList()) {
			if (!d.IsMap())
				continue;
			FormField ff;
			ff.id = Text(d.Get("id"));
			ff.type = d.Get("type").IsNil() ? std::string("text") : Text(d.Get("type"));
			ff.label = Text(d.Get("label"));
			ff.description = Text(d.Get("description"));
			ff.options = Strings(d.Get("options"));
			ff.labels = Strings(d.Get("labels"));
			ff.min = d.Get("min").AsNumber(0);
			ff.max = d.Get("max").AsNumber(100);
			ff.step = d.Get("step").AsNumber(0);
			const script::Value def = d.Get("default");
			if (ff.type == "label")
				ff.text = Text(d.Get("text").IsNil() ? d.Get("label") : d.Get("text"));
			else if (ff.type == "bool")
				ff.flag = def.Truthy();
			else if (ff.type == "slider")
				ff.number = float(std::clamp(def.AsNumber(ff.min), std::min(ff.min, ff.max), std::max(ff.min, ff.max)));
			else if (ff.type == "choice") {
				const auto it = std::ranges::find(ff.options, Text(def));
				ff.choice = it == ff.options.end() ? 0 : int(it - ff.options.begin());
			} else
				ff.text = Text(def);
			if (const script::Value vis = d.Get("visible_if"); vis.IsMap()) {
				ff.visibleField = Text(vis.Get("field"));
				ff.visibleIn = Strings(vis.Get("in"));
			}
			f.fields.push_back(std::move(ff));
		}
	if (const script::Value buttons = spec.Get("buttons"); buttons.IsList())
		for (const script::Value &b : *buttons.AsList())
			if (b.IsMap())
				f.buttons.emplace_back(Text(b.Get("id")), Text(b.Get("label")));
	if (m_formBlocks.empty())
		for (size_t i = 1; i < m_content.blocks.Count(); ++i)
			if (const std::string &n = m_content.blocks.Get(voxel::BlockId(i)).name; !n.empty())
				m_formBlocks.push_back(n);
	if (m_inventoryOpen)
		ToggleInventory();
	m_form = std::move(f);
}

// ── Fenêtre de cases ─────────────────────────────────────────────────────
void Game::OpenSlots(const script::Value &spec) {
	if (!spec.IsMap())
		return;
	if (m_options.sink)
		m_options.sink->OpenUi(m_player, "slots", spec);
	SlotsWindow w;
	w.id = Text(spec.Get("id"));
	w.title = Text(spec.Get("title"));
	w.columns = std::clamp(int(spec.Get("columns").AsNumber(9)), 1, 12);
	w.slots.assign(size_t(std::clamp(int(spec.Get("slots").AsNumber(27)), 1, 108)), ItemStack{});
	// items : [[case, objet, nombre], …]
	if (const script::Value items = spec.Get("items"); items.IsList())
		for (const script::Value &it : *items.AsList())
			if (const script::List *l = it.AsList(); l && l->size() >= 3) {
				const int at = int((*l)[0].AsNumber(-1)), count = int((*l)[2].AsNumber(0));
				const ItemId id = m_content.FindItem((*l)[1].AsString());
				if (at >= 0 && size_t(at) < w.slots.size() && id && count > 0)
					w.slots[size_t(at)] = {id, count};
			}
	if (const script::Value labels = spec.Get("labels"); labels.IsList())
		for (const script::Value &l : *labels.AsList())
			w.labels.push_back(Text(l));
	if (m_inventoryOpen)
		ToggleInventory();
	m_form.reset();
	m_slotsWindow = std::move(w);
	m_slotsWindow->saved = SlotsValue().ToString();
}

void Game::ResendSlots() {
	if (!m_slotsWindow || !m_options.sink)
		return;
	script::List labels;
	for (const std::string &l : m_slotsWindow->labels)
		labels.emplace_back(l);
	m_options.sink->OpenUi(m_player, "slots",
						   script::Value(script::Map{{"id", script::Value(m_slotsWindow->id)}, {"title", script::Value(m_slotsWindow->title)}, {"columns", script::Value(double(m_slotsWindow->columns))},
													 {"slots", script::Value(double(m_slotsWindow->slots.size()))}, {"items", SlotsValue()}, {"labels", script::Value(std::move(labels))}}));
}

script::Value Game::SlotsValue() const {
	script::List items;
	if (m_slotsWindow)
		for (size_t i = 0; i < m_slotsWindow->slots.size(); ++i)
			if (const ItemStack &st = m_slotsWindow->slots[i]; !st.Empty())
				items.emplace_back(script::List{script::Value(double(i)), script::Value(m_content.ItemName(st.id)), script::Value(double(st.count))});
	return script::Value(std::move(items));
}

void Game::CloseSlots() {
	if (!m_slotsWindow)
		return;
	if (!m_cursor.Empty()) { // la pile du curseur retourne dans l'inventaire, sinon au sol
		const int rest = Give(m_cursor.id, m_cursor.count);
		if (rest > 0)
			if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
				DropItem(m_cursor.id, rest, t->position);
		m_cursor = {};
	}
	const script::Value p(double(m_player.Bits())), id(m_slotsWindow->id), items = SlotsValue();
	m_slotsWindow.reset();
	if (Remote()) {
		m_options.link->SlotsClosed();
		return;
	}
	if (m_options.sink)
		m_options.sink->CloseUi(m_player);
	Emit("slots_closed", script::Value(script::Map{{"player", p}, {"id", id}, {"items", items}}));
}

void Game::DrawSlotsWindow(sdl3::Canvas &c) {
	EnsureIconAtlas(c);
	ui::Context &u = m_ui;
	const ui::Theme &th = u.Style();
	const float s = ui::FitScale(c.Width(), c.Height(), 1280.f, 720.f, 0.7f, 2.f);
	const sdl3::FRect screen{0, 0, c.Width(), c.Height()};
	c.FillRect(screen, sdl3::Rgba(0, 0, 0, 120));
	m_hoverItem = 0;
	SlotsWindow &w = *m_slotsWindow;
	const int rows = (int(w.slots.size()) + w.columns - 1) / w.columns;
	const float gap = 4.f * s, pad = 16.f * s, label = 20.f * s, head = 34.f * s;
	// Toujours dans l'écran : les cases rétrécissent pour les grands rangements.
	const float slot = std::floor(std::min(42.f * s, (c.Height() - 80.f - pad * 2 - head - label * 2 - gap * float(rows + 6)) / float(rows + 4)));
	const float gridW = float(std::max(w.columns, 9)) * (slot + gap) - gap;
	const float h = pad * 2 + head + label + float(rows) * (slot + gap) + label + 4.f * (slot + gap) + 8.f * s;
	const sdl3::FRect dlg = ui::Place(screen, gridW + pad * 2, h, ui::Anchor::Center);
	c.FillRoundRect(dlg, 10.f * s, sdl3::Rgba(17, 19, 27, 250));
	c.StrokeRoundRect(dlg, 10.f * s, sdl3::Rgba(72, 78, 98), 1.5f);
	c.Text(dlg.x + pad, dlg.y + pad, w.title, th.text, 18.f * s, sdl3::CanvasFont::Bold);
	if (u.ButtonAt({dlg.Right() - pad - 28.f * s, dlg.y + pad - 2.f * s, 28.f * s, 28.f * s}, "×##closeSlots", true)) {
		CloseSlots();
		return;
	}
	float y = dlg.y + pad + head;
	const ui::GridLayout box = ui::Grid({dlg.x + pad, y, gridW, float(rows) * (slot + gap)}, int(w.slots.size()), slot, gap, w.columns, ui::Align::Start);
	// Maj+clic : passe la pile de l'autre côté.
	auto move = [this](ItemStack &from, std::span<ItemStack> to) {
		const int maxStack = m_content.MaxStack(from.id);
		for (int pass = 0; pass < 2; ++pass)
			for (ItemStack &t : to) {
				if (from.Empty() || (pass == 0 ? t.Empty() || t.id != from.id : !t.Empty()))
					continue;
				const int n = std::min(from.count, maxStack - (t.Empty() ? 0 : t.count));
				if (n <= 0)
					continue;
				t = {from.id, (t.Empty() ? 0 : t.count) + n};
				from.count -= n;
			}
		if (from.count <= 0)
			from = {};
	};
	auto cell = [&](const sdl3::FRect &r, ItemStack &st, const std::string &id, std::span<ItemStack> other) {
		if (u.Shift() && !st.Empty() && u.MouseIn(r) && u.MousePressed(sdl3::MouseButton::Left)) {
			move(st, other);
			return;
		}
		DrawSlot(c, r, st, id, s);
	};
	for (size_t i = 0; i < w.slots.size(); ++i) {
		const sdl3::FRect r = box.Cell(int(i));
		cell(r, w.slots[i], std::format("box{}", i), m_slots);
		if (w.slots[i].Empty() && i < w.labels.size())
			c.TextCentered(r, w.labels[i], sdl3::WithAlpha(th.textDim, 150), 10.f * s);
	}
	y += float(rows) * (slot + gap) + 4.f * s;
	c.Text(dlg.x + pad, y, "Sac", th.textDim, 13.f * s);
	y += label;
	const ui::GridLayout bag = ui::Grid({dlg.x + pad, y, gridW, 3.f * (slot + gap)}, 27, slot, gap, 9, ui::Align::Start);
	for (int i = 0; i < 27; ++i)
		cell(bag.Cell(i), m_slots[kHotbarSlots + size_t(i)], std::format("bag{}", i), w.slots);
	y += 3.f * (slot + gap) + 6.f * s;
	const ui::GridLayout hot = ui::Grid({dlg.x + pad, y, gridW, slot}, 9, slot, gap, 9, ui::Align::Start);
	for (int i = 0; i < 9; ++i)
		cell(hot.Cell(i), m_slots[size_t(i)], std::format("bar{}", i), w.slots);
	const float mx = u.MouseX(), my = u.MouseY();
	if (!m_cursor.Empty()) {
		const float sz = 36.f * s;
		DrawItemIcon(c, {mx - sz * 0.5f, my - sz * 0.5f, sz, sz}, m_cursor.id);
		if (m_cursor.count > 1)
			c.Text(mx + sz * 0.2f, my + sz * 0.1f, std::to_string(m_cursor.count), th.text, 12.f * s, sdl3::CanvasFont::Bold);
	} else if (m_hoverItem) {
		DrawTooltip(c, mx, my, m_hoverItem, s);
	}
	// Contenu modifié : le mod l'enregistre tout de suite.
	const script::Value items = SlotsValue();
	if (std::string now = items.ToString(); now != w.saved) {
		w.saved = std::move(now);
		if (Remote())
			m_options.link->SlotsChanged(items);
		Emit("slots_changed", script::Value(script::Map{{"player", script::Value(double(m_player.Bits()))}, {"id", script::Value(w.id)}, {"items", items}}));
	}
}

void Game::CloseForm(bool notify) {
	if (!m_form)
		return;
	const std::string id = m_form->id;
	m_form.reset();
	if (!notify)
		return;
	if (Remote())
		m_options.link->FormClosed(id);
	Emit("form_closed", script::Value(script::Map{{"p", script::Value(double(m_player.Bits()))}, {"form", script::Value(id)}}));
}

void Game::SubmitForm(std::string_view button) {
	if (!m_form)
		return;
	script::Map v;
	for (const FormField &f : m_form->fields) {
		if (f.type == "label" || f.id.empty())
			continue;
		if (f.type == "bool")
			v.emplace(f.id, script::Value(f.flag));
		else if (f.type == "slider")
			v.emplace(f.id, script::Value(double(f.number)));
		else if (f.type == "choice")
			v.emplace(f.id, f.options.empty() ? script::Value() : script::Value(f.options[size_t(std::clamp(f.choice, 0, int(f.options.size()) - 1))]));
		else if (f.type == "number") {
			char *end = nullptr;
			const double d = std::strtod(f.text.c_str(), &end);
			v.emplace(f.id, !f.text.empty() && end && *end == '\0' ? script::Value(d) : script::Value(f.text)); // expression : texte
		} else
			v.emplace(f.id, script::Value(f.text));
	}
	if (!button.empty())
		v.emplace("_button", script::Value(std::string(button)));
	const std::string id = m_form->id;
	m_form.reset(); // fermé avant l'évènement : le gestionnaire peut en rouvrir un
	if (Remote()) {
		m_options.link->FormSubmit(id, script::Value(std::move(v)));
		return;
	}
	const script::Value p(double(m_player.Bits()));
	Emit("form_submit", script::Value(script::Map{{"p", p}, {"player", p}, {"form", script::Value(id)}, {"v", script::Value(std::move(v))}}));
}

void Game::DrawForm(sdl3::Canvas &c, float s) {
	if (!m_form)
		return;
	ui::Context &u = m_ui;
	const ui::Theme &th = u.Style();
	const sdl3::FRect screen{0, 0, c.Width(), c.Height()};
	c.FillRect(screen, sdl3::Rgba(0, 0, 0, 110));
	Form &f = *m_form;
	// Hauteur ajustée au contenu (estimation : lignes, descriptions), bornée à l'écran.
	float content = 30.f + 34.f + 40.f + 42.f * std::ceil(float(f.buttons.size()) / 4.f) + (f.description.empty() ? 0.f : 24.f * (1.f + float(f.description.size()) / 90.f));
	for (const FormField &ff : f.fields)
		content += (ff.type == "label" ? 22.f * (1.f + float(ff.text.size()) / 90.f) : 36.f) + (ff.description.empty() ? 0.f : 20.f);
	const sdl3::FRect dlg = ui::Place(screen, std::min(c.Width() - 24.f, f.width * s), std::min(c.Height() - 24.f, std::clamp(content, 200.f, 680.f) * s),
									  ui::Anchor::Center);
	c.FillRoundRect(dlg, 10.f * s, sdl3::Rgba(17, 19, 27, 248));
	c.StrokeRoundRect(dlg, 10.f * s, sdl3::Rgba(72, 78, 98), 1.5f);
	sdl3::FRect body = dlg.Inset(16.f * s);
	sdl3::FRect head = ui::CutTop(body, 30.f * s, 6.f * s);
	if (u.ButtonAt(ui::CutRight(head, 30.f * s, 8.f * s), "×##formClose", true)) {
		CloseForm();
		return;
	}
	c.Text(head.x, head.y + (head.h - c.LineHeight(18.f * s)) * 0.5f, f.title, th.text, 18.f * s, sdl3::CanvasFont::Bold);

	// Pied : valider et annuler à droite ; boutons du mod au-dessus, sur autant de lignes
	// qu'il le faut (jamais masqués).
	std::string clicked;
	bool submit = false, cancel = false;
	const float bh = 34.f * s, gap = 8.f * s;
	auto buttonWidth = [&](std::string_view label) { return std::min(body.w, std::max(90.f * s, c.MeasureText(label, 14.f * s) + 28.f * s)); };
	std::vector<std::vector<size_t>> lines;
	float x = body.w + 1.f;
	for (size_t i = 0; i < f.buttons.size(); ++i) {
		const float w = buttonWidth(f.buttons[i].second);
		if (x + w > body.w) {
			lines.emplace_back();
			x = 0.f;
		}
		lines.back().push_back(i);
		x += w + gap;
	}
	sdl3::FRect foot = ui::CutBottom(body, bh, 10.f * s);
	if (!f.submit.empty() && u.PrimaryButton(ui::CutRight(foot, buttonWidth(f.submit), gap), f.submit + "##formSubmit"))
		submit = true;
	if (!f.cancel.empty() && u.ButtonAt(ui::CutRight(foot, buttonWidth(f.cancel), gap), f.cancel + "##formCancel"))
		cancel = true;
	for (auto line = lines.rbegin(); line != lines.rend(); ++line) {
		sdl3::FRect row = ui::CutBottom(body, bh, gap);
		for (size_t i : *line)
			if (u.ButtonAt(ui::CutLeft(row, buttonWidth(f.buttons[i].second), gap), f.buttons[i].second + "##formBtn" + f.buttons[i].first))
				clicked = f.buttons[i].first;
	}

	// Champs, dans une zone qui défile.
	u.BeginScroll("##formFields" + f.id, body);
	if (!f.description.empty())
		u.Wrapped(f.description, th.textDim, 13.f * s);
	auto visible = [&](const FormField &ff) {
		if (ff.visibleField.empty())
			return true;
		for (const FormField &o : f.fields)
			if (o.id == ff.visibleField) {
				const std::string cur = o.type == "choice" && !o.options.empty() ? o.options[size_t(std::clamp(o.choice, 0, int(o.options.size()) - 1))]
																				 : o.text;
				return std::ranges::find(ff.visibleIn, cur) != ff.visibleIn.end();
			}
		return true;
	};
	const float rowH = 30.f * s;
	for (FormField &ff : f.fields) {
		if (!visible(ff))
			continue;
		const std::string wid = std::format("##form.{}.{}", f.id, ff.id);
		if (ff.type == "label") {
			u.Wrapped(ff.text, th.text, 13.f * s);
			continue;
		}
		if (ff.type == "bool") {
			u.Checkbox(ff.label + wid, ff.flag);
		} else {
			u.Row({1.f, 1.4f}, rowH);
			u.Label(ff.label, th.text, 14.f * s);
			const sdl3::FRect cell = u.Next();
			if (ff.type == "slider") {
				const float lo = float(std::min(ff.min, ff.max)), hi = float(std::max(ff.min, ff.max));
				sdl3::FRect value = cell;
				const sdl3::FRect track = ui::CutLeft(value, value.w - 56.f * s, 8.f * s);
				if (u.SliderAt(track, wid, ff.number, lo, hi) && ff.step > 0)
					ff.number = float(std::round(double(ff.number) / ff.step) * ff.step);
				c.Text(value.x, value.y + (value.h - c.LineHeight(13.f * s)) * 0.5f,
					   ff.step >= 1 || ff.step == 0 ? std::format("{:.0f}", ff.number) : std::format("{:.2f}", ff.number), th.text, 13.f * s);
			} else if (ff.type == "choice") {
				std::vector<std::string_view> names;
				for (size_t i = 0; i < ff.options.size(); ++i)
					names.push_back(i < ff.labels.size() && !ff.labels[i].empty() ? std::string_view(ff.labels[i]) : std::string_view(ff.options[i]));
				if (!names.empty())
					u.Choice(cell, wid, ff.choice, names);
			} else if (ff.type == "block") {
				std::vector<std::string_view> names(m_formBlocks.begin(), m_formBlocks.end());
				u.Choice(cell, wid, ff.text, names);
			} else {
				u.TextInputAt(cell, wid, ff.text);
			}
		}
		if (!ff.description.empty())
			u.Wrapped(ff.description, th.textDim, 12.f * s);
	}
	u.EndScroll();

	if (submit)
		SubmitForm({});
	else if (!clicked.empty())
		SubmitForm(clicked);
	else if (cancel)
		CloseForm();
}

} // namespace voxelia
