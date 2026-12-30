// Analyse unifiée d'un `Binary` : fonctions, graphe d'appels, références de
// données, entropie, signatures, règles YARA et identité du programme.
#include "rea/analysis.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>

#include "rea/lifter.hpp"

namespace rea {

namespace {

std::string FindVersion(std::string_view text, std::string_view marker) {
	const size_t p = text.find(marker);
	if (p == std::string_view::npos)
		return {};
	const size_t limit = std::min(text.size(), p + marker.size() + 64);
	size_t i = p + marker.size();
	while (i < limit) {
		if (std::isdigit(static_cast<unsigned char>(text[i]))) {
			size_t e = i;
			while (e < limit && (std::isdigit(static_cast<unsigned char>(text[e])) || text[e] == '.'))
				++e;
			return std::string(text.substr(i, e - i));
		}
		++i;
	}
	return {};
}

std::vector<BasicBlock> BuildBlocks(const std::vector<Instruction> &insns) {
	std::vector<BasicBlock> out;
	if (insns.empty())
		return out;
	const uint64_t lo = insns.front().address;
	const uint64_t hi = insns.back().address + insns.back().length;
	std::set<uint64_t> leaders{insns.front().address};
	for (const Instruction &i : insns) {
		if (i.isBranch && i.hasTarget && i.target >= lo && i.target < hi)
			leaders.insert(i.target);
		if ((i.isBranch || i.isReturn) && i.address + i.length < hi)
			leaders.insert(i.address + i.length);
	}
	size_t start = 0;
	for (size_t idx = 1; idx < insns.size(); ++idx) {
		if (!leaders.contains(insns[idx].address))
			continue;
		BasicBlock b;
		b.address = insns[start].address;
		for (size_t k = start; k < idx; ++k)
			b.instructions.push_back(insns[k]);
		out.push_back(std::move(b));
		start = idx;
	}
	BasicBlock last;
	last.address = insns[start].address;
	for (size_t k = start; k < insns.size(); ++k)
		last.instructions.push_back(insns[k]);
	out.push_back(std::move(last));

	std::unordered_map<uint64_t, size_t> index;
	for (size_t i = 0; i < out.size(); ++i)
		index[out[i].address] = i;
	for (size_t i = 0; i < out.size(); ++i) {
		const Instruction &tail = out[i].instructions.back();
		auto succ = [&](uint64_t addr) {
			if (index.contains(addr))
				out[i].successors.push_back(addr);
		};
		if (tail.isReturn)
			continue;
		if (tail.isBranch && tail.hasTarget && tail.target >= lo && tail.target < hi) {
			succ(tail.target);
			if (tail.isConditional)
				succ(tail.address + tail.length);
		} else {
			succ(tail.address + tail.length);
		}
	}
	return out;
}

bool ContainsText(const std::vector<StringRef> &strings, std::string_view needle, size_t maxScan = 200000) {
	for (size_t i = 0; i < strings.size() && i < maxScan; ++i)
		if (strings[i].text.find(needle) != std::string::npos)
			return true;
	return false;
}

std::string FirstText(const std::vector<StringRef> &strings, std::string_view needle, std::string_view prefix = {}) {
	for (size_t i = 0; i < strings.size() && i < 200000; ++i) {
		if (strings[i].text.find(needle) != std::string::npos) {
			if (prefix.empty())
				return strings[i].text;
			const size_t p = strings[i].text.find(prefix);
			if (p != std::string::npos)
				return strings[i].text.substr(p);
		}
	}
	return {};
}

struct Seed {
	std::string name;
	uint64_t size = 0;
	std::string kind;
};

} // namespace

BinaryIdentity DetectIdentity(const Binary &binary) {
	BinaryIdentity id;
	id.stripped = binary.Stripped();
	id.staticallyLinked = binary.StaticLinked();
	const auto strings = binary.Strings(4, 300000);
	const std::string comment = binary.MetadataValue("elf", "comment");
	const auto hasSection = [&](std::string_view name) { return binary.FindSection(name) != nullptr; };

	switch (binary.Format()) {
	case BinaryFormat::Elf: {
		bool isGo = hasSection(".go.buildinfo") || comment.find("Go") != std::string::npos;
		for (const BinaryNote &n : binary.Notes())
			if (n.owner == "Go")
				isGo = true;
		if (!isGo)
			isGo = ContainsText(strings, "Go build ID:");
		bool isRust = comment.find("rustc") != std::string::npos || ContainsText(strings, "rust_eh_personality") || ContainsText(strings, "rustc version");
		bool hasCxx = false;
		for (const BinarySymbol &s : binary.Symbols())
			if (s.name.starts_with("_Z") || s.name.starts_with("__Z")) {
				hasCxx = true;
				break;
			}
		if (!hasCxx)
			hasCxx = ContainsText(strings, "_ZN") || ContainsText(strings, "std::");
		if (isGo) {
			id.language = "Go";
			id.toolchain = FirstText(strings, "go1.", "go1.");
			if (id.toolchain.empty()) {
				if (const std::string v = FindVersion(comment, "go1."); !v.empty())
					id.toolchain = "go" + v;
			}
			if (const size_t sp = id.toolchain.find(' '); sp != std::string::npos)
				id.toolchain.resize(sp);
		} else if (isRust) {
			id.language = "Rust";
			if (const std::string v = FindVersion(comment, "rustc version "); !v.empty())
				id.toolchain = "rustc " + v;
			else if (const std::string t = FirstText(strings, "rustc version "); !t.empty())
				id.toolchain = "rustc " + FindVersion(t, "rustc version ");
			else
				id.toolchain = "rustc";
		} else if (comment.find("clang version") != std::string::npos) {
			id.language = hasCxx ? "C++" : "C";
			const std::string v = FindVersion(comment, "clang version ");
			id.toolchain = v.empty() ? "Clang" : "Clang " + v;
		} else if (comment.find("GCC:") != std::string::npos) {
			id.language = hasCxx ? "C++" : "C";
			const std::string v = FindVersion(comment, "GCC:");
			id.toolchain = v.empty() ? "GCC" : "GCC " + v;
		} else {
			id.language = hasCxx ? "C++" : "C";
			if (ContainsText(strings, "clang version"))
				id.toolchain = "Clang";
			else if (ContainsText(strings, "GCC:"))
				id.toolchain = "GCC";
		}
		break;
	}
	case BinaryFormat::Pe:
	case BinaryFormat::DotNet: {
		if (binary.Format() == BinaryFormat::DotNet) {
			id.language = ".NET";
			id.toolchain = binary.MetadataValue("dotnet", "runtime_version");
			if (id.toolchain.empty())
				id.toolchain = ".NET";
			const std::string assembly = binary.MetadataValue("dotnet", "assembly");
			if (!assembly.empty())
				id.toolchain += " (" + assembly + ")";
			break;
		}
		const bool isGo = ContainsText(strings, "Go build ID:") || binary.FindSection(".go.buildinfo") != nullptr;
		const bool isRust = ContainsText(strings, "rust_begin_unwind") || ContainsText(strings, "rustc version") || hasSection(".rustc");
		bool hasCxx = false;
		for (const BinarySymbol &s : binary.Symbols())
			if (s.name.find("?") == 0 || s.name.starts_with("_Z")) {
				hasCxx = true;
				break;
			}
		if (isGo) {
			id.language = "Go";
			id.toolchain = FirstText(strings, "go1.", "go1.");
			if (const size_t sp = id.toolchain.find(' '); sp != std::string::npos)
				id.toolchain.resize(sp);
		} else if (isRust) {
			id.language = "Rust";
			id.toolchain = "rustc";
		} else {
			const std::string linker = binary.MetadataValue("pe", "linker");
			if (ContainsText(strings, "clang version") || ContainsText(strings, "LLVM")) {
				id.toolchain = "Clang";
				id.language = hasCxx ? "C++" : "C";
			} else if (ContainsText(strings, "GCC:") || ContainsText(strings, "mingw")) {
				id.toolchain = "GCC (MinGW)";
				id.language = hasCxx ? "C++" : "C";
			} else if (!linker.empty()) {
				id.toolchain = "MSVC linker " + linker;
				id.language = hasCxx ? "C++" : "C";
			} else {
				id.language = hasCxx ? "C++" : "C";
			}
			if (ContainsText(strings, "Go build ID:"))
				id.toolchain += " + Go";
		}
		break;
	}
	case BinaryFormat::MachO: {
		const bool swift = hasSection("__TEXT.__swift5_types") || hasSection("__TEXT.__swift5_proto") || ContainsText(strings, "$s") || ContainsText(strings, "swift_");
		const bool objc = hasSection("__DATA.__objc_classlist") || hasSection("__DATA_CONST.__objc_classlist") || ContainsText(strings, "OBJC_CLASS_$");
		const bool isGo = ContainsText(strings, "Go build ID:");
		const bool isRust = ContainsText(strings, "rust_begin_unwind") || ContainsText(strings, "rustc version");
		bool hasCxx = false;
		for (const BinarySymbol &s : binary.Symbols())
			if (s.name.starts_with("__Z") || s.name.starts_with("_Z")) {
				hasCxx = true;
				break;
			}
		if (swift)
			id.language = "Swift";
		else if (isGo)
			id.language = "Go";
		else if (isRust)
			id.language = "Rust";
		else if (objc)
			id.language = "Objective-C";
		else
			id.language = hasCxx ? "C++" : "C";
		if (isGo) {
			id.toolchain = FirstText(strings, "go1.", "go1.");
		} else if (id.language == "Swift") {
			id.toolchain = "Swift";
		} else if (ContainsText(strings, "Apple clang version")) {
			id.toolchain = "Apple Clang";
		} else if (ContainsText(strings, "clang version")) {
			id.toolchain = "Clang";
		} else {
			id.toolchain = "Mach-O";
		}
		break;
	}
	case BinaryFormat::Wasm:
		id.language = "WebAssembly";
		id.toolchain = binary.MetadataValue("wasm", "has_producers_section") == "true" ? "WASM (producers)" : "WASM";
		if (const std::string goal = binary.MetadataValue("wasm", "module_name"); !goal.empty())
			id.toolchain += " (" + goal + ")";
		break;
	case BinaryFormat::JavaClass:
		id.language = "Java";
		id.toolchain = "class " + binary.MetadataValue("java", "major") + "." + binary.MetadataValue("java", "minor");
		break;
	case BinaryFormat::Jar:
		id.language = ContainsText(strings, "kotlin") ? "Kotlin/Java" : "Java";
		id.toolchain = binary.MetadataValue("jar", "created_by");
		if (id.toolchain.empty())
			id.toolchain = "JAR";
		break;
	case BinaryFormat::Apk:
	case BinaryFormat::Dex:
		id.language = ContainsText(strings, "kotlin") ? "Kotlin/Java (Android)" : "Java (Android)";
		id.toolchain = binary.Format() == BinaryFormat::Apk ? "Android APK" : "Dalvik";
		if (binary.MetadataValue("apk", "flutter") == "true")
			id.language = "Dart/Flutter";
		id.toolchain += " (DEX " + binary.MetadataValue("dex", "version") + ")";
		break;
	case BinaryFormat::PythonPyc:
		id.language = "Python";
		id.toolchain = "CPython " + binary.MetadataValue("pyc", "version");
		break;
	case BinaryFormat::Lua:
		id.language = "Lua";
		id.toolchain = "Lua " + binary.MetadataValue("lua", "version");
		break;
	case BinaryFormat::Beam:
		id.language = "Erlang";
		id.toolchain = "BEAM";
		break;
	case BinaryFormat::Firmware:
		id.language = "ROM";
		id.toolchain = binary.MetadataValue("firmware", "kind");
		break;
	case BinaryFormat::Archive:
		id.language = "Archive";
		id.toolchain = binary.MetadataValue("archive", "format");
		break;
	case BinaryFormat::Raw:
	case BinaryFormat::Unknown:
		id.language = "?";
		if (ContainsText(strings, "ELF"))
			id.toolchain = "raw";
		break;
	}
	if (id.stripped)
		id.stripped = binary.Stripped();
	return id;
}

BinaryAnalysis AnalyzeBinary(const Binary &binary, const std::vector<YaraRule> *rules) {
	BinaryAnalysis analysis;
	analysis.entropy = binary.Entropy();
	analysis.highEntropy = analysis.entropy >= 7.2;
	analysis.strings = binary.Strings(4);
	analysis.signatures = SearchSignatures(binary, ExtendedSignatures());
	static const std::vector<YaraRule> builtinRules = BuiltinYaraRules();
	analysis.yara = MatchYaraRules(binary, rules ? *rules : builtinRules);
	for (const YaraMatch &m : analysis.yara)
		if (m.rule == "upx" || m.rule == "mpress" || m.rule == "vmprotect" || m.rule == "themida") {
			analysis.packer = m.rule;
			break;
		}
	analysis.identity = DetectIdentity(binary);
	analysis.hasDebugInfo = binary.FindMetadata("dwarf", "debug_info") != nullptr || binary.FindMetadata("pe", "pdb") != nullptr || !binary.MetadataValue("java", "source_file").empty();

	// Entropie par section ou par blocs de 4 Kio pour les formats sans sections.
	for (const BinarySection &s : binary.Sections()) {
		if (s.fileSize == 0)
			continue;
		analysis.entropyRegions.push_back({s.name.empty() ? std::format("0x{:x}", s.address) : s.name, s.offset, s.fileSize, s.entropy, s.executable});
	}
	if (analysis.entropyRegions.empty() || binary.Format() == BinaryFormat::Raw || binary.Format() == BinaryFormat::Firmware) {
		analysis.entropyRegions.clear();
		const auto &raw = binary.Raw();
		const size_t block = 4096;
		size_t blocks = 0;
		for (size_t off = 0; off < raw.size() && blocks < 4096; off += block, ++blocks) {
			const size_t n = std::min(block, raw.size() - off);
			analysis.entropyRegions.push_back({std::format("0x{:x}", off), off, n, ShannonEntropy(std::span<const uint8_t>(raw.data() + off, n)), false});
		}
	}

	const bool nativeArch = binary.Architecture() != Arch::Unknown;
	const bool isX86 = binary.Architecture() == Arch::X86_64;
	if (binary.Format() == BinaryFormat::Raw || binary.Format() == BinaryFormat::Unknown)
		return analysis;

	// Graines de fonctions : symboles, exports, entités fonction, point d'entrée.
	std::map<uint64_t, Seed> seeds;
	for (const BinarySymbol &s : binary.Symbols()) {
		if (!s.isFunction || s.isImported || s.address == 0)
			continue;
		Seed &seed = seeds[s.address];
		if (seed.name.empty()) {
			seed.name = s.name;
			seed.size = s.size;
			seed.kind = "symbol";
		} else if (s.size > seed.size) {
			seed.size = s.size;
		}
	}
	for (const BinaryExport &e : binary.Exports()) {
		if (e.address == 0 || e.forwarded)
			continue;
		Seed &seed = seeds[e.address];
		if (seed.name.empty()) {
			seed.name = e.name;
			seed.kind = "export";
		}
	}
	for (const BinaryEntity &e : binary.Entities()) {
		if ((e.kind == "function") && e.address != 0 && nativeArch) {
			Seed &seed = seeds[e.address];
			if (seed.name.empty()) {
				seed.name = e.name;
				seed.kind = "function";
			}
		}
	}
	if (nativeArch && binary.EntryPoint() != 0) {
		Seed &seed = seeds[binary.EntryPoint()];
		if (seed.name.empty()) {
			seed.name = "entry_point";
			seed.kind = "entry";
		}
	}

	// Découverte heuristique des fonctions (binaire stripé ou peu de symboles) en x86-64.
	if (isX86 && (binary.Stripped() || seeds.size() < 4)) {
		struct Range {
			uint64_t start, end;
		};
		std::vector<Range> ranges;
		for (const BinarySection &s : binary.Sections())
			if (s.executable && s.fileSize >= 5)
				ranges.push_back({s.address, s.address + std::min(s.size, s.fileSize)});
		auto inRange = [&](uint64_t a) {
			for (const Range &r : ranges)
				if (a >= r.start && a < r.end)
					return true;
			return false;
		};
		size_t discovered = 0;
		for (const BinarySection &s : binary.Sections()) {
			if (!s.executable || s.fileSize < 5)
				continue;
			const std::string_view bytes = binary.Bytes(s);
			for (size_t i = 0; i + 5 <= bytes.size() && discovered < 20000; ++i) {
				if (static_cast<uint8_t>(bytes[i]) == 0xE8) {
					const uint32_t raw32 = uint32_t(uint8_t(bytes[i + 1])) | (uint32_t(uint8_t(bytes[i + 2])) << 8) | (uint32_t(uint8_t(bytes[i + 3])) << 16) |
										   (uint32_t(uint8_t(bytes[i + 4])) << 24);
					const int64_t delta = static_cast<int32_t>(raw32);
					const uint64_t target = uint64_t(int64_t(s.address + i + 5) + delta);
					if (inRange(target) && !seeds.contains(target)) {
						Seed &seed = seeds[target];
						seed.name = std::format("sub_{:x}", target);
						seed.kind = "heuristic";
						++discovered;
					}
				}
			}
			for (size_t i = 0; i + 4 <= bytes.size() && discovered < 20000; ++i) {
				// endbr64 (F3 0F 1E FA)
				if (uint8_t(bytes[i]) == 0xF3 && uint8_t(bytes[i + 1]) == 0x0F && uint8_t(bytes[i + 2]) == 0x1E && uint8_t(bytes[i + 3]) == 0xFA) {
					const uint64_t addr = s.address + i;
					if (!seeds.contains(addr)) {
						Seed &seed = seeds[addr];
						seed.name = std::format("sub_{:x}", addr);
						seed.kind = "heuristic";
						++discovered;
					}
				}
			}
		}
	}

	// Construit les fonctions triées par adresse.
	std::vector<uint64_t> addresses;
	addresses.reserve(seeds.size());
	for (const auto &[addr, seed] : seeds)
		addresses.push_back(addr);
	std::sort(addresses.begin(), addresses.end());
	analysis.functions.reserve(addresses.size());
	std::unordered_map<uint64_t, size_t> indexOf;
	for (size_t i = 0; i < addresses.size(); ++i) {
		const uint64_t addr = addresses[i];
		const Seed &seed = seeds[addr];
		AnalyzedFunction fn;
		fn.name = seed.name.empty() ? std::format("sub_{:x}", addr) : seed.name;
		fn.address = addr;
		fn.size = seed.size;
		fn.kind = seed.kind;
		indexOf[addr] = analysis.functions.size();
		analysis.functions.push_back(std::move(fn));
	}

	const auto &raw = binary.Raw();
	for (size_t idx = 0; idx < analysis.functions.size(); ++idx) {
		AnalyzedFunction &fn = analysis.functions[idx];
		uint64_t off = 0;
		if (!binary.AddressToOffset(fn.address, off) || off >= raw.size())
			continue;
		uint64_t maxSize = fn.size;
		if (maxSize == 0) {
			if (idx + 1 < analysis.functions.size() && analysis.functions[idx + 1].address > fn.address)
				maxSize = analysis.functions[idx + 1].address - fn.address;
			if (maxSize == 0 || maxSize > 8192)
				maxSize = 8192;
		}
		const uint64_t available = raw.size() - off;
		const uint64_t size = std::min(maxSize, available);
		fn.size = size;
		if (!isX86 || size == 0)
			continue;
		fn.instructions = Disassemble(raw.data() + size_t(off), size_t(size), fn.address);
		fn.decompilable = true;
		fn.blocks = BuildBlocks(fn.instructions);
	}

	// Graphe d'appels.
	std::map<uint64_t, std::set<uint64_t>> callers;
	for (AnalyzedFunction &fn : analysis.functions) {
		for (const Instruction &insn : fn.instructions) {
			if (!insn.isCall || !insn.hasTarget)
				continue;
			fn.calls.push_back(insn.target);
			if (const auto it = indexOf.find(insn.target); it != indexOf.end())
				fn.callNames.push_back(analysis.functions[it->second].name);
			else
				fn.callNames.push_back(std::format("sub_{:x}", insn.target));
			callers[insn.target].insert(fn.address);
		}
	}
	for (AnalyzedFunction &fn : analysis.functions) {
		const auto it = callers.find(fn.address);
		if (it == callers.end())
			continue;
		for (uint64_t caller : it->second) {
			fn.callers.push_back(caller);
			if (const auto c = indexOf.find(caller); c != indexOf.end())
				fn.callerNames.push_back(analysis.functions[c->second].name);
			else
				fn.callerNames.push_back(std::format("sub_{:x}", caller));
		}
	}

	// Références de données (chaînes et globales).
	std::map<uint64_t, std::string> stringAt;
	for (const StringRef &s : analysis.strings)
		if (s.address != 0)
			stringAt.emplace(s.address, s.text);
	std::map<uint64_t, std::string> objectAt;
	for (const BinarySymbol &s : binary.Symbols())
		if ((s.isObject || (!s.isFunction && !s.isImported)) && s.address != 0 && !s.name.empty())
			objectAt.emplace(s.address, s.name);
	std::map<uint64_t, std::string> exportAt;
	for (const BinaryExport &e : binary.Exports())
		if (e.address != 0)
			exportAt.emplace(e.address, e.name);
	auto resolve = [&](uint64_t addr) -> std::string {
		auto it = stringAt.upper_bound(addr);
		if (it != stringAt.begin()) {
			--it;
			if (addr < it->first + it->second.size())
				return std::format("\"{}\"", it->second);
		}
		if (const auto o = objectAt.find(addr); o != objectAt.end())
			return o->second;
		if (const auto e = exportAt.find(addr); e != exportAt.end())
			return e->second;
		if (const auto f = indexOf.find(addr); f != indexOf.end())
			return analysis.functions[f->second].name;
		return std::format("data_{:x}", addr);
	};
	for (AnalyzedFunction &fn : analysis.functions) {
		for (const Instruction &insn : fn.instructions)
			for (uint64_t addr : insn.dataRefs) {
				const bool dup = std::any_of(fn.dataRefs.begin(), fn.dataRefs.end(), [&](const DataRef &r) { return r.from == insn.address && r.target == addr; });
				if (!dup)
					fn.dataRefs.push_back({insn.address, addr, resolve(addr)});
			}
	}
	return analysis;
}

Result<size_t, String> ExportC(const BinaryAnalysis &analysis, const std::filesystem::path &directory) {
	std::error_code ec;
	std::filesystem::create_directories(directory, ec);
	if (ec)
		return Err(String(std::format("création de « {} » impossible : {}", directory.string(), ec.message())));
	size_t count = 0;
	for (const AnalyzedFunction &f : analysis.functions) {
		if (f.instructions.empty())
			continue;
		Function fn;
		fn.name = f.name;
		fn.address = f.address;
		fn.instructions = f.instructions;
		const String code = LiftFunction(fn);
		std::string base;
		for (char c : f.name) {
			if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')
				base += c;
			else
				base += '_';
		}
		if (base.empty())
			base = std::format("sub_{:x}", f.address);
		const std::filesystem::path target = directory / (base + ".c");
		std::ofstream out(target);
		if (!out)
			continue;
		out << "// " << f.name << " @ 0x" << std::hex << f.address << std::dec << " — " << f.instructions.size() << " instruction(s)\n";
		out << "// reconstruit par REA (rétro-ingénierie)\n";
		out << "#include <stdint.h>\n\n";
		out << code.View();
		++count;
	}
	return Ok(count);
}

} // namespace rea
