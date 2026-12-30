// Parseur Mach-O 32/64 bits (et binaires universels fat) : segments, sections,
// symboles, dylibs, UUID, version de déploiement, function starts, signature.
#include "bin_util.hpp"

#include <algorithm>
#include <format>
#include <set>

namespace rea::detail {

namespace {

constexpr uint32_t kLcSegment = 0x1, kLcSymtab = 0x2, kLcUnixThread = 0x5;
constexpr uint32_t kLcLoadDylib = 0xc, kLcIdDylib = 0xd, kLcLoadWeakDylib = 0x80000018u;
constexpr uint32_t kLcSegment64 = 0x19, kLcUuid = 0x1b, kLcRpath = 0x8000001cu;
constexpr uint32_t kLcCodeSignature = 0x1d, kLcReexportDylib = 0x8000001fu, kLcLazyLoadDylib = 0x20;
constexpr uint32_t kLcLoadUpwardDylib = 0x80000023u, kLcVersionMinMacosx = 0x24, kLcVersionMinIphoneos = 0x25;
constexpr uint32_t kLcFunctionStarts = 0x26, kLcMain = 0x80000028u, kLcDataInCode = 0x29, kLcSourceVersion = 0x2a;
constexpr uint32_t kLcVersionMinTvos = 0x2f, kLcVersionMinWatchos = 0x30, kLcBuildVersion = 0x32;

std::string CpuName(uint32_t cpu) {
	switch (cpu) {
	case 7: return "x86";
	case 0x01000007u: return "x86_64";
	case 12: return "arm";
	case 0x0100000cu: return "arm64";
	case 0x0200000cu: return "arm64_32";
	case 18: return "ppc";
	case 0x01000012u: return "ppc64";
	default: return std::format("cpu_{:x}", cpu);
	}
}

Arch ArchForCpu(uint32_t cpu) {
	switch (cpu) {
	case 7: return Arch::X86;
	case 0x01000007u: return Arch::X86_64;
	case 12: return Arch::Arm;
	case 0x0100000cu: return Arch::AArch64;
	default: return Arch::Unknown;
	}
}

std::string FileTypeName(uint32_t t) {
	switch (t) {
	case 1: return "object";
	case 2: return "executable";
	case 3: return "fvmlib";
	case 4: return "core";
	case 5: return "preload";
	case 6: return "dylib";
	case 7: return "dylinker";
	case 8: return "bundle";
	case 9: return "dylib_stub";
	case 10: return "dsym";
	case 11: return "kext";
	case 12: return "fileset";
	default: return std::format("type_{}", t);
	}
}

std::string PlatformName(uint32_t p) {
	switch (p) {
	case 1: return "macOS";
	case 2: return "iOS";
	case 3: return "tvOS";
	case 4: return "watchOS";
	case 5: return "bridgeOS";
	case 6: return "macCatalyst";
	case 7: return "iOS-simulator";
	case 8: return "tvOS-simulator";
	case 9: return "watchOS-simulator";
	case 10: return "driverKit";
	case 11: return "visionOS";
	case 12: return "visionOS-simulator";
	default: return std::format("platform-{}", p);
	}
}

std::string VersionString(uint32_t v) { return std::format("{}.{}.{}", v >> 16, (v >> 8) & 0xffu, v & 0xffu); }

std::string SourceVersionString(uint64_t v) {
	// 24 bits A, 10 bits B/C/D/E
	return std::format("{}.{}.{}.{}.{}", (v >> 40) & 0xffffffu, (v >> 30) & 0x3ffu, (v >> 20) & 0x3ffu, (v >> 10) & 0x3ffu, v & 0x3ffu);
}

struct SectionMeta {
	bool executable = false;
	uint64_t address = 0;
	uint64_t size = 0;
};

struct NlistRow {
	std::string name;
	uint8_t type = 0;
	uint8_t section = 0;
	uint16_t desc = 0;
	uint64_t value = 0;
};

struct MachParser {
	Binary &out;
	ByteView v; // tranche Mach-O (slice)
	uint64_t sliceOffset = 0;
	bool little = true;
	bool bits64 = true;
	uint32_t cputype = 0;
	uint32_t ncmds = 0;
	uint32_t flags = 0;
	uint64_t textVmaddr = 0;
	bool hasText = false;
	uint64_t mainEntryOff = 0;
	bool hasMain = false;
	uint64_t threadEntry = 0;
	bool hasThreadEntry = false;
	bool hasCodeSignature = false;
	uint64_t codeSignatureSize = 0;
	std::vector<SectionMeta> sectionMeta;
	std::vector<NlistRow> nlist;
	uint32_t nsyms = 0;

