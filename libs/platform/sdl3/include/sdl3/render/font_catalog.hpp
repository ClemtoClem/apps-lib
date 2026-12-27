#pragma once
/**
 * @file font_catalog.hpp
 * @brief Choix des fichiers de police : listes ordonnées de candidats (polices livrées dans
 *        `assets/fonts`, puis Linux, Android, Windows, macOS), variante grasse déduite du nom,
 *        chaîne de repli commune (symboles, chinois, japonais, coréen, thaï).
 *
 * Aucun dossier n'est parcouru : seule l'existence des candidats est testée, une fois.
 * Les variables d'environnement `APPS_LIB_FONT` et `APPS_LIB_MONO_FONT` passent en premier.
 */
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sdl3 {

/// Fichiers TTF/OTF des familles ; un chemin vide ou introuvable retombe sur `regular`
/// (ou sur une police système).
struct CanvasFontSet {
	std::string regular, bold, mono, icons;
};

/// Police de repli : fichier et face (collections TTC), fichier gras facultatif.
struct FallbackFont {
	std::string path;
	int face = 0;
	std::string bold;
	bool operator==(const FallbackFont &) const = default;
};

/// Premier candidat existant (chemins relatifs localisés par `filesystem::LocateResource`) ; vide sinon.
[[nodiscard]] std::string FirstFont(std::span<const std::string_view> candidates);
/// Fichier gras voisin de `regular` (« -Regular. » → « -Bold. »…) ; vide s'il n'existe pas.
[[nodiscard]] std::string DeriveBold(std::string_view regular);

/// Noto Sans et Noto Sans Bold pour l'interface, JetBrains Mono pour le code, Material Icons ;
/// polices du système si les fichiers livrés manquent. Valable quel que soit le dossier de lancement.
[[nodiscard]] CanvasFontSet DefaultFontSet();

/// Langue des textes affichés (« ja », « zh-CN »…), commune à tous les canvas : choisit la
/// variante des idéogrammes, dont le dessin diffère entre le japonais et le chinois.
void SetTextLanguage(std::string_view code);
[[nodiscard]] const std::string &TextLanguage() noexcept;
/// Augmente à chaque changement de langue des textes.
[[nodiscard]] uint64_t TextLanguageVersion() noexcept;
/// Polices de repli installées, dans l'ordre d'essai, pour la langue des textes en vigueur.
[[nodiscard]] const std::vector<FallbackFont> &FallbackChain();

} // namespace sdl3
