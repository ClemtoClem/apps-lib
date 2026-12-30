#pragma once
/**
 * @file modes.hpp
 * @brief Modes de difficulté du joueur : un nom et des règles, enregistrés dans `modes.json` à côté
 *        des réglages.
 *
 * Le fichier peut être écrit à la main : une valeur absente vaut celle du mode normal, une valeur
 * hors bornes est ramenée dans les siennes.
 */
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "mute/core/rules.hpp"

namespace mute {

inline constexpr size_t kMaxModes = 64;

class ModeLibrary {
public:
	/// `file` : vide pour une bibliothèque en mémoire (tests).
	explicit ModeLibrary(std::filesystem::path file = {}) : m_file(std::move(file)) {}
	/// Fichier habituel.
	[[nodiscard]] static std::filesystem::path DefaultFile();

	void Load();
	[[nodiscard]] const std::vector<CustomMode> &All() const noexcept { return m_modes; }
	/// Rang du mode de ce nom, -1 s'il n'existe pas.
	[[nodiscard]] int Find(std::string_view name) const noexcept;
	/// `name` nettoyé et, s'il est pris par un autre mode que `except`, numéroté : « Nom 2 ».
	[[nodiscard]] std::string FreeName(std::string_view name, int except = -1) const;
	/// Ajoute (`index` hors de la liste) ou remplace, puis enregistre. Rend le rang, -1 si le fichier
	/// n'a pas pu être écrit ou si la liste est pleine : rien n'est alors changé.
	int Put(int index, CustomMode mode);
	/// Supprime puis enregistre ; faux, sans rien changer, en cas d'échec.
	bool Remove(int index);

private:
	[[nodiscard]] bool Write(const std::vector<CustomMode> &modes) const;
	std::filesystem::path m_file;
	std::vector<CustomMode> m_modes;
};

} // namespace mute
