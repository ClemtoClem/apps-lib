// Analyseur ELF 32/64 bits, petit ou grand boutiste.
#include "rea/elf.hpp"

#include <algorithm>
#include <fstream>
#include <format>
#include <set>

namespace rea {

namespace {

constexpr uint8_t kClass32 = 1;
constexpr uint8_t kClass64 = 2;
constexpr uint8_t kDataLsb = 1;
constexpr uint8_t kDataMsb = 2;
constexpr uint16_t kEtRel = 1, kEtExec = 2, kEtDyn = 3, kEtCore = 4;
constexpr uint32_t kPtLoad = 1, kPtDynamic = 2, kPtInterp = 3, kPtNote = 4;
constexpr uint32_t kPtGnuStack = 0x6474e551, kPtGnuRelro = 0x6474e552;
constexpr uint32_t kPfX = 1;
constexpr uint32_t kShtSymtab = 2, kShtStrtab = 3, kShtNote = 7, kShtDynsym = 11;
constexpr uint64_t kDtNull = 0, kDtNeeded = 1, kDtStrtab = 5, kDtStrsz = 10, kDtSoname = 14, kDtRpath = 15;
constexpr uint64_t kDtBindNow = 24, kDtFlags = 30, kDtRunpath = 29, kDtFlags1 = 0x6ffffffb;
constexpr uint64_t kDfBindNow = 0x8, kDf1Now = 0x8;
constexpr uint32_t kGnuAbiTag = 1, kGnuBuildId = 3;

/// Lecture bornée avec boutisme explicite.
struct Reader {
	const std::vector<uint8_t> &b;
	bool little = true;

