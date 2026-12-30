// Parseurs de bytecodes : Python .pyc, Lua, Erlang BEAM.
#include "bin_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <map>

namespace rea::detail {

namespace {

std::string PythonVersionFromMagic(uint16_t magic) {
	static constexpr std::pair<uint16_t, const char *> kVersions[] = {
		{62211, "2.7"}, {3200, "3.0"}, {3240, "3.1"}, {3250, "3.2"}, {3260, "3.3"}, {3310, "3.4"},
		{3350, "3.5"}, {3360, "3.6"}, {3394, "3.7"}, {3413, "3.8"}, {3425, "3.9"}, {3439, "3.10"},
		{3495, "3.11"}, {3531, "3.12"}, {3571, "3.13"}, {3610, "3.14"}};
	for (const auto &[m, v] : kVersions)
		if (m == magic)
			return v;
	return {};
}

struct PyMarshal {
	ByteView v;
	size_t pos = 0;
	int minor = 0;
	size_t budget = 200000;

	struct Code {
		std::string name;
		std::vector<std::string> names;
		std::vector<std::string> constStrings;
		std::vector<Code> children;
	};

	[[nodiscard]] bool Need(size_t n) const { return pos + n <= v.size; }
	[[nodiscard]] int32_t I32() {
		if (!Need(4))
			return 0;
		const int32_t x = int32_t(v.U32Le(pos));
		pos += 4;
		return x;
	}
	[[nodiscard]] uint8_t U8() {
		if (pos >= v.size)
			return 0;
		return v.data[pos++];
	}
	std::string Str(int len) {
		if (len < 0 || !Need(size_t(len)))
			return {};
		std::string s = v.Str(pos, size_t(len));
		pos += size_t(len);
		return s;
	}
	std::string ObjectString(int32_t len) {
		const int32_t l = I32();
		if (l < 0 || l > len)
			return {};
		return Str(l);
	}

	std::vector<std::string> TupleStrings() {
		std::vector<std::string> out;
		if (--budget == 0)
			return out;
		const char type = char(U8());
		if (type == ')') {
			const uint8_t n = U8();
			for (uint8_t i = 0; i < n; ++i)
				SkipOrString(&out);
		} else if (type == '(') {
			const int32_t n = I32();
			const int32_t safe = std::min<int32_t>(n, 100000);
			for (int32_t i = 0; i < safe && budget > 0; ++i)
				SkipOrString(&out);
		}
		return out;
	}

	void SkipOrString(std::vector<std::string> *collect) {
		if (budget-- == 0 || pos >= v.size)
			return;
		const char type = char(v.data[pos++]);
		switch (type) {
		case '0': case 'N': case 'F': case 'T': case 'S': case '.': case ' ':
			break;
		case 'i': case 'I': case 'g': case 'f':
			Skip(4);
			break;
		case 'y': // float64
			Skip(8);
			break;
		case 'l': {
			const int32_t n = I32();
			Skip(size_t(std::abs(n)) * 2);
			break;
		}
		case 's': case 't': case 'u': case 'a': case 'A': {
			const int32_t n = I32();
			const std::string s = Str(n);
			if (collect && (type == 's' || type == 'u' || type == 'a' || type == 't' || type == 'A'))
				collect->push_back(s);
			break;
		}
		case 'z': case 'Z': {
			const uint8_t n = U8();
			const std::string s = Str(n);
			if (collect)
				collect->push_back(s);
			break;
		}
		case ')':
			Skip(U8());
			break;
		case '(': {
			const int32_t n = I32();
			for (int32_t i = 0; i < n && budget > 0 && pos < v.size; ++i)
				SkipOrString(collect);
			break;
		}
		case '[':
		case '<':
		case '>': {
			const int32_t n = I32();
			for (int32_t i = 0; i < n && budget > 0 && pos < v.size; ++i)
				SkipOrString(collect);
			break;
		}
		case '{': {
			for (int i = 0; i < 100000 && budget > 0 && pos < v.size; ++i) {
				if (v.data[pos] == '0') {
					++pos;
					break;
				}
				SkipOrString(nullptr);
				SkipOrString(nullptr);
			}
			break;
		}
		case 'r':
		case 'R':
			Skip(4);
			break;
		case 'c':
			SkipCode(nullptr);
			break;
		default:
			break;
		}
	}

	void Skip(size_t n) {
		if (Need(n))
			pos += n;
		else
			pos = v.size;
	}

