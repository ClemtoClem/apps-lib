#pragma once
/**
 * @file parameter.hpp
 * @brief Paramètres dimensionnels et expressions à unités du sandbox.
 *
 * Un paramètre porte une expression source (« largeur * 2 + 5 mm », « 90° / 2 ») et sa valeur
 * canonique SI. Toute cote pilotante d'esquisse ou de feature référencera un `ParameterId`.
 *
 * Règles dimensionnelles de l'évaluateur :
 *  - dans une expression, un nombre nu est sans dimension (`2 * largeur` reste une longueur) ;
 *  - une unité suffixée donne sa dimension (`120 cm` → longueur, `45°` → angle, `2 m²` → surface) ;
 *  - si le résultat d'une expression attendue comme longueur (ou angle) est encore sans
 *    dimension, il est interprété dans l'unité d'affichage (`UnitSettings`) : `2,5` → 2,5 mm
 *    avec les réglages par défaut, `45` → 45° ;
 *  - `+`/`-` exigent la même dimension, `*` et `/` composent les dimensions (m × m = m², etc.).
 *
 * `Set` est transactionnel : une expression invalide, un cycle ou une dimension incompatible
 * laisse la table et toutes les valeurs dans leur état précédent.
 */
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include <sandbox/modeling/units.hpp>

namespace modeling::parametric {

using ParameterId = uint32_t;
inline constexpr ParameterId kNoParameter = 0xFFFFFFFFu;

struct Parameter {
	ParameterId id = kNoParameter;
	String name;       ///< identifiant dans les expressions (« largeur », « hauteur »)
	String expression; ///< « 120 mm », « largeur * 2 + 5 mm », « 90° / 2 »
	MeasureKind kind = MeasureKind::Scalar;
	Quantity value; ///< dernier résultat valide
};

/// Fournit la valeur d'un paramètre référencé par une expression.
using ParameterLookup = std::function<Option<Quantity>(std::string_view)>;

/// Identifiant valide : commence par une lettre ou « _ », puis lettres/chiffres/« _ ».
[[nodiscard]] bool IsValidParameterName(std::string_view name) noexcept;

/// Évalue une expression et vérifie qu'elle produit `expected` (voir les règles ci-dessus).
[[nodiscard]] Result<Quantity, String> EvaluateExpression(std::string_view text, MeasureKind expected,
														  const ParameterLookup &resolve = {},
														  const UnitSettings &units = {});

/// Évalue sans interprétation implicite des nombres nus : `45` reste un scalaire, `45°` est un
/// angle en radians, `120cm` une longueur en mètres. Utile aux outils historiques qui attendent
/// tantôt des mètres, tantôt des degrés, et aux tests dimensionnels.
[[nodiscard]] Result<Quantity, String> EvaluateLiteralExpression(std::string_view text);

class ParameterTable {
public:
	explicit ParameterTable(UnitSettings units = {}) : m_units(units) {}

	/// Ajoute un paramètre ; échoue si le nom est invalide/déjà pris, l'expression incorrecte,
	/// ou si elle crée un cycle. Transactionnel.
	[[nodiscard]] Result<ParameterId, String> Add(String name, String expression, MeasureKind expected);
	/// Remplace l'expression et recalcule le paramètre et tous ses dépendants.
	/// NONE = succès ; sinon message d'erreur et table inchangée.
	[[nodiscard]] Option<String> Set(ParameterId id, const String &expression);

	[[nodiscard]] Option<Quantity> Get(ParameterId id) const noexcept;
	[[nodiscard]] Option<ParameterId> Find(std::string_view name) const;
	[[nodiscard]] const std::vector<Parameter> &All() const noexcept { return m_params; }
	[[nodiscard]] const UnitSettings &Units() const noexcept { return m_units; }
	/// Change l'interprétation des futures expressions (l'affichage, lui, est déjà porté par
	/// `UnitSettings` ; les valeurs déjà résolues ne changent pas).
	void SetUnits(UnitSettings units) noexcept { m_units = units; }
	/// Paramètres qui dépendent directement ou indirectement de `id` (hors `id` lui-même),
	/// triés par identifiant. Sert à calculer la première feature à reconstruire.
	[[nodiscard]] std::vector<ParameterId> DependentsOf(ParameterId id) const;
	[[nodiscard]] uint64_t Generation() const noexcept { return m_generation; }

private:
	[[nodiscard]] Option<String> RecomputeAll();
	[[nodiscard]] bool EvalParam(ParameterId id, std::vector<uint8_t> &state, String &error);

	std::vector<Parameter> m_params;
	std::vector<std::vector<ParameterId>> m_deps; // dépendances directes constatées à l'évaluation
	std::unordered_map<std::string, ParameterId> m_byName;
	UnitSettings m_units;
	uint64_t m_generation = 0;
};

} // namespace modeling::parametric
