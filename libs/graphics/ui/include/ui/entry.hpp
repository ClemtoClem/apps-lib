#pragma once
/**
 * @file entry.hpp
 * @brief Bulle de saisie : un ou plusieurs champs accrochés à un widget ou à un point dessiné, pour
 *        taper une valeur exacte là où la souris ne fait que l'approcher.
 *
 * L'application garde un `EntryModel`, l'ouvre depuis un menu ou un double-clic et, tant qu'il est
 * ouvert, pose `EntryBubble` au-dessus de son arbre, comme une boîte modale. Chaque champ lit son texte
 * à la frappe : la note dessous dit ce qui a été compris, ou pourquoi c'est refusé.
 *
 *   entry.Open("Coupure", {{.text = "440 Hz", .read = [](const std::string &s) { return ReadHertz(s); }}},
 *              ui.MenuOwnerBounds(), [&] { SetCutoff(entry.fields[0].text); });
 *   …
 *   if (entry.open)
 *       stack.Child(ui::EntryBubble(entry, theme));   // signature de l'arbre : `entry.version`
 *
 * Entrée valide, Tab change de champ, Échap abandonne. Un clic ailleurs valide aussi, comme dans un
 * champ numérique, sans rien toucher dessous ; une saisie illisible est alors abandonnée.
 */
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "builder.hpp"

namespace ui {

struct Theme;

struct EntryReading {
	bool valid = true;
	std::string note{}; ///< valeur comprise, ou raison du refus
};
struct EntryField {
	std::string label{}; ///< facultatif
	std::string text{};	 ///< texte proposé, puis tapé
	std::function<EntryReading(const std::string &text)> read = {}; ///< absent : tout est accepté
};

struct EntryModel {
	static constexpr size_t kMaxFields = 4;

	bool open = false;
	uint64_t version = 0; ///< change à chaque ouverture et fermeture
	std::string title;
	std::array<EntryField, kMaxFields> fields; ///< adresses fixes : les champs affichés y écrivent
	size_t count = 0;
	sdl3::FRect anchor{};
	bool acceptUnchanged = false; ///< les textes proposés sont eux-mêmes une réponse (demande, pas correction)

	/// Ouvre la bulle près de `target` ; `accepted` est appelé si des textes ont changé (ou `acceptUnchanged`,
	/// à poser après l'ouverture) et sont tous lisibles.
	void Open(std::string caption, std::vector<EntryField> entries, const sdl3::FRect &target, std::function<void()> accepted);
	/// Valide et ferme ; faux, bulle toujours ouverte, si un champ est illisible.
	bool Accept();
	void Cancel();
	/// Clic ailleurs : valide si c'est possible, abandonne sinon.
	void Dismiss();
	[[nodiscard]] EntryReading Read(size_t field) const;

private:
	std::function<void()> m_accepted;
	std::array<std::string, kMaxFields> m_initial;
};

/// Couche transparente qui retient les clics, et sa bulle. Identifiants : `entry`, `entry.bubble`,
/// `entry.0`, `entry.1`… pour les champs.
[[nodiscard]] WidgetBuilder EntryBubble(EntryModel &model, const Theme &theme);

} // namespace ui
