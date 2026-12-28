#pragma once
/**
 * @file toolkit.hpp
 * @brief Outils communs aux plugins (bibliothèque « toolkit »).
 *
 * Un plugin qui en dépend l'ajoute à `plugin.json` (« dependencies ») et à `plugin.toml`
 * (`[include] private = […, "../toolkit/include"]`). Les données partagées passent par les services du plugin
 * `toolkit` ; le reste est compilé dans le plugin qui l'inclut.
 */
#include <format>
#include <string>
#include <utility>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

namespace toolkit {

namespace sdk = voxelia::sdk;

/// Durée lisible : « 1:07.35 », ou « 1:07 » sans les centièmes.
[[nodiscard]] inline std::string Time(double seconds, bool hundredths = true) {
	const auto total = static_cast<int64_t>(std::max(0.0, seconds) * 100 + 0.5);
	const int64_t minutes = total / 6000, whole = total / 100 % 60;
	return hundredths ? std::format("{}:{:02}.{:02}", minutes, whole, total % 100) : std::format("{}:{:02}", minutes, whole);
}

/// Affichage et classement d'un tableau : durée (la plus courte gagne) ou points (le plus haut gagne).
enum class Order { Time, Points };

struct Record {
	std::string name;
	double value = 0;
};

/// Propose un résultat ; vrai s'il améliore celui de ce joueur.
inline bool Submit(std::string_view board, std::string_view name, double value, Order order) {
	return sdk::voxel::CallService("toolkit:submit", board, name, value, order == Order::Time).Truthy();
}
/// Meilleurs résultats, du premier au dernier.
[[nodiscard]] inline std::vector<Record> Top(std::string_view board, int count = 5) {
	std::vector<Record> out;
	const sdk::Value rows = sdk::voxel::CallService("toolkit:top", board, count);
	for (const sdk::Value &r : rows.Items())
		out.push_back({r.Str("name"), r.Num("value")});
	return out;
}
[[nodiscard]] inline std::optional<double> Best(std::string_view board, std::string_view name) {
	const sdk::Value v = sdk::voxel::CallService("toolkit:best", board, name);
	return v.IsNumber() ? std::optional(v.AsNumber()) : std::nullopt;
}

/// Décompte à l'écran : `players()` est relu chaque seconde (on peut arriver ou partir), puis `done()`.
/// `players` vide avant la fin : le décompte s'arrête sans appeler `done`.
template <typename Players, typename Done> void Countdown(int seconds, Players players, Done done) {
	const std::vector<sdk::Entity> list = players();
	if (list.empty())
		return;
	for (const sdk::Entity p : list) {
		sdk::game::Title(p, seconds > 0 ? std::to_string(seconds) : sdk::i18n::Msg("plugin.toolkit.msg.go"), {}, 1);
		sdk::game::Sound(seconds > 0 ? "ui_click" : "level_up", sdk::entity::Pos(p));
	}
	if (seconds <= 0)
		return done();
	(void)sdk::voxel::After(1, [seconds, players = std::move(players), done = std::move(done)]() mutable { Countdown(seconds - 1, players, done); });
}

} // namespace toolkit
