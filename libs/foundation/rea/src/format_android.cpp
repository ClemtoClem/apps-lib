// Parseurs Android : bytecode DEX (en-tête, chaînes, types, classes, méthodes)
// et manifeste binaire AXML (string pool, éléments, attributs).
#include "bin_util.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <map>
#include <set>

namespace rea::detail {

namespace {

std::string DecodeMutf8(const ByteView &v, size_t &pos) {
	std::string out;
	while (pos < v.size) {
		const uint8_t b = v.data[pos++];
		if (b == 0)
			break;
		if (b < 0x80) {
			out += char(b);
		} else if ((b & 0xe0) == 0xc0 && pos < v.size) {
			const uint8_t b2 = v.data[pos++];
			const uint32_t cp = (uint32_t(b & 0x1f) << 6) | (b2 & 0x3f);
			if (cp == 0) {
				out += char(0);
			} else if (cp < 0x80) {
				out += char(cp);
			} else {
				out += char(0xc0 | (cp >> 6));
				out += char(0x80 | (cp & 0x3f));
			}
		} else if ((b & 0xf0) == 0xe0 && pos + 1 < v.size) {
			const uint8_t b2 = v.data[pos++];
			const uint8_t b3 = v.data[pos++];
			const uint32_t cp = (uint32_t(b & 0x0f) << 12) | (uint32_t(b2 & 0x3f) << 6) | (b3 & 0x3f);
			out += char(0xe0 | (cp >> 12));
			out += char(0x80 | ((cp >> 6) & 0x3f));
			out += char(0x80 | (cp & 0x3f));
		}
	}
	return out;
}

struct Dex {
	const ByteView &v;
	explicit Dex(const ByteView &view) : v(view) {}
	std::vector<std::string> strings;
	std::vector<std::string> types;
	std::vector<std::string> protos;
	std::vector<uint16_t> fieldClasses, fieldTypes;
	std::vector<uint32_t> fieldNames;
	std::vector<uint16_t> methodClasses, methodProtos;
	std::vector<uint32_t> methodNames;

