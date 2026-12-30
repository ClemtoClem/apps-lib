#include "ui/entry.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "ui/ui.hpp"

namespace ui {

void EntryModel::Open(std::string caption, std::vector<EntryField> entries, const sdl3::FRect &target, std::function<void()> accepted) {
	title = std::move(caption);
	count = std::min(entries.size(), kMaxFields);
	for (size_t i = 0; i < count; ++i) {
		m_initial[i] = entries[i].text;
		fields[i] = std::move(entries[i]);
	}
	anchor = target;
	m_accepted = std::move(accepted);
	acceptUnchanged = false;
	open = true;
	++version;
}

EntryReading EntryModel::Read(size_t field) const {
	const EntryField &f = fields[field];
	return f.read ? f.read(f.text) : EntryReading{};
}

bool EntryModel::Accept() {
	if (!open)
		return true;
	bool changed = acceptUnchanged;
	for (size_t i = 0; i < count; ++i) {
		if (!Read(i).valid)
			return false;
		changed = changed || fields[i].text != m_initial[i];
	}
	const auto accepted = std::exchange(m_accepted, nullptr);
	Cancel();
	if (changed && accepted) // un texte laissé tel quel, arrondi à l'affichage, n'arrondit pas la valeur
		accepted();
	return true;
}

void EntryModel::Cancel() {
	if (!open)
		return;
	open = false;
	m_accepted = nullptr;
	++version;
}

void EntryModel::Dismiss() {
	if (!Accept())
		Cancel();
}

WidgetBuilder EntryBubble(EntryModel &model, const Theme &theme) {
	constexpr float kWidth = 304.f, kLabel = 74.f;
	std::vector<WidgetBuilder> lines;
	if (!model.title.empty())
		lines.push_back(Text(model.title).Bold().Ellipsis());
	for (size_t i = 0; i < model.count; ++i) {
		WidgetBuilder row = Row().Height(28.f).Gap(6.f).AlignItems(Align::Center);
		if (!model.fields[i].label.empty())
			row.Child(Text(model.fields[i].label).Width(kLabel).Shrink(0.f).Ellipsis().Color(theme.textDim).FontSize(12.f));
		row.Child(LineEdit().Id(std::format("entry.{}", i)).Height(28.f).Grow().Bind(model.fields[i].text).AutoFocus(i == 0).SelectOnFocus().OnSubmit([&model] { (void)model.Accept(); }).OnCancel([&model] { model.Cancel(); }));
		lines.push_back(std::move(row));
		if (!model.fields[i].read)
			continue;
		const auto note = [&](bool valid) { // une ligne toujours réservée : la bulle ne bouge pas pendant la frappe
			return Text("").Ellipsis().FontSize(11.f).Color(valid ? theme.textDim : theme.danger).BindText([&model, i] { return model.Read(i).note; }).BindShown([&model, i, valid] { return model.Read(i).valid == valid; });
		};
		lines.push_back(note(true));
		lines.push_back(note(false));
	}
	WidgetBuilder bubble = Popup().Id("entry.bubble").Anchor(model.anchor).Size(kWidth, 0.f).Padding(10.f).Gap(5.f);
	for (WidgetBuilder &line : lines)
		bubble.Child(std::move(line));
	return Box().Id("entry").Width(Length::Pct(100.f)).Height(Length::Pct(100.f)).Cursor(sdl3::SystemCursor::DEFAULT).OnMouseEvent([&model](const PointerEvent &e) {
				   if (e.kind == PointerEvent::Kind::Press)
					   model.Dismiss();
			   }).Child(std::move(bubble));
}

} // namespace ui
