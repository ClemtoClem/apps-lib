#pragma once
/**
 * @file features.hpp
 * @brief Registre des fonctionnalités du jeu, déclarées par les plugins et réglables par monde.
 *
 * Le moteur n'impose aucune règle de jeu : la faim, les dégâts de chute, l'IA des créatures,
 * le ramassage des objets… sont des **fonctionnalités** déclarées par les plugins (le plugin `vanilla`
 * en premier) dans `features/` (fichiers `.json`) :
 *
 * ```json
 * {"type": "feature", "id": "hunger", "name": "Faim", "category": "Survie",
 *  "description": "La faim baisse avec le temps ; à zéro, le joueur perd de la vie.",
 *  "enabled": true, "requires": ["vanilla:vitals"],
 *  "params": {"decay": {"value": 0.04, "min": 0, "max": 1, "step": 0.01, "label": "Baisse par seconde"}}}
 * ```
 *
 * Un paramètre est un nombre (bornes et pas facultatifs), un booléen, un texte ou un choix
 * (`"options": [...]`). Une fonctionnalité dont une dépendance (`requires`) est désactivée est
 * inactive. Un plugin plus tardif peut redéclarer une fonctionnalité d'un autre (id qualifié) pour
 * en changer les défauts. Les choix du joueur (activation, valeurs) sont des **surcharges**
 * par monde, sérialisées à part : réinitialiser = effacer la surcharge.
 */
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <dataio/json.hpp>

namespace voxelia {

/// Paramètre d'une fonctionnalité.
struct FeatureParam {
	std::string key;
	std::string label;
	std::string description;
	dataio::NodePtr defaultValue; // nombre, booléen ou texte
	dataio::NodePtr value;		  // valeur courante (surcharge ou défaut)
	double min = -1e300, max = 1e300, step = 0;
	std::vector<std::string> options; // choix d'un texte (vide : libre)
	[[nodiscard]] bool Modified() const;
};

/// Fonctionnalité déclarée par un plugin.
struct Feature {
	std::string id;	 // qualifié (« vanilla:hunger »)
	std::string plugin; // plugin déclarant (le dernier qui l'a redéfinie)
	std::string name;
	std::string description;
	std::string category = "general";
	bool defaultEnabled = true;
	bool enabled = true;
	bool hidden = false;				// non listée dans l'interface (réglage interne)
	std::vector<std::string> dependencies; // fonctionnalités nécessaires (qualifiées)
	std::vector<FeatureParam> params;
	[[nodiscard]] const FeatureParam *Param(std::string_view key) const noexcept;
	[[nodiscard]] FeatureParam *Param(std::string_view key) noexcept;
	[[nodiscard]] bool Modified() const;
};

class FeatureRegistry {
public:
	/// Efface tout (avant un rechargement des plugins).
	void Clear();
	/// Déclare (ou redéclare) une fonctionnalité depuis sa définition JSON ; `plugin` qualifie l'id.
	/// Une redéclaration remplace les défauts mais garde les surcharges du joueur.
	Result<std::string, std::string> Declare(const dataio::NodePtr &def, std::string_view plugin);

	/// Fonctionnalité par id (qualifié, ou nom court cherché dans `plugin` puis `vanilla`).
	[[nodiscard]] const Feature *Find(std::string_view id, std::string_view plugin = {}) const;
	[[nodiscard]] Feature *Find(std::string_view id, std::string_view plugin = {});
	/// Active **et** dépendances actives. Une fonctionnalité inconnue vaut `fallback`.
	[[nodiscard]] bool Enabled(std::string_view id, bool fallback = false, std::string_view plugin = {}) const;
	/// Dépendances manquantes ou inactives (vide : rien ne bloque).
	[[nodiscard]] std::vector<std::string> Blockers(std::string_view id) const;
	bool SetEnabled(std::string_view id, bool on, std::string_view plugin = {});
	/// Valeur d'un paramètre (nul si inconnu).
	[[nodiscard]] dataio::NodePtr Param(std::string_view id, std::string_view key, std::string_view plugin = {}) const;
	[[nodiscard]] double Number(std::string_view id, std::string_view key, double fallback, std::string_view plugin = {}) const;
	[[nodiscard]] bool Flag(std::string_view id, std::string_view key, bool fallback, std::string_view plugin = {}) const;
	/// Change un paramètre : type vérifié (un nombre reste un nombre…), nombre borné et arrondi
	/// au pas, choix validé. Rend la valeur effectivement retenue.
	Result<dataio::NodePtr, std::string> SetParam(std::string_view id, std::string_view key, const dataio::NodePtr &value, std::string_view plugin = {});
	/// Défauts du plugin rétablis (activation et paramètres) ; `id` vide : toutes.
	void Reset(std::string_view id = {});

	[[nodiscard]] const std::vector<Feature> &All() const noexcept { return m_features; }
	[[nodiscard]] std::vector<std::string> Categories() const;
	/// Textes visibles, avec la fin de leur clé i18n (« vanilla:hunger.param.decay.label »).
	template <typename Fn> void VisitTexts(Fn &&visit) {
		for (Feature &f : m_features) {
			visit(f.id + ".name", f.name);
			visit(f.id + ".description", f.description);
			visit(f.id + ".category", f.category);
			for (FeatureParam &p : f.params) {
				if (p.label != p.key)
					visit(f.id + ".param." + p.key + ".label", p.label);
				visit(f.id + ".param." + p.key + ".description", p.description);
			}
		}
	}
	/// Incrémenté à chaque changement (activation, paramètre, déclaration).
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }

	/// Surcharges du monde : `{"vanilla:hunger": {"enabled": false, "params": {"decay": 0.1}}}`
	/// — seulement ce qui diffère des défauts.
	[[nodiscard]] dataio::NodePtr OverridesJson() const;
	/// Applique des surcharges (fonctionnalités inconnues gardées pour plus tard : un plugin
	/// désactivé puis réactivé retrouve ses réglages).
	void ApplyOverrides(const dataio::NodePtr &overrides);

private:
	void ApplyPending(Feature &f);
	std::vector<Feature> m_features;
	std::map<std::string, size_t, std::less<>> m_index;
	dataio::NodePtr m_pending; // surcharges de fonctionnalités pas (encore) déclarées
	uint64_t m_revision = 0;
};

/// Normalise un id de fonctionnalité : « hunger » + plugin « vanilla » → « vanilla:hunger ».
[[nodiscard]] std::string QualifyFeature(std::string_view id, std::string_view plugin);

} // namespace voxelia