	[[nodiscard]] std::string String(uint32_t idx) const { return idx < strings.size() ? strings[idx] : std::string(); }
	[[nodiscard]] std::string Type(uint32_t idx) const {
		if (idx == 0xffffffffu || idx >= types.size())
			return "?";
		return types[idx];
	}
	[[nodiscard]] std::string FieldName(size_t i) const {
		if (i >= fieldNames.size())
			return "?";
		return Type(fieldClasses[i]) + "->" + String(fieldNames[i]) + ":" + Type(fieldTypes[i]);
	}
	[[nodiscard]] std::string MethodName(size_t i) const {
		if (i >= methodNames.size())
			return "?";
		return Type(methodClasses[i]) + "->" + String(methodNames[i]) + protos[methodProtos[i]];
	}
};

} // namespace

void ParseDexBytes(Binary &out, std::span<const uint8_t> bytes) {
	const ByteView v(bytes);
	if (v.size < 0x70 || std::memcmp(v.data, "dex\n", 4) != 0)
		return;
	const std::string version = v.Str(4, 3);
	const uint32_t checksum = v.U32Le(8);
	const std::string signature = HexString(v.Slice(12, 20));
	const uint32_t endian = v.U32Le(0x28);
	if (endian != 0x12345678u) {
		out.AddWarning("DEX : boutisme inversé non pris en charge");
		return;
	}
	const uint32_t stringCount = v.U32Le(0x38), stringOff = v.U32Le(0x3c);
	const uint32_t typeCount = v.U32Le(0x40), typeOff = v.U32Le(0x44);
	const uint32_t protoCount = v.U32Le(0x48), protoOff = v.U32Le(0x4c);
	const uint32_t fieldCount = v.U32Le(0x50), fieldOff = v.U32Le(0x54);
	const uint32_t methodCount = v.U32Le(0x58), methodOff = v.U32Le(0x5c);
	const uint32_t classCount = v.U32Le(0x60), classOff = v.U32Le(0x64);

	Dex dex{v};
	dex.strings.reserve(std::min<uint32_t>(stringCount, 500000));
	for (uint32_t i = 0; i < stringCount && i < 500000; ++i) {
		const size_t at = size_t(stringOff) + size_t(i) * 4;
		if (at + 4 > v.size)
			break;
		size_t strPos = v.U32Le(at);
		if (strPos >= v.size)
			continue;
		uint64_t utf16Len = 0;
		if (!ReadUleb(v, strPos, utf16Len, 5))
			continue;
		dex.strings.push_back(DecodeMutf8(v, strPos));
	}
	dex.types.reserve(std::min<uint32_t>(typeCount, 500000));
	for (uint32_t i = 0; i < typeCount && i < 500000; ++i) {
		const size_t at = size_t(typeOff) + size_t(i) * 4;
		if (at + 4 > v.size)
			break;
		dex.types.push_back(dex.String(v.U32Le(at)));
	}
	dex.protos.reserve(std::min<uint32_t>(protoCount, 500000));
	for (uint32_t i = 0; i < protoCount && i < 500000; ++i) {
		const size_t at = size_t(protoOff) + size_t(i) * 12;
		if (at + 12 > v.size)
			break;
		const uint32_t returnType = v.U32Le(at + 4);
		const uint32_t paramsOff = v.U32Le(at + 8);
		std::string desc = "(";
		if (paramsOff != 0 && paramsOff + 4 <= v.size) {
			const uint32_t n = std::min<uint32_t>(v.U32Le(paramsOff), 255);
			for (uint32_t j = 0; j < n && paramsOff + 4 + (j + 1) * 2 <= v.size; ++j)
				desc += dex.Type(v.U16Le(size_t(paramsOff) + 4 + size_t(j) * 2));
		}
		desc += ")" + dex.Type(returnType);
		dex.protos.push_back(std::move(desc));
	}
	for (uint32_t i = 0; i < fieldCount && i < 500000; ++i) {
		const size_t at = size_t(fieldOff) + size_t(i) * 8;
		if (at + 8 > v.size)
			break;
		dex.fieldClasses.push_back(v.U16Le(at));
		dex.fieldTypes.push_back(v.U16Le(at + 2));
		dex.fieldNames.push_back(v.U32Le(at + 4));
	}
	for (uint32_t i = 0; i < methodCount && i < 500000; ++i) {
		const size_t at = size_t(methodOff) + size_t(i) * 8;
		if (at + 8 > v.size)
			break;
		dex.methodClasses.push_back(v.U16Le(at));
		dex.methodProtos.push_back(v.U16Le(at + 2));
		dex.methodNames.push_back(v.U32Le(at + 4));
	}

	out.SetFormat(BinaryFormat::Dex, "DEX " + version);
	out.SetArchitecture(Arch::Unknown, "dalvik");
	out.SetBits(32, true);
	out.SetMetadata("dex", "version", version);
	out.SetMetadata("dex", "checksum", std::format("{:08x}", checksum));
	out.SetMetadata("dex", "signature", signature);
	out.SetMetadata("dex", "strings", std::to_string(stringCount));
	out.SetMetadata("dex", "types", std::to_string(typeCount));
	out.SetMetadata("dex", "protos", std::to_string(protoCount));
	out.SetMetadata("dex", "fields", std::to_string(fieldCount));
	out.SetMetadata("dex", "methods", std::to_string(methodCount));
	out.SetMetadata("dex", "classes", std::to_string(classCount));

	auto parseClassData = [&](size_t off, const std::string &className) {
		size_t p = off;
		uint64_t staticFields = 0, instanceFields = 0, directMethods = 0, virtualMethods = 0;
		if (!ReadUleb(v, p, staticFields, 5) || !ReadUleb(v, p, instanceFields, 5) || !ReadUleb(v, p, directMethods, 5) || !ReadUleb(v, p, virtualMethods, 5))
			return;
		auto parseFields = [&](uint64_t count) {
			uint64_t idx = 0;
			for (uint64_t i = 0; i < count && i < 100000; ++i) {
				uint64_t diff = 0, flags = 0;
				if (!ReadUleb(v, p, diff, 5) || !ReadUleb(v, p, flags, 5))
					return;
				idx += diff;
				BinaryEntity fe;
				fe.kind = "field";
				fe.name = idx < dex.fieldNames.size() ? dex.FieldName(size_t(idx)) : className + "->field_" + std::to_string(idx);
				fe.detail = std::format("flags=0x{:x}", flags);
				out.AddEntity(std::move(fe));
			}
		};
		auto parseMethods = [&](uint64_t count) {
			uint64_t idx = 0;
			for (uint64_t i = 0; i < count && i < 200000; ++i) {
				uint64_t diff = 0, flags = 0, codeOff = 0;
				if (!ReadUleb(v, p, diff, 5) || !ReadUleb(v, p, flags, 5) || !ReadUleb(v, p, codeOff, 5))
					return;
				idx += diff;
				BinaryEntity me;
				me.kind = "method";
				me.name = idx < dex.methodNames.size() ? dex.MethodName(size_t(idx)) : className + "->method_" + std::to_string(idx);
				size_t insns = 0, regs = 0;
				if (codeOff != 0 && codeOff + 16 <= v.size) {
					regs = v.U16Le(size_t(codeOff));
					insns = v.U32Le(size_t(codeOff) + 12);
					me.size = insns * 2;
				}
				me.detail = std::format("flags=0x{:x} code=0x{:x}{}", flags, codeOff, codeOff ? std::format(" insns={} registers={}", insns, regs) : std::string());
				out.AddEntity(std::move(me));
			}
		};
		parseFields(staticFields);
		parseFields(instanceFields);
		parseMethods(directMethods);
		parseMethods(virtualMethods);
	};

	std::vector<std::string> definedClasses;
	for (uint32_t i = 0; i < classCount && i < 500000; ++i) {
		const size_t at = size_t(classOff) + size_t(i) * 32;
		if (at + 32 > v.size)
			break;
		const uint32_t classIdx = v.U32Le(at);
		const uint32_t accessFlags = v.U32Le(at + 4);
		const uint32_t superIdx = v.U32Le(at + 8);
		const uint32_t sourceFileIdx = v.U32Le(at + 16);
		const uint32_t classDataOff = v.U32Le(at + 24);
		const std::string name = dex.Type(classIdx);
		const std::string super = dex.Type(superIdx);
		const std::string source = dex.String(sourceFileIdx);
		definedClasses.push_back(name);
		BinaryEntity ce;
		ce.kind = (accessFlags & 0x2000u) != 0 ? "interface" : (accessFlags & 0x4000u) != 0 ? "enum" : "class";
		ce.name = name;
		ce.detail = std::format("flags=0x{:x} extends {}{}", accessFlags, super, source.empty() ? std::string() : " file=" + source);
		out.AddEntity(std::move(ce));
		if (classDataOff != 0 && classDataOff < v.size)
			parseClassData(classDataOff, name);
	}
	// Exports de classes ? non : entités suffisent.
	if (out.Format() == BinaryFormat::Dex)
		out.SetStripped(false);
}

void ParseDex(Binary &out) {
	ParseDexBytes(out, out.Raw());
}

// ── Manifeste Android binaire (AXML) ────────────────────────────────────────

namespace {

struct StringPool {
	std::vector<std::string> strings;

