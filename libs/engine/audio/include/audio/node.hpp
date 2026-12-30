#pragma once
/**
 * @file node.hpp
 * @brief Ce que les effets et les instruments ont en commun : le transport qu'ils suivent et la fiche
 *        qui les décrit.
 *
 * Les types natifs et ceux qu'une application enregistre (`RegisterEffect`, `RegisterInstrument`)
 * partagent un même registre. Une fiche enregistrée n'est jamais détruite : les tables de réglages
 * rendues par le registre restent valides pendant toute la vie du programme.
 */
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "audio/parameter.hpp"

namespace audio {

/// Position musicale au début du bloc traité.
struct Transport {
	float bpm = 120.f;
	double beat = 0.0; ///< noires depuis le début du morceau
	bool playing = false;
};

/// Fiche d'un type d'effet ou d'instrument.
struct NodeInfo {
	std::string_view id;	   ///< identifiant stable (fichiers de projet, traduction)
	std::string_view category{}; ///< famille, pour les menus ; facultatif
	std::span<const ParamInfo> params{};
	std::span<const OutputInfo> outputs{};
	size_t samples = 0;		 ///< sons attendus par la fabrique
	bool available = true;	 ///< faux : type connu dont le code n'est pas chargé (l'effet laisse passer, l'instrument se tait)
	uint32_t generation = 0; ///< augmente quand la fabrique change : les nœuds vivants sont à refaire
};

} // namespace audio
