#pragma once
/**
 * @file radar.hpp
 * @brief Graphique en toile d'araignée, pour la fabrique retenue : une branche par critère, un
 *        polygone par série. Les valeurs sont lues à chaque image ; si `onChange` est donné, la
 *        première série se règle en tirant ses sommets le long de leur branche.
 *
 * Le graphique occupe la place que lui donne la mise en page : il n'a pas de taille propre. Sans
 * libellés, il tient dans une vignette.
 */
#include <functional>
#include <string>
#include <vector>

#include "builder.hpp"

namespace ui {

struct RadarSeries {
	std::function<float(size_t axis)> get;
	Color color{0, 0, 0, 0}; ///< alpha nul : couleur d'accent du thème
	bool filled = true;		 ///< faux : contour seul (référence, comparaison)
};

struct RadarChartOptions {
	std::vector<std::string> labels = {}; ///< un par branche, déjà traduits ; vide : vignette
	size_t axes = 0;					  ///< nombre de branches si `labels` est vide
	std::vector<RadarSeries> series;	  ///< dessinées de la dernière à la première
	float min = 0.f, max = 100.f, step = 1.f;
	std::function<std::string(size_t axis)> value = {}; ///< texte sous le libellé
	std::function<void(size_t axis, float value)> onChange = {};
	std::function<void(size_t axis)> onReset = {}; ///< double-clic
	int rings = 4;
	sdl3::CanvasFont font = sdl3::CanvasFont::Regular;
};
[[nodiscard]] WidgetBuilder RadarChart(RadarChartOptions options);

} // namespace ui