	void Parse(const ByteView &v, size_t start) {
		if (start + 28 > v.size)
			return;
		const uint16_t headerSize = v.U16Le(start + 2);
		const uint32_t chunkSize = v.U32Le(start + 4);
		const uint32_t count = v.U32Le(start + 8);
		const uint32_t flags = v.U32Le(start + 16);
		const uint32_t stringsStart = v.U32Le(start + 20);
		const bool utf8 = (flags & 0x100u) != 0;
		const size_t end = std::min<size_t>(v.size, start + chunkSize);
		const size_t offsets = start + headerSize;
		const size_t dataStart = start + stringsStart;
		strings.reserve(std::min<uint32_t>(count, 100000));
		for (uint32_t i = 0; i < count && i < 100000; ++i) {
			if (offsets + (i + 1) * 4 > end)
				break;
			size_t p = dataStart + v.U32Le(offsets + size_t(i) * 4);
			if (p >= end) {
				strings.emplace_back();
				continue;
			}
			if (utf8) {
				// Longueur UTF-16 (1 ou 2 octets), puis longueur UTF-8 (1 ou 2 octets).
				size_t q = p;
				if (q >= end)
					continue;
				if ((v.data[q] & 0x80) != 0)
					q += 2;
				else
					q += 1;
				if (q >= end)
					continue;
				uint32_t len = 0;
				if ((v.data[q] & 0x80) != 0) {
					if (q + 2 > end)
						continue;
					len = ((uint32_t(v.data[q] & 0x7f) << 8) | v.data[q + 1]);
					q += 2;
				} else {
					len = v.data[q];
					q += 1;
				}
				strings.push_back(v.Str(q, std::min<size_t>(len, end - q)));
			} else {
				size_t q = p;
				uint32_t len = v.U16Le(q);
				q += 2;
				if ((len & 0x8000u) != 0) {
					const uint32_t len2 = v.U16Le(q);
					q += 2;
					len = ((len & 0x7fffu) << 16) | len2;
				}
				strings.push_back(U16StringToString(v.View(q, std::min<size_t>(size_t(len) * 2, end - q))));
			}
		}
	}

