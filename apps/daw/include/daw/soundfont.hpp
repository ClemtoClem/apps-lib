#pragma once
/**
 * @file soundfont.hpp
 * @brief Banques SoundFont (`.sf2`) côté application : où les trouver, les ouvrir sans les charger,
 *        en tirer un programme que le projet embarque.
 *
 * Un projet ne garde que les programmes joués, jamais la banque entière ni son chemin : il s'ouvre à
 * l'identique sur une machine qui n'a pas la banque.
 */
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <audio/soundfont.hpp>
#include <core/result.hpp>

#include "daw/project.hpp"

namespace daw {

/// Banque connue du navigateur. `font` est nul si le fichier n'a pas pu être lu.
struct SoundFontFile {
	std::filesystem::path path;
	std::shared_ptr<const audio::SoundFont> font;
	std::string error;
	[[nodiscard]] std::string Title() const { return font ? font->Title() : path.stem().string(); }
};

/// `.sf2`, ou `.sf3` pour que son refus soit expliqué.
[[nodiscard]] bool IsSoundFont(const std::filesystem::path &path);
/// Lit les tables seulement. Tout thread.
[[nodiscard]] SoundFontFile OpenSoundFont(const std::filesystem::path &path);
/// Banques des dossiers et de leurs sous-dossiers proches, sans doublon (liens compris), triées par
/// chemin dans chaque dossier. Tout thread.
[[nodiscard]] std::vector<std::filesystem::path> FindSoundFonts(std::span<const std::filesystem::path> folders);
/// Dossier de l'application, ceux de LMMS chez l'utilisateur, puis ceux du système.
[[nodiscard]] std::vector<std::filesystem::path> SoundFontFolders();

/// Programme `preset` de la banque, prêt à embarquer. Tout thread.
[[nodiscard]] Result<Sample, std::string> LoadProgram(const audio::SoundFont &font, size_t preset);
/// Instrument qui joue le son `program` du projet.
[[nodiscard]] InstrumentState ProgramState(Id program);
/// « 000:024  Guitare nylon ».
[[nodiscard]] std::string ProgramLabel(const audio::SoundFontPreset &preset);

} // namespace daw
