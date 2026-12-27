// Voxelia — formulaires déclaratifs des mods (`game.open_ui(p, "form", spec)`) : fenêtre
// modale dessinée en interface immédiate ; la validation émet `form_submit(p, form, v)`.
#include <algorithm>
#include <cmath>
#include <format>

#include <ui/layout.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

namespace {

std::string Text(const script::Value &v) {
	if (v.IsNil())
		return {};
	if (v.IsString())
		return i18n::Localize(v.AsString()); // « i18n.msg » : dans la langue de ce joueur
	if (v.IsNumber()) {
		const double d = v.AsNumber();
		return d == std::floor(d) && std::fabs(d) < 1e15 ? std::format("{}", int64_t(d)) : std::format("{}", d);
	}
	return v.ToString();
}

std::string Raw(const script::Value &v) { return v.IsString() ? std::string(v.AsString()) : Text(v); }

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
	f.submit = spec.Get("submit").IsNil() ? std::string(ui::Tr("ui.form.submit")) : Text(spec.Get("submit"));
	f.cancel = spec.Get("cancel").IsNil() ? std::string(ui::Tr("ui.form.cancel")) : Text(spec.Get("cancel"));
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
	++m_formRevision;
}

// ── Fenêtre de cases ─────────────────────────────────────────────────────
void Game::OpenSlots(const script::Value &spec) {
	if (!spec.IsMap())
		return;
	if (m_options.sink)
		m_options.sink->OpenUi(m_player, "slots", spec);
	SlotsWindow w;
	w.id = Text(spec.Get("id"));
	w.title = Raw(spec.Get("title")); // traduit à l'affichage : la fenêtre peut être renvoyée à un autre joueur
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
			w.labels.push_back(Raw(l));
	if (m_inventoryOpen)
		ToggleInventory();
	m_form.reset();
	w.revision = 1;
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
	m_invUi.reset();
	if (Remote()) {
		m_options.link->SlotsClosed();
		return;
	}
	if (m_options.sink)
		m_options.sink->CloseUi(m_player);
	Emit("slots_closed", script::Value(script::Map{{"player", p}, {"id", id}, {"items", items}}));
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

namespace {
/// Valeur courante d'un champ, telle que la comparent les conditions `visible_if`.
template <typename Field> const std::string &CurrentValue(const Field &f) {
	return f.type == "choice" && !f.options.empty() ? f.options[size_t(std::clamp(f.choice, 0, int(f.options.size()) - 1))] : f.text;
}
} // namespace

ui::WidgetBuilder Game::BuildForm(Form &f, const sdl3::FRect &area, float s, std::function<void()> &action) {
	const float width = std::min(area.w - 24.f, f.width * s);
	const ui::Theme &th = m_formUi->GetTheme();
	ui::WidgetBuilder fields = ui::Scroll().Id("form.fields").Grow().Gap(6.f * s).Padding(math::Sides{0.f, 0.f, 8.f * s, 0.f});
	const auto note = [&](const std::string &text, float size, sdl3::Color color) { return ui::Label(text).WordWrap().FontSize(size * s).Color(color); };
	if (!f.description.empty())
		fields.Child(note(f.description, 13.f, th.textDim));
	for (FormField &ff : f.fields) {
		const std::string id = std::format("form.{}.{}", f.id, ff.id);
		if (ff.type == "label") {
			fields.Child(note(ff.text, 13.f, th.text).BindVisible(ff.visible));
			continue;
		}
		ui::WidgetBuilder control = ui::Box();
		if (ff.type == "bool")
			control = ui::Switch().Bind(ff.flag);
		else if (ff.type == "slider") {
			const float step = float(ff.step);
			control = ui::Slider(float(std::min(ff.min, ff.max)), float(std::max(ff.min, ff.max))).Bind(ff.number).ShowValue(ff.step >= 1 || ff.step == 0 ? 0 : 2).Grow();
			if (step > 0.f)
				control.OnChange([&ff, step](float v) { ff.number = std::round(v / step) * step; });
		} else if (ff.type == "choice") {
			std::vector<std::string> names;
			for (size_t i = 0; i < ff.options.size(); ++i)
				names.push_back(i < ff.labels.size() && !ff.labels[i].empty() ? ff.labels[i] : ff.options[i]);
			control = ui::ComboBox().Options(std::move(names)).Bind(ff.choice).Grow();
		} else if (ff.type == "block") { // saisie libre avec suggestions
			control = ui::Custom([this, &ff, id](ui::Context &u) {
						  const std::vector<std::string_view> names(m_formBlocks.begin(), m_formBlocks.end());
						  u.Choice(u.Remaining(), "##" + id, ff.text, names);
					  }).Height(30.f * s).Grow();
		} else {
			control = ui::LineEdit().Bind(ff.text).Grow();
		}
		ui::WidgetBuilder row = ui::Column().Gap(2.f * s).BindVisible(ff.visible);
		row.Child(ui::Row().Gap(10.f * s).AlignItems(ui::Align::Center).MinHeight(30.f * s).Children({
			ui::Label(ff.label).FontSize(14.f * s).Width(width * 0.38f).Shrink(0.f).WordWrap(),
			std::move(control.Id(id)),
		}));
		if (!ff.description.empty())
			row.Child(note(ff.description, 12.f, th.textDim));
		fields.Child(std::move(row));
	}
	// Les actions ferment le formulaire, donc cet arbre : exécutées après l'affichage.
	ui::WidgetBuilder extra = ui::Flow().Gap(8.f * s);
	for (const auto &[id, label] : f.buttons)
		extra.Child(ui::Button(label).OnClick([this, &action, id] { action = [this, id] { SubmitForm(id); }; }));
	ui::WidgetBuilder foot = ui::Row().Gap(8.f * s).Child(ui::Spacer());
	const auto cancel = [this, &action] { action = [this] { CloseForm(); }; };
	if (!f.cancel.empty())
		foot.Child(ui::Button(f.cancel).Id("form.cancel").OnClick(cancel));
	if (!f.submit.empty())
		foot.Child(ui::PrimaryButton(f.submit).Id("form.submit").OnClick([this, &action] { action = [this] { SubmitForm({}); }; }));
	ui::WidgetBuilder body = ui::Column().Grow().Gap(10.f * s).Child(std::move(fields));
	if (!f.buttons.empty())
		body.Child(std::move(extra));
	body.Child(std::move(foot));
	// Hauteur ajustée au contenu (estimation : lignes, descriptions), bornée à l'écran.
	float height = 120.f + 42.f * std::ceil(float(f.buttons.size()) / 4.f) + (f.description.empty() ? 0.f : 24.f * (1.f + float(f.description.size()) / 90.f));
	for (const FormField &ff : f.fields)
		height += (ff.type == "label" ? 26.f * (1.f + float(ff.text.size()) / 90.f) : 42.f) + (ff.description.empty() ? 0.f : 22.f);
	return ui::Modal().Id("form").Title(f.title).OnClose(cancel).Width(width)
		.Height(std::min(area.h - 24.f, std::clamp(height, 200.f, 700.f) * s)).Child(std::move(body));
}

void Game::DrawForm(const sdl3::FRect &area, float s, float dt) {
	if (!m_form)
		return;
	if (!m_formUi)
		m_formUi = style::MakeUi(m_ui);
	Form &f = *m_form;
	for (FormField &ff : f.fields) {
		const auto on = std::ranges::find(f.fields, ff.visibleField, &FormField::id);
		ff.visible = ff.visibleField.empty() || on == f.fields.end() || std::ranges::contains(ff.visibleIn, CurrentValue(*on));
	}
	m_formUi->Rebuild(ui::Signature{}.Add(m_formRevision).Add(static_cast<const void *>(f.fields.data())).Add(s).Add(area.w).Add(area.h).Add(ui::I18n().Version()).value,
					  [&] { return BuildForm(f, area, s, m_formAction); });
	m_formUi->Present(dt, area);
	if (const std::function<void()> action = std::exchange(m_formAction, {}))
		action();
}

} // namespace voxelia
