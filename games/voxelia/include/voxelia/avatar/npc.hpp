#pragma once
/**
 * @file npc.hpp
 * @brief Apparence des PNJ et accessoires des créatures, décrites dans la fiche JSON de l'entité.
 *
 * `appearance` donne à une créature à deux jambes un corps de personnage : espèce, couleurs, vêtements de la
 * bibliothèque, animations, objets tenus. Une valeur en liste est tirée au sort ; `variants` borne le nombre
 * d'individus différents, qui partagent alors maillage et texture. `accessories` pose des pièces de la même
 * bibliothèque sur les parties d'un modèle quelconque : elles suivent la partie et ne la traversent pas.
 */
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/node.hpp>
#include <voxel/model.hpp>

#include "voxelia/avatar/appearance.hpp"

namespace voxelia::avatar {

inline constexpr int kMaxNpcVariants = 24;

struct NpcLook {
	std::shared_ptr<const Appearance> look;
	std::string right, left;		  ///< objets tenus (identifiants)
	std::array<std::string, 4> armor; ///< tête, torse, jambes, pieds
};
/// Chemin d'un fichier de plugin (« vanilla:avatars/guard.zip ») ; vide : introuvable.
using NpcFiles = std::function<std::filesystem::path(std::string_view)>;

/// Nombre d'individus différents d'une fiche `appearance` ou `accessories` ; 1 sans tirage.
[[nodiscard]] int NpcVariants(const dataio::NodePtr &node);
/// Personnage `variant` d'une fiche : toujours le même pour les mêmes arguments. `skin` : image portée si la fiche le demande.
[[nodiscard]] NpcLook MakeNpcLook(const dataio::NodePtr &node, std::string_view kind, int variant, std::string_view skin = {}, const NpcFiles &files = {});
/// La fiche habille l'image (`skin`) de la créature au lieu d'un corps coloré.
[[nodiscard]] bool NpcWearsSkin(const dataio::NodePtr &node);
/// Entrées de `wear` (et `accessories`) dont l'identifiant n'existe pas : contrôle des plugins.
[[nodiscard]] std::vector<std::string> UnknownNpcPieces(const dataio::NodePtr &node);

/// Image d'une matière ajoutée à un modèle.
struct AccessoryImage {
	int width = 0, height = 0;
	std::vector<uint8_t> rgba;
};
/// Pose les accessoires de l'individu `variant` : parties de plus dans `model`, une matière par accessoire.
[[nodiscard]] std::vector<AccessoryImage> Accessorize(voxel::Model &model, const dataio::NodePtr &node, std::string_view kind, int variant);

/// Apparence d'un individu : « image#rang ». Le rang est absent des images choisies par un plugin.
struct LookId {
	std::string_view skin;
	std::optional<int> variant;
};
[[nodiscard]] LookId SplitLook(std::string_view id) noexcept;
[[nodiscard]] std::string JoinLook(std::string_view skin, int variant);

} // namespace voxelia::avatar
