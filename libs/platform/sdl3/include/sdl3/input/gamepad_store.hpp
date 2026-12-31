#pragma once
/**
 * @file gamepad_store.hpp
 * @brief Registre partagé des manettes utilisées (référence GUID) et de leurs configurations.
 *
 * Le fichier est commun à toutes les applications apps-lib :
 * `$XDG_DATA_HOME/apps-lib/gamepads.json` (par défaut `~/.local/share/apps-lib/gamepads.json`,
 * `core::UserDataRoot() / "gamepads.json"`). Chaque manette y est référencée par le GUID SDL
 * de son modèle ; on y conserve son nom, son type, son mapping SDL et les profils JSON de
 * chaque application (par exemple les touches de MUTE).
 */
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "sdl3/core/guid.hpp"
#include "sdl3/input/input.hpp"

namespace sdl3 {

class GamepadStore {
public:
	explicit GamepadStore(std::filesystem::path file = DefaultFile());

	/// Chemin du fichier partagé entre les applications apps-lib.
	[[nodiscard]] static std::filesystem::path DefaultFile();
	[[nodiscard]] const std::filesystem::path &FilePath() const noexcept { return m_file; }
	/// Clé texte d'une manette (GUID SDL).
	[[nodiscard]] static std::string Key(const Guid &guid);

	/// Mémorise la manette (GUID, nom, type, mapping SDL, date) dans le fichier partagé.
	bool Remember(const Gamepad &pad);
	bool Remember(const Guid &guid, std::string_view name, int type, std::string_view mapping);
	[[nodiscard]] bool Contains(const Guid &guid) const;

	/// Enregistre le profil JSON d'une application pour cette manette (chaîne vide : l'efface).
	bool SetProfile(const Guid &guid, std::string_view app, std::string_view profileJson);
	/// Profil JSON d'une application pour cette manette, vide s'il n'existe pas.
	[[nodiscard]] std::string Profile(const Guid &guid, std::string_view app) const;
	/// Enregistrement JSON complet d'une manette, vide si elle est inconnue.
	[[nodiscard]] std::string Record(const Guid &guid) const;
	/// Mapping SDL enregistré pour cette manette, vide s'il n'y en a pas.
	[[nodiscard]] std::string Mapping(const Guid &guid) const;
	/// Toutes les références (GUID) enregistrées, dans l'ordre du fichier.
	[[nodiscard]] std::vector<Guid> References() const;

private:
	std::filesystem::path m_file;
};

} // namespace sdl3
