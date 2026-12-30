#pragma once
/**
 * @file mode_editor.hpp
 * @brief État de l'écran « Modes de difficulté » : le mode montré, son brouillon et la bibliothèque.
 *
 * Les modes intégrés et celui d'un hôte se consultent et se copient ; seuls ceux du joueur se
 * modifient. Rien n'est écrit avant `Save`.
 */
#include <cstdint>
#include <string>

#include "mute/core/modes.hpp"
#include "mute/core/world.hpp"

namespace mute {

class ModeEditor {
public:
	/// Numéros des modes : 0 … `kPresets` − 1 intégrés, puis ceux de la bibliothèque.
	static constexpr int kDraft = -1; ///< nouveau, jamais enregistré
	static constexpr int kHost = -2;  ///< celui de la partie en cours, absent de la bibliothèque

	ModeLibrary library;
	CustomMode draft{{}, RulesOf(Difficulty::Standard)}; ///< affiché, et modifié si `Editable`
	int tab = 0;	 ///< 0 graphiques, 1 paramètres
	int subject = 0; ///< 0 robot, puis 1 + espèce

	[[nodiscard]] int Chosen() const noexcept { return m_chosen; }
	[[nodiscard]] bool Editable() const noexcept { return m_chosen == kDraft || m_chosen >= kPresets; }
	[[nodiscard]] bool Dirty() const noexcept { return m_chosen == kDraft || (m_chosen >= kPresets && draft != m_kept); }
	/// Change quand l'écran doit être remonté.
	[[nodiscard]] uint32_t Version() const noexcept { return m_version; }

	/// Montre le mode de `mission`, sauf si un brouillon attend.
	void Open(const MissionSetup &mission);
	/// Montre un mode ; un brouillon non enregistré est perdu.
	void Show(int index);
	/// Commence un nouveau mode à partir des règles affichées.
	void Duplicate(std::string_view name);
	/// Enregistre ; faux si le fichier n'a pas pu être écrit.
	bool Save();
	/// Supprime le mode affiché ; faux si le fichier n'a pas pu être écrit.
	bool Remove();
	/// Revient à la version enregistrée ; un nouveau mode est abandonné.
	void Revert();
	/// Met la mission dans le mode affiché.
	void Apply(MissionSetup &mission) const;

private:
	CustomMode m_kept; ///< version enregistrée
	CustomMode m_host; ///< mode de la partie
	int m_chosen = int(Difficulty::Standard);
	uint32_t m_version = 0;
};

} // namespace mute
