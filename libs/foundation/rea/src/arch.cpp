#include "rea/arch.hpp"

#include <cctype>
#include <string>

namespace rea {

std::string_view ArchName(Arch arch) noexcept {
	switch (arch) {
	case Arch::X86_64: return "x86_64";
	case Arch::X86: return "x86";
	case Arch::Arm: return "arm";
	case Arch::Thumb: return "thumb";
	case Arch::AArch64: return "aarch64";
	case Arch::Mips32: return "mips32";
	case Arch::RiscV32: return "riscv32";
	case Arch::RiscV64: return "riscv64";
	case Arch::Unknown: return "unknown";
	}
	return "unknown";
}

std::optional<Arch> ArchFromName(std::string_view name) {
	std::string lower;
	lower.reserve(name.size());
	for (char c : name)
		lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	if (lower == "x86_64" || lower == "x64" || lower == "x86-64" || lower == "amd64")
		return Arch::X86_64;
	if (lower == "x86" || lower == "i386" || lower == "i686" || lower == "x86_32")
		return Arch::X86;
	if (lower == "arm" || lower == "arm32" || lower == "a32" || lower == "armv5te")
		return Arch::Arm;
	if (lower == "thumb" || lower == "thumb16" || lower == "t32")
		return Arch::Thumb;
	if (lower == "aarch64" || lower == "arm64" || lower == "armv8")
		return Arch::AArch64;
	if (lower == "mips" || lower == "mips32" || lower == "mips1" || lower == "mips32el")
		return Arch::Mips32;
	if (lower == "riscv32" || lower == "riscv" || lower == "rv32")
		return Arch::RiscV32;
	if (lower == "riscv64" || lower == "rv64")
		return Arch::RiscV64;
	return std::nullopt;
}

} // namespace rea
