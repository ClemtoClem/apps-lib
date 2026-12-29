#pragma once
/**
 * @file library.hpp
 * @brief Bibliothèque de modèles du personnage : pièces de départ que le joueur porte, modifie et réenregistre.
 *
 * Un modèle est modelé sur le corps de référence ; `PlacePieces` l'adapte ensuite à chaque corps. Rien n'est
 * figé : une fois ajouté, il devient une `MeshPiece` ordinaire dont tous les sommets sont modifiables.
 */
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "voxelia/avatar/piece.hpp"

namespace voxelia::avatar {

enum class PieceGroup : uint8_t { Head, Face, Neck, Torso, Arms, Waist, Legs, Feet, Back, Held, Hair, Body, Count };
[[nodiscard]] const char *PieceGroupId(PieceGroup g) noexcept;

struct PieceTemplate {
	std::string id; ///< nom affiché : clé `ui.avatar.piece.<id>`
	PieceGroup group = PieceGroup::Torso;
	PieceKind kind = PieceKind::Accessory;
};
/// Menu de l'inspecteur qui propose des pièces de la bibliothèque.
enum class PieceTopic : uint8_t { Head, Eyes, Features, Ears, Horns, Hair, Body, Chest, Lower, Wings, Tail, Extras, Count };
[[nodiscard]] const std::vector<PieceTemplate> &PieceTemplates();
[[nodiscard]] const PieceTemplate *FindPieceTemplate(std::string_view id);
/// Vrai si le modèle `id`, rangé dans `group`, a sa place dans ce menu.
[[nodiscard]] bool Suits(PieceTopic topic, std::string_view id, PieceGroup group) noexcept;
/// Groupe d'une pièce portée : celui de son modèle, sinon d'après sa nature et la partie du corps qui la tient.
[[nodiscard]] PieceGroup GroupOf(const MeshPiece &piece);
/// Pièce neuve d'après un modèle : bibliothèque, partie du corps (`body_…`) ou catalogue de vêtements et d'accessoires.
[[nodiscard]] std::optional<MeshPiece> MakePiece(const Appearance &look, std::string_view id);

} // namespace voxelia::avatar
