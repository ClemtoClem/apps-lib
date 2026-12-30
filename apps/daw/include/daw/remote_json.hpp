#pragma once
/**
 * @file remote_json.hpp
 * @brief Traduction du modèle en JSON et inverse, pour l'API de l'application (`remote.cpp`).
 *
 * Les positions et durées sont en temps (noires) ; un réglage se désigne par un chemin :
 * « track:3/volume », « instrument:3/cutoff », « channel:0/pan », « effect:12/mix », « send:2>0/amount »,
 * « transport/bpm ». Textes et erreurs sont en anglais : ils sont lus par des programmes.
 */
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include <remote/api.hpp>

#include "daw/project.hpp"

namespace daw {

/// Dernière position acceptée, en temps.
inline constexpr double kMaxBeat = double(kMaxTick) / double(kBeat);
[[nodiscard]] constexpr double ToBeats(int64_t ticks) noexcept { return double(ticks) / double(kBeat); }
[[nodiscard]] int64_t ToTicks(double beats) noexcept;

[[nodiscard]] std::string TargetPath(const Target &target);
[[nodiscard]] std::optional<Target> ParseTargetPath(std::string_view path);
/// Propriétaire seul : « effect:12 », « transport ».
[[nodiscard]] std::string OwnerPath(const Target &target);
[[nodiscard]] std::span<const audio::ParamInfo> OwnerParams(Project &project, const Target &owner);

/// Fiche d'un réglage : bornes, échelle, unité, choix.
[[nodiscard]] remote::Json ParamInfoJson(const audio::ParamInfo &info);
/// Valeur donnée en nombre, en texte (« -6 dB », « saw ») ou en booléen ; en liste de pas pour un séquenceur.
[[nodiscard]] Result<float, remote::Error> ReadParam(const audio::ParamInfo &info, const remote::Json &value, float current);

[[nodiscard]] Result<Note, remote::Error> ReadNote(const remote::Json &value);
[[nodiscard]] Result<Point, remote::Error> ReadPoint(const remote::Json &value, const audio::ParamInfo *info);
/// Notes d'une rangée de pas : « X..x..o. », ou des vélocités de 0 à 1.
[[nodiscard]] Result<std::vector<Note>, remote::Error> ReadSteps(const remote::Json &value, int64_t stepTicks, int key);

/// Change les champs présents dans `fields` ; le reste est gardé. Rien n'est changé en cas d'erreur.
[[nodiscard]] std::optional<remote::Error> ReadClip(Project &project, const Track &track, Clip &clip, const remote::Args &fields);
/// Paramètres lus par `ReadClip`, à déclarer par les méthodes qui l'appellent.
[[nodiscard]] std::vector<remote::Param> ClipParams();

/// `content` : notes et points compris.
[[nodiscard]] remote::Json ClipJson(const Project &project, const Track &track, const Clip &clip, bool content);
[[nodiscard]] remote::Json TrackJson(const Project &project, const Track &track, bool clips);
[[nodiscard]] remote::Json ChannelJson(const Project &project, const ChannelState &channel);
[[nodiscard]] remote::Json SampleJson(Id id, const Sample &sample);

} // namespace daw
