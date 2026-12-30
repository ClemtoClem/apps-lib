#pragma once
/**
 * @file storage.hpp
 * @brief Fichier de projet `.sounddb` : une base `foundation.sql` (instantané unique, écrit de façon
 *        atomique, protégé par CRC) avec une table par entité et les sons embarqués en blobs.
 */
#include <filesystem>
#include <string>

#include <core/result.hpp>

#include "daw/project.hpp"

namespace daw {

inline constexpr std::string_view kProjectExtension = ".sounddb";
inline constexpr int kFormatVersion = 1;

/// Écrit tout le projet. En cas d'erreur, le fichier existant est intact.
[[nodiscard]] Result<bool, std::string> SaveProject(const Project &project, const std::filesystem::path &path);
/// Lit et assainit un projet. Tables, colonnes ou réglages inconnus sont ignorés, les absents prennent
/// leur défaut ; un fichier d'un format plus récent est refusé.
[[nodiscard]] Result<Project, std::string> LoadProject(const std::filesystem::path &path);

/// Encodage d'un son pour la base : entiers 16 bits si le son y tient exactement, sinon flottants ;
/// un seul canal si les deux sont identiques. Aucune perte dans les deux cas.
struct EncodedSample {
	std::string format; ///< « s16 », « f32 », ou « sf2 » pour un programme de banque SoundFont
	int channels = 2;
	std::vector<uint8_t> bytes;
};
[[nodiscard]] EncodedSample EncodeSample(const audio::SampleBuffer &sample);
[[nodiscard]] Result<audio::SampleBuffer, std::string> DecodeSample(std::string_view format, int channels, float rate, std::span<const uint8_t> bytes);

} // namespace daw
