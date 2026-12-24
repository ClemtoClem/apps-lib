#pragma once
/**
 * @file data_pack.hpp
 * @brief Data pack JSON (schéma de `docs/games/GAMEKIT.md`).
 *
 * L'arbre `dataio::Node` complet est conservé : les sections inconnues traversent le
 * chargement sans perte. Les accesseurs rendent les nœuds partagés, jamais des copies.
 * Un pack `Defaults()` minimal permet de démarrer sans fichier.
 */
#include <filesystem>
#include <string_view>
#include <vector>

#include <dataio/node.hpp>

namespace gamekit {

class DataPack {
public:
	/// Charge un fichier JSON. Erreur si illisible, non-JSON ou si la racine n'est pas un objet.
	[[nodiscard]] static Result<DataPack, String> Load(const std::filesystem::path &path);
	/// Analyse un texte JSON avec les mêmes règles que `Load`.
	[[nodiscard]] static Result<DataPack, String> Parse(StringView json);
	/// Pack de démonstration embarqué : méta `source: "default"` et sections vides.
	[[nodiscard]] static DataPack Defaults();

	[[nodiscard]] const dataio::NodePtr &Root() const noexcept { return m_root; }

	/// Section par nom (`meta`, `currencies`, `stages`, `enemies`, `upgrades`, `shop`,
	/// `ads`, ou toute section personnalisée). Nœud nul partagé si absente.
	[[nodiscard]] dataio::NodePtr Section(StringView name) const;
	[[nodiscard]] bool Has(StringView name) const;

	[[nodiscard]] dataio::NodePtr Meta() const { return Section("meta"); }
	[[nodiscard]] dataio::NodePtr Currencies() const { return Section("currencies"); }
	[[nodiscard]] dataio::NodePtr Stages() const { return Section("stages"); }
	[[nodiscard]] dataio::NodePtr Enemies() const { return Section("enemies"); }
	[[nodiscard]] dataio::NodePtr Upgrades() const { return Section("upgrades"); }
	[[nodiscard]] dataio::NodePtr Shop() const { return Section("shop"); }
	[[nodiscard]] dataio::NodePtr Ads() const { return Section("ads"); }

	/// Éléments d'une section tableau (vide si la section n'est pas un tableau).
	[[nodiscard]] std::vector<dataio::NodePtr> List(StringView section) const;
	/// Élément d'une section tableau dont le champ `id` vaut `id` (nœud nul si absent).
	[[nodiscard]] dataio::NodePtr Find(StringView section, StringView id) const;

private:
	explicit DataPack(dataio::NodePtr root) : m_root(std::move(root)) {}

	dataio::NodePtr m_root;
};

} // namespace gamekit
