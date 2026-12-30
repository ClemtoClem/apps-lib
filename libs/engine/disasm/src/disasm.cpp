// Désassembleur multi-architectures : x86-64, ARM/Thumb, MIPS32.
#include "disasm/disasm.hpp"

#include <format>

#include <consoles/arm/disasm.hpp>
#include <rea/disasm.hpp>

namespace rea {

namespace {

// ── MIPS32 (petit-boutiste, style assembleur MIPS) ───────────────────────────

const char *MipsReg(unsigned r) {
	static constexpr const char *kNames[32] = {
		"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
		"t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
		"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
		"t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
	return r < 32 ? kNames[r] : "?";
}

Line Mips(uint64_t addr, std::string mnemonic, std::string operands) {
	return {addr, 4, std::move(mnemonic), std::move(operands)};
}

/// Cible d'un branchement relatif (offset signé en mots, PC+4 + offset×4).
uint64_t MipsBranch(uint64_t address, int32_t imm) {
	return address + 4 + uint64_t(int64_t(imm) << 2);
}

Line DisassembleMips(uint64_t address, uint32_t op) {
	const unsigned opcode = op >> 26;
	const unsigned rs = (op >> 21) & 31u;
	const unsigned rt = (op >> 16) & 31u;
	const unsigned rd = (op >> 11) & 31u;
	const unsigned shamt = (op >> 6) & 31u;
	const unsigned funct = op & 63u;
	const int32_t imm = int32_t(int16_t(op & 0xffffu));
	const uint32_t target = op & 0x03ffffffu;
	const unsigned base = (address & 0xf0000000ull);

	// R-type (SPECIAL).
	if (opcode == 0x00)
		switch (funct) {
		case 0x20: return Mips(address, "add", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x21: return Mips(address, "addu", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x22: return Mips(address, "sub", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x23: return Mips(address, "subu", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x24: return Mips(address, "and", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x25: return Mips(address, "or", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x26: return Mips(address, "xor", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x27: return Mips(address, "nor", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x2a: return Mips(address, "slt", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x2b: return Mips(address, "sltu", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rs), MipsReg(rt)));
		case 0x00: return Mips(address, "sll", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rt), shamt));
		case 0x02: return Mips(address, "srl", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rt), shamt));
		case 0x03: return Mips(address, "sra", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rt), shamt));
		case 0x04: return Mips(address, "sllv", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rt), MipsReg(rs)));
		case 0x06: return Mips(address, "srlv", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rt), MipsReg(rs)));
		case 0x07: return Mips(address, "srav", std::format("{}, {}, {}", MipsReg(rd), MipsReg(rt), MipsReg(rs)));
		case 0x08: return Mips(address, "jr", std::format("{}", MipsReg(rs)));
		case 0x09: return Mips(address, "jalr", std::format("{}, {}", MipsReg(rd), MipsReg(rs)));
		case 0x0c: return Mips(address, "syscall", "");
		case 0x0d: return Mips(address, "break", "");
		case 0x10: return Mips(address, "mfhi", std::format("{}", MipsReg(rd)));
		case 0x11: return Mips(address, "mthi", std::format("{}", MipsReg(rs)));
		case 0x12: return Mips(address, "mflo", std::format("{}", MipsReg(rd)));
		case 0x13: return Mips(address, "mtlo", std::format("{}", MipsReg(rs)));
		case 0x18: return Mips(address, "mult", std::format("{}, {}", MipsReg(rs), MipsReg(rt)));
		case 0x19: return Mips(address, "multu", std::format("{}, {}", MipsReg(rs), MipsReg(rt)));
		case 0x1a: return Mips(address, "div", std::format("{}, {}", MipsReg(rs), MipsReg(rt)));
		case 0x1b: return Mips(address, "divu", std::format("{}, {}", MipsReg(rs), MipsReg(rt)));
		default: return Mips(address, "???", std::format("funct 0x{:02x}", funct));
		}

