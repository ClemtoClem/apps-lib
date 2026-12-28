#pragma once
/**
 * @file warden.hpp
 * @brief Avertissements et journal de modération, partagés par les plugins d'un serveur (bibliothèque « warden_lib »).
 *
 * Un plugin qui en dépend l'ajoute à `plugin.json` (« dependencies ») et à `plugin.toml`
 * (`[include] private = […, "../warden_lib/include"]`). Tout est enregistré dans la base du monde.
 */
#include <string>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

namespace warden {

namespace sdk = voxelia::sdk;

struct Entry {
	std::string who, action, detail, when; ///< `when` : date et heure du serveur
};

/// Note un fait : « place », « break », « warn », « mute »… `detail` peut contenir un message `i18n::Msg`.
inline void Log(std::string_view who, std::string_view action, std::string_view detail, sdk::Cell at = {}) {
	(void)sdk::voxel::CallService("warden_lib:log", who, action, detail, at.x, at.y, at.z);
}
/// Derniers faits, du plus récent au plus ancien ; `who` vide : tous les joueurs.
[[nodiscard]] inline std::vector<Entry> History(std::string_view who, int count = 10) {
	std::vector<Entry> out;
	const sdk::Value rows = sdk::voxel::CallService("warden_lib:history", who, count);
	for (const sdk::Value &r : rows.Items())
		out.push_back({r.Str("who"), r.Str("action"), r.Str("detail"), r.Str("at")});
	return out;
}
/// Ce qui est arrivé à un bloc, du plus récent au plus ancien.
[[nodiscard]] inline std::vector<Entry> Around(sdk::Cell at, int count = 5) {
	std::vector<Entry> out;
	const sdk::Value rows = sdk::voxel::CallService("warden_lib:block", at.x, at.y, at.z, count);
	for (const sdk::Value &r : rows.Items())
		out.push_back({r.Str("who"), r.Str("action"), r.Str("detail"), r.Str("at")});
	return out;
}

/// Avertit un joueur ; rend le nombre d'avertissements qu'il a reçus. Diffuse « player_warned » {name, reason, count}.
inline int Warn(std::string_view who, std::string_view reason) { return sdk::voxel::CallService("warden_lib:warn", who, reason).AsInt(); }
[[nodiscard]] inline int Warnings(std::string_view who) { return sdk::voxel::CallService("warden_lib:warnings", who).AsInt(); }
inline void Forgive(std::string_view who) { (void)sdk::voxel::CallService("warden_lib:forgive", who); }

} // namespace warden
