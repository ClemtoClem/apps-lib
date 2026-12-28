#pragma once
/**
 * @file formula.hpp
 * @brief Expressions mathématiques des plugins (formules à la manière de « mathplot »).
 *
 * Syntaxe : nombres, variables déclarées (`x`, `y`, `t`…), constantes `pi`, `tau`, `e`,
 * opérateurs `+ - * / % ^` (puissance, associative à droite), comparaisons
 * `< <= > >= == != =`, logique `and or not` (`&& || !`), fonctions (`sin`, `cos`, `tan`,
 * `asin`, `acos`, `atan`, `atan2`, `sinh`, `cosh`, `tanh`, `sqrt`, `cbrt`, `abs`, `floor`,
 * `ceil`, `round`, `exp`, `ln`/`log`, `log2`, `log10`, `sign`, `min`, `max`, `pow`, `hypot`,
 * `clamp`, `mod`) et **multiplication implicite** : `2pi`, `10cos(t)`, `(x+1)(x-1)`, `2 x`.
 *
 * Compilée une fois en code à pile, l'expression s'évalue sans allocation (millions de
 * points pour un tracé). Une expression **relation** (comparaison ou logique en tête) vaut
 * 1 (vrai) ou 0 (faux).
 */
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>

namespace voxelia::formula {

class Program {
public:
	/// Compile `text` ; `variables` : noms des variables, dans l'ordre des valeurs d'`Eval`.
	static Result<Program, std::string> Compile(std::string_view text, std::span<const std::string> variables);
	/// Valeur pour les variables `values` (même ordre qu'à la compilation).
	[[nodiscard]] double Eval(std::span<const double> values) const noexcept;
	/// Vrai si l'expression est une relation (résultat booléen).
	[[nodiscard]] bool IsRelation() const noexcept { return m_relation; }
	/// Variables effectivement utilisées (indices dans la liste de compilation).
	[[nodiscard]] const std::vector<uint8_t> &UsedVariables() const noexcept { return m_used; }

	enum class Op : uint8_t;
	struct Instr {
		Op op;
		uint8_t arg = 0; // variable, fonction ou nombre d'arguments
		double value = 0;
	};

private:
	std::vector<Instr> m_code;
	std::vector<uint8_t> m_used;
	size_t m_maxStack = 0;
	bool m_relation = false;
	friend class Parser;
};

/// Message d'erreur si `text` ne compile pas avec `variables` (vide : correct).
[[nodiscard]] std::string Check(std::string_view text, std::span<const std::string> variables);

} // namespace voxelia::formula