	switch (opcode) {
	case 0x01: // REGIMM
		switch (rt) {
		case 0x00: return Mips(address, "bltz", std::format("{}, 0x{:x}", MipsReg(rs), MipsBranch(address, imm)));
		case 0x01: return Mips(address, "bgez", std::format("{}, 0x{:x}", MipsReg(rs), MipsBranch(address, imm)));
		default: return Mips(address, "???", std::format("regimm rt={}", rt));
		}
	case 0x02: return Mips(address, "j", std::format("0x{:x}", base | (target << 2)));
	case 0x03: return Mips(address, "jal", std::format("0x{:x}", base | (target << 2)));
	case 0x04: return Mips(address, "beq", std::format("{}, {}, 0x{:x}", MipsReg(rs), MipsReg(rt), MipsBranch(address, imm)));
	case 0x05: return Mips(address, "bne", std::format("{}, {}, 0x{:x}", MipsReg(rs), MipsReg(rt), MipsBranch(address, imm)));
	case 0x06: return Mips(address, "blez", std::format("{}, 0x{:x}", MipsReg(rs), MipsBranch(address, imm)));
	case 0x07: return Mips(address, "bgtz", std::format("{}, 0x{:x}", MipsReg(rs), MipsBranch(address, imm)));
	case 0x08: return Mips(address, "addi", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), imm));
	case 0x09: return Mips(address, "addiu", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), imm));
	case 0x0a: return Mips(address, "slti", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), imm));
	case 0x0b: return Mips(address, "sltiu", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), imm));
	case 0x0c: return Mips(address, "andi", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), uint32_t(op) & 0xffffu));
	case 0x0d: return Mips(address, "ori", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), op & 0xffffu));
	case 0x0e: return Mips(address, "xori", std::format("{}, {}, 0x{:x}", MipsReg(rt), MipsReg(rs), op & 0xffffu));
	case 0x0f: return Mips(address, "lui", std::format("{}, 0x{:x}", MipsReg(rt), (op & 0xffffu) << 16));
	case 0x20: return Mips(address, "lb", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x21: return Mips(address, "lh", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x23: return Mips(address, "lw", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x24: return Mips(address, "lbu", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x25: return Mips(address, "lhu", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x28: return Mips(address, "sb", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x29: return Mips(address, "sh", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	case 0x2b: return Mips(address, "sw", std::format("{}, 0x{:x}({})", MipsReg(rt), imm, MipsReg(rs)));
	default: return Mips(address, "???", std::format("op 0x{:02x}", opcode));
	}
}

// ── AArch64 (encodage fixe 32 bits, petit-boutiste) ─────────────────────────

std::string_view A64Reg(unsigned r, bool x) {
	static constexpr const char *kX[31] = {"x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
											"x16", "x17", "x18", "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x29", "x30"};
	static constexpr const char *kW[31] = {"w0", "w1", "w2", "w3", "w4", "w5", "w6", "w7", "w8", "w9", "w10", "w11", "w12", "w13", "w14", "w15",
											"w16", "w17", "w18", "w19", "w20", "w21", "w22", "w23", "w24", "w25", "w26", "w27", "w28", "w29", "w30"};
	if (r < 31)
		return x ? kX[r] : kW[r];
	return x ? "sp" : "wsp";
}

int64_t SignExtend(uint64_t value, unsigned bits) {
	const uint64_t sign = uint64_t(1) << (bits - 1);
	return static_cast<int64_t>((value ^ sign) - sign);
}

Line DisassembleAArch64(uint64_t address, uint32_t w) {
	const uint64_t addr = address;
	const unsigned rd = w & 31u, rn = (w >> 5) & 31u, rm = (w >> 16) & 31u;
	const bool sf = (w >> 31) != 0;
	auto L = [&](std::string mnemonic, std::string operands) { return Line{addr, 4, std::move(mnemonic), std::move(operands)}; };
	if (w == 0xD503201Fu)
		return L("nop", "");
	// B / BL
	if ((w & 0x7C000000u) == 0x14000000u) {
		const int64_t imm = SignExtend(w & 0x03ffffffu, 26) << 2;
		const bool link = (w >> 31) != 0;
		return L(link ? "bl" : "b", std::format("0x{:x}", uint64_t(int64_t(addr) + imm)));
	}
	// B.cond
	if ((w & 0xFF000010u) == 0x54000000u) {
		static constexpr const char *kCond[16] = {"eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"};
		const int64_t imm = SignExtend((w >> 5) & 0x7ffffu, 19) << 2;
		return L(std::string("b.") + kCond[w & 15u], std::format("0x{:x}", uint64_t(int64_t(addr) + imm)));
	}
	// CBZ / CBNZ
	if ((w & 0x7E000000u) == 0x34000000u) {
		const bool nz = ((w >> 24) & 1u) != 0;
		const int64_t imm = SignExtend((w >> 5) & 0x7ffffu, 19) << 2;
		return L(nz ? "cbnz" : "cbz", std::format("{}, 0x{:x}", A64Reg(rd, sf), uint64_t(int64_t(addr) + imm)));
	}
	// TBZ / TBNZ
	if ((w & 0x7E000000u) == 0x36000000u) {
		const bool nz = ((w >> 24) & 1u) != 0;
		const unsigned bit = (((w >> 31) & 1u) << 5) | ((w >> 19) & 31u);
		const int64_t imm = SignExtend((w >> 5) & 0x3fffu, 14) << 2;
		return L(nz ? "tbnz" : "tbz", std::format("{}, #{}, 0x{:x}", A64Reg(rd, true), bit, uint64_t(int64_t(addr) + imm)));
	}
	// RET / BR / BLR
	if ((w & 0xFFFFFC1Fu) == 0xD65F0000u)
		return L("ret", rd == 30 ? "" : std::string(A64Reg(rd, true)));
	if ((w & 0xFFFFFC1Fu) == 0xD61F0000u)
		return L("br", std::string(A64Reg(rn, true)));
	if ((w & 0xFFFFFC1Fu) == 0xD63F0000u)
		return L("blr", std::string(A64Reg(rn, true)));
	// SVC / BRK / HLT
	if ((w & 0xFFE0001Fu) == 0xD4000001u)
		return L("svc", std::format("#0x{:x}", (w >> 5) & 0xffffu));
	if ((w & 0xFFE0001Fu) == 0xD4200000u)
		return L("brk", std::format("#0x{:x}", (w >> 5) & 0xffffu));
	if ((w & 0xFFE0001Fu) == 0xD4400000u)
		return L("hlt", std::format("#0x{:x}", (w >> 5) & 0xffffu));
	// ADR / ADRP
	if ((w & 0x1F000000u) == 0x10000000u) {
		const bool page = (w >> 31) != 0;
		const uint64_t immlo = (w >> 29) & 3u;
		const uint64_t immhi = (w >> 5) & 0x7ffffu;
		const int64_t imm = SignExtend((immhi << 2) | immlo, 21);
		const uint64_t target = page ? (uint64_t(int64_t(addr & ~uint64_t(0xfff)) + (imm << 12))) : uint64_t(int64_t(addr) + imm);
		return L(page ? "adrp" : "adr", std::format("{}, 0x{:x}", A64Reg(rd, true), target));
	}
	// ADD/SUB (immediat)
	if ((w & 0x1F000000u) == 0x11000000u) {
		const bool sub = ((w >> 30) & 1u) != 0;
		const bool setFlags = ((w >> 29) & 1u) != 0;
		const uint32_t imm = (w >> 10) & 0xfffu;
		const bool shift = ((w >> 22) & 1u) != 0;
		const uint64_t value = shift ? (uint64_t(imm) << 12) : imm;
		if (setFlags && rd == 31)
			return L(sub ? "cmp" : "cmn", std::format("{}, #0x{:x}", A64Reg(rn, sf), value));
		const char *mn = sub ? (setFlags ? "subs" : "sub") : (setFlags ? "adds" : "add");
		return L(mn, std::format("{}, {}, #0x{:x}", A64Reg(rd, sf), A64Reg(rn, sf), value));
	}
	// ADD/SUB (registre, décalé)
	if ((w & 0x1F000000u) == 0x0B000000u) {
		const bool sub = ((w >> 30) & 1u) != 0;
		const bool setFlags = ((w >> 29) & 1u) != 0;
		const unsigned shiftType = (w >> 22) & 3u;
		const uint32_t imm6 = (w >> 10) & 0x3fu;
		static constexpr const char *kShift[4] = {"lsl", "lsr", "asr", "ror"};
		if (setFlags && rd == 31)
			return L(sub ? "cmp" : "cmn", std::format("{}, {}{}", A64Reg(rn, sf), A64Reg(rm, sf), imm6 ? std::format(", {} #{}", kShift[shiftType], imm6) : std::string()));
		const char *mn = sub ? (setFlags ? "subs" : "sub") : (setFlags ? "adds" : "add");
		return L(mn, std::format("{}, {}, {}{}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf), imm6 ? std::format(", {} #{}", kShift[shiftType], imm6) : std::string()));
	}
	// ORR/AND/EOR/ANDS (registre, décalé) et alias MOV/TST
	if ((w & 0x1F000000u) == 0x0A000000u) {
		const unsigned opc = (w >> 29) & 3u; // 0 AND, 1 ORR, 2 EOR, 3 ANDS
		const unsigned shiftType = (w >> 22) & 3u;
		const uint32_t imm6 = (w >> 10) & 0x3fu;
		static constexpr const char *kShift[4] = {"lsl", "lsr", "asr", "ror"};
		if (opc == 1 && rn == 31) {
			if (rm == 31)
				return L("mov", std::format("{}, {}", A64Reg(rd, sf), A64Reg(rm, sf)));
			return L("mov", std::format("{}, {}{}", A64Reg(rd, sf), A64Reg(rm, sf), imm6 ? std::format(", {} #{}", kShift[shiftType], imm6) : std::string()));
		}
		if (opc == 3 && rd == 31)
			return L("tst", std::format("{}, {}{}", A64Reg(rn, sf), A64Reg(rm, sf), imm6 ? std::format(", {} #{}", kShift[shiftType], imm6) : std::string()));
		static constexpr const char *kMnem[4] = {"and", "orr", "eor", "ands"};
		return L(kMnem[opc], std::format("{}, {}, {}{}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf), imm6 ? std::format(", {} #{}", kShift[shiftType], imm6) : std::string()));
	}
	// MOVZ / MOVN / MOVK
	if ((w & 0x1F800000u) == 0x12800000u) {
		const unsigned opc = (w >> 29) & 3u;
		const unsigned hw = (w >> 21) & 3u;
		const uint32_t imm16 = (w >> 5) & 0xffffu;
		static constexpr const char *kMnem[4] = {"movn", "?", "movz", "movk"};
		if (opc == 1)
			return L("???", std::format("0x{:08x}", w));
		std::string ops = std::format("{}, #0x{:x}", A64Reg(rd, sf), imm16);
		if (hw != 0)
			ops += std::format(", lsl #{}", hw * 16);
		return L(kMnem[opc], std::move(ops));
	}
	// LDR/STR (immédiat non signé)
	if ((w & 0x3B000000u) == 0x39000000u) {
		const unsigned size = (w >> 30) & 3u;
		const unsigned opc = (w >> 22) & 3u;
		const uint32_t imm12 = (w >> 10) & 0xfffu;
		const uint64_t offset = uint64_t(imm12) << size;
		const char *mn = nullptr;
		if (opc == 0)
			mn = size == 0 ? "strb" : size == 1 ? "strh" : size == 2 ? "str" : "str";
		else if (opc == 1)
			mn = size == 0 ? "ldrb" : size == 1 ? "ldrh" : size == 2 ? "ldr" : "ldr";
		else if (opc == 2)
			mn = size == 0 ? "ldrsb" : size == 1 ? "ldrsh" : "ldrsw";
		if (mn)
			return L(mn, std::format("{}, [{}, #0x{:x}]", size == 3 && (opc == 0 || opc == 1) ? A64Reg(rd, true) : size == 2 ? A64Reg(rd, false) : (opc == 2 ? A64Reg(rd, true) : A64Reg(rd, false)), A64Reg(rn, true), offset));
	}
	// LDP / STP (immédiat signé, 64 bits)
	if ((w & 0x3FC00000u) == 0x29400000u || (w & 0x3FC00000u) == 0x29000000u) {
		const bool load = ((w >> 22) & 1u) != 0;
		const int64_t imm = SignExtend((w >> 15) & 0x7fu, 7) << 3;
		return L(load ? "ldp" : "stp", std::format("{}, {}, [{}, #{}]", A64Reg(rd, true), A64Reg(rd + 1, true), A64Reg(rn, true), imm));
	}
	// MADD / MSUB (MUL)
	if ((w & 0x7FE08000u) == 0x1B000000u) {
		const bool sub = ((w >> 15) & 1u) != 0;
		const unsigned ra = (w >> 10) & 31u;
		if (sub && ra == 31)
			return L("mul", std::format("{}, {}, {}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf)));
		return L(sub ? "msub" : "madd", std::format("{}, {}, {}, {}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf), A64Reg(ra, sf)));
	}
	// UDIV / SDIV (data-processing 2 sources)
	if ((w & 0x7FE0FC00u) == 0x1AC00800u) {
		const bool sign = ((w >> 10) & 1u) != 0;
		return L(sign ? "sdiv" : "udiv", std::format("{}, {}, {}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf)));
	}
	// LSLV/LSRV/ASRV/RORV
	if ((w & 0x7FE0F000u) == 0x1AC02000u) {
		const unsigned op2 = (w >> 10) & 3u;
		static constexpr const char *kMnem[4] = {"lsl", "lsr", "asr", "ror"};
		return L(kMnem[op2], std::format("{}, {}, {}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf)));
	}
	// CSEL / CSINC
	if ((w & 0x7FE00C00u) == 0x1A800000u) {
		const bool inc = ((w >> 10) & 1u) != 0;
		static constexpr const char *kCond[16] = {"eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"};
		return L(inc ? "csinc" : "csel", std::format("{}, {}, {}, {}", A64Reg(rd, sf), A64Reg(rn, sf), A64Reg(rm, sf), kCond[w & 15u]));
	}
	return L("???", std::format("0x{:08x}", w));
}

// ── RISC-V (32/64 bits, petit-boutiste ; instructions compressées en données) ─

const char *RiscvReg(unsigned r) {
	static constexpr const char *kNames[32] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
											   "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
	return r < 32 ? kNames[r] : "?";
}

Line DisassembleRiscv(uint64_t address, uint32_t insn) {
	const unsigned opcode = insn & 0x7fu;
	const unsigned rd = (insn >> 7) & 31u;
	const unsigned funct3 = (insn >> 12) & 7u;
	const unsigned rs1 = (insn >> 15) & 31u;
	const unsigned rs2 = (insn >> 20) & 31u;
	const unsigned funct7 = (insn >> 25) & 0x7fu;
	const int64_t immI = SignExtend(insn >> 20, 12);
	const int64_t immS = SignExtend((((insn >> 25) & 0x7fu) << 5) | rd, 12);
	const int64_t immB = SignExtend((((insn >> 31) & 1u) << 12) | (((insn >> 7) & 1u) << 11) | (((insn >> 25) & 0x3fu) << 5) | (((insn >> 8) & 0xfu) << 1), 13);
	const int64_t immU = SignExtend(insn & 0xfffff000u, 32);
	const int64_t immJ = SignExtend((((insn >> 31) & 1u) << 20) | (((insn >> 12) & 0xffu) << 12) | (((insn >> 20) & 1u) << 11) | (((insn >> 21) & 0x3ffu) << 1), 21);
	auto L = [&](std::string mnemonic, std::string operands) { return Line{address, 4, std::move(mnemonic), std::move(operands)}; };
	switch (opcode) {
	case 0x37: return L("lui", std::format("{}, 0x{:x}", RiscvReg(rd), uint32_t(immU)));
	case 0x17: return L("auipc", std::format("{}, 0x{:x}", RiscvReg(rd), uint32_t(immU)));
	case 0x6f: return L("jal", std::format("{}, 0x{:x}", RiscvReg(rd), uint64_t(int64_t(address) + immJ)));
	case 0x67:
		if (rd == 0 && rs1 == 1 && immI == 0)
			return L("ret", "");
		return L("jalr", std::format("{}, {}({})", RiscvReg(rd), immI, RiscvReg(rs1)));
	case 0x63: {
		static constexpr const char *kBranch[8] = {"beq", "bne", "?", "?", "blt", "bge", "bltu", "bgeu"};
		if (funct3 == 2 || funct3 == 3)
			return L("???", std::format("0x{:08x}", insn));
		return L(kBranch[funct3], std::format("{}, {}, 0x{:x}", RiscvReg(rs1), RiscvReg(rs2), uint64_t(int64_t(address) + immB)));
	}
	case 0x03: {
		static constexpr const char *kLoad[8] = {"lb", "lh", "lw", "ld", "lbu", "lhu", "lwu", "?"};
		if (funct3 == 7)
			return L("???", std::format("0x{:08x}", insn));
		return L(kLoad[funct3], std::format("{}, {}({})", RiscvReg(rd), immI, RiscvReg(rs1)));
	}
	case 0x23: {
		static constexpr const char *kStore[8] = {"sb", "sh", "sw", "sd", "?", "?", "?", "?"};
		if (funct3 >= 4)
			return L("???", std::format("0x{:08x}", insn));
		return L(kStore[funct3], std::format("{}, {}({})", RiscvReg(rs2), immS, RiscvReg(rs1)));
	}
	case 0x13: {
		static constexpr const char *kOpImm[8] = {"addi", "slli", "slti", "sltiu", "xori", "srli", "ori", "andi"};
		if (funct3 == 1)
			return L("slli", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), (insn >> 20) & 0x3fu));
		if (funct3 == 5) {
			const bool arith = (funct7 & 0x20u) != 0;
			return L(arith ? "srai" : "srli", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), (insn >> 20) & 0x3fu));
		}
		return L(kOpImm[funct3], std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), immI));
	}
	case 0x1b: { // OP-IMM 32 (RV64)
		if (funct3 == 0)
			return L("addiw", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), immI));
		if (funct3 == 1)
			return L("slliw", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), (insn >> 20) & 0x1fu));
		if (funct3 == 5)
			return L((funct7 & 0x20u) ? "sraiw" : "srliw", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), (insn >> 20) & 0x1fu));
		return L("???", std::format("0x{:08x}", insn));
	}
	case 0x33: {
		if (funct7 == 0x01) {
			static constexpr const char *kMul[8] = {"mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"};
			return L(kMul[funct3], std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		}
		if (funct7 == 0x20 && funct3 == 0)
			return L("sub", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		if (funct7 == 0x20 && funct3 == 5)
			return L("sra", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		static constexpr const char *kOp[8] = {"add", "sll", "slt", "sltu", "xor", "srl", "or", "and"};
		return L(kOp[funct3], std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
	}
	case 0x3b: { // OP 32 (RV64)
		if (funct7 == 0x01) {
			static constexpr const char *kMulw[8] = {"mulw", "?", "?", "?", "divw", "divuw", "remw", "remuw"};
			if (funct3 == 1 || funct3 == 2 || funct3 == 3)
				return L("???", std::format("0x{:08x}", insn));
			return L(kMulw[funct3], std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		}
		if (funct3 == 0)
			return L(funct7 == 0x20 ? "subw" : "addw", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		if (funct3 == 1)
			return L("sllw", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		if (funct3 == 5)
			return L(funct7 == 0x20 ? "sraw" : "srlw", std::format("{}, {}, {}", RiscvReg(rd), RiscvReg(rs1), RiscvReg(rs2)));
		return L("???", std::format("0x{:08x}", insn));
	}
	case 0x0f:
		return L(funct3 == 0 ? "fence" : "fence.i", "");
	case 0x73:
		if (insn == 0x00000073u)
			return L("ecall", "");
		if (insn == 0x00100073u)
			return L("ebreak", "");
		if (funct3 == 0 && rd == 0 && rs1 == 0 && insn == 0x30200073u)
			return L("mret", "");
		if (funct3 == 0 && rd == 0 && rs1 == 1 && insn == 0x00008067u)
			return L("ret", "");
		if (funct3 == 0 && rd == 0 && rs1 == 0 && insn == 0x10200073u)
			return L("sret", "");
		if (funct3 == 0 && rd == 0 && rs1 == 0 && insn == 0x00100073u)
			return L("ebreak", "");
		return L("csr", std::format("0x{:08x}", insn));
	case 0x2f: {
		static constexpr const char *kAmo[8] = {"amoadd", "amoswap", "lr", "sc", "amoxor", "?", "amoor", "amoand"};
		return L(kAmo[funct3], std::format("{}, {}, ({})", RiscvReg(rd), RiscvReg(rs2), RiscvReg(rs1)));
	}
	default:
		return L("???", std::format("0x{:08x}", insn));
	}
}

// ── Lecture petit-boutiste ──────────────────────────────────────────────────

uint16_t ReadLE16(const uint8_t *p) { return uint16_t(p[0]) | uint16_t(uint16_t(p[1]) << 8); }
uint32_t ReadLE32(const uint8_t *p) {
	return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

} // namespace

Result<Line, String> Decode(const uint8_t *data, size_t size, uint64_t address, Arch arch) {
	if (arch == Arch::X86_64) {
		const auto insn = rea::DecodeInstruction(data, size, address);
		if (insn.IsError())
			return Err(insn.Error());
		Line line;
		line.address = insn.Value().address;
		line.size = insn.Value().length;
		line.mnemonic = insn.Value().mnemonic;
		line.operands = insn.Value().operands;
		return Ok(std::move(line));
	}
	if (arch == Arch::Arm) {
		if (size < 4)
			return Err("tampon trop court pour une instruction ARM");
		const emu::DisassembledLine d = consoles::arm::DisassembleArm(uint32_t(address), ReadLE32(data));
		return Ok(Line{address, uint8_t(d.size), d.mnemonic, d.operands});
	}
	if (arch == Arch::Thumb) {
		if (size < 2)
			return Err("tampon trop court pour une instruction Thumb");
		const uint16_t op = ReadLE16(data);
		const uint16_t next = size >= 4 ? ReadLE16(data + 2) : 0;
		const emu::DisassembledLine d = consoles::arm::DisassembleThumb(uint32_t(address), op, next);
		return Ok(Line{address, uint8_t(d.size), d.mnemonic, d.operands});
	}
	if (arch == Arch::Mips32) {
		if (size < 4)
			return Err("tampon trop court pour une instruction MIPS");
		return Ok(DisassembleMips(address, ReadLE32(data)));
	}
	if (arch == Arch::AArch64) {
		if (size < 4)
			return Err("tampon trop court pour une instruction AArch64");
		return Ok(DisassembleAArch64(address, ReadLE32(data)));
	}
	if (arch == Arch::RiscV32 || arch == Arch::RiscV64) {
		if (size < 2)
			return Err("tampon trop court pour une instruction RISC-V");
		const uint16_t half = ReadLE16(data);
		if ((half & 3u) != 3u && size >= 2) {
			// Instruction compressée (RVC) : rendue en données brutes, 2 octets.
			return Ok(Line{address, 2, "c.insn", std::format("0x{:04x}", half)});
		}
		if (size < 4)
			return Err("tampon trop court pour une instruction RISC-V 32 bits");
		return Ok(DisassembleRiscv(address, ReadLE32(data)));
	}
	if (arch == Arch::X86) {
		// Les opcodes x86 32 bits courants se décodent en mode long Zydis pour l'essentiel.
		const auto insn = rea::DecodeInstruction(data, size, address);
		if (insn.IsError())
			return Err(insn.Error());
		Line line;
		line.address = insn.Value().address;
		line.size = insn.Value().length;
		line.mnemonic = insn.Value().mnemonic;
		line.operands = insn.Value().operands;
		return Ok(std::move(line));
	}
	return Err("architecture inconnue");
}

std::vector<Line> Disassemble(const uint8_t *data, size_t size, uint64_t address, Arch arch) {
	std::vector<Line> out;
	size_t off = 0;
	while (off < size) {
		auto line = Decode(data + off, size - off, address + off, arch);
		if (line.IsError())
			break;
		off += line.Value().size;
		out.push_back(std::move(line.Value()));
	}
	return out;
}

} // namespace rea
