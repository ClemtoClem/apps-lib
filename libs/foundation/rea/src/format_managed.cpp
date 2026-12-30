// Lecteur de métadonnées .NET (ECMA-335) : assembly, types, méthodes, champs,
// références, P/Invoke et ressources. Ne lit que les tables utiles, avec bornes.
#include "bin_util.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <set>

namespace rea::detail {

bool PeContext::RvaToOffset(uint32_t rva, uint64_t &offset) const {
	for (const SectionMap &s : sections) {
		const uint32_t span = std::max(s.virtualSize, s.rawSize);
		if (rva >= s.virtualAddress && uint64_t(rva) < uint64_t(s.virtualAddress) + span) {
			const uint64_t delta = uint64_t(rva) - s.virtualAddress;
			if (delta >= s.rawSize)
				return false;
			offset = uint64_t(s.rawOffset) + delta;
			return true;
		}
	}
	return false;
}

namespace {

struct Coded {
	const uint8_t *tables = nullptr;
	size_t count = 0;
	unsigned bits = 0;
	std::vector<uint32_t> rows;

	[[nodiscard]] size_t Size() const {
		uint32_t maxRows = 0;
		for (size_t i = 0; i < count; ++i)
			if (tables[i] < rows.size())
				maxRows = std::max(maxRows, rows[tables[i]]);
		return maxRows < (uint32_t(1) << (16 - bits)) ? 2 : 4;
	}
};

struct Metadata {
	ByteView root;
	ByteView strings;
	ByteView blob;
	ByteView guid;
	ByteView tables;
	uint8_t heapSizes = 0;
	size_t strIndex = 2, guidIndex = 2, blobIndex = 2;
	std::vector<uint32_t> rows = std::vector<uint32_t>(64, 0);
	std::vector<size_t> tableOffset = std::vector<size_t>(64, 0);
	std::vector<size_t> tableSize = std::vector<size_t>(64, 0);
	size_t rowSize[64]{};

	[[nodiscard]] uint32_t ReadIndex(size_t pos, size_t size) const { return size == 4 ? tables.U32Le(pos) : tables.U16Le(pos); }
	[[nodiscard]] size_t T(uint32_t id) const { return id < 64 && rows[id] >= 0x10000u ? 4 : 2; }
	[[nodiscard]] size_t CodedSize(std::initializer_list<uint32_t> list, unsigned bits) const {
		uint32_t maxRows = 0;
		for (uint32_t id : list)
			if (id < 64)
				maxRows = std::max(maxRows, rows[id]);
		return maxRows < (uint32_t(1) << (16 - bits)) ? 2 : 4;
	}

	std::string String(uint32_t index) const {
		if (index == 0 || index >= strings.size)
			return {};
		const size_t max = strings.size - index;
		const char *p = reinterpret_cast<const char *>(strings.data + index);
		const size_t n = strnlen(p, max);
		return std::string(p, n);
	}

	std::span<const uint8_t> Blob(uint32_t index) const {
		if (index == 0 || index >= blob.size)
			return {};
		size_t pos = index;
		uint64_t len = 0;
		if (!ReadUleb(blob, pos, len, 4))
			return {};
		if (len > blob.size - pos)
			return {};
		return blob.Slice(pos, size_t(len));
	}

