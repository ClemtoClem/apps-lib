// En-têtes de ROM console et exécutables rétro : NES, Game Boy/GBA, NDS, N64,
// Mega Drive, PlayStation EXE.
#include "bin_util.hpp"

#include <algorithm>
#include <format>

namespace rea::detail {

namespace {

void OneSection(Binary &out, const std::string &name, uint64_t address, uint64_t offset, uint64_t size, bool executable = true) {
	BinarySection s;
	s.name = name;
	s.address = address;
	s.offset = offset;
	s.size = size;
	s.fileSize = offset < out.Raw().size() ? std::min<uint64_t>(size, out.Raw().size() - offset) : 0;
	s.readable = true;
	s.executable = executable;
	out.AddSection(std::move(s));
	BinarySegment seg;
	seg.name = name;
	seg.offset = offset;
	seg.vaddr = address;
	seg.filesz = s.fileSize;
	seg.memsz = size;
	seg.readable = true;
	seg.executable = executable;
	out.AddSegment(std::move(seg));
}

std::string LowerExt(const std::string &path) {
	const size_t dot = path.rfind('.');
	if (dot == std::string::npos)
		return {};
	std::string out = path.substr(dot);
	for (char &c : out)
		if (c >= 'A' && c <= 'Z')
			c = char(c + 32);
	return out;
}

std::string TrimNul(std::string_view raw) {
	const size_t n = strnlen(raw.data(), raw.size());
	return std::string(raw.data(), n);
}

} // namespace

void ParseFirmware(Binary &out) {
	const ByteView v(out.Raw());
	const std::string ext = LowerExt(out.Path());
	out.SetFormat(BinaryFormat::Firmware, "ROM / firmware");
	out.SetArchitecture(Arch::Unknown, "raw");
	out.SetBits(8, true);

	// NES : iNES.
	if (v.size >= 16 && v.data[0] == 'N' && v.data[1] == 'E' && v.data[2] == 'S' && v.data[3] == 0x1a) {
		const uint32_t prg = v.data[4], chr = v.data[5];
		const uint8_t flags6 = v.data[6], flags7 = v.data[7];
		const uint32_t mapper = (uint32_t(flags7 & 0xf0u)) | (flags6 >> 4);
		out.SetFormat(BinaryFormat::Firmware, "iNES ROM");
		out.SetArchitecture(Arch::Unknown, "6502");
		out.SetBits(16, true);
		out.SetMetadata("firmware", "kind", "NES");
		out.SetMetadata("nes", "mapper", std::to_string(mapper));
		out.SetMetadata("nes", "prg_banks", std::to_string(prg));
		out.SetMetadata("nes", "chr_banks", std::to_string(chr));
		out.SetMetadata("nes", "mirroring", (flags6 & 8u) ? "four-screen" : (flags6 & 1u) ? "vertical" : "horizontal");
		out.SetMetadata("nes", "battery", (flags6 & 2u) ? "true" : "false");
		out.SetMetadata("nes", "trainer", (flags6 & 4u) ? "true" : "false");
		uint64_t off = 16;
		if ((flags6 & 4u) != 0)
			off += 512;
		const uint64_t prgSize = uint64_t(prg) * 16384;
		const uint64_t chrSize = uint64_t(chr) * 8192;
		OneSection(out, "PRG", 0x8000, off, prgSize);
		if (chrSize > 0)
			OneSection(out, "CHR", 0, off + prgSize, chrSize, false);
		out.SetEntryPoint(0x8000);
		out.SetBaseAddress(0x8000);
		out.SetMetadata("nes", "prg_bytes", std::to_string(std::min<uint64_t>(prgSize, out.Raw().size() - std::min<uint64_t>(off, out.Raw().size()))));
		return;
	}

	// PlayStation PS-X EXE.
	if (v.size >= 0x800 && std::memcmp(v.data, "PS-X EXE", 8) == 0) {
		const uint32_t pc = v.U32Le(0x10);
		const uint32_t gp = v.U32Le(0x14);
		const uint32_t textAddr = v.U32Le(0x18);
		const uint32_t textSize = v.U32Le(0x1c);
		const uint32_t dataSize = v.U32Le(0x30);
		const uint32_t bssSize = v.U32Le(0x34);
		const uint32_t stackBase = v.U32Le(0x38);
		const uint32_t stackSize = v.U32Le(0x3c);
		const std::string region = TrimNul(v.View(0x40, 16));
		out.SetFormat(BinaryFormat::Firmware, "PlayStation PS-X EXE");
		out.SetArchitecture(Arch::Mips32, "mips32");
		out.SetBits(32, true);
		out.SetMetadata("firmware", "kind", "PlayStation EXE");
		out.SetMetadata("psx", "initial_pc", std::format("0x{:08x}", pc));
		out.SetMetadata("psx", "gp", std::format("0x{:08x}", gp));
		out.SetMetadata("psx", "text_address", std::format("0x{:08x}", textAddr));
		out.SetMetadata("psx", "text_size", std::to_string(textSize));
		out.SetMetadata("psx", "data_size", std::to_string(dataSize));
		out.SetMetadata("psx", "bss_size", std::to_string(bssSize));
		out.SetMetadata("psx", "stack", std::format("0x{:08x}+0x{:x}", stackBase, stackSize));
		if (!region.empty())
			out.SetMetadata("psx", "region", region);
		OneSection(out, "text", textAddr, 0x800, textSize);
		if (dataSize > 0)
			OneSection(out, "data", textAddr + textSize, 0x800 + textSize, dataSize, false);
		out.SetEntryPoint(pc);
		out.SetBaseAddress(textAddr);
		out.SetImageSize(uint64_t(textSize) + dataSize + bssSize);
		return;
	}

	// Nintendo 64 : magic 80371240 (big), 37804012 (byte-swapped), 40123780 (little).
	if (v.size >= 0x40) {
		const uint32_t be = v.U32Be(0);
		if (be == 0x80371240u || be == 0x37804012u || be == 0x40123780u) {
			const std::string title = TrimNul(v.View(0x20, 20));
			const std::string code = TrimNul(v.View(0x3b, 4));
			out.SetFormat(BinaryFormat::Firmware, "Nintendo 64 ROM");
			out.SetArchitecture(Arch::Mips32, "mips32");
			out.SetBits(32, be == 0x80371240u);
			out.SetMetadata("firmware", "kind", "Nintendo 64");
			out.SetMetadata("n64", "title", title);
			out.SetMetadata("n64", "game_code", code);
			out.SetMetadata("n64", "crc1", std::format("0x{:08x}", v.U32Be(0x10)));
			out.SetMetadata("n64", "crc2", std::format("0x{:08x}", v.U32Be(0x14)));
			out.SetMetadata("n64", "byte_order", be == 0x80371240u ? "big-endian (.z64)" : be == 0x37804012u ? "byte-swapped (.v64)" : "little-endian (.n64)");
			const uint64_t entry = v.U32Be(8);
			OneSection(out, "rom", 0x1000, 0, v.size);
			out.SetEntryPoint(entry);
			out.SetBaseAddress(0x1000);
			return;
		}
	}

	// Game Boy / Game Boy Color : logo Nintendo à 0x104.
	if (v.size >= 0x150) {
		static constexpr uint8_t kGbLogo[8] = {0xce, 0xed, 0x66, 0x66, 0xcc, 0x0d, 0x00, 0x0b};
		if (std::memcmp(v.data + 0x104, kGbLogo, 8) == 0) {
			const std::string title = TrimNul(v.View(0x134, 16));
			const uint8_t cartType = v.data[0x147];
			const uint8_t romSize = v.data[0x148];
			const uint8_t ramSize = v.data[0x149];
			const uint8_t cgb = v.data[0x143];
			uint8_t sum = 0;
			for (size_t i = 0x134; i <= 0x14c; ++i)
				sum = uint8_t(sum - v.data[i] - 1);
			const uint8_t headerSum = v.data[0x14d];
			out.SetFormat(BinaryFormat::Firmware, "Game Boy ROM");
			out.SetArchitecture(Arch::Unknown, "sm83");
			out.SetBits(16, true);
			out.SetMetadata("firmware", "kind", (cgb & 0x80u) ? "Game Boy Color" : "Game Boy");
			out.SetMetadata("gb", "title", title);
			out.SetMetadata("gb", "cartridge_type", std::format("0x{:02x}", cartType));
			out.SetMetadata("gb", "rom_size_code", std::to_string(romSize));
			out.SetMetadata("gb", "ram_size_code", std::to_string(ramSize));
			out.SetMetadata("gb", "cgb_flag", std::format("0x{:02x}", cgb));
			out.SetMetadata("gb", "header_checksum", std::format("0x{:02x} ({})", headerSum, headerSum == sum ? "ok" : std::format("attendu 0x{:02x}", sum)));
			OneSection(out, "rom", 0, 0, v.size);
			out.SetEntryPoint(0x100);
			out.SetBaseAddress(0);
			return;
		}
	}

	// Game Boy Advance : logo Nintendo à 0x04.
	if (v.size >= 0xc0) {
		static constexpr uint8_t kGbaLogo[8] = {0x24, 0xff, 0xae, 0x51, 0x69, 0x9a, 0xa2, 0x21};
		if (std::memcmp(v.data + 0x04, kGbaLogo, 8) == 0) {
			const std::string title = TrimNul(v.View(0xa0, 12));
			const std::string code = TrimNul(v.View(0xac, 4));
			const std::string maker = TrimNul(v.View(0xb0, 2));
			const uint8_t complement = v.data[0xbd];
			uint8_t sum = 0;
			for (size_t i = 0xa0; i <= 0xbc; ++i)
				sum = uint8_t(sum + v.data[i]);
			const uint8_t expected = uint8_t(-(sum + 0x19));
			out.SetFormat(BinaryFormat::Firmware, "Game Boy Advance ROM");
			out.SetArchitecture(Arch::Arm, "arm");
			out.SetBits(32, true);
			out.SetMetadata("firmware", "kind", "Game Boy Advance");
			out.SetMetadata("gba", "title", title);
			out.SetMetadata("gba", "game_code", code);
			out.SetMetadata("gba", "maker_code", maker);
			out.SetMetadata("gba", "fixed_0x96", v.data[0xb2] == 0x96 ? "ok" : std::format("0x{:02x}", v.data[0xb2]));
			out.SetMetadata("gba", "complement_check", complement == expected ? "ok" : std::format("0x{:02x} (attendu 0x{:02x})", complement, expected));
			OneSection(out, "rom", 0x08000000, 0, v.size);
			out.SetEntryPoint(0x08000000);
			out.SetBaseAddress(0x08000000);
			return;
		}
	}

	// Nintendo DS : logo Nintendo à 0xC0 ou extension .nds.
	if (v.size >= 0x200) {
		static constexpr uint8_t kNdsLogo[8] = {0x24, 0xff, 0xae, 0x51, 0x69, 0x9a, 0xa2, 0x21};
		if (std::memcmp(v.data + 0xc0, kNdsLogo, 8) == 0 || ext == ".nds") {
			const std::string title = TrimNul(v.View(0, 12));
			const std::string code = TrimNul(v.View(0x0c, 4));
			const uint32_t arm9Off = v.U32Le(0x20);
			const uint32_t arm9Entry = v.U32Le(0x24);
			const uint32_t arm9Ram = v.U32Le(0x28);
			const uint32_t arm9Size = v.U32Le(0x2c);
			const uint32_t arm7Off = v.U32Le(0x30);
			const uint32_t arm7Entry = v.U32Le(0x34);
			const uint32_t arm7Ram = v.U32Le(0x38);
			const uint32_t arm7Size = v.U32Le(0x3c);
			out.SetFormat(BinaryFormat::Firmware, "Nintendo DS ROM");
			out.SetArchitecture(Arch::Arm, "arm");
			out.SetBits(32, true);
			out.SetMetadata("firmware", "kind", "Nintendo DS");
			out.SetMetadata("nds", "title", title);
			out.SetMetadata("nds", "game_code", code);
			out.SetMetadata("nds", "arm9_entry", std::format("0x{:08x}", arm9Entry));
			out.SetMetadata("nds", "arm9_load", std::format("0x{:08x}+0x{:x}", arm9Ram, arm9Size));
			out.SetMetadata("nds", "arm7_entry", std::format("0x{:08x}", arm7Entry));
			out.SetMetadata("nds", "arm7_load", std::format("0x{:08x}+0x{:x}", arm7Ram, arm7Size));
			OneSection(out, "arm9", arm9Ram, arm9Off, arm9Size);
			OneSection(out, "arm7", arm7Ram, arm7Off, arm7Size);
			out.SetEntryPoint(arm9Entry);
			out.SetBaseAddress(arm9Ram);
			return;
		}
	}

	// Mega Drive / Genesis : "SEGA" à 0x100.
	if (v.size >= 0x200 && std::memcmp(v.data + 0x100, "SEGA", 4) == 0) {
		const std::string title = TrimNul(v.View(0x120, 48));
		const std::string intl = TrimNul(v.View(0x150, 48));
		const std::string serial = TrimNul(v.View(0x180, 14));
		const uint16_t declared = v.U16Be(0x18e);
		uint16_t computed = 0;
		for (size_t i = 0x200; i + 1 < v.size; i += 2)
			computed = uint16_t(computed + v.U16Be(i));
		out.SetFormat(BinaryFormat::Firmware, "Mega Drive / Genesis ROM");
		out.SetArchitecture(Arch::Unknown, "m68k");
		out.SetBits(16, false);
		out.SetMetadata("firmware", "kind", "Mega Drive");
		out.SetMetadata("megadrive", "title", title);
		if (!intl.empty())
			out.SetMetadata("megadrive", "title_intl", intl);
		out.SetMetadata("megadrive", "serial", serial);
		out.SetMetadata("megadrive", "checksum", std::format("0x{:04x} ({})", declared, declared == computed ? "ok" : std::format("calculé 0x{:04x}", computed)));
		OneSection(out, "rom", 0, 0, v.size);
		out.SetEntryPoint(0);
		out.SetBaseAddress(0);
		return;
	}

	// Super Nintendo (extension ou titre à 0x7fc) : format brut sans en-tête magique.
	if (ext == ".smc" || ext == ".sfc" || (v.size > 0x8000 && (v.size % 0x8000u) == 0)) {
		out.SetFormat(BinaryFormat::Firmware, "SNES ROM");
		out.SetArchitecture(Arch::Unknown, "65816");
		out.SetBits(16, true);
		out.SetMetadata("firmware", "kind", "Super Nintendo");
		OneSection(out, "rom", 0, 0, v.size);
		out.SetEntryPoint(0);
		out.SetBaseAddress(0);
		return;
	}

	// Format brut générique.
	out.SetArchitecture(Arch::Unknown, "raw");
	out.SetFormat(BinaryFormat::Raw, "données brutes");
}

} // namespace rea::detail
