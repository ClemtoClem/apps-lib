// Matériaux : palette en vignettes, matériaux prêts à l'emploi, réglages du matériau courant.
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <ranges>

#include <sdl3/io/dialog.hpp>

#include "sandbox/render/material_preview.hpp"
#include "sandbox/render/scene_view.hpp"
#include "ui_kit.hpp"

namespace sandbox {

namespace {

using modeling::Material;
using modeling::MaterialKind;

constexpr float kThumbHeight = 84.f;
constexpr std::string_view kKinds[] = {"sandbox.material.plastic", "sandbox.material.metal", "sandbox.material.glass", "sandbox.material.emissive", "sandbox.material.unlit", "sandbox.material.checker", "sandbox.material.pbr"};

uint64_t KeyOf(const Material &m, std::string_view folder) {
	ui::Signature key;
	key.Add(int(m.kind)).Add(m.pattern ? int(*m.pattern) : -1).Add(m.roughness).Add(m.metallic).Add(m.strength).Add(m.bump);
	for (const modeling::Color &c : {m.color, m.accent})
		key.Add(c.r).Add(c.g).Add(c.b).Add(c.a);
	if (!m.image.IsEmpty())
		key.Add(std::string_view(m.image)).Add(folder);
	return key.value;
}

} // namespace

sdl3::Texture *SandboxApp::MaterialThumbnail(const Material &material) {
	const std::filesystem::path folder = MaterialFolder(m_path);
	const uint64_t key = KeyOf(material, folder.native());
	if (const auto it = m_thumbnails.find(key); it != m_thumbnails.end())
		return it->second ? &*it->second : nullptr;
	if (m_thumbnailBudget <= 0)
		return nullptr;
	--m_thumbnailBudget;
	if (m_thumbnails.size() > 512) // réglages essayés au curseur : la plupart ne resserviront pas
		m_thumbnails.clear();
	std::optional<sdl3::Texture> &slot = m_thumbnails[key];
	const Picture picture = MaterialPreview(material, folder, 112);
	if (auto surface = sdl3::Surface::FromRgba8(picture.rgba, picture.width, picture.height); surface.IsOk())
		if (auto texture = sdl3::Texture::CreateFromSurface(Renderer(), surface.Value()); texture.IsOk())
			slot.emplace(std::move(texture.Value()));
	return slot ? &*slot : nullptr;
}

void SandboxApp::EditMaterial(std::string_view undo, bool merge, const std::function<void(Material &)> &edit) {
	const uint32_t index = m_editor.material;
	if (index >= m_editor.Doc().Materials().size())
		return;
	Material next = m_editor.Doc().Materials()[index];
	edit(next);
	if (next == m_editor.Doc().Materials()[index])
		return;
	m_editor.Change(String(undo), merge);
	m_editor.Doc().SetMaterial(index, next);
}

ui::WidgetBuilder SandboxApp::BuildMaterialsPanel() {
	const Document &doc = m_editor.Doc();
	const ui::Theme &th = m_ui->GetTheme();
	const std::vector<Material> &all = doc.Materials();
	const uint32_t current = m_editor.material;
	std::vector<uint32_t> shown;
	const std::string needle = Lower(m_materialFilter);
	for (uint32_t i = 0; i < all.size(); ++i)
		if (needle.empty() || Lower(Shown(all[i].name)).contains(needle))
			shown.push_back(i);

	const auto add = [this](Material m) {
		m_editor.Checkpoint("sandbox.new.material");
		Document &d = m_editor.Doc();
		m_editor.material = d.AddMaterial(m.name, m.color);
		d.SetMaterial(m_editor.material, m);
	};
	std::vector<ui::MenuItem> presets;
	for (const auto &[name, preset] : MaterialPresets())
		presets.push_back(Action(name, [add, name, preset] {
			Material m = preset;
			m.name = String(ui::Tr(name));
			add(std::move(m));
		}));
	ui::WidgetBuilder bar = PanelBar().Children({
		ui::LineEdit().Id("material.filter").Bind(m_materialFilter).Placeholder(ui::Tr("sandbox.filter.by.name")).Icon(Ico(MI::SEARCH)).Height(27.f).Grow().MinWidth(0.f),
		ui::Button(ui::Tr("sandbox.library")).Id("material.presets").Icon(Ico(MI::AUTO_AWESOME)).Class("small").Tooltip(ui::Tr("sandbox.library.help")).DropMenu(std::move(presets)),
		ui::ToolButton(Ico(MI::ADD)).Id("material.new").Width(27.f).Height(27.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.new.material")).OnClick([this, add] {
			Material m;
			m.name = String(ui::TrF("sandbox.material.numbered", m_editor.Doc().Materials().size() + 1));
			m.color = {0.72f, 0.74f, 0.78f, 1.f};
			add(std::move(m));
		}),
		ui::ToolButton(Ico(MI::CONTENT_COPY)).Id("material.duplicate").Width(27.f).Height(27.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.duplicate")).Disabled(current >= all.size()).OnClick([this, add] {
			if (m_editor.material >= m_editor.Doc().Materials().size())
				return;
			Material m = m_editor.Doc().Materials()[m_editor.material];
			m.name = String(ui::TrF("sandbox.copy.of", Shown(m.name)));
			add(std::move(m));
		}),
	});

	const float width = m_dock.Size(m_dock.Find("materials") == Side::Count ? Side::Right : m_dock.Find("materials")) - 30.f;
	ui::WidgetBuilder page = ui::Column().Gap(8.f).Padding(8.f);
	if (shown.empty())
		page.Child(Hint(ui::TrF("sandbox.no.material.matches", m_materialFilter)));
	else
		page.Child(ui::CellGrid({
			.count = shown.size(),
			.columns = std::clamp(int(width / 78.f), 3, 12),
			.cellHeight = kThumbHeight,
			.gap = 5.f,
			.paint = [this, shown](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
				const std::vector<Material> &materials = m_editor.Doc().Materials();
				if (i >= shown.size() || shown[i] >= materials.size())
					return;
				const Material &m = materials[shown[i]];
				const ui::Theme &t = m_ui->GetTheme();
				const bool active = shown[i] == m_editor.material;
				c.FillRoundRect(r, 7.f, active ? sdl3::WithAlpha(t.accent, 46) : sdl3::Rgba(255, 255, 255, hovered ? 20 : 9));
				if (active)
					c.StrokeRoundRect(r, 7.f, t.accent, 1.5f);
				const float side = std::min(r.w - 12.f, r.h - 25.f);
				const sdl3::FRect ball{r.x + (r.w - side) * 0.5f, r.y + 5.f, side, side};
				if (sdl3::Texture *texture = MaterialThumbnail(m))
					c.Image(*texture, ball);
				else
					c.FillCircle(ball.x + side * 0.5f, ball.y + side * 0.5f, side * 0.46f, ToGfx(m.color));
				c.PushClip({r.x + 4.f, r.y, r.w - 8.f, r.h});
				const std::string name = Shown(m.name);
				const float w = c.MeasureText(name, 11.f);
				c.Text(r.x + std::max(4.f, (r.w - w) * 0.5f), r.y + r.h - 18.f, name, active ? t.text : t.textDim, 11.f);
				c.PopClip();
			},
			.onClick = [this, shown](size_t i, const ui::PointerEvent &e) {
				if (i >= shown.size() || shown[i] >= m_editor.Doc().Materials().size() || e.button != sdl3::MouseButton::Left)
					return;
				const bool target = !m_editor.Selection().IsEmpty() || !m_editor.SelectedEntities().empty();
				if (e.Alt() || !target) { // rien à peindre : la matière est prête pour l'outil Peinture
					m_editor.material = shown[i];
					if (!e.Alt() && m_workspace == "viewport")
						m_editor.SetTool(modeling::ToolKind::PAINT);
				} else {
					m_editor.PaintSelection(shown[i]);
				}
			},
			.tooltip = [this, shown](size_t i) { return i < shown.size() && shown[i] < m_editor.Doc().Materials().size() ? Shown(m_editor.Doc().Materials()[shown[i]].name) : std::string(); },
		}).Id("material.grid"));
	if (current >= all.size())
		return Sheet(std::move(bar), std::move(page), "materials.scroll");

	// ── Réglages du matériau courant ──
	const Material &mat = all[current];
	const auto read = [this](auto get) {
		return [this, get] {
			const std::vector<Material> &m = m_editor.Doc().Materials();
			return m_editor.material < m.size() ? get(m[m_editor.material]) : decltype(get(m[0])){};
		};
	};
	const auto slider = [&](std::string_view label, float Material::*field, float lo, float hi, float step, int decimals, std::string_view suffix = {}) {
		return ui::PropertyRow(ui::Tr(label), ui::Slider(lo, hi).Step(step).BindValue(read([field](const Material &m) { return m.*field; }), [this, field](float v) { EditMaterial("sandbox.material.edit", true, [&](Material &m) { m.*field = v; }); }).ShowValue(decimals, suffix).Width(kControlWidth));
	};
	const auto color = [&](std::string id, std::string_view label, modeling::Color Material::*field) {
		return ColorField("material." + id, ui::Tr(label), current, read([field](const Material &m) { return m.*field; }), [this, field](modeling::Color c) {
			EditMaterial("sandbox.material.edit", true, [&](Material &m) { m.*field = {c.r, c.g, c.b, (m.*field).a}; });
		});
	};
	page.Child(Card("card.material", "sandbox.material.rendering", MI::PALETTE, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(TextField("material.name", current, read([](const Material &m) { return Shown(m.name); }), [this](const std::string &text) {
			if (!text.empty())
				EditMaterial("sandbox.rename", true, [&](Material &m) { m.name = String(text); });
		}).Placeholder(ui::Tr("sandbox.name")));
		std::vector<std::string> kinds;
		for (const std::string_view k : kKinds)
			kinds.emplace_back(ui::Tr(k));
		col.Child(ChoiceOf(ui::Tr("sandbox.type"), std::move(kinds), read([](const Material &m) { return int(m.kind); }), [this](int i) { EditMaterial("sandbox.material.edit", false, [&](Material &m) { m.kind = MaterialKind(std::clamp(i, 0, int(std::size(kKinds)) - 1)); }); }));
		col.Child(color("color", "sandbox.color", &Material::color));
		if (mat.kind != MaterialKind::Unlit && mat.kind != MaterialKind::Checker && mat.kind != MaterialKind::Emissive)
			col.Child(slider("sandbox.roughness", &Material::roughness, 0.02f, 1.f, 0.01f, 2));
		if (mat.kind == MaterialKind::Pbr)
			col.Child(slider("sandbox.metallic", &Material::metallic, 0.f, 1.f, 0.01f, 2));
		if (mat.kind == MaterialKind::Emissive)
			col.Child(slider("sandbox.intensity", &Material::strength, 0.f, 20.f, 0.1f, 1));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.opacity"), ui::Slider(0.05f, 1.f).Step(0.01f).BindValue(read([](const Material &m) { return m.color.a; }), [this](float v) { EditMaterial("sandbox.material.edit", true, [&](Material &m) { m.color.a = v; }); }).ShowValue(2).Width(kControlWidth)));
		return col;
	}));
	page.Child(Card("card.texture", "sandbox.texture", MI::TEXTURE, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		std::vector<std::string> patterns{std::string(ui::Tr("sandbox.none"))};
		for (const generator::PatternKind k : generator::kPatternKinds)
			patterns.emplace_back(ui::Tr("sandbox.pattern." + std::string(generator::PatternName(k))));
		col.Child(ChoiceOf(ui::Tr("sandbox.pattern"), std::move(patterns), read([](const Material &m) {
			const auto it = m.pattern ? std::ranges::find(generator::kPatternKinds, *m.pattern) : generator::kPatternKinds.end();
			return it == generator::kPatternKinds.end() ? 0 : int(it - generator::kPatternKinds.begin()) + 1;
		}), [this](int i) {
			EditMaterial("sandbox.material.edit", false, [&](Material &m) { m.pattern = i <= 0 ? std::nullopt : std::optional(generator::kPatternKinds[std::min(size_t(i - 1), generator::kPatternKinds.size() - 1)]); });
		}));
		if (mat.pattern && mat.image.IsEmpty())
			col.Child(color("accent", "sandbox.second.color", &Material::accent));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.image"), ui::Row().Width(kControlWidth).Gap(3.f).AlignItems(ui::Align::Center).Children({
			TextField("material.image", current, read([](const Material &m) { return std::string(m.image); }), [this](const std::string &text) { EditMaterial("sandbox.material.edit", false, [&](Material &m) { m.image = String(text); }); }, false).Placeholder(ui::Tr("sandbox.none")).Grow().MinWidth(0.f),
			MiniButton(MI::FOLDER_OPEN, ui::Tr("sandbox.browse"), [this] { sdl3::dialog::ShowOpenFile(Answer(5), Window(), {{String(ui::Tr("sandbox.assets.images")), "png;jpg;jpeg;webp"}}, String(ExplorerRoot().string())); }),
			MiniButton(MI::CLOSE, ui::Tr("sandbox.clear"), [this] { EditMaterial("sandbox.material.edit", false, [](Material &m) { m.image = {}; }); }).Disabled(mat.image.IsEmpty()),
		})));
		const bool textured = mat.pattern || !mat.image.IsEmpty() || mat.kind == MaterialKind::Checker;
		if (textured) {
			col.Child(slider("sandbox.texture.scale", &Material::textureScale, 0.05f, 10.f, 0.05f, 2, " m"));
			if (mat.kind != MaterialKind::Checker && mat.kind != MaterialKind::Unlit)
				col.Child(ui::PropertyRow(ui::Tr("sandbox.bump"), ui::Slider(-30.f, 30.f).Step(0.5f).BindValue(read([](const Material &m) { return m.bump * 1000.f; }), [this](float v) { EditMaterial("sandbox.material.edit", true, [&](Material &m) { m.bump = v / 1000.f; }); }).ShowValue(1, " mm").Width(kControlWidth)));
		} else {
			col.Child(Hint(ui::Tr("sandbox.texture.help")));
		}
		return col;
	}));
	page.Child(Hint(ui::Tr("sandbox.materials.help")).Color(th.textDim));
	return Sheet(std::move(bar), std::move(page), "materials.scroll");
}

} // namespace sandbox
