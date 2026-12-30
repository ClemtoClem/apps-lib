#pragma once
/**
 * @file document.hpp
 * @brief Projet ouvert : modèle, fichier, historique d'annulation et constructeur de plans ; et le
 *        presse-papiers partagé par tous les projets ouverts.
 */
#include <chrono>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "daw/plan_builder.hpp"
#include "daw/project.hpp"

namespace daw {

class Document {
public:
	Document(Project initial, float sampleRate);

	Project project; ///< modifié en place, puis validé par `Commit`
	std::filesystem::path path;
	PlanBuilder plans;
	PlayScope scope;

	/// Valide les modifications depuis le dernier `Commit` ; `label` : clé de traduction du geste. Des
	/// validations de même `merge` rapprochées (< 1 s) forment une seule étape. Sans changement réel,
	/// ne fait rien et rend faux.
	bool Commit(std::string_view label, std::string_view merge = {});
	bool Undo();
	bool Redo();
	/// Un plugin a été chargé, rechargé ou retiré : le projet et tout l'historique suivent.
	void Upgrade();
	[[nodiscard]] bool CanUndo() const noexcept { return !m_undo.empty(); }
	[[nodiscard]] bool CanRedo() const noexcept { return !m_redo.empty(); }
	/// Clé du geste qui serait annulé ou rétabli (vide si aucun).
	[[nodiscard]] std::string_view UndoLabel() const noexcept { return m_undo.empty() ? std::string_view{} : m_undo.back().label; }
	[[nodiscard]] std::string_view RedoLabel() const noexcept { return m_redo.empty() ? std::string_view{} : m_redo.back().label; }

	/// Augmente à chaque changement validé, annulé ou rétabli : l'interface et le plan s'y calent.
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }
	[[nodiscard]] bool Dirty() const noexcept { return m_current != m_saved; }
	void MarkSaved() noexcept { m_saved = m_current; }
	/// Instantané validé, partageable avec un autre thread (enregistrement, export).
	[[nodiscard]] std::shared_ptr<const Project> Snapshot() const noexcept { return m_current; }
	/// L'instantané enregistré peut dater d'avant les dernières modifications.
	void MarkSaved(std::shared_ptr<const Project> written) noexcept { m_saved = std::move(written); }

private:
	struct Step {
		std::shared_ptr<const Project> state;
		std::string label;
	};
	static constexpr size_t kMaxSteps = 200;
	std::shared_ptr<const Project> m_current, m_saved;
	std::deque<Step> m_undo, m_redo;
	std::string m_merge;
	std::chrono::steady_clock::time_point m_last{};
	uint64_t m_revision = 1;
};

/// Contenu copié, indépendant du projet d'origine : les sons et les motifs voyagent avec.
struct Clipboard {
	struct Tracks {
		std::vector<Track> tracks;	 ///< dans l'ordre
		std::vector<Track> patterns; ///< pistes de l'éditeur de beats, réduites aux motifs des pistes Beat copiées
		std::map<Id, Sample> samples;
	};
	struct Clips {
		std::vector<std::pair<int, Clip>> clips; ///< (rang dans `lanes`, extrait) ; débuts relatifs
		std::vector<int> lanes;					 ///< décalage de chaque piste d'origine depuis la première
		Tracks source;							 ///< ces pistes, sans leurs extraits : recréées si la destination n'en a pas
	};
	struct Notes {
		std::vector<Note> notes; ///< débuts relatifs
	};
	struct Points {
		std::vector<Point> points; ///< ticks relatifs, valeurs de 0 à 1 sur la course du réglage : collables sur un autre
	};
	struct Effects {
		std::vector<EffectState> effects;
		std::map<Id, Sample> samples{};
	};
	std::variant<std::monostate, Clips, Tracks, Notes, Points, Effects> data;
	const Project *origin = nullptr; ///< comparé, jamais lu : le projet a pu être fermé
	[[nodiscard]] bool Empty() const noexcept { return data.index() == 0; }
};

[[nodiscard]] Clipboard CopyClips(const Project &from, std::span<const Id> clips);
[[nodiscard]] Clipboard CopyTracks(const Project &from, std::span<const Id> tracks);

/// Colle des extraits à partir du tick `at` et de la piste du morceau de rang `lane`. Une piste du
/// mauvais type est sautée ; il en est créé au besoin. Rend les nouveaux extraits.
std::vector<Id> PasteClips(Project &to, const Clipboard &from, int lane, int64_t at);
/// Colle des pistes à la fin, avec motifs, effets d'instrument et sons. Rend les nouvelles pistes.
std::vector<Id> PasteTracks(Project &to, const Clipboard &from);
/// Colle des effets à la fin de la chaîne d'un canal.
std::vector<Id> PasteEffects(Project &to, const Clipboard &from, Id channel);

} // namespace daw
