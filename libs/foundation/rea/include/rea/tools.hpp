#pragma once
/**
 * @file tools.hpp
 * @brief Découverte et orchestration des outils de rétro-ingénierie présents
 *        sur la machine (Ghidra headless, JADX, apktool, Frida, ADB, objdump,
 *        readelf, dotnet, YARA, Rizin…), notamment le dossier `re-tools`.
 *
 * Les commandes sont construites en listes d'arguments (jamais de shell) et
 * lancées avec un délai maximal, une sortie bornée et nettoyage du groupe de
 * processus en cas de dépassement.
 */
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <core/core.hpp>

namespace rea {

/// Un outil externe détecté sur la machine.
struct ExternalTool {
	std::string id;		  ///< « ghidra », « jadx », « apktool », « frida », « adb »…
	std::string name;	  ///< nom affichable
	std::string category; ///< « decompiler », « android », « debugger », « binary », « runtime »
	std::string path;	  ///< chemin de l'exécutable (vide si absent)
	std::string version;  ///< version connue sans lancer l'outil (fichier de version)
	std::string role;	  ///< à quoi il sert
	bool available = false;
};

/// Dossier des outils externes : `$RE_TOOLS_DIR`, sinon `~/development/re-tools` s'il existe.
[[nodiscard]] std::filesystem::path FindReToolsDirectory();

/// Cherche un exécutable dans `$PATH`, dans `re-tools/bin` et dans ses sous-dossiers connus.
[[nodiscard]] std::string FindExecutable(std::string_view name);

/// Inventaire des outils connus (sans les lancer).
[[nodiscard]] std::vector<ExternalTool> DetectTools();

/// Résultat d'un processus externe.
struct ProcessResult {
	bool started = false;
	bool timedOut = false;
	int exitCode = -1;
	std::string stdoutText;
	std::string stderrText;
};

/// Lance un programme directement (sans shell), avec entrée standard éventuelle.
[[nodiscard]] ProcessResult RunProcess(const std::vector<std::string> &arguments, std::string_view stdinText = {}, int timeoutMs = 120000);

/// Commande externe décrite (arguments et fichiers produits attendus).
struct ToolCommand {
	std::string tool;
	std::string description;
	std::vector<std::string> arguments;
	std::vector<std::string> outputs;
};

/// Construit les commandes des principaux outils (chemins absolus recommandés).
[[nodiscard]] ToolCommand BuildJadxCommand(const std::filesystem::path &input, const std::filesystem::path &outputDir);
[[nodiscard]] ToolCommand BuildApktoolCommand(const std::filesystem::path &input, const std::filesystem::path &outputDir);
[[nodiscard]] ToolCommand BuildGhidraDecompileCommand(const std::filesystem::path &input, const std::filesystem::path &workDir, const std::filesystem::path &outputFile);
[[nodiscard]] ToolCommand BuildFridaTraceCommand(const std::filesystem::path &program, const std::filesystem::path &outputFile = {});
[[nodiscard]] ToolCommand BuildAdbDevicesCommand();

/// Script Java Ghidra « DecompileAll » écrit dans `workDir`, puis analyse headless.
[[nodiscard]] Result<ProcessResult, String> DecompileWithGhidra(const std::filesystem::path &input, const std::filesystem::path &workDir, const std::filesystem::path &outputFile, int timeoutMs = 900000);
/// Décompilation JADX (APK, DEX, JAR, classe) vers `outputDir`.
[[nodiscard]] Result<ProcessResult, String> DecompileWithJadx(const std::filesystem::path &input, const std::filesystem::path &outputDir, int timeoutMs = 600000);
/// Décodage APK avec apktool vers `outputDir`.
[[nodiscard]] Result<ProcessResult, String> DecodeApkWithApktool(const std::filesystem::path &input, const std::filesystem::path &outputDir, int timeoutMs = 600000);

} // namespace rea
