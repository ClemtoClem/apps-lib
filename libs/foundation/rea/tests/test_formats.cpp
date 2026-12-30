// Tests des parseurs multi-formats, de l'analyse unifiée, YARA et des outils.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <rea/rea.hpp>

namespace {

using Bytes = std::vector<uint8_t>;

void Put8(Bytes &b, uint8_t v) { b.push_back(v); }
void Put16(Bytes &b, uint16_t v, bool be = false) {
	if (be) {
		b.push_back(uint8_t(v >> 8));
		b.push_back(uint8_t(v));
	} else {
		b.push_back(uint8_t(v));
		b.push_back(uint8_t(v >> 8));
	}
}
void Put32(Bytes &b, uint32_t v, bool be = false) {
	if (be) {
		b.push_back(uint8_t(v >> 24));
		b.push_back(uint8_t(v >> 16));
		b.push_back(uint8_t(v >> 8));
		b.push_back(uint8_t(v));
	} else {
		b.push_back(uint8_t(v));
		b.push_back(uint8_t(v >> 8));
		b.push_back(uint8_t(v >> 16));
		b.push_back(uint8_t(v >> 24));
	}
}
void Put64(Bytes &b, uint64_t v, bool be = false) {
	if (be) {
		for (int i = 7; i >= 0; --i)
			b.push_back(uint8_t(v >> (8 * i)));
	} else {
		for (int i = 0; i < 8; ++i)
			b.push_back(uint8_t(v >> (8 * i)));
	}
}
void Patch16(Bytes &b, size_t off, uint16_t v, bool be = false) {
	if (be) {
		b[off] = uint8_t(v >> 8);
		b[off + 1] = uint8_t(v);
	} else {
		b[off] = uint8_t(v);
		b[off + 1] = uint8_t(v >> 8);
	}
}
void Patch32(Bytes &b, size_t off, uint32_t v, bool be = false) {
	for (int i = 0; i < 4; ++i) {
		const int shift = be ? (24 - 8 * i) : (8 * i);
		b[off + size_t(i)] = uint8_t(v >> shift);
	}
}
void PutStr(Bytes &b, std::string_view s) { b.insert(b.end(), s.begin(), s.end()); }
void Patch64(Bytes &b, size_t off, uint64_t v) {
	for (int i = 0; i < 8; ++i)
		b[off + size_t(i)] = uint8_t(v >> (8 * i));
}

uint32_t Crc32(const std::string &data) {
	uint32_t crc = 0xffffffffu;
	for (char ch : data) {
		const uint8_t c = uint8_t(ch);
		crc ^= c;
		for (int k = 0; k < 8; ++k)
			crc = (crc & 1u) ? (0xedb88320u ^ (crc >> 1)) : (crc >> 1);
	}
	return ~crc;
}

Bytes MakeZip(const std::vector<std::pair<std::string, std::string>> &entries) {
	Bytes out;
	struct Central {
		std::string name;
		uint32_t crc, size, offset;
	};
	std::vector<Central> centrals;
	for (const auto &[name, data] : entries) {
		const uint32_t offset = uint32_t(out.size());
		const uint32_t crc = Crc32(data);
		Put32(out, 0x04034b50);
		Put16(out, 20);
		Put16(out, 0);
		Put16(out, 0);
		Put16(out, 0);
		Put16(out, 0);
		Put32(out, crc);
		Put32(out, uint32_t(data.size()));
		Put32(out, uint32_t(data.size()));
		Put16(out, uint16_t(name.size()));
		Put16(out, 0);
		PutStr(out, name);
		PutStr(out, data);
		centrals.push_back({name, crc, uint32_t(data.size()), offset});
	}
	const uint32_t cdOffset = uint32_t(out.size());
	for (const Central &c : centrals) {
		Put32(out, 0x02014b50);
		Put16(out, 20);
		Put16(out, 20);
		Put16(out, 0);
		Put16(out, 0);
		Put16(out, 0);
		Put16(out, 0);
		Put32(out, c.crc);
		Put32(out, c.size);
		Put32(out, c.size);
		Put16(out, uint16_t(c.name.size()));
		Put16(out, 0);
		Put16(out, 0);
		Put16(out, 0);
		Put16(out, 0);
		Put32(out, 0);
		Put32(out, c.offset);
		PutStr(out, c.name);
	}
	const uint32_t cdSize = uint32_t(out.size()) - cdOffset;
	Put32(out, 0x06054b50);
	Put16(out, 0);
	Put16(out, 0);
	Put16(out, uint16_t(centrals.size()));
	Put16(out, uint16_t(centrals.size()));
	Put32(out, cdSize);
	Put32(out, cdOffset);
	Put16(out, 0);
	return out;
}

Bytes MakeSyntheticPe(bool dotnet) {
	Bytes b(0x600, 0);
	b[0] = 'M';
	b[1] = 'Z';
	Patch32(b, 0x3c, 0x80);
	const size_t pe = 0x80;
	b[pe] = 'P';
	b[pe + 1] = 'E';
	const size_t coff = pe + 4;
	Patch16(b, coff, 0x8664);	 // x86-64
	Patch16(b, coff + 2, 1);	 // 1 section
	Patch32(b, coff + 4, 0x12345678);
	Patch16(b, coff + 16, 240);	 // taille en-tête optionnel
	Patch16(b, coff + 18, 0x22);
	const size_t opt = coff + 20;
	Patch16(b, opt, 0x20b); // PE32+
	b[opt + 2] = 14;		// linker 14.0
	Patch32(b, opt + 4, 0x400);
	Patch32(b, opt + 16, 0x1000); // entry RVA
	Patch32(b, opt + 20, 0x1000);
	Patch64(b, opt + 24, 0x140000000ull);
	Patch32(b, opt + 32, 0x1000);
	Patch32(b, opt + 36, 0x200);
	Patch32(b, opt + 56, 0x2000);
	Patch32(b, opt + 60, 0x200);
	Patch16(b, opt + 68, 3);	  // console
	Patch16(b, opt + 70, 0x4160); // ASLR | NX | CFG | terminal service?
	Patch32(b, opt + 108, 16);
	const size_t dirs = opt + 112;
	if (dotnet) {
		Patch32(b, dirs + 14 * 8, 0x1100);
		Patch32(b, dirs + 14 * 8 + 4, 72);
	}
	const size_t sec = opt + 240;
	const char *name = ".text";
	for (int i = 0; i < 8; ++i)
		b[sec + size_t(i)] = i < 5 ? uint8_t(name[i]) : uint8_t(0);
	Patch32(b, sec + 8, 0x400);
	Patch32(b, sec + 12, 0x1000);
	Patch32(b, sec + 16, 0x400);
	Patch32(b, sec + 20, 0x200);
	Patch32(b, sec + 36, 0x60000020u);
	b[0x200] = 0xC3; // ret dans .text
	if (dotnet) {
		// En-tête CLR (COR20) à RVA 0x1100 -> offset 0x300.
		Patch32(b, 0x300, 72);
		Patch16(b, 0x304, 2);
		Patch16(b, 0x306, 5);
		Patch32(b, 0x308, 0x1200); // métadonnées RVA
		Patch32(b, 0x30c, 40);
		Patch32(b, 0x310, 1); // IL-only
		Patch32(b, 0x314, 0x06000001);
		// Racine de métadonnées .NET à RVA 0x1200 -> offset 0x400.
		const size_t m = 0x400;
		Patch32(b, m, 0x424a5342u); // BSJB
		Patch16(b, m + 4, 1);
		Patch16(b, m + 6, 1);
		Patch32(b, m + 12, 12);
		const std::string_view ver = "v4.0.30319";
		for (size_t i = 0; i < 12; ++i)
			b[m + 16 + i] = i < ver.size() ? uint8_t(ver[i]) : uint8_t(0);
		Patch16(b, m + 28, 0);
		Patch16(b, m + 30, 0);
	}
	return b;
}

Bytes MakeRichDotNetPe() {
	Bytes pe = MakeSyntheticPe(true);
	const size_t base = 0x400;
	// Heaps.
	Bytes strings(1, 0);
	auto addStr = [&](const char *s) -> uint16_t {
		const uint16_t off = uint16_t(strings.size());
		strings.insert(strings.end(), s, s + std::strlen(s));
		strings.push_back(0);
		return off;
	};
	const uint16_t sMod = addStr("Test.dll"), sType = addStr("MyType"), sNs = addStr("Demo"), sMethod = addStr("Main"), sField = addStr("value");
	const uint16_t sAsm = addStr("DemoAsm"), sRef = addStr("System.Runtime"), sRes = addStr("res.txt"), sTrNs = addStr("System"), sTrName = addStr("Object");
	Bytes blob(1, 0);
	auto addBlob = [&](std::initializer_list<uint8_t> data) -> uint16_t {
		const uint16_t off = uint16_t(blob.size());
		blob.push_back(uint8_t(data.size()));
		blob.insert(blob.end(), data.begin(), data.end());
		return off;
	};
	const uint16_t bFieldSig = addBlob({0x06, 0x08});
	const uint16_t bMethodSig = addBlob({0x00, 0x01, 0x08, 0x08});
	Bytes guid(16, 0);
	guid[0] = 0x11;
	// Flux de tables #~ : lignes Module, TypeRef, TypeDef, Field, MethodDef, Assembly, AssemblyRef, ManifestResource.
	Bytes tables;
	Put32(tables, 0); // reserved
	Put8(tables, 2);
	Put8(tables, 0);
	Put8(tables, 0); // heapSizes
	Put8(tables, 1);
	const uint64_t valid = (uint64_t(1) << 0) | (uint64_t(1) << 1) | (uint64_t(1) << 2) | (uint64_t(1) << 4) | (uint64_t(1) << 6) | (uint64_t(1) << 32) |
						   (uint64_t(1) << 35) | (uint64_t(1) << 40);
	Put64(tables, valid);
	Put64(tables, 0); // sorted
	for (int i = 0; i < 8; ++i)
		Put32(tables, 1); // une ligne par table valide
	// Module
	Put16(tables, 0);
	Put16(tables, sMod);
	Put16(tables, 1);
	Put16(tables, 0);
	Put16(tables, 0);
	// TypeRef
	Put16(tables, uint16_t((1u << 2) | 2u)); // AssemblyRef[1]
	Put16(tables, sTrName);
	Put16(tables, sTrNs);
	// TypeDef
	Put32(tables, 0x00100001u);
	Put16(tables, sType);
	Put16(tables, sNs);
	Put16(tables, uint16_t((1u << 2) | 1u)); // extends TypeRef[1]
	Put16(tables, 1);
	Put16(tables, 1);
	// Field
	Put16(tables, 0x0006);
	Put16(tables, sField);
	Put16(tables, bFieldSig);
	// MethodDef
	Put32(tables, 0x1010);
	Put16(tables, 0);
	Put16(tables, 0x0096);
	Put16(tables, sMethod);
	Put16(tables, bMethodSig);
	Put16(tables, 0);
	// Assembly
	Put32(tables, 0x8004);
	Put16(tables, 1);
	Put16(tables, 2);
	Put16(tables, 3);
	Put16(tables, 4);
	Put32(tables, 0);
	Put16(tables, 0);
	Put16(tables, sAsm);
	Put16(tables, 0);
	// AssemblyRef
	Put16(tables, 4);
	Put16(tables, 0);
	Put16(tables, 0);
	Put16(tables, 0);
	Put32(tables, 0);
	Put16(tables, 0);
	Put16(tables, sRef);
	Put16(tables, 0);
	Put16(tables, 0);
	// ManifestResource
	Put32(tables, 0);
	Put32(tables, 1);
	Put16(tables, sRes);
	Put16(tables, 0);
	// Racine des métadonnées avec 4 flux : #~, #Strings, #GUID, #Blob.
	Bytes meta;
	Put32(meta, 0x424a5342u);
	Put16(meta, 1);
	Put16(meta, 1);
	Put32(meta, 0);
	Put32(meta, 12);
	const std::string_view ver = "v4.0.30319";
	for (size_t i = 0; i < 12; ++i)
		Put8(meta, i < ver.size() ? uint8_t(ver[i]) : uint8_t(0));
	Put16(meta, 0);
	Put16(meta, 4);
	auto streamName = [&](const char *name) {
		Bytes n{name, name + std::strlen(name)};
		n.push_back(0);
		while (n.size() % 4 != 0)
			n.push_back(0);
		return n;
	};
	const Bytes nTables = streamName("#~"), nStrings = streamName("#Strings"), nGuid = streamName("#GUID"), nBlob = streamName("#Blob");
	const size_t headerEnd = 16 + 12 + 4 + (8 + nTables.size()) + (8 + nStrings.size()) + (8 + nGuid.size()) + (8 + nBlob.size());
	const uint32_t tablesOff = uint32_t(headerEnd);
	const uint32_t stringsOff = tablesOff + uint32_t(tables.size());
	const uint32_t guidOff = stringsOff + uint32_t(strings.size());
	const uint32_t blobOff = guidOff + uint32_t(guid.size());
	auto stream = [&](const Bytes &name, uint32_t off, uint32_t size) {
		Put32(meta, off);
		Put32(meta, size);
		meta.insert(meta.end(), name.begin(), name.end());
	};
	stream(nTables, tablesOff, uint32_t(tables.size()));
	stream(nStrings, stringsOff, uint32_t(strings.size()));
	stream(nGuid, guidOff, uint32_t(guid.size()));
	stream(nBlob, blobOff, uint32_t(blob.size()));
	meta.insert(meta.end(), tables.begin(), tables.end());
	meta.insert(meta.end(), strings.begin(), strings.end());
	meta.insert(meta.end(), guid.begin(), guid.end());
	meta.insert(meta.end(), blob.begin(), blob.end());
	if (pe.size() < base + meta.size())
		pe.resize(base + meta.size(), 0);
	std::copy(meta.begin(), meta.end(), pe.begin() + long(base));
	Patch32(pe, 0x30c, uint32_t(meta.size())); // taille des métadonnées dans COR20
	return pe;
}

} // namespace