	bool SkipCode(Code *out) {
		if (minor < 3) {
			// < 3.0
		}
		if (minor >= 8)
			Skip(4); // posonlyargcount
		Skip(4 * 4); // argcount, kwonlyargcount, nlocals, stacksize
		Skip(4); // flags
		SkipOrString(nullptr); // code
		std::vector<std::string> consts;
		const char t = char(U8());
		if (t == '(') {
			const int32_t n = I32();
			for (int32_t i = 0; i < n && budget > 0 && pos < v.size; ++i)
				SkipOrString(&consts);
		} else if (t == ')') {
			const uint8_t n = U8();
			for (uint8_t i = 0; i < n && budget > 0 && pos < v.size; ++i)
				SkipOrString(&consts);
		}
		std::vector<std::string> names = TupleStrings();
		TupleStrings(); // varnames
		TupleStrings(); // freevars
		TupleStrings(); // cellvars
		const int32_t fileLen = I32();
		const std::string filename = Str(fileLen);
		const int32_t nameLen = I32();
		const std::string name = Str(nameLen);
		Skip(4); // firstlineno
		SkipOrString(nullptr); // lnotab / linetable
		if (minor >= 11)
			SkipOrString(nullptr); // exceptiontable
		if (out) {
			out->name = name;
			out->names = std::move(names);
			for (const std::string &c : consts)
				if (c.size() >= 3 && c.size() <= 200)
					out->constStrings.push_back(c);
		}
		(void)filename;
		return true;
	}

