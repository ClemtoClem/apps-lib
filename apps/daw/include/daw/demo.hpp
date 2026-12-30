#pragma once
/// @file demo.hpp — Projets de départ : gabarit vide et morceau de démonstration.
#include "daw/project.hpp"

namespace daw {

/// Une piste mélodique, une batterie en beat et ses fûts, prêts à jouer.
[[nodiscard]] Project MakeTemplate();
/// Morceau complet qui montre chaque éditeur : beats, basse, accords, mélodie, automation, effets.
[[nodiscard]] Project MakeDemo();

} // namespace daw
