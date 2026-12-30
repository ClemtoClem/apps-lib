#pragma once
/// rea:: — rétro-ingénierie de binaires et de programmes compilés.
///   binary.hpp    modèle unifié multi-formats (ELF, PE/.NET, Mach-O, WASM, Java, DEX/APK, bytecode, ROM, archives)
///   elf.hpp       analyseur ELF 32/64 (sections, symboles, segments, dépendances)
///   disasm.hpp    désassembleur x86-64 (Zydis vendu) — décodage + balayage linéaire
///   lifter.hpp    lifting « au mieux » d'une fonction désassemblée vers du C
///   analysis.hpp  chaînes, désassemblage complet, graphe d'appels et identité (ELF + binaire unifié)
///   arch.hpp      architecture cible (x86-64, x86, ARM, Thumb, AArch64, MIPS32, RISC-V)
///   project.hpp   projet sérialisable (binaire, architecture, annotations)
///   signature.hpp recherche de motifs (signatures d'algorithmes, YARA-lite)
///   tools.hpp     découverte et orchestration des outils externes (Ghidra, JADX, apktool, Frida, ADB…)
///   report.hpp    rapports JSON / Markdown de l'analyse complète
#include "analysis.hpp"
#include "arch.hpp"
#include "binary.hpp"
#include "disasm.hpp"
#include "elf.hpp"
#include "lifter.hpp"
#include "project.hpp"
#include "report.hpp"
#include "signature.hpp"
#include "tools.hpp"
#include "yara.hpp"
