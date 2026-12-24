// Métadonnées des scènes du remake ; les textes sont dans i18n/<langue>.json.
#include "asterix/story_data.hpp"

namespace asterix::story {

const Scene kScenes[] = {
	{"intro_chasse", "avant Gaule 1 : chasse, orage, village en flammes", 8},
	{"intro_panoramix", "avant Gaule 1 : César, la carte brisée, départ pour la Normandie", 6},
	{"normandie", "après Normandie 2 : groupe libéré sur le glacier, Falbala à Athènes", 7},
	{"grece", "après Grèce 2 : Falbala et Bonemine libérées, Agécanonix à Genève", 8},
	{"helvetie", "après Helvétie 2 : Assurancetourix prisonnier en Égypte", 8},
	{"egypte", "après Égypte 2 : Assurancetourix libéré, Abraracourcix à Rome", 9},
	{"victoire", "après Rome 2 : César vaincu, tous les Gaulois libérés", 8},
	{"epilogue", "retour au village : banquet final", 6},
};
const size_t kSceneCount = sizeof(kScenes) / sizeof(kScenes[0]);

} // namespace asterix::story
