#pragma once
/// Plugin « skyblock » : îles à cultiver, cœur qui se régénère, défis.
#include <format>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

namespace skyblock {

using namespace voxelia::sdk;

inline constexpr int kSpacing = 160; ///< distance entre deux îles
inline constexpr int kGround = 64;	 ///< altitude de l'herbe
inline constexpr int kRadius = 7;

struct Island {
	int index = 0; ///< place dans l'archipel (0 : au centre du monde)
	std::string owner;
	std::vector<std::string> members = {};
	int mined = 0;						///< blocs tirés du cœur
	std::vector<std::string> done = {}; ///< défis relevés

	[[nodiscard]] bool Has(std::string_view name) const { return owner == name || std::ranges::contains(members, name); }
};

struct Islands {
	bool loaded = false;
	std::vector<Island> all = {};
	std::map<std::string, int> invites = {};		///< joueur → île qui l'invite
	std::map<std::string, int64_t> rescued = {}; ///< joueur → pas de jeu jusqu'auquel sa chute ne blesse pas
};

/// Vrai si le monde ouvert est un archipel : ailleurs, le plugin ne fait rien.
[[nodiscard]] bool Active();
[[nodiscard]] std::vector<Island> &All();
void SaveIslands();

/// Île d'un joueur ; nul s'il n'en a pas.
[[nodiscard]] Island *Of(std::string_view player);
/// Île occupée dont le territoire contient cette colonne.
[[nodiscard]] Island *At(int x, int z);
/// Milieu d'une place de l'archipel, en spirale autour du centre ; le cœur est à l'altitude `kGround`.
[[nodiscard]] Cell CenterOf(int index);
[[nodiscard]] inline Cell HeartOf(const Island &i) { return CenterOf(i.index); }
[[nodiscard]] inline Vec3 HomeOf(const Island &i) { return HeartOf(i).Center() + Vec3{2, 1.5, 0}; }

struct Tier {
	int from = 0; ///< blocs à tirer avant d'y arriver
	std::string name;
	size_t index = 0;
};
/// Un défi qui demande un autre plugin n'existe que s'il est actif.
[[nodiscard]] bool Offered(const Value &challenge);
[[nodiscard]] Tier TierOf(const Island &i);
[[nodiscard]] std::optional<Tier> NextTier(const Island &i);

void RegisterArchipelago(); ///< générateur
void RegisterIslands();		///< arrivée, équipe, protection, /island
void RegisterHeart();
void RegisterChallenges();

} // namespace skyblock
