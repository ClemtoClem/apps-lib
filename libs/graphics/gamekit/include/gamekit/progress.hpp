#pragma once
/**
 * @file progress.hpp
 * @brief Progression d'un jeu à niveaux (`save.txt`) et langue de l'interface au lancement.
 */
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace gamekit {

/// Entier au début de `text`, sinon `fallback`.
[[nodiscard]] int IntOr(std::string_view text, int fallback) noexcept;

/// « mm:ss ».
[[nodiscard]] std::string FormatTime(float seconds);

/// Partie en cours et préférences, enregistrées en lignes `clé=valeur`.
struct Progress {
	bool exists = false; ///< un fichier a été lu ou écrit
	bool started = false;
	int level = 0;
	int score = 0;
	std::string language;
	int quality = 2; ///< 0 à 2

	/// `<données de l'application>/save.txt`.
	[[nodiscard]] static std::filesystem::path DefaultPath(std::string_view appName);
	/// Lit `path` ; valeurs ramenées dans leurs bornes, valeurs par défaut si le fichier manque.
	[[nodiscard]] static Progress Load(const std::filesystem::path &path, int levelCount);
	/// Écrit `path` ; faux (et un avertissement) si c'est impossible.
	bool Save(const std::filesystem::path &path);
};

/// Langue demandée par `--lang=` : un code (« fr ») ou un rang dans la liste des langues.
struct LanguageChoice {
	int index = -1; ///< −1 : non demandée
	std::string code;

	[[nodiscard]] static LanguageChoice Parse(std::string_view value);
};

/// Charge les catalogues de `appName` (source « fr », repli « en ») puis la langue : celle demandée, sinon `saved`, sinon
/// celle du système. Rend son rang dans `i18n::Languages()`.
[[nodiscard]] size_t SetupLanguage(std::string_view appName, const std::string &saved, const LanguageChoice &asked);
/// Langue suivante (`delta` = 1) ou précédente (−1) ; rend le rang de la langue courante.
[[nodiscard]] size_t CycleLanguage(size_t current, int delta);

} // namespace gamekit