TEST(Rea_Binary_Formats) {
	// PE32+ synthétique.
	{
		auto r = rea::Binary::FromBytes(MakeSyntheticPe(false));
		REQUIRE(r.IsOk());
		const rea::Binary &bin = r.Value();
		CHECK(bin.Format() == rea::BinaryFormat::Pe);
		CHECK(bin.Architecture() == rea::Arch::X86_64);
		CHECK_EQ(bin.EntryPoint(), uint64_t(0x140001000));
		CHECK_EQ(bin.MetadataValue("pe", "subsystem"), std::string("windows-console"));
		CHECK(bin.Security().nx);
		CHECK(bin.Security().aslr);
		CHECK(bin.Security().cfg);
		CHECK(bin.FindSection(".text") != nullptr);
		uint64_t off = 0;
		CHECK(bin.AddressToOffset(0x140001000, off));
		CHECK_EQ(off, uint64_t(0x200));
		auto analysis = rea::AnalyzeBinary(bin);
		CHECK_FALSE(analysis.functions.empty());
		bool hasRet = false;
		for (const rea::AnalyzedFunction &f : analysis.functions)
			for (const rea::Instruction &i : f.instructions)
				hasRet = hasRet || i.isReturn;
		CHECK(hasRet);
	}

	// PE/.NET synthétique.
	{
		auto r = rea::Binary::FromBytes(MakeSyntheticPe(true));
		REQUIRE(r.IsOk());
		const rea::Binary &bin = r.Value();
		CHECK(bin.Format() == rea::BinaryFormat::DotNet);
		CHECK_EQ(bin.MetadataValue("dotnet", "runtime_version"), std::string("v4.0.30319"));
		CHECK_EQ(bin.MetadataValue("dotnet", "il_only"), std::string("true"));
		CHECK_EQ(bin.MetadataValue("dotnet", "entry_token"), std::string("0x06000001"));
	}

	// PE/.NET avec tables complètes (assembly, classe, méthode, champ, dépendance, ressource).
	{
		auto r = rea::Binary::FromBytes(MakeRichDotNetPe(), "Demo.dll");
		REQUIRE(r.IsOk());
		const rea::Binary &bin = r.Value();
		CHECK(bin.Format() == rea::BinaryFormat::DotNet);
		CHECK_EQ(bin.MetadataValue("dotnet", "assembly"), std::string("DemoAsm"));
		CHECK_EQ(bin.MetadataValue("dotnet", "assembly_version"), std::string("1.2.3.4"));
		CHECK_EQ(bin.MetadataValue("dotnet", "module"), std::string("Test.dll"));
		CHECK_EQ(bin.MetadataValue("dotnet", "entry_method"), std::string("Demo.MyType::Main"));
		CHECK_EQ(bin.MetadataValue("dotnet", "type_count"), std::string("1"));
		CHECK_EQ(bin.MetadataValue("dotnet", "method_count"), std::string("1"));
		CHECK_EQ(bin.MetadataValue("dotnet", "field_count"), std::string("1"));
		CHECK_EQ(bin.MetadataValue("dotnet", "resource_count"), std::string("1"));
		bool cls = false, method = false, field = false, res = false, dep = false;
		for (const rea::BinaryEntity &e : bin.Entities()) {
			if (e.kind == "class" && e.name == "Demo.MyType") cls = true;
			if (e.kind == "method" && e.name == "Demo.MyType::Main" && e.detail.find("int32 (int32)") != std::string::npos) method = true;
			if (e.kind == "field" && e.name == "Demo.MyType::value") field = true;
			if (e.kind == "resource" && e.name == "res.txt") res = true;
		}
		for (const rea::BinaryDependency &d : bin.Dependencies())
			if (d.name == "System.Runtime" && d.kind == "assembly") dep = true;
		CHECK(cls);
		CHECK(method);
		CHECK(field);
		CHECK(res);
		CHECK(dep);
	}

	// WebAssembly synthétique.
	{
		Bytes w = {0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00};
		// type : (func)
		Put8(w, 1);
		Put8(w, 4);
		Put8(w, 1);
		Put8(w, 0x60);
		Put8(w, 0);
		Put8(w, 0);
		// import env.log : func type 0
		Put8(w, 2);
		Put8(w, 11);
		Put8(w, 1);
		Put8(w, 3);
		PutStr(w, "env");
		Put8(w, 3);
		PutStr(w, "log");
		Put8(w, 0);
		Put8(w, 0);
		// function : 1 type 0
		Put8(w, 3);
		Put8(w, 2);
		Put8(w, 1);
		Put8(w, 0);
		// export "add" func 1
		Put8(w, 7);
		Put8(w, 7);
		Put8(w, 1);
		Put8(w, 3);
		PutStr(w, "add");
		Put8(w, 0);
		Put8(w, 1);
		// code : 1 body (end)
		Put8(w, 10);
		Put8(w, 4);
		Put8(w, 1);
		Put8(w, 2);
		Put8(w, 0);
		Put8(w, 0x0b);
		// Section personnalisée "name" : sous-section des noms de fonctions.
		Bytes sub;
		Put8(sub, 1); // nombre de fonctions nommées
		Put8(sub, 1); // index de fonction
		Put8(sub, 8);
		PutStr(sub, "add_impl");
		Bytes payload;
		Put8(payload, 4);
		PutStr(payload, "name");
		Put8(payload, 1); // sous-section fonction names
		Put8(payload, uint8_t(sub.size()));
		payload.insert(payload.end(), sub.begin(), sub.end());
		Put8(w, 0);
		Put8(w, uint8_t(payload.size()));
		w.insert(w.end(), payload.begin(), payload.end());
		auto r = rea::Binary::FromBytes(w, "test.wasm");
		REQUIRE(r.IsOk());
		const rea::Binary &bin = r.Value();
		CHECK(bin.Format() == rea::BinaryFormat::Wasm);
		CHECK_EQ(bin.MetadataValue("wasm", "function_count"), std::string("2"));
		CHECK_EQ(bin.MetadataValue("wasm", "import_count"), std::string("1"));
		CHECK_EQ(bin.MetadataValue("wasm", "export_count"), std::string("1"));
		bool importedLog = false, exportedAdd = false, namedFunc = false;
		for (const rea::BinaryImport &i : bin.Imports())
			if (i.name == "log" && i.library == "env")
				importedLog = true;
		for (const rea::BinaryExport &e : bin.Exports())
			if (e.name == "add")
				exportedAdd = true;
		for (const rea::BinaryEntity &e : bin.Entities())
			if (e.kind == "function" && e.name == "add_impl")
				namedFunc = true;
		CHECK(importedLog);
		CHECK(exportedAdd);
		CHECK(namedFunc);
	}

	// Classe Java synthétique.
	{
		Bytes c;
		Put32(c, 0xcafebabe, true);
		Put16(c, 0, true);
		Put16(c, 61, true);
		Put16(c, 10, true); // constant_pool_count
		auto utf8 = [&](const char *s) {
			Put8(c, 1);
			Put16(c, uint16_t(std::strlen(s)), true);
			PutStr(c, s);
		};
		utf8("Test");			// #1
		Put8(c, 7); Put16(c, 1, true); // #2 Class
		utf8("java/lang/Object"); // #3
		Put8(c, 7); Put16(c, 3, true); // #4 Class
		utf8("main");			 // #5
		utf8("()V");			 // #6
		utf8("Code");			 // #7
		utf8("Test.java");		 // #8
		utf8("SourceFile");		 // #9
		Put16(c, 0x0021, true);		  // public super
		Put16(c, 2, true);
		Put16(c, 4, true);
		Put16(c, 0, true); // interfaces
		Put16(c, 0, true); // fields
		Put16(c, 1, true); // methods
		Put16(c, 0x0009, true); // public static
		Put16(c, 5, true);
		Put16(c, 6, true);
		Put16(c, 1, true); // attributes
		Put16(c, 7, true);
		Put32(c, 13, true);
		Put16(c, 1, true); // max_stack
		Put16(c, 1, true); // max_locals
		Put32(c, 1, true); // code_length
		Put8(c, 0xb1); // return
		Put16(c, 0, true);   // exception table
		Put16(c, 0, true);   // code attributes
		Put16(c, 1, true);   // class attributes
		Put16(c, 9, true);   // SourceFile
		Put32(c, 2, true);
		Put16(c, 8, true);
		auto r = rea::Binary::FromBytes(c, "Test.class");
		REQUIRE(r.IsOk());
		const rea::Binary &bin = r.Value();
		CHECK(bin.Format() == rea::BinaryFormat::JavaClass);
		CHECK_EQ(bin.MetadataValue("java", "this_class"), std::string("Test"));
		CHECK_EQ(bin.MetadataValue("java", "super_class"), std::string("java/lang/Object"));
		CHECK_EQ(bin.MetadataValue("java", "source_file"), std::string("Test.java"));
		bool method = false;
		for (const rea::BinaryEntity &e : bin.Entities())
			if (e.kind == "method" && e.name == "Test::main" && e.size == 1)
				method = true;
		CHECK(method);
	}

	// Erlang BEAM synthétique.
	{
		Bytes beam = {'F', 'O', 'R', '1'};
		Put32(beam, 0, true);
		PutStr(beam, "BEAM");
		auto chunk = [&](const char *id, const Bytes &payload) {
			PutStr(beam, id);
			Put32(beam, uint32_t(payload.size()), true);
			beam.insert(beam.end(), payload.begin(), payload.end());
			if (payload.size() & 1)
				Put8(beam, 0);
		};
		Bytes atoms;
		Put32(atoms, 3, true);
		auto atom = [&](const char *s) { Put8(atoms, uint8_t(std::strlen(s))); PutStr(atoms, s); };
		atom("mod");
		atom("fun");
		atom("ext");
		chunk("AtU8", atoms);
		Bytes exp;
		Put32(exp, 1, true);
		Put32(exp, 0, true);
		Put32(exp, 1, true);
		Put32(exp, 2, true);
		chunk("ExpT", exp);
		Bytes imp;
		Put32(imp, 1, true);
		Put32(imp, 2, true);
		Put32(imp, 1, true);
		Put32(imp, 1, true);
		chunk("ImpT", imp);
		Patch32(beam, 4, uint32_t(beam.size() - 8), true);
		auto r = rea::Binary::FromBytes(beam, "mod.beam");
		REQUIRE(r.IsOk());
		const rea::Binary &bin = r.Value();
		CHECK(bin.Format() == rea::BinaryFormat::Beam);
		CHECK_EQ(bin.MetadataValue("beam", "module"), std::string("mod"));
		CHECK_EQ(bin.Exports().size(), size_t(1));
		CHECK_EQ(bin.Imports().size(), size_t(1));
	}

	// ROM NES et GBA.
	{
		Bytes nes(16 + 16384, 0);
		nes[0] = 'N'; nes[1] = 'E'; nes[2] = 'S'; nes[3] = 0x1a;
		nes[4] = 1;
		nes[5] = 1;
		nes[6] = 0x01; // mapper 0 | vertical
		auto r = rea::Binary::FromBytes(nes, "game.nes");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::Firmware);
		CHECK_EQ(r.Value().MetadataValue("firmware", "kind"), std::string("NES"));
		CHECK_EQ(r.Value().MetadataValue("nes", "mapper"), std::string("0"));
		CHECK_EQ(r.Value().EntryPoint(), uint64_t(0x8000));
	}
	{
		Bytes gba(0x200, 0);
		static constexpr uint8_t logo[8] = {0x24, 0xff, 0xae, 0x51, 0x69, 0x9a, 0xa2, 0x21};
		for (int i = 0; i < 8; ++i)
			gba[0x04 + size_t(i)] = logo[i];
		const char *title = "TESTGAME";
		for (int i = 0; i < 8; ++i)
			gba[0xa0 + size_t(i)] = uint8_t(title[i]);
		gba[0xb2] = 0x96;
		uint8_t sum = 0;
		for (size_t i = 0xa0; i <= 0xbc; ++i)
			sum = uint8_t(sum + gba[i]);
		gba[0xbd] = uint8_t(-(sum + 0x19));
		auto r = rea::Binary::FromBytes(gba, "game.gba");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::Firmware);
		CHECK_EQ(r.Value().Architecture(), rea::Arch::Arm);
		CHECK_EQ(r.Value().MetadataValue("firmware", "kind"), std::string("Game Boy Advance"));
		CHECK_EQ(r.Value().MetadataValue("gba", "title"), std::string("TESTGAME"));
		CHECK_EQ(r.Value().MetadataValue("gba", "complement_check"), std::string("ok"));
		CHECK_EQ(r.Value().EntryPoint(), uint64_t(0x08000000));
	}

	// Python .pyc et Lua.
	{
		Bytes pyc = {0xa7, 0x0d, 0x0d, 0x0a};
		Put32(pyc, 0);
		Put32(pyc, 12345);
		Put32(pyc, 4096);
		auto r = rea::Binary::FromBytes(pyc, "mod.pyc");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::PythonPyc);
		CHECK_EQ(r.Value().MetadataValue("pyc", "version"), std::string("3.11"));
	}
	{
		Bytes lua = {0x1b, 'L', 'u', 'a', 0x54, 0x00, 0x19, 0x93, 0x0d, 0x0a, 0x1a, 0x0a, 8, 8, 4, 8, 8};
		auto r = rea::Binary::FromBytes(lua, "mod.luac");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::Lua);
		CHECK_EQ(r.Value().MetadataValue("lua", "version"), std::string("5.4"));
	}
}