	Code ParseCode() {
		Code code;
		if (pos < v.size && v.data[pos] == 'c') {
			++pos;
			SkipCode(&code);
			// Les constantes contenant des sous-fonctions ne sont pas visitées ici (elles ont été sautées).
		}
		return code;
	}
};

} // namespace

void ParsePythonPyc(Binary &out) {
	const ByteView v(out.Raw());
	if (v.size < 16)
		return;
	const uint16_t magic = v.U16Le(0);
	const std::string version = PythonVersionFromMagic(magic);
	std::string detail = "Python bytecode";
	if (!version.empty())
		detail += " " + version;
	out.SetFormat(BinaryFormat::PythonPyc, detail);
	out.SetArchitecture(Arch::Unknown, "cpython");
	out.SetBits(32, true);
	const uint32_t flags = v.U32Le(4);
	out.SetMetadata("pyc", "magic", std::format("0x{:04x}", magic));
	if (!version.empty())
		out.SetMetadata("pyc", "version", version);
	out.SetMetadata("pyc", "flags", std::to_string(flags));
	if ((flags & 1u) == 0) {
		out.SetMetadata("pyc", "timestamp", std::to_string(v.U32Le(8)));
		out.SetMetadata("pyc", "source_size", std::to_string(v.U32Le(12)));
	} else {
		out.SetMetadata("pyc", "hash", HexString(v.Slice(8, 8)));
	}
	int minor = 7;
	if (!version.empty()) {
		const size_t dot = version.find('.');
		if (dot != std::string::npos)
			minor = std::atoi(version.c_str() + dot + 1);
	}
	if (minor >= 7 && v.size > 16) {
		PyMarshal marshal{v, 16, minor};
		marshal.budget = 50000;
		const PyMarshal::Code root = marshal.ParseCode();
		if (!root.name.empty())
			out.SetMetadata("pyc", "module_name", root.name);
		size_t nameCount = 0;
		for (const std::string &n : root.names) {
			if (n.empty() || n.size() > 200)
				continue;
			out.AddEntity({"name", n, 0, 0, "co_names"});
			++nameCount;
		}
		size_t constCount = 0;
		for (const std::string &c : root.constStrings) {
			if (constCount++ >= 2000)
				break;
			out.AddEntity({"constant", c, 0, 0, "string constant"});
		}
		out.SetMetadata("pyc", "co_names", std::to_string(nameCount));
		out.SetMetadata("pyc", "marshal_parsed", "true");
	}
}

void ParseLua(Binary &out) {
	const ByteView v(out.Raw());
	if (v.size < 12)
		return;
	const uint8_t version = v.data[4];
	const std::string ver = version == 0x51 ? "5.1" : version == 0x52 ? "5.2" : version == 0x53 ? "5.3" : version == 0x54 ? "5.4" : std::format("0x{:02x}", version);
	out.SetFormat(BinaryFormat::Lua, "Lua " + ver + " bytecode");
	out.SetArchitecture(Arch::Unknown, "lua");
	out.SetBits(32, true);
	out.SetMetadata("lua", "version", ver);
	out.SetMetadata("lua", "format", std::to_string(v.data[5]));
	if (v.size >= 16) {
		const bool little = v.data[6] == 1;
		out.SetBits(32, little);
		out.SetMetadata("lua", "little_endian", little ? "true" : "false");
	}
	if (version >= 0x53 && v.size >= 15) {
		out.SetMetadata("lua", "int_size", std::to_string(v.data[12]));
		out.SetMetadata("lua", "size_t", std::to_string(v.data[13]));
		out.SetMetadata("lua", "instruction_size", std::to_string(v.data[14]));
		if (v.size >= 16)
			out.SetMetadata("lua", "integer_size", std::to_string(v.data[15]));
		if (v.size >= 17)
			out.SetMetadata("lua", "number_size", std::to_string(v.data[16]));
	}
}

void ParseBeam(Binary &out) {
	const ByteView v(out.Raw());
	if (v.size < 12 || std::memcmp(v.data, "FOR1", 4) != 0 || std::memcmp(v.data + 8, "BEAM", 4) != 0)
		return;
	out.SetFormat(BinaryFormat::Beam, "Erlang BEAM");
	out.SetArchitecture(Arch::Unknown, "beam");
	out.SetBits(64, false);
	out.SetMetadata("beam", "iff_size", std::to_string(v.U32Be(4)));

	std::vector<std::string> atoms;
	std::string moduleName;
	size_t pos = 12;
	size_t chunkCount = 0;
	struct ExportRow {
		std::string module, function;
		uint32_t arity = 0;
	};
	std::vector<ExportRow> exports, imports;
	while (pos + 8 <= v.size) {
		const std::string_view id = v.View(pos, 4);
		const uint32_t size = v.U32Be(pos + 4);
		const size_t dataPos = pos + 8;
		if (size > v.size - dataPos)
			break;
		pos = dataPos + size + (size & 1u);
		++chunkCount;
		const ByteView chunk(v.Slice(dataPos, size));
		if (id == "AtU8" || id == "Atom") {
			if (chunk.size < 4)
				continue;
			const uint32_t count = std::min<uint32_t>(chunk.U32Be(0), 200000);
			size_t p = 4;
			atoms.reserve(std::min<uint32_t>(count, 100000));
			for (uint32_t i = 0; i < count && p < chunk.size; ++i) {
				size_t len = chunk.data[p++];
				if (len == 0xff && p + 2 <= chunk.size) {
					len = chunk.U16Be(p);
					p += 2;
				}
				if (len > chunk.size - p)
					break;
				atoms.push_back(chunk.Str(p, len));
				p += len;
			}
		} else if (id == "ExpT" || id == "ExpC" || id == "ImpT" || id == "ImpC") {
			if (chunk.size < 4)
				continue;
			const uint32_t count = std::min<uint32_t>(chunk.U32Be(0), 200000);
			size_t p = 4;
			auto &dest = (id.starts_with("Exp") ? exports : imports);
			for (uint32_t i = 0; i < count && p + 12 <= chunk.size; ++i) {
				const uint32_t modIdx = chunk.U32Be(p);
				const uint32_t funIdx = chunk.U32Be(p + 4);
				const uint32_t arity = chunk.U32Be(p + 8);
				p += 12;
				ExportRow row;
				row.module = modIdx < atoms.size() ? atoms[modIdx] : std::format("atom_{}", modIdx);
				row.function = funIdx < atoms.size() ? atoms[funIdx] : std::format("atom_{}", funIdx);
				row.arity = arity;
				dest.push_back(std::move(row));
			}
		} else if (id == "CInf" || id == "Attr" || id == "Abst") {
			if (chunk.size >= 4)
				out.SetMetadata("beam", std::string(id), chunk.Str(4, std::min<size_t>(128, chunk.size - 4)));
		}
	}
	if (!exports.empty()) {
		moduleName = exports.front().module;
		out.SetMetadata("beam", "module", moduleName);
	}
	for (const ExportRow &e : exports) {
		const std::string full = e.module + ":" + e.function + "/" + std::to_string(e.arity);
		BinaryEntity entity{"function", full, 0, 0, "export"};
		out.AddEntity(std::move(entity));
		BinarySymbol sym;
		sym.name = full;
		sym.isFunction = true;
		sym.isExported = true;
		out.AddSymbol(std::move(sym));
		BinaryExport exp;
		exp.name = full;
		out.AddExport(std::move(exp));
	}
	for (const ExportRow &e : imports) {
		const std::string full = e.module + ":" + e.function + "/" + std::to_string(e.arity);
		out.AddImport({e.module, full, 0, e.arity, false});
		out.AddDependency({e.module, "beam-import"});
		out.AddEntity({"import", full, 0, 0, "external call"});
	}
	out.SetMetadata("beam", "atom_count", std::to_string(atoms.size()));
	out.SetMetadata("beam", "chunk_count", std::to_string(chunkCount));
	out.SetMetadata("beam", "export_count", std::to_string(exports.size()));
	out.SetMetadata("beam", "import_count", std::to_string(imports.size()));
	out.SetStripped(atoms.empty());
	out.SetStatic(imports.empty());
}

} // namespace rea::detail
