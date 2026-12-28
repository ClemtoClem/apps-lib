#pragma once
/// Affichage tête haute en interface retenue : l'arbre est construit une fois par échelle et par
/// langue, puis suit `HudModel` par liaison. Un élément absent est masqué, donc ni mis en page
/// ni dessiné ; viseur, cases et jauges sont peints par la partie (`HudPainters`).
#include <functional>
#include <memory>
#include <string>

#include <ui/retained.hpp>

namespace voxelia {

/// Contenu affiché, relu à chaque image.
struct HudModel {
	std::string hint, itemName, state, info, debug;
	std::string targetName, targetText, targetFacts;
	std::string boardTitle, boardLeft, boardRight, title, subtitle; ///< panneau et grand titre des plugins
	bool showBoard = false, showBoardTitle = false, showTitle = false, showSubtitle = false;
	bool crosshair = false, showHint = false, showItemName = false, showState = false, showInfo = false, showDebug = false, showHelp = false;
	bool showTarget = false, showTargetIcon = false, showTargetText = false, showTargetFacts = false;
	bool showGauges = false, showXp = false, showVitals = false, showArmorAir = false, showOffhand = false;
	float itemNameAlpha = 1.f, helpAlpha = 1.f, titleAlpha = 1.f; ///< fondus de disparition (0..1)
};

/// Dessins propres au jeu, dans la boîte calculée par la mise en page.
struct HudPainters {
	using Paint = std::function<void(sdl3::Canvas &, const sdl3::FRect &)>;
	Paint crosshair, targetIcon, hotbar, offhand, gauges, xp, vitals, armorAir;
};

class HudView {
public:
	HudView(ui::Context &immediate, HudPainters painters);
	/// Met l'arbre à jour depuis `model` et l'affiche dans `area` à l'échelle `scale`.
	void Present(const HudModel &model, const sdl3::FRect &area, float scale, float dt);
	[[nodiscard]] const ui::Ui &Tree() const noexcept { return *m_ui; }

private:
	[[nodiscard]] ui::WidgetBuilder Build(float s, float top);
	void SizeTarget(float s, float maxWidth);

	std::unique_ptr<ui::Ui> m_ui;
	HudPainters m_painters;
	HudModel m_model; ///< variables liées aux widgets
	uint64_t m_targetKey = 0;
};

} // namespace voxelia
