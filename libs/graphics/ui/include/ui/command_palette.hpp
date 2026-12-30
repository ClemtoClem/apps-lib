#pragma once
/**
 * @file command_palette.hpp
 * @brief Palette de commandes : une recherche approchée au clavier sur tout ce que l'application sait
 *        faire (ou ouvrir). L'application fournit les entrées et pose `Build` au-dessus de son arbre.
 *
 *   palette.Open(entries);
 *   …
 *   if (palette.IsOpen())
 *       stack.Child(palette.Build(theme, width, height, "Commande…", "Rien"));  // signature : `Version()`
 *   …
 *   if (const auto run = palette.TakeChosen()) // hors du rendu de l'arbre
 *       run();
 */
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "builder.hpp"

namespace ui {

struct Theme;

/// Note d'un texte pour une recherche approchée, sans casse (lettres dans l'ordre ; une suite exacte
/// passe devant) ; négative : ne convient pas.
[[nodiscard]] int FuzzyScore(std::string_view text, std::string_view query);

class CommandPalette {
public:
	struct Entry {
		std::string title, detail{};
		char32_t icon = 0;
		bool enabled = true;
		std::function<void()> run{};
	};

	void Open(std::vector<Entry> entries);
	void Close();
	[[nodiscard]] bool IsOpen() const noexcept { return m_open; }
	/// Change quand l'arbre est à reconstruire.
	[[nodiscard]] uint64_t Version() const noexcept { return m_version; }
	/// Voile et boîte de recherche. Identifiants : `palette`, `palette.query`, `palette.list`.
	[[nodiscard]] WidgetBuilder Build(const Theme &theme, float width, float height, std::string_view placeholder, std::string_view empty);
	/// Action choisie, une seule fois ; vide sinon.
	[[nodiscard]] std::function<void()> TakeChosen() { return std::exchange(m_chosen, {}); }

	/// Recherche courante et entrées retenues, les meilleures d'abord.
	void SetQuery(std::string query);
	[[nodiscard]] size_t MatchCount() const noexcept { return m_matches.size(); }
	[[nodiscard]] const Entry &Match(size_t rank) const { return m_entries[m_matches[rank]]; }
	bool Choose(size_t rank);

private:
	void Filter();

	bool m_open = false;
	uint64_t m_version = 0;
	std::string m_query;
	std::vector<Entry> m_entries;
	std::vector<size_t> m_matches;
	size_t m_selected = 0;
	std::function<void()> m_chosen;
};

} // namespace ui
