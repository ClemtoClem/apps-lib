#pragma once
/**
 * @file arch.hpp
 * @brief Architecture cible du désassemblage (partagée entre les modules).
 *
 * Une énumération de vocabulaire et ses conversions nom ↔ valeur, pour que
 * l'interface (menu « Architecture ») et les désassembleurs multi-architectures
 * parlent la même langue.
 */
#include <cstdint>
#include <optional>
#include <string_view>

namespace rea {

/// Architecture cible du désassemblage.
enum class Arch : uint8_t { X86_64, X86, Arm, Thumb, AArch64, Mips32, RiscV32, RiscV64, Unknown };

/// Nom canonique (« x86_64 », « x86 », « arm », « thumb », « aarch64 », « mips32 », « riscv32 », « riscv64 »).
[[nodiscard]] std::string_view ArchName(Arch arch) noexcept;

/// Architecture depuis un nom (insensible à la casse) ; `std::nullopt` si inconnu.
[[nodiscard]] std::optional<Arch> ArchFromName(std::string_view name);

/// Vrai si l'architecture se désassemble en x86 (Zydis, 32 ou 64 bits).
[[nodiscard]] constexpr bool IsX86(Arch arch) noexcept { return arch == Arch::X86 || arch == Arch::X86_64; }

/// Taille d'une instruction minimale (1 en x86, 4 en ARM/MIPS/RISC-V, 2 en Thumb).
[[nodiscard]] constexpr uint8_t ArchMinInstructionSize(Arch arch) noexcept {
	switch (arch) {
	case Arch::Thumb: return 2;
	case Arch::Arm:
	case Arch::AArch64:
	case Arch::Mips32:
	case Arch::RiscV32:
	case Arch::RiscV64: return 4;
	default: return 1;
	}
}

} // namespace rea
