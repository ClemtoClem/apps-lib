#pragma once
/**
 * @file reward.hpp
 * @brief Récompenses temporisées ou payées en monnaie virtuelle (remplacement des pubs).
 *
 * `RewardTimer` ne lit aucune horloge : `now` (secondes epoch) est fourni par
 * l'appelant, ce qui rend les tests déterministes et évite tout thread. `RewardService`
 * associe une place (`ad_rewarded_GOLD`…) à une règle et applique une limite
 * quotidienne simple via `DailyCounters`.
 */
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <dataio/node.hpp>

#include "gamekit/types.hpp"
#include "gamekit/wallet.hpp"

namespace gamekit {

/// Compte à rebours d'une récompense, exprimé en secondes epoch.
class RewardTimer {
public:
	/// Démarre (ou redémarre) le compte à rebours à `nowSeconds`.
	void Start(int64_t nowSeconds, int64_t durationSeconds);
	void Stop();

	[[nodiscard]] bool Started() const noexcept { return m_started; }
	/// Vrai si aucun timer n'est en cours, ou si la durée est écoulée.
	[[nodiscard]] bool Ready(int64_t nowSeconds) const noexcept;
	/// Secondes restantes (0 si prêt ou non démarré).
	[[nodiscard]] int64_t Remaining(int64_t nowSeconds) const noexcept;
	/// Consomme un timer prêt ; faux s'il n'a pas été démarré ou s'il n'est pas prêt.
	bool Claim(int64_t nowSeconds) noexcept;

	[[nodiscard]] int64_t StartTime() const noexcept { return m_start; }
	[[nodiscard]] int64_t Duration() const noexcept { return m_duration; }
	[[nodiscard]] int64_t ReadyAt() const noexcept { return m_start + m_duration; }

private:
	int64_t m_start = 0;
	int64_t m_duration = 0;
	bool m_started = false;
};

enum class RewardMode : uint8_t { Timer, Currency };

/// Règle d'une place de récompense.
struct RewardRule {
	String place;
	RewardMode mode = RewardMode::Timer;
	int64_t durationSeconds = 0;
	CurrencyAmount cost;
	std::vector<CurrencyAmount> grants;
	/// 0 : aucune limite quotidienne.
	int dailyLimit = 0;
};

enum class RewardStatus : uint8_t {
	Ok,
	UnknownPlace,
	NotReady,
	InsufficientFunds,
	DailyLimit,
};

/// Service de récompenses : règles, timers par place et compteurs quotidiens.
class RewardService {
public:
	RewardService();

	void AddRule(RewardRule rule);
	/// Charge la section `ads` d'un data pack ; rend le nombre de règles ajoutées.
	size_t Load(const dataio::NodePtr &ads);

	[[nodiscard]] const RewardRule *Find(StringView place) const noexcept;
	[[nodiscard]] RewardTimer *TimerFor(StringView place) noexcept;
	[[nodiscard]] const RewardTimer *TimerFor(StringView place) const noexcept;

	/// Vrai si la récompense est disponible maintenant (timer prêt, monnaie suffisante,
	/// limite quotidienne non atteinte). `day` vide conserve le jour courant.
	[[nodiscard]] bool Available(StringView place, const Wallet &wallet, int64_t nowSeconds,
								 StringView day = {}) const noexcept;
	/// Crédite les grants et consomme la ressource (timer ou monnaie).
	RewardStatus Claim(StringView place, Wallet &wallet, int64_t nowSeconds, StringView day = {});

	[[nodiscard]] DailyCounters &Counters() noexcept { return m_counters; }
	[[nodiscard]] const DailyCounters &Counters() const noexcept { return m_counters; }
	[[nodiscard]] const std::vector<RewardRule> &Rules() const noexcept { return m_rules; }

	/// Analyse une règle de la section `ads` (champs `place`, `mode`, `duration`,
	/// `cost`, `grants`, `dailyLimit`).
	[[nodiscard]] static Option<RewardRule> RuleFromNode(const dataio::NodePtr &node);

private:
	[[nodiscard]] int CountFor(StringView place, StringView day) const noexcept;

	std::vector<RewardRule> m_rules;
	std::unordered_map<String, RewardTimer, TransparentHash, TransparentEqual> m_timers;
	DailyCounters m_counters;
};

} // namespace gamekit