TEST(Rea_Binary_MachO) {
	Bytes m;
	Put32(m, 0xfeedfacf); // little-endian 64
	Put32(m, 0x01000007); // x86-64
	Put32(m, 3);
	Put32(m, 2); // executable
	Put32(m, 2); // ncmds
	const size_t sizeofcmdsOff = m.size();
	Put32(m, 0);
	Put32(m, 0); // flags
	Put32(m, 0); // reserved
	// LC_SEGMENT_64 avec une section __text.
	Put32(m, 0x19);
	Put32(m, 152);
	PutStr(m, "__TEXT");
	for (int i = 0; i < 10; ++i) Put8(m, 0);
	Put64(m, 0x100000000ull);
	Put64(m, 0x1000);
	Put64(m, 0);
	Put64(m, 0x1000);
	Put32(m, 5);
	Put32(m, 5);
	Put32(m, 1);
	Put32(m, 0);
	PutStr(m, "__text");
	for (int i = 0; i < 10; ++i) Put8(m, 0);
	PutStr(m, "__TEXT");
	for (int i = 0; i < 10; ++i) Put8(m, 0);
	Put64(m, 0x100000100ull);
	Put64(m, 0x100);
	Put32(m, 0x100);
	Put32(m, 4);
	Put32(m, 0);
	Put32(m, 0);
	Put32(m, 0x80000400u);
	Put32(m, 0);
	Put32(m, 0);
	Put32(m, 0);
	// LC_MAIN entryoff 0x100.
	Put32(m, 0x80000028u);
	Put32(m, 24);
	Put64(m, 0x100);
	Put64(m, 0);
	Patch32(m, sizeofcmdsOff, uint32_t(m.size() - 32));
	m.resize(0x1000, 0);
	auto r = rea::Binary::FromBytes(std::move(m), "test.macho");
	REQUIRE(r.IsOk());
	const rea::Binary &bin = r.Value();
	CHECK(bin.Format() == rea::BinaryFormat::MachO);
	CHECK(bin.Architecture() == rea::Arch::X86_64);
	CHECK_EQ(bin.EntryPoint(), uint64_t(0x100000100));
	CHECK(bin.FindSection("__TEXT.__text") != nullptr);
	CHECK(bin.FindSection("__TEXT.__text") && bin.FindSection("__TEXT.__text")->executable);
	uint64_t off = 0;
	CHECK(bin.AddressToOffset(0x100000100, off));
	CHECK_EQ(off, uint64_t(0x100));
}

