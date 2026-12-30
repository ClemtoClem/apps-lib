#pragma once
/**
 * @file analysis.hpp
 * @brief Analyses de haut niveau inspirées du flux « REA » : extraction des
 *        chaînes, désassemblage de toutes les fonctions, graphe d'appels
 *        (références croisées), identité du binaire et export du C reconstruit.
 */
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <core/core.hpp>

#include "binary.hpp"
#include "disasm.hpp"
#include "elf.hpp"
#include "signature.hpp"
#include "yara.hpp"

namespace rea {

/// Extrait les chaînes ASCII imprimables (longueur ≥ `minLength`) de toutes les
/// sections du fichier. Les chaînes sont dédupliquées par (section, offset).
std::vector<StringRef> ExtractStrings(const Elf &elf, size_t minLength = 4);

/// Bloc de base : séquence maximale d'instructions sans branche interne.
struct BasicBlock {
	uint64_t address = 0;					///< adresse du premier octet
	std::vector<Instruction> instructions;	///< instructions du bloc
	std::vector<uint64_t> successors;		///< adresses des blocs suivants (sauts / retombée)
};

/// Référence de données : une instruction référence une chaîne ou une globale.
struct DataRef {
	uint64_t from = 0;   ///< adresse de l'instruction qui référence
	uint64_t target = 0; ///< adresse référencée (chaîne / globale)
	std::string what;	 ///< texte pointé (entre guillemets), nom de symbole, ou « data_xxxx »
};

/// Identité du binaire : langage, chaîne d'outils, liaison et présence des symboles.
struct BinaryIdentity {
	std::string language;		  ///< « Go », « Rust », « C++ », « C », « ? »
	std::string toolchain;		  ///< « go1.22.0 », « rustc 1.100.0 », « GCC 15.2.0 », « Clang 21.1.8 »…
	bool stripped = false;		  ///< pas de table .symtab
	bool staticallyLinked = false; ///< pas d'interpréteur PT_INTERP
};

/// Analyse d'une fonction : désassemblage, appels, blocs et références de données.
struct FunctionAnalysis {
	const ElfSymbol *symbol = nullptr;	///< symbole ELF (ou nul pour l'entrée)
	std::vector<Instruction> instructions; ///< corps désassemblé
	std::vector<BasicBlock> blocks;		   ///< blocs de base (graphe de flot de contrôle)
	std::vector<uint64_t> calls;		   ///< adresses cibles des appels (résolues)
	std::vector<std::string> callNames;	   ///< noms résolus (ou « sub_xxxx »)
	size_t xrefs = 0;					   ///< nombre de fonctions qui appellent celle-ci
	std::vector<uint64_t> callers;		   ///< adresses des fonctions appelantes
	std::vector<std::string> callerNames;  ///< noms des appelants (ou « sub_xxxx »)
	std::vector<DataRef> dataRefs;		   ///< chaînes / globales référencées par le corps
};

/// Désassemble toutes les fonctions du binaire et construit le graphe d'appels
/// (chaque fonction connaît ses appels ; `xrefs` compte les appelants).
std::vector<FunctionAnalysis> AnalyzeFunctions(const Elf &elf);

/// Détecte le langage, la chaîne d'outils et la liaison d'un binaire à partir de
/// ses marqueurs embarqués (.comment, sections, symboles, segments).
BinaryIdentity DetectIdentity(const Elf &elf);

/// Exporte le C reconstruit de toutes les fonctions : un fichier `<nom>.c` par
/// fonction dans `directory` (créé au besoin). Rend le nombre de fichiers écrits.
Result<size_t, String> ExportC(const std::vector<FunctionAnalysis> &functions, const std::filesystem::path &directory);

// ── Analyse unifiée d'un `Binary` (tous formats) ─────────────────────────────

/// Région analysée pour l'entropie (section, segment ou bloc).
struct EntropyRegion {
	std::string name;
	uint64_t offset = 0;
	uint64_t size = 0;
	double entropy = 0.0;
	bool executable = false;
};

/// Fonction analysée dans un binaire unifié (symbole, export, entrée ou heuristique).
struct AnalyzedFunction {
	std::string name;
	uint64_t address = 0;
	uint64_t size = 0;
	std::string kind; ///< « symbol », « export », « entry », « heuristic », « function »
	std::vector<Instruction> instructions;
	std::vector<BasicBlock> blocks;
	std::vector<uint64_t> calls;
	std::vector<std::string> callNames;
	std::vector<uint64_t> callers;
	std::vector<std::string> callerNames;
	std::vector<DataRef> dataRefs;
	bool decompilable = false;
};

/// Résultat complet de l'analyse d'un programme compilé.
struct BinaryAnalysis {
	std::vector<AnalyzedFunction> functions;
	std::vector<StringRef> strings;
	std::vector<ByteSignatureMatch> signatures;
	std::vector<YaraMatch> yara;
	std::vector<EntropyRegion> entropyRegions;
	BinaryIdentity identity;
	double entropy = 0.0;
	std::string packer;
	bool highEntropy = false;
	bool hasDebugInfo = false;
};

/// Analyse générique : chaînes, signatures, règles YARA, entropie, identité,
/// fonctions (symboles/exports/entrée + heuristique sur binaire x86-64 stripé),
/// graphe d'appels et références de données.
[[nodiscard]] BinaryAnalysis AnalyzeBinary(const Binary &binary, const std::vector<YaraRule> *rules = nullptr);

/// Détecte langage et chaîne d'outils pour n'importe quel format.
[[nodiscard]] BinaryIdentity DetectIdentity(const Binary &binary);

/// Exporte le C reconstruit des fonctions x86 analysées (même format que ExportC).
[[nodiscard]] Result<size_t, String> ExportC(const BinaryAnalysis &analysis, const std::filesystem::path &directory);

} // namespace rea