	MachParser(Binary &o, ByteView view, uint64_t offset, bool le, bool is64) : out(o), v(view), sliceOffset(offset), little(le), bits64(is64) {}
	void Parse();
	void ParseSymtab(uint32_t symoff, uint32_t nsymsCount, uint32_t stroff, uint32_t strsize);
	void ParseFunctionStarts(uint32_t dataoff, uint32_t datasize);
};

void MachParser::ParseSymtab(uint32_t symoff, uint32_t nsymsCount, uint32_t stroff, uint32_t strsize) {
	nsyms = nsymsCount;
	const size_t entrySize = bits64 ? 16 : 12;
	if (!v.Has(symoff, uint64_t(nsymsCount) * entrySize))
		return;
	if (!v.Has(stroff, strsize))
		return;
	for (uint32_t i = 0; i < nsymsCount && i < 2000000; ++i) {
		const size_t at = size_t(symoff) + size_t(i) * entrySize;
		const uint32_t strx = v.U32(at, little);
		if (strx >= strsize)
			continue;
		const std::string_view strTable = v.View(stroff, strsize);
		const char *p = strTable.data() + strx;
		const size_t n = strnlen(p, strsize - strx);
		NlistRow row;
		row.name.assign(p, n);
		row.type = v.U8(at + 4);
		row.section = v.U8(at + 5);
		row.desc = v.U16(at + 6, little);
		row.value = bits64 ? v.U64(at + 8, little) : uint64_t(v.U32(at + 8, little));
		if ((row.type & 0xe0u) == 0 && !row.name.empty())
			nlist.push_back(std::move(row));
	}
}

void MachParser::ParseFunctionStarts(uint32_t dataoff, uint32_t datasize) {
	if (datasize == 0 || !v.Has(dataoff, datasize))
		return;
	const ByteView data(v.Slice(dataoff, datasize));
	size_t pos = 0;
	uint64_t address = hasText ? textVmaddr : 0;
	size_t count = 0;
	while (pos < data.size && count < 2000000) {
		uint64_t delta = 0;
		if (!ReadUleb(data, pos, delta, 10))
			break;
		if (delta == 0)
			break;
		address += delta;
		BinaryEntity e;
		e.kind = "function";
		e.name = std::format("func_{:x}", address);
		e.address = address;
		out.AddEntity(std::move(e));
		++count;
	}
	out.SetMetadata("macho", "function_starts", std::to_string(count));
}

void MachParser::Parse() {
	if (v.size < 28)
		return;
	const size_t headerSize = bits64 ? 32 : 28;
	if (v.size < headerSize)
		return;
	cputype = v.U32(4, little);
	const uint32_t cpusubtype = v.U32(8, little);
	const uint32_t filetype = v.U32(12, little);
	ncmds = v.U32(16, little);
	const uint32_t sizeofcmds = v.U32(20, little);
	flags = v.U32(24, little);

	out.SetFormat(BinaryFormat::MachO, std::string("Mach-O ") + (bits64 ? "64" : "32") + (little ? " LE" : " BE"));
	out.SetArchitecture(ArchForCpu(cputype));
	if (ArchForCpu(cputype) == Arch::Unknown)
		out.SetArchitecture(Arch::Unknown, CpuName(cputype));
	out.SetMetadata("macho", "cpu_name", CpuName(cputype));
	out.SetBits(bits64 ? 64 : 32, little);
	out.SetMetadata("macho", "cputype", std::format("0x{:x}", cputype));
	out.SetMetadata("macho", "cpusubtype", std::format("0x{:x}", cpusubtype));
	out.SetMetadata("macho", "filetype", FileTypeName(filetype));
	out.SetMetadata("macho", "flags", std::format("0x{:08x}", flags));
	out.SetMetadata("macho", "ncmds", std::to_string(ncmds));

	size_t pos = headerSize;
	for (uint32_t c = 0; c < ncmds && pos + 8 <= v.size && pos < headerSize + sizeofcmds; ++c) {
		const uint32_t cmd = v.U32(pos, little);
		const uint32_t cmdsize = v.U32(pos + 4, little);
		if (cmdsize < 8 || pos + cmdsize > v.size)
			break;
		const size_t cmdPos = pos;
		switch (cmd) {
		case kLcSegment:
		case kLcSegment64: {
			const bool seg64 = cmd == kLcSegment64;
			const size_t segHeader = seg64 ? 72 : 56;
			if (cmdsize >= segHeader) {
				const std::string segName = std::string(v.View(cmdPos + 8, 16).substr(0, strnlen(v.View(cmdPos + 8, 16).data(), 16)));
				uint64_t vmaddr = 0, vmsize = 0, fileoff = 0, filesize = 0;
				int32_t initprot = 0;
				uint32_t nsects = 0;
				if (seg64) {
					vmaddr = v.U64(cmdPos + 24, little);
					vmsize = v.U64(cmdPos + 32, little);
					fileoff = v.U64(cmdPos + 40, little);
					filesize = v.U64(cmdPos + 48, little);
					initprot = int32_t(v.U32(cmdPos + 60, little));
					nsects = v.U32(cmdPos + 64, little);
				} else {
					vmaddr = v.U32(cmdPos + 24, little);
					vmsize = v.U32(cmdPos + 28, little);
					fileoff = v.U32(cmdPos + 32, little);
					filesize = v.U32(cmdPos + 36, little);
					initprot = int32_t(v.U32(cmdPos + 44, little));
					nsects = v.U32(cmdPos + 48, little);
				}
				const bool segExec = (initprot & 4) != 0;
				BinarySegment seg;
				seg.name = segName;
				seg.type = cmd;
				seg.flags = uint32_t(initprot);
				seg.offset = sliceOffset + fileoff;
				seg.vaddr = vmaddr;
				seg.filesz = filesize;
				seg.memsz = vmsize;
				seg.readable = (initprot & 1) != 0;
				seg.writable = (initprot & 2) != 0;
				seg.executable = segExec;
				out.AddSegment(std::move(seg));
				if (segName == "__TEXT" && !hasText) {
					textVmaddr = vmaddr;
					hasText = true;
				}
				const size_t secSize = seg64 ? 80 : 68;
				const size_t secBase = cmdPos + segHeader;
				for (uint32_t s = 0; s < nsects && secBase + (size_t(s) + 1) * secSize <= cmdPos + cmdsize; ++s) {
					const size_t at = secBase + size_t(s) * secSize;
					const std::string sectName = std::string(v.View(at, 16).substr(0, strnlen(v.View(at, 16).data(), 16)));
					const std::string segOfSect = std::string(v.View(at + 16, 16).substr(0, strnlen(v.View(at + 16, 16).data(), 16)));
					uint64_t addr = 0, size = 0;
					uint32_t offset = 0, sflags = 0;
					if (seg64) {
						addr = v.U64(at + 32, little);
						size = v.U64(at + 40, little);
						offset = v.U32(at + 48, little);
						sflags = v.U32(at + 64, little);
					} else {
						addr = v.U32(at + 32, little);
						size = v.U32(at + 36, little);
						offset = v.U32(at + 40, little);
						sflags = v.U32(at + 56, little);
					}
					const bool zerofill = (sflags & 0xffu) == 1 || (sflags & 0xffu) == 0xc;
					const bool exec = ((sflags & 0x80000000u) != 0) || ((sflags & 0x00000400u) != 0) || segExec;
					BinarySection sec;
					sec.name = segOfSect.empty() ? sectName : segOfSect + "." + sectName;
					sec.type = sflags & 0xffu;
					sec.flags = sflags;
					sec.address = addr;
					sec.offset = sliceOffset + offset;
					sec.size = size;
					sec.fileSize = zerofill || offset == 0 ? 0 : (sliceOffset + offset < out.Raw().size() ? std::min<uint64_t>(size, out.Raw().size() - (sliceOffset + offset)) : 0);
					sec.executable = exec;
					sec.writable = seg.writable;
					sec.readable = true;
					out.AddSection(std::move(sec));
					sectionMeta.push_back({exec, addr, size});
				}
			}
			break;
		}
		case kLcSymtab:
			if (cmdsize >= 24)
				ParseSymtab(v.U32(cmdPos + 8, little), v.U32(cmdPos + 12, little), v.U32(cmdPos + 16, little), v.U32(cmdPos + 20, little));
			break;
		case kLcLoadDylib:
		case kLcIdDylib:
		case kLcLoadWeakDylib:
		case kLcReexportDylib:
		case kLcLazyLoadDylib:
		case kLcLoadUpwardDylib:
			if (cmdsize >= 12) {
				const uint32_t nameOff = v.U32(cmdPos + 8, little);
				if (nameOff < cmdsize) {
					const std::string name = v.CStr(cmdPos + nameOff, cmdsize - nameOff);
					const char *kind = cmd == kLcIdDylib ? "id" : cmd == kLcLoadWeakDylib ? "weak" : cmd == kLcReexportDylib ? "reexport" : cmd == kLcLoadUpwardDylib ? "upward" : "dylib";
					if (cmd == kLcIdDylib)
						out.SetMetadata("macho", "install_name", name);
					else if (!name.empty())
						out.AddDependency({name, kind});
				}
			}
			break;
		case kLcRpath:
			if (cmdsize >= 12) {
				const uint32_t pathOff = v.U32(cmdPos + 8, little);
				if (pathOff < cmdsize) {
					const std::string path = v.CStr(cmdPos + pathOff, cmdsize - pathOff);
					if (!path.empty())
						out.AddDependency({path, "rpath"});
				}
			}
			break;
		case kLcUuid:
			if (cmdsize >= 24) {
				const auto uuid = v.Slice(cmdPos + 8, 16);
				const std::string hex = HexString(uuid);
				const std::string formatted = hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-" + hex.substr(20, 12);
				out.SetMetadata("macho", "uuid", formatted);
				out.AddNote({"macho", kLcUuid, formatted, {uuid.begin(), uuid.end()}});
			}
			break;
		case kLcMain:
			if (cmdsize >= 16) {
				mainEntryOff = v.U64(cmdPos + 8, little);
				hasMain = true;
			}
			break;
		case kLcUnixThread:
			if (cmdsize >= 16) {
				const uint32_t flavor = v.U32(cmdPos + 8, little);
				const uint32_t count = v.U32(cmdPos + 12, little);
				const size_t state = cmdPos + 16;
				if ((cputype == 0x01000007u || cputype == 7) && flavor == 4 && count >= 42) {
					const size_t ripOff = cputype == 0x01000007u ? state + 16 * 8 : state + 10 * 4;
					if (ripOff + (cputype == 0x01000007u ? 8 : 4) <= cmdPos + cmdsize) {
						threadEntry = cputype == 0x01000007u ? v.U64(ripOff, little) : v.U32(ripOff, little);
						hasThreadEntry = true;
					}
				} else if ((cputype == 0x0100000cu || cputype == 12) && (flavor == 6 || flavor == 1) && count >= 68) {
					const size_t pcOff = state + (cputype == 0x0100000cu ? 32 * 8 : 15 * 4);
					if (pcOff + 8 <= cmdPos + cmdsize) {
						threadEntry = cputype == 0x0100000cu ? v.U64(pcOff, little) : v.U32(pcOff, little);
						hasThreadEntry = true;
					}
				}
			}
			break;
		case kLcCodeSignature:
			if (cmdsize >= 16) {
				hasCodeSignature = true;
				codeSignatureSize = v.U32(cmdPos + 12, little);
				out.SetMetadata("macho", "code_signature_size", std::to_string(codeSignatureSize));
			}
			break;
		case kLcFunctionStarts:
			if (cmdsize >= 16)
				ParseFunctionStarts(v.U32(cmdPos + 8, little), v.U32(cmdPos + 12, little));
			break;
		case kLcBuildVersion:
			if (cmdsize >= 24) {
				out.SetMetadata("macho", "platform", PlatformName(v.U32(cmdPos + 8, little)));
				out.SetMetadata("macho", "minos", VersionString(v.U32(cmdPos + 12, little)));
				out.SetMetadata("macho", "sdk", VersionString(v.U32(cmdPos + 16, little)));
			}
			break;
		case kLcVersionMinMacosx:
		case kLcVersionMinIphoneos:
		case kLcVersionMinTvos:
		case kLcVersionMinWatchos:
			if (cmdsize >= 16) {
				const char *plat = cmd == kLcVersionMinMacosx ? "macOS" : cmd == kLcVersionMinIphoneos ? "iOS" : cmd == kLcVersionMinTvos ? "tvOS" : "watchOS";
				out.SetMetadata("macho", "platform", plat);
				out.SetMetadata("macho", "minos", VersionString(v.U32(cmdPos + 8, little)));
				out.SetMetadata("macho", "sdk", VersionString(v.U32(cmdPos + 12, little)));
			}
			break;
		case kLcSourceVersion:
			if (cmdsize >= 16)
				out.SetMetadata("macho", "source_version", SourceVersionString(v.U64(cmdPos + 8, little)));
			break;
		default:
			break;
		}
		pos += cmdsize;
	}

	if (hasMain)
		out.SetEntryPoint(textVmaddr + mainEntryOff);
	else if (hasThreadEntry)
		out.SetEntryPoint(threadEntry);
	else if (hasText)
		out.SetEntryPoint(textVmaddr);
	out.SetBaseAddress(hasText ? textVmaddr : 0);

	// Symboles nlist : résolution de la section porteuse.
	for (const NlistRow &row : nlist) {
		const uint8_t kind = row.type & 0x0eu;
		const bool ext = (row.type & 0x01u) != 0;
		BinarySymbol sym;
		sym.name = row.name;
		sym.address = row.value;
		if (kind == 0x0eu && row.section >= 1 && row.section <= sectionMeta.size()) {
			sym.isFunction = sectionMeta[row.section - 1].executable;
			sym.isObject = !sym.isFunction;
			sym.isExported = ext;
		} else if (kind == 0x00u) {
			sym.isImported = true;
			sym.address = 0;
		} else {
			continue;
		}
		out.AddSymbol(std::move(sym));
	}
	std::set<std::string> importSeen;
	for (const BinarySymbol &s : out.Symbols())
		if (s.isImported && !s.name.empty() && importSeen.insert(s.name).second)
			out.AddImport({"", s.name, 0, 0, false});
	std::set<std::string> exportSeen;
	for (const BinarySymbol &s : out.Symbols())
		if (s.isExported && !s.name.empty() && exportSeen.insert(s.name).second)
			out.AddExport({s.name, s.address, 0, false, {}});
	if (!nlist.empty() && nsyms > 0)
		out.AddEntity({"symbols", std::to_string(nsyms), 0, 0, "nlist entries"});

	SecurityReport sec;
	sec.pie = (flags & 0x200000u) != 0; // MH_PIE
	sec.aslr = sec.pie;
	sec.nx = true;
	sec.dep = true;
	sec.relro = false;
	sec.fullRelro = false;
	sec.signedBinary = hasCodeSignature;
	if (hasCodeSignature && sec.signer.empty())
		sec.signer = "Mach-O code signature";
	for (const BinaryImport &imp : out.Imports()) {
		if (imp.name == "___stack_chk_fail" || imp.name == "__stack_chk_fail")
			sec.stackCanary = true;
		if (imp.name.find("_chk") != std::string::npos)
			sec.fortify = true;
	}
	if (const BinaryMetadata *uuid = out.FindMetadata("macho", "uuid"))
		sec.buildId = uuid->value;
	out.SetSecurity(std::move(sec));
	out.SetStripped(nlist.empty());
	out.SetStatic(out.Dependencies().empty());
}

void ParseMachOSlice(Binary &out, ByteView slice, uint64_t sliceOffset, bool little, bool bits64) {
	MachParser parser{out, slice, sliceOffset, little, bits64};
	parser.Parse();
}

void ParseFat(Binary &out, ByteView v, bool little) {
	const bool fat64 = v.U32(0, little) == 0xcafebabfu;
	const uint32_t count = std::min<uint32_t>(v.U32(4, little), 64);
	const size_t entrySize = fat64 ? 32 : 20;
	struct Slice {
		uint32_t cpu = 0, subtype = 0;
		uint64_t offset = 0, size = 0;
	};
	std::vector<Slice> slices;
	std::string list;
	for (uint32_t i = 0; i < count; ++i) {
		const size_t at = 8 + size_t(i) * entrySize;
		if (!v.Has(at, entrySize))
			break;
		Slice s;
		s.cpu = v.U32(at, little);
		s.subtype = v.U32(at + 4, little);
		s.offset = fat64 ? v.U64(at + 8, little) : v.U32(at + 8, little);
		s.size = fat64 ? v.U64(at + 16, little) : v.U32(at + 12, little);
		if (!v.Has(s.offset, s.size))
			break;
		if (!list.empty())
			list += ", ";
		list += std::format("{}@0x{:x}+0x{:x}", CpuName(s.cpu), s.offset, s.size);
		slices.push_back(s);
	}
	if (slices.empty())
		return;
	out.SetFat(true);
	out.SetMetadata("macho", "fat_slices", list);
	out.SetMetadata("macho", "fat_arch_count", std::to_string(slices.size()));
	const Slice *chosen = &slices.front();
	bool foundPreferred = false;
	for (const Slice &s : slices) {
		out.AddEntity({"slice", CpuName(s.cpu), s.offset, s.size, std::format("fat slice subtype=0x{:x}", s.subtype)});
		if (!foundPreferred && (s.cpu == 0x01000007u || s.cpu == 0x0100000cu)) {
			chosen = &s;
			foundPreferred = true;
		}
	}
	const ByteView slice(v.Slice(size_t(chosen->offset), size_t(chosen->size)));
	const uint32_t magicLe = slice.size >= 4 ? slice.U32Le(0) : 0;
	const bool sliceLittle = magicLe == 0xfeedfaceu || magicLe == 0xfeedfacfu;
	const bool slice64 = magicLe == 0xfeedfacfu || (slice.size >= 4 && slice.U32Be(0) == 0xfeedfacfu);
	ParseMachOSlice(out, slice, chosen->offset, sliceLittle, slice64);
}

} // namespace

void ParseMachO(Binary &out) {
	ByteView v(out.Raw());
	if (v.size < 4)
		return;
	const uint32_t le = v.U32Le(0);
	const uint32_t be = v.U32Be(0);
	if (be == 0xcafebabeu || le == 0xcafebabeu || be == 0xcafebabfu || le == 0xcafebabfu || be == 0xbebafecau || le == 0xbebafecau || be == 0xbfbafecau || le == 0xbfbafecau) {
		const bool littleFat = be == 0xbebafecau || be == 0xbfbafecau;
		ParseFat(out, v, littleFat);
		return;
	}
	bool little = true;
	bool bits64 = true;
	if (le == 0xfeedfaceu) {
		little = true;
		bits64 = false;
	} else if (le == 0xfeedfacfu) {
		little = true;
		bits64 = true;
	} else if (be == 0xfeedfaceu) {
		little = false;
		bits64 = false;
	} else if (be == 0xfeedfacfu) {
		little = false;
		bits64 = true;
	} else {
		return;
	}
	ParseMachOSlice(out, v, 0, little, bits64);
}

} // namespace rea::detail