TEST(Rea_Binary_Archives) {
	// ZIP simple.
	{
		const Bytes zip = MakeZip({{"hello.txt", "bonjour le monde"}});
		auto r = rea::Binary::FromBytes(zip, "test.zip");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::Archive);
		CHECK_EQ(r.Value().MetadataValue("archive", "entry_count"), std::string("1"));
		bool file = false;
		for (const rea::BinaryEntity &e : r.Value().Entities())
			if (e.kind == "file" && e.name == "hello.txt")
				file = true;
		CHECK(file);
	}
	// JAR.
	{
		const Bytes jar = MakeZip({{"META-INF/MANIFEST.MF", "Manifest-Version: 1.0\r\nMain-Class: Test\r\nCreated-By: unit-test\r\n\r\n"}, {"Test.class", "fake"}});
		auto r = rea::Binary::FromBytes(jar, "test.jar");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::Jar);
		CHECK_EQ(r.Value().MetadataValue("jar", "main_class"), std::string("Test"));
		CHECK_EQ(r.Value().MetadataValue("jar", "created_by"), std::string("unit-test"));
	}
	// APK (manifeste binaire minimal, sans DEX).
	{
		const std::string axml("\x03\x00\x08\x00\x08\x00\x00\x00", 8);
		const Bytes apk = MakeZip({{"AndroidManifest.xml", axml}});
		auto r = rea::Binary::FromBytes(apk, "test.apk");
		REQUIRE(r.IsOk());
		CHECK(r.Value().Format() == rea::BinaryFormat::Apk);
		CHECK_EQ(r.Value().MetadataValue("apk", "entry_count"), std::string("1"));
	}
}