	std::string Guid(uint32_t index) const {
		if (index == 0)
			return {};
		const size_t off = size_t(index - 1) * 16;
		if (off + 16 > guid.size)
			return {};
		const auto g = guid.Slice(off, 16);
		return std::format("{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", guid.U32Le(off), guid.U16Le(off + 4), guid.U16Le(off + 6), g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
	}

	void ComputeRowSizes() {
		auto t = [&](uint32_t id) { return T(id); };
		auto c = [&](std::initializer_list<uint32_t> list, unsigned bits) { return CodedSize(list, bits); };
		auto set = [&](uint32_t id, size_t size) { rowSize[id] = size; };
		const size_t str = strIndex, g = guidIndex, blobIdx = blobIndex;
		set(0, 2 + str + g * 3);
		set(1, c({0, 26, 35, 1}, 2) + str * 2);
		set(2, 4 + str * 2 + c({2, 1, 27}, 2) + t(4) + t(6));
		set(3, t(4));
		set(4, 2 + str + blobIdx);
		set(5, t(6));
		set(6, 4 + 2 + 2 + str + blobIdx + t(8));
		set(7, t(8));
		set(8, 2 + 2 + str);
		set(9, t(2) + c({2, 1, 27}, 2));
		set(10, c({2, 1, 26, 6, 27}, 3) + str + blobIdx);
		set(11, 2 + c({4, 8, 23}, 2) + blobIdx);
		set(12, c({6, 4, 1, 2, 8, 9, 10, 0, 14, 23, 20, 17, 26, 27, 32, 35, 38, 39, 40, 42, 44, 43}, 5) + c({6, 10}, 3) + blobIdx);
		set(13, c({4, 8}, 1) + blobIdx);
		set(14, 2 + c({2, 6, 32}, 2) + blobIdx);
		set(15, 2 + 4 + t(2));
		set(16, 4 + t(4));
		set(17, blobIdx);
		set(18, t(2) + t(20));
		set(19, t(20));
		set(20, 2 + str + c({2, 1, 27}, 2));
		set(21, t(2) + t(23));
		set(22, t(23));
		set(23, 2 + str + blobIdx);
		set(24, 2 + t(6) + c({20, 23}, 1));
		set(25, t(2) + c({6, 10}, 1) + c({6, 10}, 1));
		set(26, str);
		set(27, blobIdx);
		set(28, 2 + c({4, 6}, 1) + str + t(26));
		set(29, 4 + t(4));
		set(30, 8);
		set(31, 4);
		set(32, 4 + 2 + 2 + 2 + 2 + 4 + blobIdx + str + str);
		set(33, 4);
		set(34, 12);
		set(35, 2 + 2 + 2 + 2 + 4 + blobIdx + str + str + blobIdx);
		set(36, 4 + t(35));
		set(37, 12 + t(35));
		set(38, 4 + str + blobIdx);
		set(39, 4 + 4 + str + str + c({38, 35, 39}, 2));
		set(40, 4 + 4 + str + c({38, 35, 39}, 2));
		set(41, t(2) + t(2));
		set(42, 2 + 2 + c({2, 6}, 1) + str);
		set(43, c({6, 10}, 1) + blobIdx);
		set(44, t(42) + c({2, 1, 27}, 2));
	}

	[[nodiscard]] bool Parse() {
		if (tables.size < 24 || tables.U8(0) != 0)
			return false;
		heapSizes = tables.U8(6);
		strIndex = (heapSizes & 1u) ? 4 : 2;
		guidIndex = (heapSizes & 2u) ? 4 : 2;
		blobIndex = (heapSizes & 4u) ? 4 : 2;
		const uint64_t valid = tables.U64Le(8);
		size_t pos = 24;
		for (uint32_t i = 0; i < 64; ++i)
			if ((valid >> i) & 1ull) {
				if (pos + 4 > tables.size)
					return false;
				rows[i] = tables.U32Le(pos);
				pos += 4;
			}
		ComputeRowSizes();
		for (uint32_t i = 0; i < 64; ++i) {
			tableOffset[i] = pos;
			tableSize[i] = size_t(rows[i]) * rowSize[i];
			if (tableSize[i] > tables.size || pos > tables.size - tableSize[i])
				return false;
			pos += tableSize[i];
		}
		return true;
	}

	[[nodiscard]] size_t RowAt(uint32_t table, uint32_t row1Based) const {
		return tableOffset[table] + size_t(row1Based - 1) * rowSize[table];
	}
};

struct TypeDefRow {
	uint32_t flags = 0;
	std::string name;
	std::string ns;
	uint32_t extends = 0; // coded TypeDefOrRef
	uint32_t fieldList = 0;
	uint32_t methodList = 0;
};

struct MethodRow {
	uint32_t rva = 0;
	uint16_t implFlags = 0;
	uint16_t flags = 0;
	std::string name;
	std::string typeName;
	uint32_t sigIndex = 0;
	uint32_t paramList = 0;
};

std::string CodedTypeName(uint32_t coded, const std::vector<TypeDefRow> &types, const std::vector<std::string> &typeRefs) {
	if (coded == 0)
		return {};
	const uint32_t tag = coded & 3u;
	const uint32_t index = coded >> 2;
	auto full = [](const std::string &ns, const std::string &name) { return ns.empty() ? name : ns + "." + name; };
	if (tag == 0 && index >= 1 && index <= types.size())
		return full(types[index - 1].ns, types[index - 1].name);
	if (tag == 1 && index >= 1 && index <= typeRefs.size())
		return typeRefs[index - 1];
	return std::format("ref_{}", index);
}

std::string TypeNameFromBlob(const Metadata &md, const std::vector<TypeDefRow> &types, const std::vector<std::string> &typeRefs, ByteView sig, size_t &pos, int depth = 0);

std::string CodedTypeFromSig(const Metadata &md, const std::vector<TypeDefRow> &types, const std::vector<std::string> &typeRefs, ByteView sig, size_t &pos) {
	(void)md;
	uint64_t raw = 0;
	if (!ReadUleb(sig, pos, raw, 4))
		return "?";
	return CodedTypeName(uint32_t(raw), types, typeRefs);
}

std::string TypeNameFromBlob(const Metadata &md, const std::vector<TypeDefRow> &types, const std::vector<std::string> &typeRefs, ByteView sig, size_t &pos, int depth) {
	if (depth > 8 || pos >= sig.size)
		return "?";
	const uint8_t elem = sig.data[pos++];
	switch (elem) {
	case 0x01: return "void";
	case 0x02: return "bool";
	case 0x03: return "char";
	case 0x04: return "int8";
	case 0x05: return "uint8";
	case 0x06: return "int16";
	case 0x07: return "uint16";
	case 0x08: return "int32";
	case 0x09: return "uint32";
	case 0x0a: return "int64";
	case 0x0b: return "uint64";
	case 0x0c: return "float32";
	case 0x0d: return "float64";
	case 0x0e: return "string";
	case 0x0f: return TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1) + "*";
	case 0x10: return TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1) + "&";
	case 0x11:
	case 0x12: return CodedTypeFromSig(md, types, typeRefs, sig, pos);
	case 0x13: {
		uint64_t n = 0;
		if (!ReadUleb(sig, pos, n, 4))
			return "!";
		return std::format("!{}", n);
	}
	case 0x14: { // generic array: element, rank, numSizes, sizes..., numLoBounds...
		std::string base = TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1);
		uint64_t rank = 0, numSizes = 0, numLo = 0;
		(void)ReadUleb(sig, pos, rank, 4);
		(void)ReadUleb(sig, pos, numSizes, 4);
		for (uint64_t i = 0; i < numSizes && i < 64; ++i) {
			uint64_t skip = 0;
			(void)ReadUleb(sig, pos, skip, 4);
		}
		(void)ReadUleb(sig, pos, numLo, 4);
		for (uint64_t i = 0; i < numLo && i < 64; ++i) {
			int64_t skip = 0;
			(void)ReadSleb(sig, pos, skip, 4);
		}
		return base + "[" + std::string(rank > 0 ? size_t(rank - 1) : 0, ',') + "]";
	}
	case 0x15: {
		std::string base = TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1);
		uint64_t count = 0;
		if (!ReadUleb(sig, pos, count, 4))
			return base;
		std::string out = base + "<";
		for (uint64_t i = 0; i < count && i < 32; ++i) {
			if (i)
				out += ", ";
			out += TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1);
		}
		return out + ">";
	}
	case 0x16: return "typedref";
	case 0x18: return "native int";
	case 0x19: return "native uint";
	case 0x1b: return "fnptr";
	case 0x1c: return "object";
	case 0x1d: return TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1) + "[]";
	case 0x1e: {
		uint64_t n = 0;
		if (!ReadUleb(sig, pos, n, 4))
			return "!!";
		return std::format("!!{}", n);
	}
	case 0x1f:
	case 0x20: {
		const std::string mod = CodedTypeFromSig(md, types, typeRefs, sig, pos);
		const std::string inner = TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1);
		return inner + (elem == 0x1f ? " modreq(" : " modopt(") + mod + ")";
	}
	case 0x45: return TypeNameFromBlob(md, types, typeRefs, sig, pos, depth + 1);
	default: return std::format("0x{:02x}", elem);
	}
}

