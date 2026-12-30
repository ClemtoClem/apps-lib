#pragma once
/**
 * @file lan.hpp
 * @brief Annonce et recherche de parties sur le réseau local (UDP, une annonce par seconde).
 *
 * L'hôte d'une session diffuse une courte annonce avec `Announcer` ; `Scanner` tient la liste des
 * annonces récentes. `app` filtre les programmes entre eux. Le contenu d'une annonce vient du
 * réseau : il est borné et validé au décodage, et ne sert qu'à l'affichage et à la connexion.
 */
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <core/option.hpp>
#include <core/result.hpp>

namespace net::lan {

inline constexpr uint16_t kDefaultPort = 48710;
inline constexpr uint64_t kAnnounceEveryMs = 1000, kExpiresMs = 3500;
inline constexpr size_t kMaxText = 64;

struct Advert {
	std::string app;	 ///< programme et version du protocole (« mute/2 »)
	std::string name;	 ///< nom de la partie ou de l'hôte
	std::string info;	 ///< détail libre (carte, difficulté)
	uint32_t sessionId = 0;
	uint16_t tcpPort = 0;
	uint8_t players = 0, maxPlayers = 0;
	bool started = false;
};

struct Found {
	Advert advert;
	std::string address;
	uint64_t seenMs = 0;
};

[[nodiscard]] std::vector<uint8_t> Encode(const Advert &advert);
/// Rien si le datagramme n'est pas une annonce bien formée.
[[nodiscard]] Option<Advert> Decode(std::span<const uint8_t> data);

class Announcer {
public:
	[[nodiscard]] static Result<std::unique_ptr<Announcer>, std::string> Open(uint16_t port = kDefaultPort);
	~Announcer();
	/// À appeler à chaque image : n'émet qu'une fois par seconde.
	void Update(const Advert &advert, uint64_t nowMs);

private:
	Announcer();
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

class Scanner {
public:
	[[nodiscard]] static Result<std::unique_ptr<Scanner>, std::string> Open(std::string app, uint16_t port = kDefaultPort);
	~Scanner();
	/// Lit les annonces reçues et oublie les parties muettes. Vrai si la liste a changé.
	bool Poll(uint64_t nowMs);
	[[nodiscard]] const std::vector<Found> &Games() const noexcept;

private:
	Scanner();
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

} // namespace net::lan
