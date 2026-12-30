#pragma once
/**
 * @file mixer.hpp
 * @brief Table de mixage : tranches (volume, panoramique, muet, solo, mesure) et graphe de canaux
 *        reliés par des départs, avec chaînes d'effets et compensation de latence.
 *
 * Le canal 0 est le master. Le graphe est construit hors du thread audio par `MixGraph::Build`, qui
 * refuse les cycles ; il est ensuite parcouru sans allocation, des sources vers le master.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <core/result.hpp>

#include "audio/effect.hpp"
#include "audio/meter.hpp"
#include "audio/parameter.hpp"

namespace audio {

/// Tranche commune aux pistes et aux canaux : gain et panoramique lissés, mesure en sortie.
class Strip {
public:
	enum Param : size_t { kVolume, kPan, kMute, kSolo, kCount };
	explicit Strip(float sampleRate);

	[[nodiscard]] static std::span<const ParamInfo> Infos() noexcept;
	[[nodiscard]] ParamSet &Params() noexcept { return *m_params; }
	[[nodiscard]] const ParamSet &Params() const noexcept { return *m_params; }
	[[nodiscard]] const std::shared_ptr<ParamSet> &SharedParams() const noexcept { return m_params; }
	[[nodiscard]] StereoMeter &Meter() noexcept { return m_meter; }
	[[nodiscard]] bool Muted() const noexcept { return m_params->GetBool(kMute); }
	[[nodiscard]] bool Soloed() const noexcept { return m_params->GetBool(kSolo); }

	/// Applique la tranche en place. `audible` faux : coupée par le solo d'une autre.
	void Process(float *left, float *right, size_t frames, bool audible) noexcept;

private:
	float m_rate;
	std::shared_ptr<ParamSet> m_params;
	Smoother m_left, m_right;
	StereoMeter m_meter;
	bool m_primed = false;
};

/// Départ vers un autre canal, après la tranche. Unique réglage : « amount » (gain).
struct Send {
	size_t target = 0; ///< rang du canal d'arrivée
	std::shared_ptr<ParamSet> params{};
	[[nodiscard]] static std::span<const ParamInfo> Infos() noexcept;
};

struct Channel {
	std::shared_ptr<Strip> strip;
	std::vector<std::shared_ptr<Effect>> inserts;
	std::vector<Send> sends; ///< vides pour le master ; un canal sans départ n'est pas entendu
};

class MixGraph {
public:
	/// Erreur : graphe vide, départ vers un canal inconnu, départ du master, cycle.
	[[nodiscard]] static Result<std::shared_ptr<MixGraph>, std::string> Build(std::vector<Channel> channels, float sampleRate);

	[[nodiscard]] size_t ChannelCount() const noexcept { return m_nodes.size(); }
	/// Retard du master sur les pistes, en échantillons.
	[[nodiscard]] size_t Latency() const noexcept { return m_latency; }

	// ── Thread audio ────────────────────────────────────────────────────
	/// Vide les entrées avant d'y verser les pistes.
	void Begin(size_t frames) noexcept;
	/// Ajoute une piste à l'entrée du canal `channel` (master si hors bornes).
	void Add(size_t channel, const float *left, const float *right, size_t frames) noexcept;
	/// Traite tous les canaux ; `frames` ≤ `kBlockFrames`.
	void Process(size_t frames, const Transport &transport = {}) noexcept;
	/// Sortie du canal `channel` après `Process`.
	[[nodiscard]] const float *Left(size_t channel) const noexcept { return m_nodes[channel].left.data(); }
	[[nodiscard]] const float *Right(size_t channel) const noexcept { return m_nodes[channel].right.data(); }
	/// Oublie queues et retards.
	void Reset() noexcept;

private:
	/// Retard fixe d'un bloc stéréo.
	struct Compensation {
		size_t delay = 0;
		std::array<DelayLine, 2> lines;
		void Apply(float *left, float *right, size_t frames) noexcept;
	};
	struct Edge {
		size_t target = 0;
		std::shared_ptr<ParamSet> params;
		Smoother gain{0.f, 0.008f};
		Compensation align;
		float rate = 48000.f;
		bool primed = false;
	};
	struct Node {
		std::shared_ptr<Strip> strip;
		std::vector<std::shared_ptr<Effect>> inserts;
		std::vector<Edge> edges;
		Compensation direct; ///< pistes jouées droit dans ce canal
		std::array<float, kBlockFrames> trackLeft{}, trackRight{}, left{}, right{};
		bool before = false, after = false; ///< reliés à un canal en solo (amont, aval)
	};
	std::vector<Node> m_nodes;
	std::vector<size_t> m_order; ///< sources d'abord, master à la fin
	size_t m_latency = 0;
};

} // namespace audio
