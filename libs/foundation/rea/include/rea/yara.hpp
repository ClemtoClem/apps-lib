#pragma once
/**
 * @file yara.hpp
 * @brief Moteur de règles YARA-lite : chaînes texte ou hexadécimales (avec
 *        jokers), métadonnées et conditions simples (`any of them`,
 *        `all of them`, `N of them`, `$a and not $b`, parenthèses).
 */
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <core/core.hpp>

#include "binary.hpp"

namespace rea {

/// Motif d'une règle : texte (éventuellement insensible à la casse / UTF-16)
/// ou hexadécimal avec jokers (`??`, `?A`).
struct YaraPattern {
	std::string id; ///< « $a »
	std::string kind; ///< « text », « hex »
	std::vector<uint8_t> bytes;
	std::vector<uint8_t> mask; ///< 0xff = octet exact, sinon bits significatifs
	bool nocase = false;
	bool wide = false;
	std::string source; ///< texte d'origine du motif
};

struct YaraRule {
	std::string name;
	std::vector<std::string> tags;
	std::vector<std::pair<std::string, std::string>> meta;
	std::vector<YaraPattern> strings;
	std::string condition;
};

struct YaraStringMatch {
	std::string id;
	uint64_t offset = 0;
	uint64_t length = 0;
};

struct YaraMatch {
	std::string rule;
	std::vector<std::string> tags;
	std::vector<std::pair<std::string, std::string>> meta;
	std::vector<YaraStringMatch> strings;
};

/// Analyse un ensemble de règles YARA (sous-ensemble documenté ci-dessus).
[[nodiscard]] Result<std::vector<YaraRule>, String> ParseYaraRules(std::string_view text);

/// Applique les règles à un tampon.
[[nodiscard]] std::vector<YaraMatch> MatchYaraRules(const uint8_t *data, size_t size, const std::vector<YaraRule> &rules, size_t maxMatchesPerString = 1000);
[[nodiscard]] std::vector<YaraMatch> MatchYaraRules(const Binary &binary, const std::vector<YaraRule> &rules, size_t maxMatchesPerString = 1000);

/// Règles intégrées de détection de packers / runtimes (UPX, MPRESS, VMProtect,
/// PyInstaller, Go, .NET, Electron…).
[[nodiscard]] std::vector<YaraRule> BuiltinYaraRules();

} // namespace rea
