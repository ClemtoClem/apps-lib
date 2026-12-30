// Parseur de classes Java (.class) : pool de constantes, champs, méthodes,
// attributs Code / SourceFile.
#include "bin_util.hpp"

#include <algorithm>
#include <format>

namespace rea::detail {

namespace {

struct Constant {
	uint8_t tag = 0;
	uint32_t a = 0, b = 0;
	int32_t i32 = 0;
	int64_t i64 = 0;
	std::string utf8;
};

std::string AccessFlags(uint16_t flags, bool method) {
	std::string out;
	auto add = [&](const char *name, uint16_t bit) {
		if ((flags & bit) != 0)
			out += (out.empty() ? "" : " ") + std::string(name);
	};
	add("public", 0x0001);
	add("private", 0x0002);
	add("protected", 0x0004);
	add("static", 0x0008);
	add("final", 0x0010);
	if (method) {
		add("synchronized", 0x0020);
		add("bridge", 0x0040);
		add("varargs", 0x0080);
		add("native", 0x0100);
		add("abstract", 0x0400);
		add("strict", 0x0800);
		add("synthetic", 0x1000);
	} else {
		add("volatile", 0x0040);
		add("transient", 0x0080);
	}
	if (!method) {
		add("interface", 0x0200);
		add("abstract", 0x0400);
		add("synthetic", 0x1000);
		add("annotation", 0x2000);
		add("enum", 0x4000);
	}
	return out;
}

} // namespace

void ParseJavaClass(Binary &out) {
	const ByteView v(out.Raw());
	if (v.size < 10)
		return;
	const uint16_t minor = v.U16Be(4);
	const uint16_t major = v.U16Be(6);
	const uint16_t cpCount = v.U16Be(8);
	if (cpCount == 0 || v.size < 10 + size_t(cpCount))
		return;
	out.SetFormat(BinaryFormat::JavaClass, std::format("Java class {}.{}", major, minor));
	out.SetArchitecture(Arch::Unknown, "jvm");
	out.SetBits(32, false);
	out.SetMetadata("java", "major", std::to_string(major));
	out.SetMetadata("java", "minor", std::to_string(minor));

	std::vector<Constant> cp(cpCount);
	size_t pos = 10;
	for (uint16_t i = 1; i < cpCount && pos < v.size; ++i) {
		const uint8_t tag = v.data[pos++];
		Constant &c = cp[i];
		c.tag = tag;
		auto need = [&](size_t n) { return pos + n <= v.size; };
		switch (tag) {
		case 1: { // Utf8
			if (!need(2))
				return;
			const uint16_t len = v.U16Be(pos);
			pos += 2;
			if (!need(len))
				return;
			c.utf8 = v.Str(pos, len);
			pos += len;
			break;
		}
		case 3: // Integer
		case 4: // Float
			if (!need(4))
				return;
			c.i32 = int32_t(v.U32Be(pos));
			pos += 4;
			break;
		case 5: // Long
		case 6: // Double
			if (!need(8))
				return;
			c.i64 = int64_t(v.U64Be(pos));
			pos += 8;
			++i; // occupe deux entrées
			break;
		case 7: // Class
		case 8: // String
		case 16: // MethodType
		case 19: // Module
		case 20: // Package
			if (!need(2))
				return;
			c.a = v.U16Be(pos);
			pos += 2;
			break;
		case 9: // Fieldref
		case 10: // Methodref
		case 11: // InterfaceMethodref
		case 12: // NameAndType
		case 17: // Dynamic
		case 18: // InvokeDynamic
			if (!need(4))
				return;
			c.a = v.U16Be(pos);
			c.b = v.U16Be(pos + 2);
			pos += 4;
			break;
		case 15: // MethodHandle
			if (!need(3))
				return;
			c.a = v.U8(pos);
			c.b = v.U16Be(pos + 1);
			pos += 3;
			break;
		default:
			out.AddWarning(std::format("classe Java : tag de constante inconnu {}", tag));
			return;
		}
	}
	auto Utf8 = [&](uint32_t idx) -> std::string {
		if (idx == 0 || idx >= cp.size() || cp[idx].tag != 1)
			return {};
		return cp[idx].utf8;
	};
	auto ClassName = [&](uint32_t idx) -> std::string {
		if (idx == 0 || idx >= cp.size())
			return {};
		if (cp[idx].tag == 7)
			return Utf8(cp[idx].a);
		return {};
	};

	if (pos + 8 > v.size)
		return;
	const uint16_t access = v.U16Be(pos);
	const uint32_t thisClass = v.U16Be(pos + 2);
	const uint32_t superClass = v.U16Be(pos + 4);
	const uint16_t interfacesCount = v.U16Be(pos + 6);
	pos += 8;
	const std::string className = ClassName(thisClass);
	const std::string superName = ClassName(superClass);
	std::vector<std::string> interfaces;
	for (uint16_t i = 0; i < interfacesCount && pos + 2 <= v.size; ++i) {
		interfaces.push_back(ClassName(v.U16Be(pos)));
		pos += 2;
	}

	BinaryEntity ce;
	ce.kind = (access & 0x2000u) != 0 ? "annotation" : (access & 0x0200u) != 0 ? "interface" : (access & 0x4000u) != 0 ? "enum" : "class";
	ce.name = className;
	std::string detail = "flags=" + AccessFlags(access, false);
	if (!superName.empty())
		detail += " extends " + superName;
	if (!interfaces.empty()) {
		detail += " implements ";
		for (size_t i = 0; i < interfaces.size(); ++i)
			detail += (i ? ", " : "") + interfaces[i];
	}
	ce.detail = std::move(detail);
	out.AddEntity(std::move(ce));
	out.SetMetadata("java", "this_class", className);
	if (!superName.empty())
		out.SetMetadata("java", "super_class", superName);
	out.SetMetadata("java", "access", AccessFlags(access, false));

	struct AttrSummary {
		uint32_t codeLen = 0;
		uint16_t maxStack = 0;
		uint16_t maxLocals = 0;
		size_t codeAt = 0;
	};
	auto skipAttributes = [&](uint16_t count, bool isMethod, AttrSummary *summary) {
		for (uint16_t a = 0; a < count && pos + 6 <= v.size; ++a) {
			const uint32_t attrName = v.U16Be(pos);
			const uint32_t attrLen = v.U32Be(pos + 2);
			pos += 6;
			if (attrLen > v.size - pos)
				return false;
			const std::string name = Utf8(attrName);
			if (isMethod && name == "Code" && attrLen >= 8 && summary) {
				summary->maxStack = v.U16Be(pos);
				summary->maxLocals = v.U16Be(pos + 2);
				summary->codeLen = v.U32Be(pos + 4);
				summary->codeAt = pos + 8;
			} else if (!isMethod && name == "SourceFile" && attrLen >= 2) {
				out.SetMetadata("java", "source_file", Utf8(v.U16Be(pos)));
			} else if (name == "Signature" && attrLen >= 2) {
				const std::string sig = Utf8(v.U16Be(pos));
				if (!sig.empty())
					out.SetMetadata("java", "signature", sig);
			}
			pos += attrLen;
		}
		return true;
	};

	// Champs.
	size_t fieldCount = 0;
	if (pos + 2 > v.size)
		return;
	const uint16_t fieldsCount = v.U16Be(pos);
	pos += 2;
	for (uint16_t i = 0; i < fieldsCount && pos + 8 <= v.size; ++i) {
		const uint16_t fAccess = v.U16Be(pos);
		const uint32_t fName = v.U16Be(pos + 2);
		const uint32_t fDesc = v.U16Be(pos + 4);
		const uint16_t attrs = v.U16Be(pos + 6);
		pos += 8;
		BinaryEntity fe;
		fe.kind = "field";
		fe.name = className + "." + Utf8(fName);
		fe.detail = std::format("{} {} [{}]", Utf8(fDesc), Utf8(fName), AccessFlags(fAccess, false));
		out.AddEntity(std::move(fe));
		++fieldCount;
		if (!skipAttributes(attrs, false, nullptr))
			return;
	}

	// Méthodes.
	size_t methodCount = 0;
	if (pos + 2 > v.size)
		return;
	const uint16_t methodsCount = v.U16Be(pos);
	pos += 2;
	for (uint16_t i = 0; i < methodsCount && pos + 8 <= v.size; ++i) {
		const uint16_t mAccess = v.U16Be(pos);
		const uint32_t mName = v.U16Be(pos + 2);
		const uint32_t mDesc = v.U16Be(pos + 4);
		const uint16_t attrs = v.U16Be(pos + 6);
		pos += 8;
		const std::string name = Utf8(mName);
		const std::string desc = Utf8(mDesc);
		AttrSummary summary;
		if (!skipAttributes(attrs, true, &summary))
			break;
		BinaryEntity me;
		me.kind = "method";
		me.name = className + "::" + name;
		me.size = summary.codeLen;
		me.detail = std::format("{} [{}]{}", desc, AccessFlags(mAccess, true),
								summary.codeLen ? std::format(" max_stack={} max_locals={} code_at=0x{:x}", summary.maxStack, summary.maxLocals, summary.codeAt) : std::string(" abstract/native"));
		out.AddEntity(std::move(me));
		++methodCount;
	}
	out.SetMetadata("java", "field_count", std::to_string(fieldCount));
	out.SetMetadata("java", "method_count", std::to_string(methodCount));
	out.SetMetadata("java", "interfaces", std::to_string(interfaces.size()));
	out.SetMetadata("java", "constant_pool_count", std::to_string(cpCount));

	// Attributs de classe finaux (SourceFile).
	if (pos + 2 <= v.size) {
		const uint16_t classAttrs = v.U16Be(pos);
		pos += 2;
		skipAttributes(classAttrs, false, nullptr);
	}
	out.SetStripped(out.MetadataValue("java", "source_file").empty());
}

} // namespace rea::detail
