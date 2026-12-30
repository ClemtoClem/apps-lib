// Parseur PE/COFF 32/64 bits : sections, imports (et différés), exports, ressources,
// débogage, certificats, en-tête CLR .NET.
#include "bin_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <set>

namespace rea::detail {

namespace {

constexpr uint32_t kScnMemExecute = 0x20000000u;
constexpr uint32_t kScnMemRead = 0x40000000u;
constexpr uint32_t kScnMemWrite = 0x80000000u;

std::string MachineName(uint16_t m) {
	switch (m) {
	case 0x014cu: return "x86";
	case 0x0166u: return "MIPS R4000";
	case 0x01a2u: return "SH3";
	case 0x01a6u: return "SH4";
	case 0x01c0u: return "ARM";
	case 0x01c2u: return "Thumb";
	case 0x01c4u: return "ARMv7";
	case 0x01f0u: return "PowerPC";
	case 0x0200u: return "Itanium";
	case 0x8664u: return "x86-64";
	case 0xaa64u: return "ARM64";
	case 0x5032u: return "RISC-V 32";
	case 0x5064u: return "RISC-V 64";
	case 0x5128u: return "RISC-V 128";
	default: return std::format("unknown(0x{:x})", m);
	}
}

std::string SubsystemName(uint16_t s) {
	switch (s) {
	case 0: return "unknown";
	case 1: return "native";
	case 2: return "windows-gui";
	case 3: return "windows-console";
	case 5: return "os2-console";
	case 7: return "posix-console";
	case 9: return "windows-ce";
	case 10: return "efi-application";
	case 11: return "efi-boot-service";
	case 12: return "efi-runtime";
	case 13: return "efi-rom";
	case 14: return "xbox";
	case 16: return "windows-boot";
	default: return std::format("subsystem-{}", s);
	}
}

struct PeParser {
	Binary &out;
	ByteView v;
	bool p64 = false;
	uint64_t imageBase = 0;
	uint64_t sizeOfHeaders = 0;
	uint64_t entryRva = 0;
	uint64_t exceptDirRva = 0, exceptDirSize = 0;
	std::vector<std::pair<uint32_t, uint32_t>> dirs;
	std::vector<PeContext::SectionMap> sections;

	PeParser(Binary &o, ByteView view) : out(o), v(view) {}

	bool RvaToOffset(uint64_t rva, uint64_t &off) const {
		if (rva < sizeOfHeaders && rva < v.size) {
			off = rva;
			return true;
		}
		for (const PeContext::SectionMap &s : sections) {
			const uint64_t span = std::max<uint64_t>(s.virtualSize, s.rawSize);
			if (rva >= s.virtualAddress && rva < uint64_t(s.virtualAddress) + span) {
				const uint64_t delta = rva - s.virtualAddress;
				if (delta >= s.rawSize)
					return false;
				const uint64_t file = uint64_t(s.rawOffset) + delta;
				if (file >= v.size)
					return false;
				off = file;
				return true;
			}
		}
		return false;
	}

	std::string StrAtRva(uint64_t rva, size_t max = 1024) const {
		uint64_t off = 0;
		if (!RvaToOffset(rva, off))
			return {};
		return v.CStr(size_t(off), max);
	}

	std::pair<uint32_t, uint32_t> Dir(size_t index) const {
		if (index >= dirs.size())
			return {0, 0};
		return dirs[index];
	}

	void ParseImports();
	void ParseExports();
	void ParseDebug();
	void ParseResources();
	void ParseCertificates();
	void ParseSymbols(uint32_t ptrSym, uint32_t nsym);
	void ParseClr();
	void ParseDelayImports();
	void ParseTls();