TEST(Rea_Yara) {
	auto parsed = rea::ParseYaraRules(R"(
		// règle de test
		rule Demo : pack test {
			meta:
				author = "unit"
			strings:
				$a = "hello" nocase
				$b = { 4D 5A ?? 90 }
				$c = "wide" wide
			condition:
				$a and $b or $c
		}
	)");
	REQUIRE(parsed.IsOk());
	const auto &rules = parsed.Value();
	REQUIRE(rules.size() == size_t(1));
	CHECK_EQ(rules[0].name, std::string("Demo"));
	CHECK_EQ(rules[0].tags.size(), size_t(2));
	CHECK_EQ(rules[0].strings.size(), size_t(3));
	Bytes data = {'x', 'H', 'E', 'L', 'L', 'O', 'M', 'Z', 0x11, 0x90, 'y'};
	auto matches = rea::MatchYaraRules(data.data(), data.size(), rules);
	REQUIRE(matches.size() == size_t(1));
	CHECK_EQ(matches[0].rule, std::string("Demo"));
	CHECK(matches[0].strings.size() >= 2);
	// Règle qui ne doit pas correspondre.
	auto parsed2 = rea::ParseYaraRules("rule No { strings: $a = \"absent\" condition: all of them }");
	REQUIRE(parsed2.IsOk());
	CHECK(rea::MatchYaraRules(data.data(), data.size(), parsed2.Value()).empty());
	// Règle intégrée UPX.
	const auto builtin = rea::BuiltinYaraRules();
	Bytes upx = {'U', 'P', 'X', '!'};
	auto hits = rea::MatchYaraRules(upx.data(), upx.size(), builtin);
	bool upxHit = false;
	for (const auto &m : hits)
		upxHit = upxHit || m.rule == "upx";
	CHECK(upxHit);
}