	[[nodiscard]] bool Ok(size_t off, size_t n) const noexcept { return off <= b.size() && n <= b.size() - off; }
	[[nodiscard]] uint8_t U8(size_t off) const { return b[off]; }
	[[nodiscard]] uint16_t U16(size_t off) const {
		const uint16_t a = b[off], c = b[off + 1];
		return little ? uint16_t(a | uint16_t(c << 8)) : uint16_t(uint16_t(a << 8) | c);
	}
	[[nodiscard]] uint32_t U32(size_t off) const {
		if (little)
			return uint32_t(b[off]) | (uint32_t(b[off + 1]) << 8) | (uint32_t(b[off + 2]) << 16) | (uint32_t(b[off + 3]) << 24);
		return (uint32_t(b[off]) << 24) | (uint32_t(b[off + 1]) << 16) | (uint32_t(b[off + 2]) << 8) | uint32_t(b[off + 3]);
	}
	[[nodiscard]] uint64_t U64(size_t off) const {
		const uint64_t lo = little ? U32(off) : U32(off + 4);
		const uint64_t hi = little ? U32(off + 4) : U32(off);
		return lo | (hi << 32);
	}
};

std::string ReadName(std::string_view strtab, uint64_t off) {
	if (off >= strtab.size())
		return {};
	const char *p = strtab.data() + off;
	const size_t max = strtab.size() - size_t(off);
	const size_t len = strnlen(p, max);
	return std::string(p, len);
}

std::string ToHex(const std::vector<uint8_t> &bytes) {
	std::string out;
	out.reserve(bytes.size() * 2);
	for (uint8_t b : bytes)
		out += std::format("{:02x}", b);
	return out;
}

Arch ArchFor(uint16_t machine, uint8_t cls) {
	switch (machine) {
	case 3: return Arch::X86;
	case 8: return cls == kClass64 ? Arch::Unknown : Arch::Mips32;
	case 40: return Arch::Arm;
	case 62: return Arch::X86_64;
	case 183: return Arch::AArch64;
	case 243: return cls == kClass64 ? Arch::RiscV64 : Arch::RiscV32;
	default: return Arch::Unknown;
	}
}

struct DynamicEntry {
	uint64_t tag = 0;
	uint64_t value = 0;
};

std::vector<DynamicEntry> ReadDynamic(const Elf &elf, const Reader &r, const std::vector<ElfSection> &sections) {
	std::vector<DynamicEntry> out;
	const bool bits64 = elf.Class() == kClass64;
	const size_t step = bits64 ? 16 : 8;
	const auto readRange = [&](uint64_t off, uint64_t size) {
		if (off >= r.b.size())
			return;
		const size_t end = size_t(std::min<uint64_t>(off + size, r.b.size()));
		for (size_t p = size_t(off); p + step <= end; p += step) {
			DynamicEntry e;
			if (bits64) {
				e.tag = r.U64(p);
				e.value = r.U64(p + 8);
			} else {
				e.tag = r.U32(p);
				e.value = r.U32(p + 4);
			}
			if (e.tag == kDtNull)
				break;
			out.push_back(e);
		}
	};
	for (const ElfSection &s : sections)
		if (s.type == 6 /* SHT_DYNAMIC */ && s.HasFileBytes())
			readRange(s.offset, s.size);
	if (out.empty())
		for (const ElfSegment &p : elf.Segments())
			if (p.type == kPtDynamic)
				readRange(p.offset, p.filesz);
	return out;
}

std::string_view DynamicStrings(const Elf &elf, const Reader &r, const std::vector<ElfSection> &sections, const std::vector<DynamicEntry> &dyn) {
	for (const ElfSection &s : sections)
		if (s.type == 6 && s.link < sections.size()) {
			const ElfSection &str = sections[size_t(s.link)];
			if (str.HasFileBytes() && str.offset < r.b.size())
				return std::string_view(reinterpret_cast<const char *>(r.b.data() + str.offset),
										size_t(std::min<uint64_t>(str.size, r.b.size() - str.offset)));
		}
	if (const ElfSection *str = elf.FindSection(".dynstr"))
		return elf.Bytes(*str);
	uint64_t addr = 0, size = 0;
	for (const DynamicEntry &e : dyn) {
		if (e.tag == kDtStrtab)
			addr = e.value;
		else if (e.tag == kDtStrsz)
			size = e.value;
	}
	uint64_t off = 0;
	if (addr != 0 && size != 0 && elf.AddressToOffset(addr, off) && off < r.b.size()) {
		const size_t n = size_t(std::min<uint64_t>(size, r.b.size() - off));
		return std::string_view(reinterpret_cast<const char *>(r.b.data() + off), n);
	}
	return {};
}

} // namespace

std::string_view Elf::MachineName() const noexcept {
	switch (m_machine) {
	case 3: return "x86";
	case 8: return "MIPS";
	case 20: return "PowerPC";
	case 21: return "PowerPC64";
	case 22: return "S/390";
	case 40: return "ARM";
	case 62: return "x86-64";
	case 183: return "AArch64";
	case 243: return "RISC-V";
	default: return "inconnue";
	}
}

Result<Elf, String> Elf::Load(const std::filesystem::path &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return Err(String(std::format("impossible d'ouvrir « {} »", path.string())));
	std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	return LoadBytes(std::move(raw));
}

Result<Elf, String> Elf::LoadBytes(std::vector<uint8_t> raw) {
	if (raw.size() < 52)
		return Err("fichier trop petit pour un en-tête ELF");
	if (raw[0] != 0x7f || raw[1] != 'E' || raw[2] != 'L' || raw[3] != 'F')
		return Err("pas un fichier ELF (magic manquant)");
	const uint8_t cls = raw[4];
	const uint8_t data = raw[5];
	if (cls != kClass32 && cls != kClass64)
		return Err(std::format("classe ELF invalide ({})", cls));
	if (data != kDataLsb && data != kDataMsb)
		return Err(std::format("boutisme ELF invalide ({})", data));
	const bool bits64 = cls == kClass64;
	if (bits64 && raw.size() < 64)
		return Err("en-tête ELF64 tronqué");

	Elf elf;
	elf.m_raw = std::move(raw);
	elf.m_class = cls;
	elf.m_data = data;
	Reader r{elf.m_raw, data == kDataLsb};

	const uint16_t type = r.U16(16);
	if (type != kEtRel && type != kEtExec && type != kEtDyn && type != kEtCore)
		return Err(std::format("type ELF non exploitable (e_type = {})", type));
	const uint16_t machine = r.U16(18);
	elf.m_machine = machine;
	elf.m_type = type;
	elf.m_arch = ArchFor(machine, cls);

	uint64_t phoff = 0, shoff = 0;
	uint16_t phentsize = 0, phnum = 0, shentsize = 0, shnum = 0, shstrndx = 0;
	if (bits64) {
		elf.m_entry = r.U64(24);
		phoff = r.U64(32);
		shoff = r.U64(40);
		phentsize = r.U16(54);
		phnum = r.U16(56);
		shentsize = r.U16(58);
		shnum = r.U16(60);
		shstrndx = r.U16(62);
	} else {
		elf.m_entry = r.U32(24);
		phoff = r.U32(28);
		shoff = r.U32(32);
		phentsize = r.U16(42);
		phnum = r.U16(44);
		shentsize = r.U16(46);
		shnum = r.U16(48);
		shstrndx = r.U16(50);
	}

	// Segments de programme.
	if (phnum > 0 && phentsize >= (bits64 ? 56u : 32u))
		for (uint16_t i = 0; i < phnum; ++i) {
			const size_t off = size_t(phoff) + size_t(i) * phentsize;
			if (!r.Ok(off, bits64 ? 56u : 32u))
				break;
			ElfSegment seg;
			if (bits64) {
				seg.type = r.U32(off);
				seg.flags = r.U32(off + 4);
				seg.offset = r.U64(off + 8);
				seg.vaddr = r.U64(off + 16);
				seg.filesz = r.U64(off + 32);
				seg.memsz = r.U64(off + 40);
			} else {
				seg.type = r.U32(off);
				seg.offset = r.U32(off + 4);
				seg.vaddr = r.U32(off + 8);
				seg.filesz = r.U32(off + 16);
				seg.memsz = r.U32(off + 20);
				seg.flags = r.U32(off + 24);
			}
			elf.m_segments.push_back(seg);
		}

	// Sections.
	std::vector<uint32_t> nameOffsets;
	if (shnum > 0 && shentsize >= (bits64 ? 64u : 40u))
		for (uint16_t i = 0; i < shnum; ++i) {
			const size_t off = size_t(shoff) + size_t(i) * shentsize;
			if (!r.Ok(off, bits64 ? 64u : 40u))
				break;
			ElfSection s;
			nameOffsets.push_back(r.U32(off));
			if (bits64) {
				s.type = r.U32(off + 4);
				s.flags = r.U64(off + 8);
				s.address = r.U64(off + 16);
				s.offset = r.U64(off + 24);
				s.size = r.U64(off + 32);
				s.link = r.U32(off + 40);
				s.info = r.U32(off + 44);
				s.align = r.U64(off + 48);
				s.entsize = r.U64(off + 56);
			} else {
				s.type = r.U32(off + 4);
				s.flags = r.U32(off + 8);
				s.address = r.U32(off + 12);
				s.offset = r.U32(off + 16);
				s.size = r.U32(off + 20);
				s.link = r.U32(off + 24);
				s.info = r.U32(off + 28);
				s.align = r.U32(off + 32);
				s.entsize = r.U32(off + 36);
			}
			elf.m_sections.push_back(std::move(s));
		}

	if (shstrndx < elf.m_sections.size()) {
		const auto strtab = elf.Bytes(elf.m_sections[shstrndx]);
		for (size_t i = 0; i < elf.m_sections.size() && i < nameOffsets.size(); ++i)
			elf.m_sections[i].name = ReadName(strtab, nameOffsets[i]);
	}

	// Interpréteur.
	for (const ElfSegment &p : elf.m_segments)
		if (p.type == kPtInterp && p.offset < elf.m_raw.size() && p.filesz > 0) {
			const size_t n = size_t(std::min<uint64_t>(p.filesz, elf.m_raw.size() - p.offset));
			elf.m_interpreter.assign(reinterpret_cast<const char *>(elf.m_raw.data() + p.offset), strnlen(reinterpret_cast<const char *>(elf.m_raw.data() + p.offset), n));
			break;
		}

	// Adresse de base : première PT_LOAD (minimum).
	bool hasLoad = false;
	for (const ElfSegment &p : elf.m_segments)
		if (p.type == kPtLoad) {
			if (!hasLoad || p.vaddr < elf.m_base)
				elf.m_base = p.vaddr;
			hasLoad = true;
		}
	if (!hasLoad)
		elf.m_base = elf.m_entry;

	// Symboles : tables SHT_SYMTAB / SHT_DYNSYM pointant vers leur strtab (sh_link).
	const size_t symSize = bits64 ? 24 : 16;
	for (const ElfSection &symtab : elf.m_sections) {
		if (symtab.type != kShtSymtab && symtab.type != kShtDynsym)
			continue;
		if (symtab.link >= elf.m_sections.size())
			continue;
		const auto strtab = elf.Bytes(elf.m_sections[size_t(symtab.link)]);
		const size_t entsize = symtab.entsize >= symSize ? size_t(symtab.entsize) : symSize;
		const size_t count = entsize ? size_t(symtab.size / entsize) : 0;
		for (size_t i = 0; i < count; ++i) {
			const size_t off = size_t(symtab.offset) + i * entsize;
			if (!r.Ok(off, symSize))
				break;
			ElfSymbol sym;
			sym.name = ReadName(strtab, r.U32(off));
			if (bits64) {
				sym.info = r.U8(off + 4);
				sym.section = r.U16(off + 6);
				sym.value = r.U64(off + 8);
				sym.size = r.U64(off + 16);
			} else {
				sym.value = r.U32(off + 4);
				sym.size = r.U32(off + 8);
				sym.info = r.U8(off + 12);
				sym.section = r.U16(off + 14);
			}
			elf.m_symbols.push_back(std::move(sym));
		}
	}

	std::stable_sort(elf.m_symbols.begin(), elf.m_symbols.end(),
					 [](const ElfSymbol &a, const ElfSymbol &b) { return a.value < b.value; });

	return Ok(std::move(elf));
}

const ElfSection *Elf::FindSection(std::string_view name) const {
	for (const ElfSection &s : m_sections)
		if (s.name == name)
			return &s;
	return nullptr;
}

const ElfSymbol *Elf::FindSymbol(std::string_view name) const {
	for (const ElfSymbol &s : m_symbols)
		if (s.name == name)
			return &s;
	return nullptr;
}

std::vector<const ElfSection *> Elf::ExecutableSections() const {
	std::vector<const ElfSection *> out;
	for (const ElfSection &s : m_sections)
		if (s.IsExecutable() && s.HasFileBytes() && s.size > 0)
			out.push_back(&s);
	return out;
}

std::vector<const ElfSymbol *> Elf::Functions() const {
	std::vector<const ElfSymbol *> out;
	for (const ElfSymbol &s : m_symbols)
		if (s.IsFunction() && s.size > 0 && s.value != 0)
			out.push_back(&s);
	return out;
}

std::string_view Elf::Bytes(const ElfSection &section) const {
	if (!section.HasFileBytes())
		return {};
	if (section.offset >= m_raw.size())
		return {};
	const size_t n = std::min<size_t>(size_t(section.size), m_raw.size() - size_t(section.offset));
	return {reinterpret_cast<const char *>(m_raw.data() + section.offset), n};
}

bool Elf::AddressToOffset(uint64_t address, uint64_t &offset) const {
	for (const ElfSegment &p : m_segments) {
		if (p.type != kPtLoad)
			continue;
		if (address >= p.vaddr && address < p.vaddr + p.filesz) {
			offset = p.offset + (address - p.vaddr);
			return true;
		}
	}
	for (const ElfSection &s : m_sections) {
		if (!s.HasFileBytes() || (s.flags & 0x2u /* SHF_ALLOC */) == 0)
			continue;
		if (address >= s.address && address < s.address + s.size) {
			offset = s.offset + (address - s.address);
			return true;
		}
	}
	return false;
}

std::vector<const ElfSymbol *> Elf::Imports() const {
	std::vector<const ElfSymbol *> out;
	for (const ElfSymbol &s : m_symbols)
		if (s.section == 0 /* SHN_UNDEF */ && s.IsFunction() && !s.name.empty())
			out.push_back(&s);
	return out;
}

std::vector<ElfNote> Elf::Notes() const {
	std::vector<ElfNote> out;
	Reader r{m_raw, LittleEndian()};
	std::set<uint64_t> seenStarts;
	auto parse = [&](uint64_t soff, uint64_t ssize) {
		if (soff >= m_raw.size() || ssize == 0)
			return;
		const size_t start = size_t(soff);
		const size_t end = size_t(std::min<uint64_t>(soff + ssize, m_raw.size()));
		size_t off = start;
		while (off + 12 <= end && r.Ok(off, 12)) {
			const uint32_t namesz = r.U32(off);
			const uint32_t descsz = r.U32(off + 4);
			const uint32_t type = r.U32(off + 8);
			const size_t nameOff = off + 12;
			if (nameOff + namesz > end)
				break;
			std::string owner;
			owner.reserve(namesz);
			for (size_t i = 0; i < namesz; ++i) {
				const char c = static_cast<char>(m_raw[nameOff + i]);
				if (c == '\0')
					break;
				owner += c;
			}
			const size_t descOff = (nameOff + namesz + 3) & ~size_t(3);
			const size_t descEnd = descOff + descsz;
			if (descEnd > end)
				break;
			if (!seenStarts.insert(off).second) {
				off = (descEnd + 3) & ~size_t(3);
				continue;
			}
			ElfNote note;
			note.owner = std::move(owner);
			note.type = type;
			note.desc.assign(m_raw.begin() + long(descOff), m_raw.begin() + long(descEnd));
			out.push_back(std::move(note));
			off = (descEnd + 3) & ~size_t(3);
		}
	};
	for (const ElfSegment &p : m_segments)
		if (p.type == kPtNote)
			parse(p.offset, p.filesz);
	for (const ElfSection &s : m_sections)
		if (s.type == kShtNote)
			parse(s.offset, s.size);
	return out;
}

std::vector<ElfDependency> Elf::Dependencies() const {
	std::vector<ElfDependency> out;
	Reader r{m_raw, LittleEndian()};
	const auto dyn = ReadDynamic(*this, r, m_sections);
	const auto strtab = DynamicStrings(*this, r, m_sections, dyn);
	if (strtab.empty())
		return out;
	auto add = [&](uint64_t tag, std::string_view kind) {
		std::set<std::string> seen;
		for (const DynamicEntry &e : dyn)
			if (e.tag == tag) {
				std::string name = ReadName(strtab, e.value);
				if (!name.empty() && seen.insert(name).second)
					out.push_back({std::move(name), std::string(kind)});
			}
	};
	add(kDtNeeded, "needed");
	add(kDtSoname, "soname");
	add(kDtRpath, "rpath");
	add(kDtRunpath, "runpath");
	return out;
}

SecurityReport Elf::Security() const {
	SecurityReport r;
	r.pie = (m_type == kEtDyn);
	r.aslr = r.pie;

	for (const ElfSegment &p : m_segments) {
		if (p.type == kPtGnuStack)
			r.nx = (p.flags & kPfX) == 0;
		else if (p.type == kPtGnuRelro)
			r.relro = true;
	}
	r.dep = r.nx;

	Reader rd{m_raw, LittleEndian()};
	const auto dyn = ReadDynamic(*this, rd, m_sections);
	bool bindNow = false;
	for (const DynamicEntry &e : dyn)
		if (e.tag == kDtBindNow || (e.tag == kDtFlags && (e.value & kDfBindNow)) || (e.tag == kDtFlags1 && (e.value & kDf1Now)))
			bindNow = true;
	r.fullRelro = r.relro && bindNow;

	const ElfSymbol *canary = FindSymbol("__stack_chk_fail");
	r.stackCanary = canary && canary->section == 0;
	for (const char *name : {"__printf_chk", "__memcpy_chk", "__sprintf_chk", "__strcpy_chk", "__fprintf_chk", "__snprintf_chk"})
		if (const ElfSymbol *chk = FindSymbol(name); chk && chk->section == 0) {
			r.fortify = true;
			break;
		}

	for (const ElfNote &n : Notes())
		if (n.owner == "GNU" && n.type == kGnuBuildId)
			r.buildId = ToHex(n.desc);

	return r;
}

} // namespace rea