	void Run();
};

void PeParser::ParseImports() {
	const auto [rva, size] = Dir(1);
	if (rva == 0 || size == 0)
		return;
	uint64_t off = 0;
	if (!RvaToOffset(rva, off))
		return;
	const size_t thunkSize = p64 ? 8 : 4;
	const uint64_t ordFlag = p64 ? 0x8000000000000000ull : 0x80000000ull;
	size_t pos = size_t(off);
	size_t descriptors = 0;
	while (pos + 20 <= v.size && descriptors++ < 4096) {
		const uint32_t oft = v.U32Le(pos);
		const uint32_t nameRva = v.U32Le(pos + 12);
		const uint32_t firstThunk = v.U32Le(pos + 16);
		if (oft == 0 && nameRva == 0 && firstThunk == 0)
			break;
		const std::string dll = StrAtRva(nameRva);
		if (!dll.empty())
			out.AddDependency({dll, "import"});
		const uint32_t thunkRva = oft != 0 ? oft : firstThunk;
		uint64_t thunkOff = 0;
		if (thunkRva == 0 || !RvaToOffset(thunkRva, thunkOff)) {
			pos += 20;
			continue;
		}
		size_t t = size_t(thunkOff);
		for (size_t i = 0; i < 65536; ++i) {
			if (t + thunkSize > v.size)
				break;
			const uint64_t entry = p64 ? v.U64Le(t) : uint64_t(v.U32Le(t));
			if (entry == 0)
				break;
			BinaryImport imp;
			imp.library = dll;
			if ((entry & ordFlag) != 0) {
				imp.byOrdinal = true;
				imp.ordinal = entry & 0xffffu;
				imp.name = std::format("ordinal_{}", imp.ordinal);
			} else {
				uint64_t nameOff = 0;
				if (!RvaToOffset(entry & 0x7fffffffu, nameOff))
					break;
				if (nameOff + 2 <= v.size)
					imp.name = v.CStr(size_t(nameOff) + 2, 512);
			}
			if (firstThunk != 0)
				imp.address = imageBase + uint64_t(firstThunk) + uint64_t(i) * thunkSize;
			if (!imp.name.empty())
				out.AddImport(std::move(imp));
			t += thunkSize;
		}
		pos += 20;
	}
}

void PeParser::ParseDelayImports() {
	const auto [rva, size] = Dir(13);
	if (rva == 0 || size == 0)
		return;
	uint64_t off = 0;
	if (!RvaToOffset(rva, off))
		return;
	const size_t thunkSize = p64 ? 8 : 4;
	const uint64_t ordFlag = p64 ? 0x8000000000000000ull : 0x80000000ull;
	size_t pos = size_t(off);
	for (size_t d = 0; d < 1024 && pos + 32 <= v.size; ++d, pos += 32) {
		const uint32_t attributes = v.U32Le(pos);
		uint32_t nameRva = v.U32Le(pos + 4);
		const uint32_t iatRva = v.U32Le(pos + 12);
		uint32_t intRva = v.U32Le(pos + 16);
		if (nameRva == 0 && intRva == 0 && iatRva == 0)
			break;
		bool rvaBased = (attributes & 1u) != 0;
		auto normalize = [&](uint32_t value) -> uint32_t {
			if (rvaBased)
				return value;
			if (value >= imageBase && value - imageBase <= 0xffffffffull)
				return uint32_t(uint64_t(value) - imageBase);
			return 0;
		};
		nameRva = normalize(nameRva);
		uint32_t thunkRva = normalize(intRva);
		const uint32_t iat = normalize(iatRva);
		const std::string dll = StrAtRva(nameRva);
		if (!dll.empty())
			out.AddDependency({dll, "delay-import"});
		if (thunkRva == 0)
			thunkRva = iat;
		uint64_t thunkOff = 0;
		if (thunkRva == 0 || !RvaToOffset(thunkRva, thunkOff))
			continue;
		size_t t = size_t(thunkOff);
		for (size_t i = 0; i < 65536; ++i, t += thunkSize) {
			if (t + thunkSize > v.size)
				break;
			const uint64_t entry = p64 ? v.U64Le(t) : uint64_t(v.U32Le(t));
			if (entry == 0)
				break;
			BinaryImport imp;
			imp.library = dll;
			imp.address = imageBase + uint64_t(iat) + uint64_t(i) * thunkSize;
			if ((entry & ordFlag) != 0) {
				imp.byOrdinal = true;
				imp.ordinal = entry & 0xffffu;
				imp.name = std::format("ordinal_{}", imp.ordinal);
			} else {
				uint64_t nameOff = 0;
				if (!RvaToOffset(entry & 0x7fffffffu, nameOff))
					break;
				if (nameOff + 2 <= v.size)
					imp.name = v.CStr(size_t(nameOff) + 2, 512);
			}
			if (!imp.name.empty())
				out.AddImport(std::move(imp));
		}
	}
}

void PeParser::ParseExports() {
	const auto [rva, size] = Dir(0);
	if (rva == 0 || size == 0)
		return;
	uint64_t off = 0;
	if (!RvaToOffset(rva, off) || off + 40 > v.size)
		return;
	const size_t base = size_t(off);
	const uint32_t dllNameRva = v.U32Le(base + 12);
	const uint32_t ordinalBase = v.U32Le(base + 16);
	const uint32_t numberFunctions = v.U32Le(base + 20);
	const uint32_t numberNames = v.U32Le(base + 24);
	const uint32_t funcsRva = v.U32Le(base + 28);
	const uint32_t namesRva = v.U32Le(base + 32);
	const uint32_t ordsRva = v.U32Le(base + 36);
	const std::string dll = StrAtRva(dllNameRva);
	if (!dll.empty())
		out.SetMetadata("pe", "export_dll", dll);
	uint64_t funcsOff = 0, namesOff = 0, ordsOff = 0;
	if (!RvaToOffset(funcsRva, funcsOff) || !RvaToOffset(namesRva, namesOff) || !RvaToOffset(ordsRva, ordsOff))
		return;
	const size_t limitNames = std::min<uint64_t>(numberNames, 100000);
	std::set<uint16_t> namedOrdinals;
	for (size_t i = 0; i < limitNames; ++i) {
		if (namesOff + i * 4 + 4 > v.size || ordsOff + i * 2 + 2 > v.size)
			break;
		const uint32_t nameRva = v.U32Le(size_t(namesOff) + i * 4);
		const uint16_t ordIndex = v.U16Le(size_t(ordsOff) + i * 2);
		if (ordIndex >= numberFunctions)
			continue;
		if (funcsOff + uint64_t(ordIndex) * 4 + 4 > v.size)
			continue;
		const uint32_t funcRva = v.U32Le(size_t(funcsOff) + uint64_t(ordIndex) * 4);
		if (funcRva == 0)
			continue;
		namedOrdinals.insert(ordIndex);
		BinaryExport e;
		e.name = StrAtRva(nameRva);
		e.ordinal = uint64_t(ordinalBase) + ordIndex;
		if (funcRva >= rva && funcRva < rva + size) {
			e.forwarded = true;
			e.forwardTarget = StrAtRva(funcRva);
		} else {
			e.address = imageBase + funcRva;
		}
		if (e.name.empty())
			e.name = std::format("ordinal_{}", e.ordinal);
		BinarySymbol sym;
		sym.name = e.name;
		sym.address = e.address;
		sym.isFunction = true;
		sym.isExported = true;
		out.AddSymbol(sym);
		out.AddExport(std::move(e));
	}
	// Exports sans nom (par ordinal).
	const size_t limitFuncs = std::min<uint64_t>(numberFunctions, 100000);
	for (size_t i = 0; i < limitFuncs; ++i) {
		if (namedOrdinals.contains(uint16_t(i)))
			continue;
		if (funcsOff + i * 4 + 4 > v.size)
			break;
		const uint32_t funcRva = v.U32Le(size_t(funcsOff) + i * 4);
		if (funcRva == 0)
			continue;
		BinaryExport e;
		e.ordinal = uint64_t(ordinalBase) + i;
		e.name = std::format("ordinal_{}", e.ordinal);
		if (funcRva >= rva && funcRva < rva + size) {
			e.forwarded = true;
			e.forwardTarget = StrAtRva(funcRva);
		} else {
			e.address = imageBase + funcRva;
		}
		out.AddExport(std::move(e));
	}
}

void PeParser::ParseDebug() {
	const auto [rva, size] = Dir(6);
	if (rva == 0 || size == 0)
		return;
	uint64_t off = 0;
	if (!RvaToOffset(rva, off))
		return;
	size_t pos = size_t(off);
	const size_t end = size_t(std::min<uint64_t>(off + size, v.size));
	size_t entries = 0;
	while (pos + 28 <= end && entries++ < 64) {
		const uint32_t type = v.U32Le(pos + 12);
		const uint32_t sizeOfData = v.U32Le(pos + 16);
		const uint32_t addressRaw = v.U32Le(pos + 20);
		const uint32_t ptrRaw = v.U32Le(pos + 24);
		if (type == 2 && ptrRaw != 0 && ptrRaw < v.size) {
			const std::string_view data = v.View(ptrRaw, sizeOfData);
			if (data.size() >= 24 && data.substr(0, 4) == "RSDS") {
				const size_t pathLen = strnlen(data.data() + 24, data.size() - 24);
				out.SetMetadata("pe", "pdb", std::string(data.data() + 24, pathLen));
				out.SetMetadata("pe", "pdb_guid", HexString(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(data.data() + 4), 16)));
				out.SetMetadata("pe", "pdb_age", std::to_string(uint32_t(uint8_t(data[20])) | (uint32_t(uint8_t(data[21])) << 8) | (uint32_t(uint8_t(data[22])) << 16) | (uint32_t(uint8_t(data[23])) << 24)));
			} else if (data.size() >= 16 && data.substr(0, 4) == "NB10") {
				const size_t pathLen = strnlen(data.data() + 16, data.size() - 16);
				out.SetMetadata("pe", "pdb", std::string(data.data() + 16, pathLen));
			}
		}
		(void)addressRaw;
		pos += 28;
	}
}

void PeParser::ParseResources() {
	const auto [rva, size] = Dir(2);
	if (rva == 0 || size == 0)
		return;
	uint64_t base = 0;
	if (!RvaToOffset(rva, base))
		return;
	size_t total = 0;
	std::vector<std::string> types;
	const auto walk = [&](auto &&self, size_t rel, int depth, const std::string &prefix) -> void {
		if (depth > 6 || total > 100000 || rel + 16 > size || base + rel + 16 > v.size)
			return;
		const size_t at = size_t(base) + rel;
		const uint16_t named = v.U16Le(at + 12);
		const uint16_t ids = v.U16Le(at + 14);
		const size_t count = std::min<size_t>(size_t(named) + size_t(ids), 4096);
		for (size_t i = 0; i < count && total < 100000; ++i) {
			const size_t entry = at + 16 + i * 8;
			if (entry + 8 > v.size || rel + 16 + (i + 1) * 8 > size)
				break;
			const uint32_t nameOrId = v.U32Le(entry);
			const uint32_t dataOrDir = v.U32Le(entry + 4);
			std::string label;
			if ((nameOrId & 0x80000000u) != 0) {
				const size_t strRel = size_t(nameOrId & 0x7fffffffu);
				if (base + strRel + 2 <= v.size) {
					const uint16_t len = v.U16Le(size_t(base) + strRel);
					if (uint64_t(base) + strRel + 2 + uint64_t(len) * 2 <= v.size)
						label = U16StringToString(v.View(size_t(base) + strRel + 2, size_t(len) * 2));
				}
			} else {
				label = std::to_string(nameOrId);
			}
			const std::string next = prefix.empty() ? label : prefix + "/" + label;
			if ((dataOrDir & 0x80000000u) != 0) {
				if (depth == 0 && !label.empty())
					types.push_back(label);
				self(self, size_t(dataOrDir & 0x7fffffffu), depth + 1, next);
			} else {
				const size_t dataEntry = size_t(base) + size_t(dataOrDir & 0x7fffffffu);
				if (dataEntry + 16 > v.size)
					continue;
				const uint32_t dataRva = v.U32Le(dataEntry);
				const uint32_t dataSize = v.U32Le(dataEntry + 4);
				++total;
				if (total <= 4096) {
					BinaryEntity e;
					e.kind = "resource";
					e.name = next;
					e.size = dataSize;
					e.address = imageBase + dataRva;
					out.AddEntity(std::move(e));
				}
			}
		}
	};
	walk(walk, 0, 0, {});
	out.SetMetadata("pe", "resource_count", std::to_string(total));
	// Types usuels (RT_*).
	std::string typeList;
	for (const std::string &t : types) {
		if (!typeList.empty())
			typeList += ", ";
		const int id = std::atoi(t.c_str());
		const char *name = id == 1 ? "CURSOR" : id == 2 ? "BITMAP" : id == 3 ? "ICON" : id == 4 ? "MENU" : id == 5 ? "DIALOG" : id == 6 ? "STRING"
							 : id == 9 ? "ACCELERATOR" : id == 10 ? "RCDATA" : id == 14 ? "GROUP_ICON" : id == 16 ? "VERSION" : id == 24 ? "MANIFEST" : nullptr;
		typeList += name ? name : t;
	}
	if (!typeList.empty())
		out.SetMetadata("pe", "resource_types", typeList);
}

void PeParser::ParseCertificates() {
	const auto [off32, size] = Dir(4);
	if (off32 == 0 || size == 0)
		return;
	const size_t start = size_t(off32);
	const size_t end = size_t(std::min<uint64_t>(uint64_t(off32) + size, v.size));
	if (start + 8 > end)
		return;
	size_t pos = start;
	size_t certs = 0;
	while (pos + 8 <= end && certs < 32) {
		const uint32_t len = v.U32Le(pos);
		const uint16_t rev = v.U16Le(pos + 4);
		const uint16_t type = v.U16Le(pos + 6);
		if (len < 8 || pos + len > end)
			break;
		if (type == 2) {
			++certs;
			const std::string_view der = v.View(pos + 8, len - 8);
			// Recherche prudente d'un nom commun lisible (OID 2.5.4.3 = 55 04 03) dans le DER.
			static constexpr uint8_t kCnOid[] = {0x55, 0x04, 0x03};
			for (size_t i = 0; i + 5 < der.size(); ++i)
				if (uint8_t(der[i]) == kCnOid[0] && uint8_t(der[i + 1]) == kCnOid[1] && uint8_t(der[i + 2]) == kCnOid[2] && (uint8_t(der[i + 3]) == 0x0c || uint8_t(der[i + 3]) == 0x13 || uint8_t(der[i + 3]) == 0x14 || uint8_t(der[i + 3]) == 0x16)) {
					const size_t n = std::min<size_t>(size_t(uint8_t(der[i + 4])), der.size() - i - 5);
					if (n > 0) {
						out.SetMetadata("pe", "certificate_subject", std::string(der.substr(i + 5, n)));
						break;
					}
				}
		}
		out.SetMetadata("pe", "certificate_revision", std::to_string(rev));
		pos += len;
	}
	if (certs > 0) {
		SecurityReport sec = out.Security();
		sec.signedBinary = true;
		if (sec.signer.empty())
			sec.signer = out.MetadataValue("pe", "certificate_subject");
		out.SetSecurity(std::move(sec));
	}
	out.SetMetadata("pe", "certificate_count", std::to_string(certs));
}

void PeParser::ParseSymbols(uint32_t ptrSym, uint32_t nsym) {
	if (ptrSym == 0 || nsym == 0 || ptrSym >= v.size)
		return;
	const uint64_t strTabOff = uint64_t(ptrSym) + uint64_t(nsym) * 18;
	for (uint32_t i = 0; i < nsym;) {
		const uint64_t off = uint64_t(ptrSym) + uint64_t(i) * 18;
		if (off + 18 > v.size)
			break;
		uint8_t aux = v.U8(size_t(off) + 17);
		std::string name;
		if (v.U32Le(size_t(off)) == 0) {
			const uint32_t strOff = v.U32Le(size_t(off) + 4);
			if (strTabOff + strOff < v.size)
				name = v.CStr(size_t(strTabOff + strOff));
		} else {
			const std::string_view raw = v.View(size_t(off), 8);
			name.assign(raw.data(), strnlen(raw.data(), 8));
		}
		const uint32_t value = v.U32Le(size_t(off) + 8);
		const int16_t sectionNumber = static_cast<int16_t>(v.U16Le(size_t(off) + 12));
		const uint16_t type = v.U16Le(size_t(off) + 14);
		const uint8_t storage = v.U8(size_t(off) + 16);
		if (!name.empty() && sectionNumber > 0 && size_t(sectionNumber) <= sections.size()) {
			BinarySymbol sym;
			sym.name = name;
			sym.address = imageBase + sections[size_t(sectionNumber - 1)].virtualAddress + value;
			sym.isFunction = (type & 0x20u) != 0;
			sym.isObject = !sym.isFunction;
			sym.isExported = storage == 2;
			out.AddSymbol(std::move(sym));
		}
		i += 1 + aux;
	}
}

void PeParser::ParseTls() {
	const auto [rva, size] = Dir(9);
	if (rva == 0 || size < (p64 ? 40u : 24u))
		return;
	uint64_t off = 0;
	if (!RvaToOffset(rva, off))
		return;
	const uint32_t callbacksRva = v.U32Le(size_t(off) + (p64 ? 24u : 12u));
	if (callbacksRva == 0)
		return;
	uint64_t cbOff = 0;
	if (!RvaToOffset(callbacksRva, cbOff))
		return;
	size_t pos = size_t(cbOff);
	for (size_t i = 0; i < 64; ++i) {
		if (pos + (p64 ? 8 : 4) > v.size)
			break;
		const uint64_t callback = p64 ? v.U64Le(pos) : uint64_t(v.U32Le(pos));
		if (callback == 0)
			break;
		BinaryEntity e;
		e.kind = "tls_callback";
		e.name = std::format("tls_callback_{}", i);
		e.address = callback;
		out.AddEntity(std::move(e));
		pos += p64 ? 8 : 4;
	}
}

void PeParser::ParseClr() {
	const auto [rva, size] = Dir(14);
	if (rva == 0 || size == 0)
		return;
	uint64_t off = 0;
	if (!RvaToOffset(rva, off) || off + 72 > v.size)
		return;
	const uint32_t metaRva = v.U32Le(size_t(off) + 8);
	const uint32_t metaSize = v.U32Le(size_t(off) + 12);
	const uint32_t flags = v.U32Le(size_t(off) + 16);
	const uint32_t entryToken = v.U32Le(size_t(off) + 20);
	const uint32_t resourcesRva = v.U32Le(size_t(off) + 24);
	const uint32_t resourcesSize = v.U32Le(size_t(off) + 28);
	const uint32_t strongRva = v.U32Le(size_t(off) + 32);
	const uint32_t strongSize = v.U32Le(size_t(off) + 36);
	uint64_t metaOff = 0;
	if (!RvaToOffset(metaRva, metaOff) || metaSize == 0 || metaOff + metaSize > v.size)
		return;
	out.SetFormat(BinaryFormat::DotNet, std::string("PE") + (p64 ? "32+" : "32") + " (.NET)");
	PeContext ctx;
	ctx.sections = sections;
	ctx.imageBase = imageBase;
	ctx.entryRva = entryRva;
	ctx.metadataOffset = metaOff;
	ctx.metadataSize = metaSize;
	ctx.clrFlags = flags;
	ctx.entryToken = entryToken;
	if (resourcesRva != 0 && resourcesSize != 0 && RvaToOffset(resourcesRva, ctx.resourcesOffset)) {
		ctx.resourcesSize = resourcesSize;
	} else {
		ctx.resourcesOffset = 0;
		ctx.resourcesSize = 0;
	}
	if (strongRva != 0 && strongSize != 0 && RvaToOffset(strongRva, ctx.strongNameOffset)) {
		ctx.strongNameSize = strongSize;
		SecurityReport sec = out.Security();
		if (strongSize > 0) {
			sec.signedBinary = true;
			if (sec.signer.empty())
				sec.signer = "strong name";
		}
		out.SetSecurity(std::move(sec));
	}
	ParseManaged(out, v, ctx);
}

void PeParser::Run() {
	if (v.size < 0x40 || v.U16Le(0) != 0x5a4d)
		return;
	const uint32_t peOff = v.U32Le(0x3c);
	if (peOff > v.size || v.size - peOff < 24 || v.U32Le(peOff) != 0x00004550u)
		return;
	const size_t coff = size_t(peOff) + 4;
	const uint16_t machine = v.U16Le(coff);
	const uint16_t numSections = v.U16Le(coff + 2);
	const uint32_t timestamp = v.U32Le(coff + 4);
	const uint32_t ptrSym = v.U32Le(coff + 8);
	const uint32_t numSym = v.U32Le(coff + 12);
	const uint16_t optSize = v.U16Le(coff + 16);
	const uint16_t characteristics = v.U16Le(coff + 18);
	const size_t opt = coff + 20;
	if (optSize < 2 || opt + optSize > v.size)
		return;
	const uint16_t magic = v.U16Le(opt);
	if (magic != 0x10b && magic != 0x20b)
		return;
	p64 = magic == 0x20b;
	if (p64 && optSize < 112)
		return;
	if (!p64 && optSize < 96)
		return;

	entryRva = v.U32Le(opt + 16);
	imageBase = p64 ? v.U64Le(opt + 24) : uint64_t(v.U32Le(opt + 28));
	sizeOfHeaders = v.U32Le(opt + 60);
	const uint32_t sizeOfImage = v.U32Le(opt + 56);
	const uint16_t subsystem = v.U16Le(opt + 68);
	const uint16_t dllChars = v.U16Le(opt + 70);
	const uint32_t numDirs = std::min<uint32_t>(v.U32Le(opt + (p64 ? 108u : 92u)), 16u);
	const size_t dirBase = opt + (p64 ? 112u : 96u);
	for (uint32_t i = 0; i < numDirs; ++i) {
		if (dirBase + i * 8 + 8 > opt + optSize || dirBase + i * 8 + 8 > v.size)
			break;
		dirs.emplace_back(v.U32Le(dirBase + i * 8), v.U32Le(dirBase + i * 8 + 4));
	}
	const auto except = Dir(3);
	exceptDirRva = except.first;
	exceptDirSize = except.second;

	out.SetFormat(BinaryFormat::Pe, p64 ? "PE32+" : "PE32");
	out.SetBits(p64 ? 64 : 32, true);
	const Arch arch = machine == 0x8664u ? Arch::X86_64
					  : (machine == 0x14cu || machine == 0x1c0u || machine == 0x1c2u || machine == 0x1c4u)
						  ? (machine == 0x14cu ? Arch::X86 : (machine == 0x1c2u ? Arch::Thumb : Arch::Arm))
					  : machine == 0xaa64u ? Arch::AArch64 : machine == 0x5032u ? Arch::RiscV32 : machine == 0x5064u ? Arch::RiscV64 : Arch::Unknown;
	out.SetArchitecture(arch);
	if (arch == Arch::Unknown)
		out.SetArchitecture(Arch::Unknown, MachineName(machine));
	out.SetEntryPoint(imageBase + entryRva);
	out.SetBaseAddress(imageBase);
	out.SetImageSize(sizeOfImage);

	const size_t secTable = opt + optSize;
	size_t maxEnd = 0;
	for (uint16_t i = 0; i < numSections; ++i) {
		const size_t at = secTable + size_t(i) * 40;
		if (at + 40 > v.size)
			break;
		BinarySection s;
		const std::string_view nameRaw = v.View(at, 8);
		s.name.assign(nameRaw.data(), strnlen(nameRaw.data(), 8));
		const uint32_t vsize = v.U32Le(at + 8);
		const uint32_t va = v.U32Le(at + 12);
		const uint32_t rawSize = v.U32Le(at + 16);
		const uint32_t rawOff = v.U32Le(at + 20);
		const uint32_t scn = v.U32Le(at + 36);
		s.address = imageBase + va;
		s.offset = rawOff;
		s.size = vsize != 0 ? vsize : rawSize;
		s.fileSize = rawOff < v.size ? std::min<uint64_t>(rawSize, v.size - rawOff) : 0;
		s.flags = scn;
		s.executable = (scn & kScnMemExecute) != 0;
		s.readable = (scn & kScnMemRead) != 0;
		s.writable = (scn & kScnMemWrite) != 0;
		PeContext::SectionMap map{va, vsize, rawOff, rawSize};
		sections.push_back(map);
		out.AddSection(std::move(s));
		BinarySegment seg;
		seg.name = v.View(at, 8).empty() ? std::string() : std::string(v.View(at, 8).substr(0, strnlen(v.View(at, 8).data(), 8)));
		seg.type = scn;
		seg.flags = scn;
		seg.offset = rawOff;
		seg.vaddr = imageBase + va;
		seg.filesz = rawSize;
		seg.memsz = s.size;
		seg.readable = (scn & kScnMemRead) != 0;
		seg.writable = (scn & kScnMemWrite) != 0;
		seg.executable = (scn & kScnMemExecute) != 0;
		out.AddSegment(std::move(seg));
		maxEnd = std::max<size_t>(maxEnd, std::min<size_t>(v.size, size_t(rawOff) + rawSize));
	}

	out.SetMetadata("pe", "machine", std::format("0x{:04x}", machine));
	out.SetMetadata("pe", "machine_name", MachineName(machine));
	out.SetMetadata("pe", "timestamp", std::to_string(timestamp));
	out.SetMetadata("pe", "linker", std::format("{}.{}", v.U8(opt + 2), v.U8(opt + 3)));
	out.SetMetadata("pe", "subsystem", SubsystemName(subsystem));
	out.SetMetadata("pe", "characteristics", std::format("0x{:04x}", characteristics));
	out.SetMetadata("pe", "dll_characteristics", std::format("0x{:04x}", dllChars));
	out.SetMetadata("pe", "image_base", std::format("0x{:x}", imageBase));
	out.SetMetadata("pe", "entry_rva", std::format("0x{:x}", entryRva));
	out.SetMetadata("pe", "size_of_image", std::to_string(sizeOfImage));
	out.SetMetadata("pe", "size_of_headers", std::to_string(sizeOfHeaders));
	out.SetMetadata("pe", "section_alignment", std::to_string(v.U32Le(opt + 32)));
	out.SetMetadata("pe", "file_alignment", std::to_string(v.U32Le(opt + 36)));
	out.SetMetadata("pe", "checksum", std::format("0x{:08x}", v.U32Le(opt + 64)));
	if (maxEnd < v.size)
		out.SetMetadata("pe", "overlay_size", std::to_string(v.size - maxEnd));
	if ((dllChars & 0x0080u) != 0)
		out.SetMetadata("pe", "force_integrity", "true");

	ParseImports();
	ParseDelayImports();
	ParseExports();
	ParseDebug();
	ParseResources();
	ParseCertificates();
	ParseTls();
	ParseSymbols(ptrSym, numSym);
	ParseClr();

	SecurityReport sec = out.Security();
	sec.aslr = (dllChars & 0x0040u) != 0;
	sec.pie = sec.aslr;
	sec.dep = (dllChars & 0x0100u) != 0;
	sec.nx = sec.dep;
	sec.cfg = (dllChars & 0x4000u) != 0;
	sec.seh = exceptDirRva != 0 && exceptDirSize != 0;
	for (const BinaryImport &imp : out.Imports()) {
		if (imp.name == "__security_cookie" || imp.name == "__stack_chk_fail" || imp.name == "_security_check_cookie")
			sec.stackCanary = true;
		if (imp.name.starts_with("__") && imp.name.find("_chk") != std::string::npos)
			sec.fortify = true;
	}
	out.SetSecurity(std::move(sec));
	bool hasDebug = false;
	for (const BinaryMetadata &meta : out.Metadata())
		if (meta.key == "pdb")
			hasDebug = true;
	out.SetStripped(numSym == 0 && out.Exports().empty());
	out.SetStatic(out.Dependencies().empty());
	out.SetMetadata("pe", "has_pdb", hasDebug ? "true" : "false");
}

} // namespace

void ParsePe(Binary &out) { PeParser(out, ByteView(out.Raw())).Run(); }

} // namespace rea::detail