std::string MethodSignature(const Metadata &md, const std::vector<TypeDefRow> &types, const std::vector<std::string> &typeRefs, std::span<const uint8_t> blobBytes) {
	if (blobBytes.empty())
		return {};
	ByteView sig(blobBytes);
	size_t pos = 0;
	const uint8_t cc = sig.data[pos++];
	if ((cc & 0x0f) == 0x06 || (cc & 0x0f) == 0x07) // field / local sig
		return {};
	if ((cc & 0x10) != 0) {
		uint64_t genericParams = 0;
		if (!ReadUleb(sig, pos, genericParams, 4))
			return {};
	}
	uint64_t count = 0;
	if (!ReadUleb(sig, pos, count, 4))
		return {};
	if ((cc & 0x10) != 0) {
		// generic arity inclusive dans le compte pour les signatures génériques simples
	}
	const std::string ret = TypeNameFromBlob(md, types, typeRefs, sig, pos);
	std::string out = ret + " (";
	for (uint64_t i = 0; i < count && i < 64 && pos < sig.size; ++i) {
		if (i)
			out += ", ";
		out += TypeNameFromBlob(md, types, typeRefs, sig, pos);
	}
	out += ")";
	return out;
}

} // namespace

void ParseManaged(Binary &out, const ByteView &v, const PeContext &ctx) {
	if (!v.Has(ctx.metadataOffset, ctx.metadataSize) || ctx.metadataSize < 20)
		return;
	ByteView meta(v.Slice(size_t(ctx.metadataOffset), size_t(ctx.metadataSize)));
	if (meta.U32Le(0) != 0x424a5342u)
		return;
	const uint16_t major = meta.U16Le(4);
	const uint16_t minor = meta.U16Le(6);
	const uint32_t versionLen = meta.U32Le(12);
	if (versionLen > meta.size - 16)
		return;
	std::string runtimeVersion = meta.Str(16, strnlen(meta.View(16, versionLen).data(), versionLen));
	const size_t afterVersion = 16 + ((size_t(versionLen) + 3) & ~size_t(3));
	if (afterVersion + 4 > meta.size)
		return;
	const uint16_t flags = meta.U16Le(afterVersion);
	const uint16_t numStreams = meta.U16Le(afterVersion + 2);
	size_t pos = afterVersion + 4;
	Metadata md;
	md.root = meta;
	for (uint16_t i = 0; i < numStreams && pos + 8 <= meta.size; ++i) {
		const uint32_t streamOff = meta.U32Le(pos);
		const uint32_t streamSize = meta.U32Le(pos + 4);
		pos += 8;
		const size_t nameStart = pos;
		while (pos < meta.size && meta.data[pos] != 0)
			++pos;
		const std::string name = meta.Str(nameStart, pos - nameStart);
		while (pos < meta.size && pos - nameStart < 32 && meta.data[pos] != 0)
			++pos;
		if (pos < meta.size && meta.data[pos] == 0)
			++pos;
		pos = (pos + 3) & ~size_t(3);
		if (streamOff > meta.size || streamSize > meta.size - streamOff)
			continue;
		const ByteView span = ByteView(meta.Slice(streamOff, streamSize));
		if (name == "#~" || name == "#-")
			md.tables = span;
		else if (name == "#Strings")
			md.strings = span;
		else if (name == "#Blob")
			md.blob = span;
		else if (name == "#GUID")
			md.guid = span;
	}
	out.SetMetadata("dotnet", "runtime_version", runtimeVersion);
	out.SetMetadata("dotnet", "metadata_version", std::format("{}.{}", major, minor));
	out.SetMetadata("dotnet", "clr_flags", std::format("0x{:x}", ctx.clrFlags));
	out.SetMetadata("dotnet", "il_only", (ctx.clrFlags & 1u) ? "true" : "false");
	out.SetMetadata("dotnet", "strong_name_signed", (ctx.clrFlags & 8u) ? "true" : "false");
	out.SetMetadata("dotnet", "native_entrypoint", (ctx.clrFlags & 0x10u) ? "true" : "false");
	out.SetMetadata("dotnet", "entry_token", std::format("0x{:08x}", ctx.entryToken));
	if (ctx.metadataSize > 0)
		out.SetMetadata("dotnet", "metadata_size", std::to_string(ctx.metadataSize));
	if (!md.Parse()) {
		out.AddWarning("métadonnées .NET : table des flux invalide");
		return;
	}

	// TypeRefs.
	std::vector<std::string> typeRefs;
	if (md.rows[1] > 0) {
		for (uint32_t r = 1; r <= md.rows[1] && r <= 200000; ++r) {
			const size_t at = md.RowAt(1, r);
			const size_t scopeSize = md.CodedSize({0, 26, 35, 1}, 2);
			const size_t nameIdx = at + scopeSize;
			const std::string name = md.String(md.ReadIndex(nameIdx, md.strIndex));
			const std::string ns = md.String(md.ReadIndex(nameIdx + md.strIndex, md.strIndex));
			typeRefs.push_back(ns.empty() ? name : ns + "." + name);
		}
	}

	// TypeDefs.
	std::vector<TypeDefRow> types;
	if (md.rows[2] > 0) {
		const size_t codedSize = md.CodedSize({2, 1, 27}, 2);
		for (uint32_t r = 1; r <= md.rows[2] && r <= 200000; ++r) {
			const size_t at = md.RowAt(2, r);
			TypeDefRow t;
			t.flags = md.tables.U32Le(at);
			t.name = md.String(md.ReadIndex(at + 4, md.strIndex));
			t.ns = md.String(md.ReadIndex(at + 4 + md.strIndex, md.strIndex));
			t.extends = md.ReadIndex(at + 4 + md.strIndex * 2, codedSize);
			t.fieldList = md.ReadIndex(at + 4 + md.strIndex * 2 + codedSize, md.T(4));
			t.methodList = md.ReadIndex(at + 4 + md.strIndex * 2 + codedSize + md.T(4), md.T(6));
			types.push_back(std::move(t));
		}
	}
	auto typeFull = [](const TypeDefRow &t) { return t.ns.empty() ? t.name : t.ns + "." + t.name; };

	// Fields.
	struct FieldRow {
		std::string name;
		uint16_t flags = 0;
		uint32_t sig = 0;
	};
	std::vector<FieldRow> fields;
	if (md.rows[4] > 0) {
		for (uint32_t r = 1; r <= md.rows[4] && r <= 200000; ++r) {
			const size_t at = md.RowAt(4, r);
			FieldRow f;
			f.flags = md.tables.U16Le(at);
			f.name = md.String(md.ReadIndex(at + 2, md.strIndex));
			f.sig = md.ReadIndex(at + 2 + md.strIndex, md.blobIndex);
			fields.push_back(std::move(f));
		}
	}

	// MethodDefs.
	std::vector<MethodRow> methods;
	if (md.rows[6] > 0) {
		for (uint32_t r = 1; r <= md.rows[6] && r <= 300000; ++r) {
			const size_t at = md.RowAt(6, r);
			MethodRow m;
			m.rva = md.tables.U32Le(at);
			m.implFlags = md.tables.U16Le(at + 4);
			m.flags = md.tables.U16Le(at + 6);
			m.name = md.String(md.ReadIndex(at + 8, md.strIndex));
			m.sigIndex = md.ReadIndex(at + 8 + md.strIndex, md.blobIndex);
			m.paramList = md.ReadIndex(at + 8 + md.strIndex + md.blobIndex, md.T(8));
			methods.push_back(std::move(m));
		}
	}

	// Associe et publie types, champs, méthodes.
	size_t typeCount = 0, methodCount = 0, fieldCount = 0;
	for (size_t i = 0; i < types.size(); ++i) {
		const TypeDefRow &t = types[i];
		const std::string full = typeFull(t);
		BinaryEntity te;
		const bool iface = (t.flags & 0x20u) != 0;
		te.kind = iface ? "interface" : "class";
		te.name = full;
		const std::string base = CodedTypeName(t.extends, types, typeRefs);
		te.detail = std::format("flags=0x{:x}{}", t.flags, base.empty() ? std::string() : " extends " + base);
		out.AddEntity(std::move(te));
		++typeCount;
		const uint32_t fStart = t.fieldList == 0 ? 1 : t.fieldList;
		const uint32_t fEnd = (i + 1 < types.size() && types[i + 1].fieldList != 0) ? types[i + 1].fieldList : uint32_t(fields.size() + 1);
		for (uint32_t f = fStart; f < fEnd && f >= 1 && size_t(f) <= fields.size(); ++f) {
			const FieldRow &fr = fields[size_t(f - 1)];
			BinaryEntity fe;
			fe.kind = "field";
			fe.name = full + "::" + fr.name;
			fe.detail = std::format("flags=0x{:x} sig={}", fr.flags, HexString(md.Blob(fr.sig)));
			out.AddEntity(std::move(fe));
			++fieldCount;
		}
		const uint32_t mStart = t.methodList == 0 ? 1 : t.methodList;
		const uint32_t mEnd = (i + 1 < types.size() && types[i + 1].methodList != 0) ? types[i + 1].methodList : uint32_t(methods.size() + 1);
		for (uint32_t m = mStart; m < mEnd && m >= 1 && size_t(m) <= methods.size(); ++m) {
			MethodRow &mr = methods[size_t(m - 1)];
			mr.typeName = full;
			BinaryEntity me;
			me.kind = "method";
			me.name = full + "::" + mr.name;
			me.address = mr.rva != 0 ? ctx.imageBase + mr.rva : 0;
			const std::string sig = MethodSignature(md, types, typeRefs, md.Blob(mr.sigIndex));
			me.detail = std::format("{}flags=0x{:x} rva=0x{:x}{}", sig.empty() ? "" : sig + " ", mr.flags, mr.rva, mr.implFlags ? std::format(" impl=0x{:x}", mr.implFlags) : std::string());
			out.AddEntity(std::move(me));
			++methodCount;
		}
	}

	// Assembly, Module, références d'assembly, ModuleRef.
	if (md.rows[0] > 0) {
		const size_t at = md.RowAt(0, 1);
		const uint32_t nameIdx = md.ReadIndex(at + 2, md.strIndex);
		const uint32_t mvidIdx = md.ReadIndex(at + 2 + md.strIndex, md.guidIndex);
		const std::string moduleName = md.String(nameIdx);
		const std::string mvid = md.Guid(mvidIdx);
		out.SetMetadata("dotnet", "module", moduleName);
		if (!mvid.empty())
			out.SetMetadata("dotnet", "mvid", mvid);
	}
	if (md.rows[32] > 0) {
		const size_t at = md.RowAt(32, 1);
		const uint16_t maj = md.tables.U16Le(at + 4), min = md.tables.U16Le(at + 6), build = md.tables.U16Le(at + 8), rev = md.tables.U16Le(at + 10);
		const uint32_t aflags = md.tables.U32Le(at + 12);
		const uint32_t publicKey = md.ReadIndex(at + 16, md.blobIndex);
		const std::string name = md.String(md.ReadIndex(at + 16 + md.blobIndex, md.strIndex));
		const std::string culture = md.String(md.ReadIndex(at + 16 + md.blobIndex + md.strIndex, md.strIndex));
		const std::string version = std::format("{}.{}.{}.{}", maj, min, build, rev);
		out.SetMetadata("dotnet", "assembly", name);
		out.SetMetadata("dotnet", "assembly_version", version);
		out.SetMetadata("dotnet", "assembly_flags", std::format("0x{:x}", aflags));
		if (!culture.empty())
			out.SetMetadata("dotnet", "culture", culture);
		(void)publicKey;
		BinaryEntity ae;
		ae.kind = "assembly";
		ae.name = name + " " + version;
		out.AddEntity(std::move(ae));
	}
	std::vector<std::string> moduleRefs;
	if (md.rows[26] > 0)
		for (uint32_t r = 1; r <= md.rows[26] && r <= 10000; ++r)
			moduleRefs.push_back(md.String(md.ReadIndex(md.RowAt(26, r), md.strIndex)));
	if (md.rows[35] > 0) {
		for (uint32_t r = 1; r <= md.rows[35] && r <= 10000; ++r) {
			const size_t at = md.RowAt(35, r);
			const uint16_t maj = md.tables.U16Le(at), min = md.tables.U16Le(at + 2), build = md.tables.U16Le(at + 4), rev = md.tables.U16Le(at + 6);
			const uint32_t publicKeyOrToken = md.ReadIndex(at + 12, md.blobIndex);
			const std::string name = md.String(md.ReadIndex(at + 12 + md.blobIndex, md.strIndex));
			const std::string culture = md.String(md.ReadIndex(at + 12 + md.blobIndex + md.strIndex, md.strIndex));
			const std::string version = std::format("{}.{}.{}.{}", maj, min, build, rev);
			out.AddDependency({name, "assembly"});
			BinaryEntity e;
			e.kind = "assembly_ref";
			e.name = name + " " + version;
			if (!culture.empty())
				e.detail = culture;
			out.AddEntity(std::move(e));
			(void)publicKeyOrToken;
		}
	}

	// P/Invoke (ImplMap) : méthode ou champ → import natif.
	if (md.rows[28] > 0) {
		const size_t forwardSize = md.CodedSize({4, 6}, 1);
		for (uint32_t r = 1; r <= md.rows[28] && r <= 100000; ++r) {
			const size_t at = md.RowAt(28, r);
			const uint16_t mappingFlags = md.tables.U16Le(at);
			const uint32_t memberForwarded = md.ReadIndex(at + 2, forwardSize);
			const std::string importName = md.String(md.ReadIndex(at + 2 + forwardSize, md.strIndex));
			const uint32_t moduleRef = md.ReadIndex(at + 2 + forwardSize + md.strIndex, md.T(26));
			const std::string library = moduleRef >= 1 && size_t(moduleRef) <= moduleRefs.size() ? moduleRefs[size_t(moduleRef - 1)] : std::string();
			const bool isMethod = (memberForwarded & 1u) != 0;
			const uint32_t row = memberForwarded >> 1;
			BinaryImport imp;
			imp.library = library;
			imp.name = importName;
			if (isMethod && row >= 1 && size_t(row) <= methods.size()) {
				const MethodRow &mr = methods[size_t(row - 1)];
				imp.address = mr.rva != 0 ? ctx.imageBase + mr.rva : 0;
				if (!imp.name.empty())
					out.AddImport(imp);
				BinaryEntity e;
				e.kind = "pinvoke";
				e.name = (mr.typeName.empty() ? std::string() : mr.typeName + "::") + mr.name;
				e.detail = std::format("{}!{} flags=0x{:x}", library, importName, mappingFlags);
				e.address = imp.address;
				out.AddEntity(std::move(e));
			}
			if (!library.empty())
				out.AddDependency({library, "p/invoke"});
		}
	}

	// Ressources manifestes.
	size_t resourceCount = 0;
	if (md.rows[40] > 0) {
		const size_t implSize = md.CodedSize({38, 35, 39}, 2);
		for (uint32_t r = 1; r <= md.rows[40] && r <= 100000; ++r) {
			const size_t at = md.RowAt(40, r);
			const uint32_t offset = md.tables.U32Le(at);
			const uint32_t rflags = md.tables.U32Le(at + 4);
			const std::string name = md.String(md.ReadIndex(at + 8, md.strIndex));
			const uint32_t impl = md.ReadIndex(at + 8 + md.strIndex, implSize);
			BinaryEntity e;
			e.kind = "resource";
			e.name = name;
			e.detail = std::format("offset={} flags=0x{:x}{}", offset, rflags, impl == 0 ? " embedded" : " linked");
			if (impl == 0 && ctx.resourcesOffset + offset < v.size)
				e.address = ctx.imageBase + offset;
			out.AddEntity(std::move(e));
			++resourceCount;
		}
	}
	out.SetMetadata("dotnet", "type_count", std::to_string(typeCount));
	out.SetMetadata("dotnet", "method_count", std::to_string(methodCount));
	out.SetMetadata("dotnet", "field_count", std::to_string(fieldCount));
	out.SetMetadata("dotnet", "resource_count", std::to_string(resourceCount));
	if (ctx.resourcesSize > 0)
		out.SetMetadata("dotnet", "resources_size", std::to_string(ctx.resourcesSize));
	if (ctx.strongNameSize > 0)
		out.SetMetadata("dotnet", "strong_name_size", std::to_string(ctx.strongNameSize));
	// Méthode d'entrée (token 0x060000xx).
	if ((ctx.entryToken >> 24) == 0x06) {
		const uint32_t row = ctx.entryToken & 0xffffffu;
		if (row >= 1 && size_t(row) <= methods.size()) {
			const MethodRow &mr = methods[size_t(row - 1)];
			out.SetMetadata("dotnet", "entry_method", (mr.typeName.empty() ? std::string() : mr.typeName + "::") + mr.name);
			out.AddEntity({"entry", out.MetadataValue("dotnet", "entry_method"), mr.rva != 0 ? ctx.imageBase + mr.rva : 0, 0, "entry point"});
		}
	}
	(void)flags;
}

} // namespace rea::detail
