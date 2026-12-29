#pragma once
/**
 * @file bundle.hpp
 * @brief Personnage en fichiers ordinaires : dossier de travail et archive à partager.
 *
 * Les deux ont le même contenu, que n'importe quel logiciel sait ouvrir :
 *
 *     avatar.json            corps, visage, vêtements du catalogue, réglages de chaque pièce
 *     models/<pièce>.obj     maillages
 *     images/<nom>.png       textures peintes ou importées
 *     sounds/<nom>.wav|ogg   sons joués par les animations
 *     animations/<nom>.json  clés de posture
 *
 * L'archive (`.voxavatar`, un zip) ne sert qu'au transport : l'importer l'extrait dans un nouveau dossier de travail,
 * et tout ce qui y est modifié ensuite est relu. Seuls les fichiers ci-dessus sont extraits.
 */
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "voxelia/avatar/appearance.hpp"

namespace voxelia::avatar {

/// Contenu d'un dossier ou d'une archive : chemin relatif, octets.
using BundleFiles = std::map<std::string, std::vector<uint8_t>>;

struct BundleLimits {
	size_t entries = 400;
	size_t fileBytes = 8u << 20, allBytes = 40u << 20;
	int imageSide = 4096; ///< une image plus grande que `PieceImage::kMaxSide` est réduite à la lecture
};
struct BundleResult {
	std::optional<Appearance> look;
	std::vector<std::string> skipped; ///< fichiers présents mais illisibles ou hors limites
	std::string error;				  ///< clé i18n ; vide : lu
	std::filesystem::path folder;	  ///< dossier extrait (`ImportBundle`)
};

inline constexpr const char *kBundleExtension = "voxavatar";

[[nodiscard]] BundleFiles PackLook(const Appearance &look);
[[nodiscard]] BundleResult UnpackLook(const BundleFiles &files, const BundleLimits &limits = {});

/// Empreinte de chaque fichier.
using BundleHashes = std::map<std::string, uint64_t>;
[[nodiscard]] BundleHashes HashFiles(const BundleFiles &files);

/// Met le dossier à jour : seuls les fichiers changés sont récrits, ceux d'une pièce supprimée sont retirés. `keep` :
/// fichiers à ne pas toucher (illisibles : leur auteur les répare peut-être). `written` reçoit les empreintes.
bool WriteFolder(const Appearance &look, const std::filesystem::path &folder, const std::vector<std::string> &keep = {}, BundleHashes *written = nullptr);
[[nodiscard]] BundleResult ReadFolder(const std::filesystem::path &folder, const BundleLimits &limits = {});
/// Réunit `look` et les fichiers qu'un autre logiciel a changés depuis `base` (empreintes de la dernière écriture).
[[nodiscard]] BundleResult MergeFolder(const Appearance &look, const BundleHashes &base, const std::filesystem::path &folder);
/// Empreinte des noms, tailles et dates du dossier : elle change quand un autre logiciel y écrit.
[[nodiscard]] uint64_t FolderStamp(const std::filesystem::path &folder);
/// Dossier libre dans `parent`, d'après le nom du personnage.
[[nodiscard]] std::filesystem::path FreeFolder(const std::filesystem::path &parent, std::string_view name);

/// Rend une clé i18n d'erreur, vide si l'archive est écrite.
[[nodiscard]] std::string ExportBundle(const Appearance &look, const std::filesystem::path &file);
/// Lit l'archive sans rien écrire (zip, 7z, tar…).
[[nodiscard]] BundleResult ReadBundle(const std::filesystem::path &file, const BundleLimits &limits = {});
/// Lit l'archive, puis l'extrait dans un nouveau dossier de `parent`.
[[nodiscard]] BundleResult ImportBundle(const std::filesystem::path &file, const std::filesystem::path &parent, const BundleLimits &limits = {});

/// Image, son ou maillage venu d'un fichier quelconque, ramené dans les limites.
[[nodiscard]] std::optional<PieceImage> LoadPieceImage(std::string_view name, const std::vector<uint8_t> &bytes, int most = BundleLimits{}.imageSide);
[[nodiscard]] std::vector<uint8_t> ReadBytes(const std::filesystem::path &file, size_t most); ///< vide : absent ou trop gros

} // namespace voxelia::avatar
