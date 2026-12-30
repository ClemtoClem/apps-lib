#pragma once
/// @file presets.hpp — Préréglages d'instruments : fournis avec l'application, ou de l'utilisateur
/// (un fichier JSON chacun, `foundation.dataio`).
#include <filesystem>
#include <string>
#include <vector>

#include <core/result.hpp>

#include <audio/soundfont.hpp>

#include "daw/project.hpp"

namespace daw {

struct Preset {
	std::string id;		  ///< « factory/warm_pad », ou chemin du fichier
	std::string name;	  ///< clé de traduction (fournis) ou nom saisi
	std::string category; ///< clé de traduction
	bool factory = true;
	InstrumentState state;
	int previewKey = 60;
	std::filesystem::path soundFont; ///< programme rangé à côté d'un préréglage de l'utilisateur ; vide sinon
};

[[nodiscard]] const std::vector<Preset> &FactoryPresets();
/// Préréglage d'usine par identifiant court (« warm_pad ») ; le défaut de l'instrument s'il est inconnu.
[[nodiscard]] InstrumentState FactoryState(std::string_view id);
/// Lit les `*.json` d'un dossier ; un fichier illisible est ignoré.
[[nodiscard]] std::vector<Preset> LoadUserPresets(const std::filesystem::path &directory);
class PluginHost;
/// Instruments des plugins en service : un préréglage par défaut chacun, puis ceux de leurs dossiers `presets`.
[[nodiscard]] std::vector<Preset> PluginPresets(const PluginHost &host);
/// Écrit un préréglage. Le programme d'une banque SoundFont est rangé à côté, dans un `.sf2` ; les sons
/// d'un échantillonneur ne sont pas inclus. Rend le chemin créé.
[[nodiscard]] Result<std::filesystem::path, std::string> SaveUserPreset(const std::filesystem::path &directory, std::string_view name, const InstrumentState &state, const audio::SoundProgram *program = nullptr);

} // namespace daw
