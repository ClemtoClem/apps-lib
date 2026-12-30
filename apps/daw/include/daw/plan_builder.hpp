#pragma once
/**
 * @file plan_builder.hpp
 * @brief Traduit un `Project` en `audio::Plan` : motifs dépliés, muets et solos appliqués, courbes
 *        d'automation reliées aux réglages. Les nœuds (instruments, tranches, effets) survivent d'un
 *        plan au suivant : modifier le morceau pendant la lecture ne coupe aucun son.
 */
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "daw/project.hpp"

namespace daw {

/// Ce que joue le transport.
struct PlayScope {
	enum class Mode : uint8_t { Song, Beat, Clip };
	Mode mode = Mode::Song;
	Id focus = 0;	   ///< `Beat` : piste Beat ; `Clip` : extrait de notes
	bool loop = true;  ///< `Song` : respecte la zone de boucle du projet
	Id only = 0;	   ///< seule piste audible (export d'une piste) ; 0 : toutes
	bool operator==(const PlayScope &) const = default;
};

class PlanBuilder {
public:
	explicit PlanBuilder(float sampleRate) : m_rate(sampleRate) {}
	[[nodiscard]] float SampleRate() const noexcept { return m_rate; }

	/// Construit le plan. Le graphe invalide (impossible après `Sanitize`) rend nullptr.
	[[nodiscard]] std::unique_ptr<audio::Plan> Build(const Project &project, const PlayScope &scope = {});

	/// Applique une valeur tout de suite, sans nouveau plan (potard tourné pendant la lecture).
	void Apply(const Target &target, float value);
	/// Réglages vivants visés (valeur automatisée courante) ; nullptr s'il n'est pas encore construit.
	[[nodiscard]] std::pair<std::shared_ptr<audio::ParamSet>, size_t> Live(const Target &target) const;
	/// Mesures publiées par l'effet ou l'instrument visé (`param` ignoré) ; nullptr s'il n'est pas construit.
	[[nodiscard]] std::shared_ptr<audio::OutputSet> Outputs(const Target &target) const;
	[[nodiscard]] audio::Strip *TrackStrip(Id track) const;
	[[nodiscard]] audio::Strip *ChannelStrip(Id channel) const;
	/// Rang du canal dans le graphe (0 : master ou inconnu).
	[[nodiscard]] size_t ChannelIndex(Id channel) const;

private:
	struct TrackNode {
		std::shared_ptr<audio::Strip> strip;
		std::shared_ptr<audio::Instrument> instrument;
		std::vector<audio::SamplePtr> samples;
		uint32_t generation = 0;
	};
	struct EffectNode {
		std::shared_ptr<audio::Effect> effect;
		std::vector<audio::SamplePtr> samples;
		uint32_t generation = 0;
		Id serial = 0; ///< distingue deux nœuds successifs du même effet
	};
	/// Forme du graphe : le même graphe sert tant qu'elle ne change pas (queues conservées).
	struct Shape {
		std::vector<Id> ids;
		bool operator==(const Shape &) const = default;
	};
	[[nodiscard]] std::shared_ptr<audio::MixGraph> Graph(const Project &project);

	float m_rate;
	std::unordered_map<Id, TrackNode> m_tracks;
	std::unordered_map<Id, std::shared_ptr<audio::Strip>> m_channels;
	std::unordered_map<Id, EffectNode> m_effects;
	std::map<std::pair<Id, Id>, std::shared_ptr<audio::ParamSet>> m_sends;
	std::unordered_map<Id, size_t> m_channelIndex;
	std::shared_ptr<audio::ParamSet> m_transport = std::make_shared<audio::ParamSet>(audio::Plan::TransportInfos());
	std::shared_ptr<audio::MixGraph> m_graph;
	Shape m_shape;
	Id m_serial = 0;
};

} // namespace daw
