#pragma once
/**
 * @file assets.hpp
 * @brief Bibliothèque d'assets d'un document : images (PNG) et polices stockées en brut,
 *        organisées dans des répertoires virtuels (chemin « images/… », « fonts/… »),
 *        dédupliquées par contenu, référencées par des liens symboliques `@asset:`.
 *
 * Un lien d'asset est une chaîne portée par la propriété `Link` d'un nœud (image) :
 *  - `@asset:chemin_dans_la_base`                     → asset du stockage local du document ;
 *  - `@asset:chemin_package_os:chemin_dans_la_base`   → asset d'un package lié (fichier `.packdb`).
 *
 * Les paquets d'assets (`.packdb`) sont des instantanés `foundation.sql` contenant une table
 * `meta` et une table `assets` : ils s'importent (contenu copié dans le document) ou se
 * référencent (les assets restent dans le fichier package).
 */
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "document/types.hpp"

namespace doc {

enum class AssetKind : uint8_t { Image, Font };

using AssetId = uint64_t;
inline constexpr AssetId kNoAsset = 0;

/// Préfixe des liens symboliques d'assets.
inline constexpr std::string_view kAssetScheme = "@asset:";

/// Un asset : octets bruts (PNG pour une image, fichier de police pour une police) et
/// métadonnées ; `path` est son emplacement dans la base (« images/logo.png »).
struct Asset {
	std::string path;
	AssetKind kind = AssetKind::Image;
	std::string mime;			   ///< « image/png », « image/jpeg », « font/ttf », …
	uint32_t width = 0, height = 0; ///< images uniquement
	std::vector<uint8_t> data;
};

/// Mode d'utilisation d'un paquet d'assets : lié (les ressources restent dans le fichier
/// `.packdb`, nécessaire pour ouvrir le document) ou intégré (le contenu est copié dans le
/// document à l'importation).
enum class PackageMode : uint8_t { Linked, Embedded };

/// Paquet d'assets référencé par un document.
struct Package {
	std::string name; ///< nom affiché
	std::string path; ///< chemin du fichier `.packdb` sur le disque
	PackageMode mode = PackageMode::Linked;
};

/// Lien `@asset:` résolu : un asset local (package vide) ou un asset de package lié.
struct AssetRef {
	std::string package; ///< chemin du fichier `.packdb` sur le disque ; vide : stockage local
	std::string path;	 ///< chemin de la ressource dans la base (« images/… », « fonts/… »)
	bool valid = false;
};

/// Analyse un lien `@asset:…` ; `AssetRef{valid=false}` si le lien n'est pas un lien d'asset.
[[nodiscard]] AssetRef ParseAssetLink(std::string_view link) noexcept;
/// Reconstruit le lien d'asset d'une référence (inverse de `ParseAssetLink`).
[[nodiscard]] std::string MakeAssetLink(const AssetRef &ref);
/// Vrai si `link` est un lien d'asset (`@asset:…`).
[[nodiscard]] inline bool IsAssetLink(std::string_view link) noexcept {
	return link.starts_with(kAssetScheme);
}

/// Enregistre des assets dans un paquet `.packdb` (instantané `foundation.sql` : tables `meta`,
/// `assets`). Écriture atomique.
[[nodiscard]] Status SavePackage(const std::vector<Asset> &assets, const std::filesystem::path &path);
/// Lit un paquet `.packdb` et rend ses assets, dans l'ordre d'enregistrement.
[[nodiscard]] DocResult<std::vector<Asset>> LoadPackage(const std::filesystem::path &path);

} // namespace doc
