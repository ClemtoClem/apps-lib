#include "voxelia/game/hud_view.hpp"

#include <algorithm>

#include <ui/i18n.hpp>

#include "voxelia/ui/style.hpp"

namespace voxelia {

namespace {

constexpr std::string_view kHelpKeys[] = {"hud.help.lmb",		"hud.help.rmb",	   "hud.help.mmb",	   "hud.help.drop", "hud.help.sneak",
										  "hud.help.inventory", "hud.help.camera", "hud.help.gesture", "hud.help.hud"};
constexpr int kSlots = 9;

uint8_t Fade(float alpha, float full = 255.f) noexcept { return uint8_t(full * std::clamp(alpha, 0.f, 1.f)); }

/// Encart translucide.
ui::WidgetBuilder Plate(uint8_t alpha, float radius, const math::Sides &padding) {
	return ui::Column().Background(sdl3::Rgba(0, 0, 0, alpha)).BorderRadius(math::Corners{radius, radius, radius, radius}).Padding(padding);
}

} // namespace

HudView::HudView(ui::Context &immediate, HudPainters painters) : m_ui(style::MakeUi(immediate)), m_painters(std::move(painters)) {
	m_ui->SetBlocked(true); // jamais survolé ni cliqué : la souris vise le monde
}

ui::WidgetBuilder HudView::Build(float s, float top) {
	const ui::Theme &th = m_ui->GetTheme();
	HudModel &m = m_model;
	const auto pad = [s](float x, float y) { return math::Sides{x * s, y * s, x * s, y * s}; };
	const auto pinned = [](ui::WidgetBuilder w, ui::Anchor anchor) { return std::move(w.Position(ui::Position::Absolute).Anchor(anchor)); };
	const float slot = 44.f * s, gap = 4.f * s, barW = kSlots * slot + (kSlots - 1) * gap + 10.f * s, barH = slot + 10.f * s;
	const float icon = 11.f * s;

	ui::WidgetBuilder root = ui::Box().Id("hud");
	// Le regard porte au centre de la fenêtre, pas de la zone affichée (`top` : barre de titre).
	const auto fromEye = [top](float offset) { return ui::Length(50.f, ui::Unit::Pct, offset - top * 0.5f); };
	root.Child(pinned(ui::Custom(m_painters.crosshair).Width(20.f * s).Height(20.f * s).BindVisible(m.crosshair), ui::Anchor::Top).Top(fromEye(-10.f * s)));
	root.Child(pinned(ui::Column(), ui::Anchor::Top).Top(fromEye(14.f * s))
				   .Child(ui::Label("").Bind(m.hint).BindVisible(m.showHint).FontSize(12.f * s).Color(th.text).Padding(pad(9.f, 3.f))
							  .Background(sdl3::WithAlpha(th.accent, 70)).BorderRadius(math::Corners{4.f * s, 4.f * s, 4.f * s, 4.f * s})));

	// Objet visé : icône, nom, description, caractéristiques.
	root.Child(pinned(ui::Row().Id("hud.target").Gap(10.f * s).AlignItems(ui::Align::Center).Padding(pad(10.f, 10.f)).Background(sdl3::Rgba(10, 12, 18, 170))
						  .BorderRadius(math::Corners{8.f * s, 8.f * s, 8.f * s, 8.f * s}).BindVisible(m.showTarget),
					  ui::Anchor::Top)
				   .Top(10.f * s)
				   .Children({
					   ui::Custom(m_painters.targetIcon).Width(34.f * s).Height(34.f * s).Shrink(0.f).BindVisible(m.showTargetIcon),
					   ui::Column().Id("hud.target.body").Children({
						   ui::Label("").Bind(m.targetName).Bold().FontSize(15.f * s).Color(th.text),
						   ui::Label("").Bind(m.targetText).BindVisible(m.showTargetText).WordWrap().FontSize(12.f * s).Color(sdl3::WithAlpha(th.text, 215)),
						   ui::Label("").Bind(m.targetFacts).BindVisible(m.showTargetFacts).FontSize(12.f * s).Color(th.textDim),
					   }),
				   }));

	// Barre d'outils et, au-dessus, tout ce qui concerne le joueur (de haut en bas).
	root.Child(pinned(ui::Column().Gap(6.f * s).AlignItems(ui::Align::Center), ui::Anchor::Bottom)
				   .Bottom(10.f * s)
				   .Children({
					   ui::Label("").Id("hud.item").Bind(m.itemName).BindVisible(m.showItemName).FontSize(15.f * s).Padding(pad(10.f, 3.f))
						   .BorderRadius(math::Corners{4.f * s, 4.f * s, 4.f * s, 4.f * s}),
					   ui::Custom(m_painters.armorAir).Width(barW).Height(icon).BindVisible(m.showArmorAir),
					   ui::Custom(m_painters.vitals).Width(barW).Height(icon).BindVisible(m.showVitals),
					   ui::Custom(m_painters.xp).Width(barW).Height(18.f * s).BindVisible(m.showXp),
					   ui::Custom(m_painters.hotbar).Width(barW).Height(barH),
				   }));
	root.Child(pinned(ui::Custom(m_painters.offhand).Width(barH).Height(barH).BindVisible(m.showOffhand), ui::Anchor::Bottom)
				   .Left(ui::Length(50.f, ui::Unit::Pct, -barW * 0.5f - 12.f * s - barH)).Bottom(10.f * s));

	root.Child(pinned(Plate(140, 5.f * s, pad(10.f, 4.f)).BindVisible(m.showState), ui::Anchor::Top).Top(100.f * s)
				   .Child(ui::Label("").Bind(m.state).FontSize(13.f * s).Color(th.text)));
	root.Child(pinned(Plate(110, 6.f * s, pad(10.f, 5.f)).BindVisible(m.showInfo), ui::Anchor::TopLeft).Left(10.f * s).Top(10.f * s)
				   .Child(ui::Label("").Bind(m.info).FontSize(12.f * s).Color(th.text)));

	// Plugins : cadrans (vitesse, carburant…) en bas à gauche, hors de la barre d'outils.
	root.Child(pinned(ui::Custom(m_painters.gauges).Width(412.f * s).Height(132.f * s).BindVisible(m.showGauges), ui::Anchor::BottomLeft).Left(10.f * s).Bottom(10.f * s));

	// Plugins : panneau (score, chrono…) au milieu du bord droit, grand titre au-dessus du viseur.
	root.Child(pinned(Plate(140, 6.f * s, pad(12.f, 8.f)).Gap(4.f * s).BindVisible(m.showBoard), ui::Anchor::Right).Right(10.f * s)
				   .Children({
					   ui::Label("").Bind(m.boardTitle).BindVisible(m.showBoardTitle).Bold().FontSize(14.f * s).Color(th.accent),
					   ui::Row().Gap(18.f * s).Justify(ui::Justify::SpaceBetween).Children({
						   ui::Label("").Bind(m.boardLeft).FontSize(13.f * s).Color(th.text),
						   ui::Label("").Bind(m.boardRight).FontSize(13.f * s).Color(th.text),
					   }),
				   }));
	root.Child(pinned(ui::Column().Id("hud.title").Gap(2.f * s).AlignItems(ui::Align::Center).BindVisible(m.showTitle), ui::Anchor::Top)
				   .Top(ui::Length(24.f, ui::Unit::Pct, 0.f))
				   .Children({
					   ui::Label("").Id("hud.title.text").Bind(m.title).Bold().FontSize(40.f * s).Padding(pad(16.f, 4.f))
						   .BorderRadius(math::Corners{8.f * s, 8.f * s, 8.f * s, 8.f * s}),
					   ui::Label("").Id("hud.title.sub").Bind(m.subtitle).BindVisible(m.showSubtitle).FontSize(18.f * s).Padding(pad(12.f, 3.f))
						   .BorderRadius(math::Corners{6.f * s, 6.f * s, 6.f * s, 6.f * s}),
				   }));

	std::string help;
	for (const std::string_view key : kHelpKeys)
		help += (help.empty() ? "" : "\n") + std::string(ui::Tr(key));
	root.Child(pinned(Plate(128, 6.f * s, pad(10.f, 6.f)).Id("hud.help").BindVisible(m.showHelp), ui::Anchor::TopRight).Right(10.f * s).Top(58.f * s)
				   .Child(ui::Label(help).Id("hud.help.text").FontSize(12.f * s)));
	root.Child(pinned(Plate(150, 0.f, math::Sides{6.f, 4.f, 6.f, 6.f}).BindVisible(m.showDebug), ui::Anchor::TopLeft).Left(8.f).Top(6.f)
				   .Child(ui::Label("").Bind(m.debug).FontSize(13.f).Color(sdl3::Rgba(230, 236, 245))));
	return root;
}

/// Largeur de l'encart de l'objet visé : celle du texte, dans la limite de `maxWidth`.
void HudView::SizeTarget(float s, float maxWidth) {
	const uint64_t key = ui::Signature{}.Add(m_model.targetName).Add(m_model.targetText).Add(m_model.targetFacts).Add(s).Add(maxWidth)
							 .Add(m_ui->Canvas().MetricsVersion()).value;
	if (key == m_targetKey)
		return;
	m_targetKey = key;
	sdl3::Canvas &c = m_ui->Canvas();
	const float width = std::max({c.MeasureText(m_model.targetName, 15.f * s, sdl3::CanvasFont::Bold), c.MeasureText(m_model.targetText, 12.f * s),
								  c.MeasureText(m_model.targetFacts, 12.f * s)});
	m_ui->Find("hud.target.body").SetWidth(std::min(width + 1.f, maxWidth));
}

void HudView::Present(const HudModel &model, const sdl3::FRect &area, float s, float dt) {
	m_model = model;
	if (m_ui->Rebuild(ui::Signature{}.Add(s).Add(area.y).Add(ui::I18n().Version()).value, [&] { return Build(s, area.y); }))
		m_targetKey = 0;
	const ui::Theme &th = m_ui->GetTheme();
	if (model.showTarget)
		SizeTarget(s, std::min(460.f * s, area.w * 0.4f));
	if (model.showItemName)
		m_ui->Find("hud.item").SetColor(sdl3::WithAlpha(th.text, Fade(model.itemNameAlpha))).SetBackground(sdl3::Rgba(0, 0, 0, Fade(model.itemNameAlpha, 128.f)));
	if (model.showHelp) {
		m_ui->Find("hud.help").SetBackground(sdl3::Rgba(0, 0, 0, Fade(model.helpAlpha, 128.f)));
		m_ui->Find("hud.help.text").SetColor(sdl3::WithAlpha(th.text, Fade(model.helpAlpha)));
	}
	if (model.showTitle)
		for (const std::string_view id : {"hud.title.text", "hud.title.sub"})
			m_ui->Find(id).SetColor(sdl3::WithAlpha(th.text, Fade(model.titleAlpha))).SetBackground(sdl3::Rgba(0, 0, 0, Fade(model.titleAlpha, 110.f)));
	m_ui->Present(dt, area);
}

} // namespace voxelia