	[[nodiscard]] std::string Get(uint32_t idx) const { return idx < strings.size() ? strings[idx] : std::string(); }
};

std::string TypedValue(const ByteView &v, size_t at, const StringPool &pool, uint32_t rawValue) {
	if (rawValue != 0xffffffffu)
		return pool.Get(rawValue);
	if (at + 8 > v.size)
		return {};
	const uint8_t type = v.data[at + 3];
	const uint32_t data = v.U32Le(at + 4);
	switch (type) {
	case 0x03: return pool.Get(data);
	case 0x10: return std::to_string(int32_t(data));
	case 0x11: return std::format("0x{:x}", data);
	case 0x12: return data != 0 ? "true" : "false";
	case 0x01: return std::format("@0x{:08x}", data);
	case 0x04: return std::format("{:g}", double(std::bit_cast<float>(data)));
	default: return std::format("0x{:x}", data);
	}
}

std::string ResolveComponent(const std::string &package, std::string name) {
	if (name.empty())
		return name;
	if (name.starts_with("."))
		return package + name;
	if (name.find('.') == std::string::npos && !package.empty())
		return package + "." + name;
	return name;
}

} // namespace

void ParseAndroidManifest(Binary &out, std::span<const uint8_t> bytes) {
	const ByteView v(bytes);
	if (v.size < 8 || v.U16Le(0) != 0x0003)
		return;
	StringPool pool;
	size_t pos = v.U16Le(2);
	const size_t totalSize = std::min<size_t>(v.size, v.U32Le(4));
	std::string package, versionName, label, compileSdk;
	std::string minSdk, targetSdk;
	std::vector<std::string> permissions, features;
	std::set<std::string> components;
	size_t pos2 = pos;
	while (pos2 + 8 <= totalSize) {
		const uint16_t type = v.U16Le(pos2);
		const uint16_t headerSize = v.U16Le(pos2 + 2);
		const uint32_t chunkSize = v.U32Le(pos2 + 4);
		if (chunkSize < 8 || pos2 + chunkSize > totalSize)
			break;
		if (type == 0x0001) {
			pool.Parse(v, pos2);
		} else if (type == 0x0102) { // START_ELEMENT
			const size_t ext = pos2 + headerSize;
			if (ext + 20 <= pos2 + chunkSize) {
				const uint32_t nameIdx = v.U32Le(ext + 4);
				const uint16_t attrStart = v.U16Le(ext + 8);
				const uint16_t attrSize = v.U16Le(ext + 10);
				const uint16_t attrCount = v.U16Le(ext + 12);
				const std::string element = pool.Get(nameIdx);
				size_t attrs = ext + attrStart;
				std::string compName, exported;
				for (uint16_t i = 0; i < attrCount; ++i) {
					const size_t at = attrs + size_t(i) * (attrSize ? attrSize : 20);
					if (at + 20 > pos2 + chunkSize)
						break;
					const std::string an = pool.Get(v.U32Le(at + 4));
					const std::string av = TypedValue(v, at + 12, pool, v.U32Le(at + 8));
					if (an == "package")
						package = av;
					else if (an == "versionName")
						versionName = av;
					else if (an == "versionCode")
						out.SetMetadata("apk", "version_code", av);
					else if (an == "compileSdkVersion")
						compileSdk = av;
					else if (an == "minSdkVersion")
						minSdk = av;
					else if (an == "targetSdkVersion")
						targetSdk = av;
					else if (an == "label")
						label = av;
					else if (an == "name")
						compName = av;
					else if (an == "exported")
						exported = av;
				}
				if (element == "uses-permission" || element == "uses-permission-sdk-23") {
					if (!compName.empty())
						permissions.push_back(compName);
				} else if (element == "uses-feature") {
					if (!compName.empty()) {
						features.push_back(compName);
						out.AddEntity({"feature", compName, 0, 0, ""});
					}
				} else if (element == "application") {
					if (!compName.empty())
						out.SetMetadata("apk", "application_name", compName);
					if (!label.empty())
						out.SetMetadata("apk", "application_label", label);
				} else if (element == "activity" || element == "activity-alias" || element == "service" || element == "receiver" || element == "provider") {
					const std::string full = ResolveComponent(package, compName);
					if (!full.empty()) {
						components.insert(element + "|" + full);
						out.AddEntity({element, full, 0, 0, exported.empty() ? "" : "exported=" + exported});
					}
				}
			}
		}
		pos2 += chunkSize;
	}
	(void)pos;
	if (!package.empty())
		out.SetMetadata("apk", "package", package);
	if (!versionName.empty())
		out.SetMetadata("apk", "version_name", versionName);
	if (!minSdk.empty())
		out.SetMetadata("apk", "min_sdk", minSdk);
	if (!targetSdk.empty())
		out.SetMetadata("apk", "target_sdk", targetSdk);
	if (!compileSdk.empty())
		out.SetMetadata("apk", "compile_sdk", compileSdk);
	if (!label.empty())
		out.SetMetadata("apk", "application_label", label);
	out.SetMetadata("apk", "component_count", std::to_string(components.size()));
	std::string permList, featList;
	for (const std::string &p : permissions)
		permList += (permList.empty() ? "" : ", ") + p;
	for (const std::string &f : features)
		featList += (featList.empty() ? "" : ", ") + f;
	if (!permList.empty())
		out.SetMetadata("apk", "permissions", permList);
	if (!featList.empty())
		out.SetMetadata("apk", "features", featList);
	for (const std::string &p : permissions)
		out.AddEntity({"permission", p, 0, 0, ""});
}

} // namespace rea::detail