TEST(Rea_Tools) {
	const auto tools = rea::DetectTools();
	CHECK(!tools.empty());
	bool hasGhidra = false, hasJadx = false;
	for (const rea::ExternalTool &t : tools) {
		CHECK_FALSE(t.id.empty());
		hasGhidra = hasGhidra || t.id == "ghidra";
		hasJadx = hasJadx || t.id == "jadx";
	}
	CHECK(hasGhidra);
	CHECK(hasJadx);
	const auto jadx = rea::BuildJadxCommand("/tmp/a.apk", "/tmp/out");
	CHECK_EQ(jadx.arguments.size(), size_t(5));
	CHECK(jadx.arguments[1] == "-d");
	const auto apk = rea::BuildApktoolCommand("/tmp/a.apk", "/tmp/out");
	CHECK(apk.arguments.size() >= 5);
	const auto ghidra = rea::BuildGhidraDecompileCommand("/tmp/a.bin", "/tmp/work", "/tmp/out.c");
	CHECK(std::find(ghidra.arguments.begin(), ghidra.arguments.end(), "-postScript") != ghidra.arguments.end());
	// Processus réel : echo.
	const auto echo = rea::RunProcess({"/bin/echo", "bonjour"}, {}, 5000);
	CHECK(echo.started);
	CHECK_EQ(echo.exitCode, 0);
	CHECK(echo.stdoutText.find("bonjour") != std::string::npos);
	// Délai dépassé.
	const auto slow = rea::RunProcess({"/bin/sleep", "5"}, {}, 100);
	CHECK(slow.started);
	CHECK(slow.timedOut);
}

