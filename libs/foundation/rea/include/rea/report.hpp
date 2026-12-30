#pragma once
/**
 * @file report.hpp
 * @brief Rapports d'analyse complets : JSON structuré (réouvrable par un
 *        outil ou une IA) et Markdown lisible par une personne.
 */
#include <filesystem>
#include <string>
#include <string_view>

#include <core/core.hpp>

#include "analysis.hpp"
#include "binary.hpp"
#include "project.hpp"

namespace rea {

/// Rapport JSON complet : format, architecture, empreintes, durcissement,
/// sections, segments, imports/exports, symboles, entités, métadonnées,
/// fonctions (instructions, appels, décompilé), chaînes, signatures, YARA,
/// entropie et annotations du projet.
[[nodiscard]] std::string BuildJsonReport(const Binary &binary, const BinaryAnalysis &analysis, const Project *project = nullptr);

/// Rapport Markdown synthétique et lisible.
[[nodiscard]] std::string BuildMarkdownReport(const Binary &binary, const BinaryAnalysis &analysis, const Project *project = nullptr);

/// Écrit le rapport (`format` : « json » ou « md » ; vide = d'après l'extension).
[[nodiscard]] Result<size_t, String> ExportReport(const Binary &binary, const BinaryAnalysis &analysis, const std::filesystem::path &path, std::string_view format = {}, const Project *project = nullptr);

} // namespace rea
