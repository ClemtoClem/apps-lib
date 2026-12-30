// Parseur WebAssembly (modules WASM binaires) : sections, imports/exports,
// noms, fonctions, mémoire et tables.
#include "bin_util.hpp"

#include <algorithm>
#include <format>
#include <map>

namespace rea::detail {

namespace {

constexpr const char *kSectionNames[] = {"custom", "type", "import", "function", "table", "memory", "global", "export", "start", "element", "code", "data", "data_count", "tag"};

std::string ReadName(const ByteView &v, size_t &pos) {
	uint64_t len = 0;
	if (!ReadUleb(v, pos, len, 5) || len > v.size - pos)
		return {};
	std::string s = v.Str(pos, size_t(len));
	pos += size_t(len);
	return s;
}

void SkipLimits(const ByteView &v, size_t &pos, bool &ok) {
	if (pos >= v.size) {
		ok = false;
		return;
	}
	const uint8_t flags = v.data[pos++];
	uint64_t min = 0, max = 0;
	if (!ReadUleb(v, pos, min, 10)) {
		ok = false;
		return;
	}
	if ((flags & 1u) != 0 && !ReadUleb(v, pos, max, 10)) {
		ok = false;
		return;
	}
}

} // namespace

void ParseWasm(Binary &out) {
	const ByteView v(out.Raw());
	if (v.size < 8)
		return;
	out.SetFormat(BinaryFormat::Wasm, "WebAssembly 1.0");
	out.SetArchitecture(Arch::Unknown, "wasm32");
	out.SetBits(32, true);
	out.SetMetadata("wasm", "version", std::to_string(v.U32Le(4)));

	size_t pos = 8;
	size_t sectionCount = 0;
	uint64_t functionCount = 0, codeCount = 0, importCount = 0, exportCount = 0, typeCount = 0, memoryCount = 0, tableCount = 0, globalCount = 0, dataCount = 0;
	uint64_t totalDataBytes = 0;
	uint64_t startFunction = 0;
	bool hasStart = false;
	std::map<uint32_t, std::string> functionNames;
	std::map<uint32_t, std::string> exportNames;
	std::vector<uint32_t> definedFunctionTypes;
	std::string moduleName;
	std::vector<std::pair<std::string, std::string>> imports;

	while (pos < v.size) {
		const uint8_t id = v.data[pos++];
		uint64_t size = 0;
		if (!ReadUleb(v, pos, size, 5) || size > v.size - pos)
			break;
		const size_t start = pos;
		const ByteView payload(v.Slice(pos, size_t(size)));
		pos += size_t(size);
		++sectionCount;
		const std::string_view baseName = id < std::size(kSectionNames) ? kSectionNames[id] : "unknown";
		std::string sectionName(baseName);
		if (id == 0) {
			// Section personnalisée : nom en tête.
			size_t p = 0;
			const std::string customName = ReadName(payload, p);
			sectionName = customName.empty() ? "custom" : "custom:" + customName;
			if (customName == "name") {
				while (p < payload.size) {
					const uint8_t subId = payload.data[p++];
					uint64_t subSize = 0;
					if (!ReadUleb(payload, p, subSize, 5) || subSize > payload.size - p)
						break;
					const ByteView sub(payload.Slice(p, size_t(subSize)));
					p += size_t(subSize);
					size_t q = 0;
					if (subId == 0) {
						moduleName = ReadName(sub, q);
					} else if (subId == 1) {
						uint64_t count = 0;
						if (ReadUleb(sub, q, count, 5))
							for (uint64_t i = 0; i < count && i < 2000000; ++i) {
								uint64_t idx = 0;
								if (!ReadUleb(sub, q, idx, 5))
									break;
								const std::string fn = ReadName(sub, q);
								if (idx <= 0xffffffffull)
									functionNames[uint32_t(idx)] = fn;
							}
					}
				}
			} else if (customName == "producers") {
				out.SetMetadata("wasm", "has_producers_section", "true");
			}
		}
		BinarySection sec;
		sec.name = sectionName;
		sec.type = id;
		sec.offset = start;
		sec.size = size;
		sec.fileSize = size;
		sec.executable = id == 10;
		out.AddSection(std::move(sec));

		size_t p = 0;
		if (id == 1) { // types
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5)) {
				typeCount += count;
				for (uint64_t i = 0; i < count && p < payload.size; ++i) {
					const uint8_t form = payload.data[p++];
					if (form != 0x60)
						break;
					uint64_t params = 0, results = 0;
					if (!ReadUleb(payload, p, params, 5))
						break;
					if (params > payload.size - p)
						break;
					p += size_t(params);
					if (!ReadUleb(payload, p, results, 5))
						break;
					if (results > payload.size - p)
						break;
					p += size_t(results);
				}
			}
		} else if (id == 2) { // imports
			uint64_t count = 0;
			if (!ReadUleb(payload, p, count, 5))
				continue;
			for (uint64_t i = 0; i < count && p < payload.size; ++i) {
				const std::string mod = ReadName(payload, p);
				const std::string name = ReadName(payload, p);
				if (p >= payload.size)
					break;
				const uint8_t kind = payload.data[p++];
				bool ok = true;
				uint64_t typeIdx = 0;
				if (kind == 0) {
					if (!ReadUleb(payload, p, typeIdx, 5))
						ok = false;
				} else if (kind == 1) {
					if (p < payload.size)
						p++; // reftype
					SkipLimits(payload, p, ok);
				} else if (kind == 2) {
					SkipLimits(payload, p, ok);
				} else if (kind == 3) {
					if (p + 2 <= payload.size)
						p += 2;
					else
						ok = false;
				} else if (kind == 4) {
					if (p < payload.size)
						p++;
					if (!ReadUleb(payload, p, typeIdx, 5))
						ok = false;
				} else {
					ok = false;
				}
				++importCount;
				if (kind == 0)
					++functionCount;
				const char *kindName = kind == 0 ? "func" : kind == 1 ? "table" : kind == 2 ? "memory" : kind == 3 ? "global" : "tag";
				BinaryImport imp;
				imp.library = mod;
				imp.name = name;
				imp.ordinal = typeIdx;
				out.AddImport(std::move(imp));
				out.AddDependency({mod, "wasm-import"});
				BinaryEntity e;
				e.kind = "import";
				e.name = name;
				e.detail = std::format("{} from {} ({})", kindName, mod, kind == 0 ? std::format("type {}", typeIdx) : "");
				out.AddEntity(std::move(e));
				imports.emplace_back(mod, name);
				if (!ok)
					break;
			}
		} else if (id == 3) { // function type indices
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5)) {
				for (uint64_t i = 0; i < count; ++i) {
					uint64_t idx = 0;
					if (!ReadUleb(payload, p, idx, 5))
						break;
					definedFunctionTypes.push_back(uint32_t(idx));
				}
			}
		} else if (id == 4) {
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5))
				tableCount += count;
		} else if (id == 5) {
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5))
				memoryCount += count;
		} else if (id == 6) {
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5))
				globalCount += count;
		} else if (id == 7) { // exports
			uint64_t count = 0;
			if (!ReadUleb(payload, p, count, 5))
				continue;
			for (uint64_t i = 0; i < count && p < payload.size; ++i) {
				const std::string name = ReadName(payload, p);
				if (p >= payload.size)
					break;
				const uint8_t kind = payload.data[p++];
				uint64_t index = 0;
				if (!ReadUleb(payload, p, index, 5))
					break;
				++exportCount;
				BinaryExport exp;
				exp.name = name;
				exp.ordinal = index;
				out.AddExport(std::move(exp));
				const char *kindName = kind == 0 ? "func" : kind == 1 ? "table" : kind == 2 ? "memory" : kind == 3 ? "global" : "tag";
				BinaryEntity e;
				e.kind = "export";
				e.name = name;
				e.detail = std::format("{} {}", kindName, index);
				out.AddEntity(std::move(e));
				if (kind == 0 && index <= 0xffffffffull)
					exportNames[uint32_t(index)] = name;
			}
		} else if (id == 8) {
			uint64_t index = 0;
			if (ReadUleb(payload, p, index, 5)) {
				hasStart = true;
				startFunction = index;
			}
		} else if (id == 10) { // code
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5)) {
				codeCount = count;
				out.SetMetadata("wasm", "code_count", std::to_string(count));
			}
		} else if (id == 11) { // data
			uint64_t count = 0;
			if (ReadUleb(payload, p, count, 5)) {
				dataCount = count;
				totalDataBytes = size;
			}
		}
	}

	const uint64_t totalFunctions = functionCount + definedFunctionTypes.size();
	out.SetMetadata("wasm", "sections", std::to_string(sectionCount));
	out.SetMetadata("wasm", "type_count", std::to_string(typeCount));
	out.SetMetadata("wasm", "import_count", std::to_string(importCount));
	out.SetMetadata("wasm", "export_count", std::to_string(exportCount));
	out.SetMetadata("wasm", "function_count", std::to_string(totalFunctions));
	out.SetMetadata("wasm", "defined_functions", std::to_string(definedFunctionTypes.size()));
	out.SetMetadata("wasm", "memory_count", std::to_string(memoryCount));
	out.SetMetadata("wasm", "table_count", std::to_string(tableCount));
	out.SetMetadata("wasm", "global_count", std::to_string(globalCount));
	out.SetMetadata("wasm", "data_segments", std::to_string(dataCount));
	if (totalDataBytes > 0)
		out.SetMetadata("wasm", "data_section_bytes", std::to_string(totalDataBytes));
	if (!moduleName.empty())
		out.SetMetadata("wasm", "module_name", moduleName);
	if (hasStart) {
		out.SetEntryPoint(startFunction);
		out.SetMetadata("wasm", "start_function", std::to_string(startFunction));
	}
	for (uint64_t i = 0; i < totalFunctions && i < 2000000; ++i) {
		const uint32_t idx = uint32_t(i);
		std::string name;
		if (const auto it = functionNames.find(idx); it != functionNames.end())
			name = it->second;
		else if (const auto jt = exportNames.find(idx); jt != exportNames.end())
			name = jt->second;
		else
			name = std::format("func_{}", idx);
		BinaryEntity e;
		e.kind = "function";
		e.name = name;
		e.address = idx;
		e.detail = i < functionCount ? "imported" : std::format("type {}", i - functionCount < definedFunctionTypes.size() ? definedFunctionTypes[size_t(i - functionCount)] : 0);
		out.AddEntity(std::move(e));
		if (!functionNames.empty() || exportNames.contains(idx)) {
			BinarySymbol sym;
			sym.name = name;
			sym.address = idx;
			sym.isFunction = true;
			sym.isExported = exportNames.contains(idx);
			out.AddSymbol(std::move(sym));
		}
	}
	if (codeCount != definedFunctionTypes.size())
		out.SetMetadata("wasm", "code_function_mismatch", "true");
	out.SetStripped(functionNames.empty());
	out.SetStatic(!imports.empty() ? false : true);
}

} // namespace rea::detail