TEST(Rea_Binary_ElfReport) {
	auto loaded = rea::Binary::Load("/bin/true");
	REQUIRE(loaded.IsOk());
	const rea::Binary &bin = loaded.Value();
	CHECK(bin.Format() == rea::BinaryFormat::Elf);
	CHECK(bin.Architecture() == rea::Arch::X86_64);
	CHECK_FALSE(bin.Sections().empty());
	const rea::BinaryAnalysis analysis = rea::AnalyzeBinary(bin);
	CHECK_FALSE(analysis.strings.empty());
	CHECK_FALSE(analysis.functions.empty());
	CHECK_FALSE(analysis.entropyRegions.empty());
	CHECK(!analysis.identity.language.empty());
	const auto dir = std::filesystem::temp_directory_path() / "rea-test-formats";
	std::filesystem::create_directories(dir);
	const std::string md = rea::BuildMarkdownReport(bin, analysis);
	CHECK(md.find("# Rapport REA") != std::string::npos);
	CHECK(md.find("SHA-256") != std::string::npos);
	const std::string json = rea::BuildJsonReport(bin, analysis);
	CHECK(json.find("\"format_name\"") != std::string::npos);
	const auto exported = rea::ExportReport(bin, analysis, dir / "report.json", "json");
	CHECK(exported.IsOk());
	std::ifstream in(dir / "report.json");
	CHECK(bool(in));
}
