#pragma once
/**
 * @file scene_api.hpp
 * @brief Méthodes JSON de la scène (groupes, faces, matériaux, scripts, ambiance), sans fenêtre ni GPU :
 *        l'éditeur seul suffit, donc elles se testent sans application.
 *
 * Longueurs en mètres, angles en degrés, Y vers le haut. Chaque appel qui modifie la scène fait un pas
 * d'annulation ; un appel refusé ne change rien.
 */
#include <remote/api.hpp>

#include "sandbox/editor/editor.hpp"

namespace sandbox {

/// Ajoute à `api` les méthodes `scene.*`, `entity.*`, `face.*`, `material.*`, `script.*`, `environment.set` et
/// `document.undo` / `document.redo`. `editor` doit vivre plus longtemps que `api`.
void RegisterSceneApi(remote::Api &api, Editor &editor);

/// Point `[x, y, z]`.
[[nodiscard]] remote::Json PointJson(const math::FVector3 &p);
[[nodiscard]] Result<math::FVector3, remote::Error> ReadPoint(const remote::Json &value, std::string_view what);

} // namespace sandbox
