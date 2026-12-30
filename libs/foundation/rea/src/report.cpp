// Génération des rapports JSON et Markdown.
#include "rea/report.hpp"

#include <format>
#include <fstream>
#include <map>

#include <dataio/json.hpp>
#include "rea/lifter.hpp"

namespace rea {

namespace {

dataio::NodePtr SectionJson(const BinarySection &s) {
	auto o = dataio::Node::MakeObject();
	o->Set("name", dataio::Node::MakeString(s.name));
	o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", s.address)));
	o->Set("offset", dataio::Node::MakeInt(int64_t(s.offset)));
	o->Set("size", dataio::Node::MakeInt(int64_t(s.size)));
	o->Set("file_size", dataio::Node::MakeInt(int64_t(s.fileSize)));
	o->Set("executable", dataio::Node::MakeBool(s.executable));
	o->Set("writable", dataio::Node::MakeBool(s.writable));
	o->Set("entropy", dataio::Node::MakeFloat(s.entropy));
	return o;
}

std::string JsonString(dataio::NodePtr node, int indent = 2) { return std::string(dataio::WriteJson(node, indent)); }

} // namespace

std::string BuildJsonReport(const Binary &binary, const BinaryAnalysis &analysis, const Project *project) {
	auto root = dataio::Node::MakeObject();
	root->Set("format", dataio::Node::MakeString("rea-report"));
	root->Set("version", dataio::Node::MakeInt(1));
	root->Set("file", dataio::Node::MakeString(binary.Path()));
	root->Set("format_name", dataio::Node::MakeString(std::string(FormatName(binary.Format()))));
	root->Set("format_detail", dataio::Node::MakeString(binary.FormatDetail()));
	root->Set("architecture", dataio::Node::MakeString(binary.ArchNameString()));
	root->Set("bits", dataio::Node::MakeInt(int64_t(binary.Bits())));
	root->Set("little_endian", dataio::Node::MakeBool(binary.LittleEndian()));
	root->Set("entry_point", dataio::Node::MakeString(std::format("0x{:x}", binary.EntryPoint())));
	root->Set("base_address", dataio::Node::MakeString(std::format("0x{:x}", binary.BaseAddress())));
	root->Set("size", dataio::Node::MakeInt(int64_t(binary.Raw().size())));
	root->Set("entropy", dataio::Node::MakeFloat(analysis.entropy));
	root->Set("high_entropy", dataio::Node::MakeBool(analysis.highEntropy));
	root->Set("stripped", dataio::Node::MakeBool(binary.Stripped()));
	root->Set("static_linked", dataio::Node::MakeBool(binary.StaticLinked()));
	if (!binary.Interpreter().empty())
		root->Set("interpreter", dataio::Node::MakeString(binary.Interpreter()));

	auto identity = dataio::Node::MakeObject();
	identity->Set("language", dataio::Node::MakeString(analysis.identity.language));
	identity->Set("toolchain", dataio::Node::MakeString(analysis.identity.toolchain));
	identity->Set("stripped", dataio::Node::MakeBool(analysis.identity.stripped));
	identity->Set("statically_linked", dataio::Node::MakeBool(analysis.identity.staticallyLinked));
	root->Set("identity", identity);

	auto hashes = dataio::Node::MakeObject();
	hashes->Set("md5", dataio::Node::MakeString(binary.Hashes().md5));
	hashes->Set("sha1", dataio::Node::MakeString(binary.Hashes().sha1));
	hashes->Set("sha256", dataio::Node::MakeString(binary.Hashes().sha256));
	hashes->Set("crc32", dataio::Node::MakeString(binary.Hashes().crc32));
	root->Set("hashes", hashes);

	const SecurityReport &sec = binary.Security();
	auto security = dataio::Node::MakeObject();
	security->Set("pie", dataio::Node::MakeBool(sec.pie));
	security->Set("nx", dataio::Node::MakeBool(sec.nx));
	security->Set("relro", dataio::Node::MakeBool(sec.relro));
	security->Set("full_relro", dataio::Node::MakeBool(sec.fullRelro));
	security->Set("stack_canary", dataio::Node::MakeBool(sec.stackCanary));
	security->Set("fortify", dataio::Node::MakeBool(sec.fortify));
	security->Set("aslr", dataio::Node::MakeBool(sec.aslr));
	security->Set("dep", dataio::Node::MakeBool(sec.dep));
	security->Set("cfg", dataio::Node::MakeBool(sec.cfg));
	security->Set("seh", dataio::Node::MakeBool(sec.seh));
	security->Set("signed", dataio::Node::MakeBool(sec.signedBinary));
	security->Set("signer", dataio::Node::MakeString(sec.signer));
	security->Set("build_id", dataio::Node::MakeString(sec.buildId));
	root->Set("security", security);
	if (!analysis.packer.empty())
		root->Set("packer", dataio::Node::MakeString(analysis.packer));

	auto sections = dataio::Node::MakeArray();
	for (const BinarySection &s : binary.Sections())
		sections->Push(SectionJson(s));
	root->Set("sections", sections);

	auto segments = dataio::Node::MakeArray();
	for (const BinarySegment &s : binary.Segments()) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(s.name));
		o->Set("vaddr", dataio::Node::MakeString(std::format("0x{:x}", s.vaddr)));
		o->Set("offset", dataio::Node::MakeInt(int64_t(s.offset)));
		o->Set("filesz", dataio::Node::MakeInt(int64_t(s.filesz)));
		o->Set("memsz", dataio::Node::MakeInt(int64_t(s.memsz)));
		o->Set("readable", dataio::Node::MakeBool(s.readable));
		o->Set("writable", dataio::Node::MakeBool(s.writable));
		o->Set("executable", dataio::Node::MakeBool(s.executable));
		segments->Push(o);
	}
	root->Set("segments", segments);

	auto symbols = dataio::Node::MakeArray();
	for (size_t i = 0; i < binary.Symbols().size() && i < 20000; ++i) {
		const BinarySymbol &s = binary.Symbols()[i];
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(s.name));
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", s.address)));
		o->Set("size", dataio::Node::MakeInt(int64_t(s.size)));
		o->Set("function", dataio::Node::MakeBool(s.isFunction));
		o->Set("imported", dataio::Node::MakeBool(s.isImported));
		o->Set("exported", dataio::Node::MakeBool(s.isExported));
		symbols->Push(o);
	}
	root->Set("symbols", symbols);

	auto imports = dataio::Node::MakeArray();
	for (const BinaryImport &imp : binary.Imports()) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(imp.name));
		o->Set("library", dataio::Node::MakeString(imp.library));
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", imp.address)));
		imports->Push(o);
	}
	root->Set("imports", imports);

	auto exports = dataio::Node::MakeArray();
	for (const BinaryExport &exp : binary.Exports()) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(exp.name));
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", exp.address)));
		o->Set("ordinal", dataio::Node::MakeInt(int64_t(exp.ordinal)));
		if (exp.forwarded)
			o->Set("forwarded_to", dataio::Node::MakeString(exp.forwardTarget));
		exports->Push(o);
	}
	root->Set("exports", exports);

	auto dependencies = dataio::Node::MakeArray();
	for (const BinaryDependency &d : binary.Dependencies()) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(d.name));
		o->Set("kind", dataio::Node::MakeString(d.kind));
		dependencies->Push(o);
	}
	root->Set("dependencies", dependencies);

	auto entities = dataio::Node::MakeArray();
	for (size_t i = 0; i < binary.Entities().size() && i < 20000; ++i) {
		const BinaryEntity &e = binary.Entities()[i];
		auto o = dataio::Node::MakeObject();
		o->Set("kind", dataio::Node::MakeString(e.kind));
		o->Set("name", dataio::Node::MakeString(e.name));
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", e.address)));
		o->Set("size", dataio::Node::MakeInt(int64_t(e.size)));
		o->Set("detail", dataio::Node::MakeString(e.detail));
		entities->Push(o);
	}
	root->Set("entities", entities);

	auto metadata = dataio::Node::MakeArray();
	for (const BinaryMetadata &m : binary.Metadata()) {
		auto o = dataio::Node::MakeObject();
		o->Set("group", dataio::Node::MakeString(m.group));
		o->Set("key", dataio::Node::MakeString(m.key));
		o->Set("value", dataio::Node::MakeString(m.value));
		metadata->Push(o);
	}
	root->Set("metadata", metadata);

	auto functions = dataio::Node::MakeArray();
	for (const AnalyzedFunction &f : analysis.functions) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(f.name));
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", f.address)));
		o->Set("size", dataio::Node::MakeInt(int64_t(f.size)));
		o->Set("kind", dataio::Node::MakeString(f.kind));
		o->Set("instruction_count", dataio::Node::MakeInt(int64_t(f.instructions.size())));
		auto calls = dataio::Node::MakeArray();
		for (size_t i = 0; i < f.calls.size() && i < 1000; ++i) {
			auto c = dataio::Node::MakeObject();
			c->Set("name", dataio::Node::MakeString(i < f.callNames.size() ? f.callNames[i] : std::string()));
			c->Set("address", dataio::Node::MakeString(std::format("0x{:x}", f.calls[i])));
			calls->Push(c);
		}
		o->Set("calls", calls);
		auto callers = dataio::Node::MakeArray();
		for (size_t i = 0; i < f.callers.size() && i < 1000; ++i) {
			auto c = dataio::Node::MakeObject();
			c->Set("name", dataio::Node::MakeString(i < f.callerNames.size() ? f.callerNames[i] : std::string()));
			c->Set("address", dataio::Node::MakeString(std::format("0x{:x}", f.callers[i])));
			callers->Push(c);
		}
		o->Set("callers", callers);
		auto refs = dataio::Node::MakeArray();
		for (const DataRef &r : f.dataRefs) {
			auto d = dataio::Node::MakeObject();
			d->Set("from", dataio::Node::MakeString(std::format("0x{:x}", r.from)));
			d->Set("target", dataio::Node::MakeString(std::format("0x{:x}", r.target)));
			d->Set("what", dataio::Node::MakeString(r.what));
			refs->Push(d);
		}
		o->Set("data_refs", refs);
		if (f.decompilable && !f.instructions.empty()) {
			Function fn;
			fn.name = f.name;
			fn.address = f.address;
			fn.instructions = f.instructions;
			o->Set("decompiled", dataio::Node::MakeString(std::string(LiftFunction(fn).View())));
		}
		functions->Push(o);
	}
	root->Set("functions", functions);

	auto strings = dataio::Node::MakeArray();
	for (size_t i = 0; i < analysis.strings.size() && i < 10000; ++i) {
		const StringRef &s = analysis.strings[i];
		auto o = dataio::Node::MakeObject();
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", s.address)));
		o->Set("offset", dataio::Node::MakeInt(int64_t(s.offset)));
		o->Set("section", dataio::Node::MakeString(s.section));
		o->Set("text", dataio::Node::MakeString(s.text));
		strings->Push(o);
	}
	root->Set("strings", strings);

	auto signatures = dataio::Node::MakeArray();
	for (const ByteSignatureMatch &m : analysis.signatures) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(m.name));
		o->Set("offset", dataio::Node::MakeString(std::format("0x{:x}", m.offset)));
		o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", m.address)));
		o->Set("description", dataio::Node::MakeString(m.description));
		signatures->Push(o);
	}
	root->Set("signatures", signatures);

	auto yara = dataio::Node::MakeArray();
	for (const YaraMatch &m : analysis.yara) {
		auto o = dataio::Node::MakeObject();
		o->Set("rule", dataio::Node::MakeString(m.rule));
		auto matches = dataio::Node::MakeArray();
		for (const YaraStringMatch &s : m.strings) {
			auto mo = dataio::Node::MakeObject();
			mo->Set("id", dataio::Node::MakeString(s.id));
			mo->Set("offset", dataio::Node::MakeString(std::format("0x{:x}", s.offset)));
			mo->Set("length", dataio::Node::MakeInt(int64_t(s.length)));
			matches->Push(mo);
		}
		o->Set("matches", matches);
		yara->Push(o);
	}
	root->Set("yara", yara);

	auto entropy = dataio::Node::MakeArray();
	for (const EntropyRegion &r : analysis.entropyRegions) {
		auto o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(r.name));
		o->Set("offset", dataio::Node::MakeString(std::format("0x{:x}", r.offset)));
		o->Set("size", dataio::Node::MakeInt(int64_t(r.size)));
		o->Set("entropy", dataio::Node::MakeFloat(r.entropy));
		entropy->Push(o);
	}
	root->Set("entropy_regions", entropy);

	if (project) {
		auto annotations = dataio::Node::MakeArray();
		for (const Annotation &a : project->annotations) {
			auto o = dataio::Node::MakeObject();
			o->Set("address", dataio::Node::MakeString(std::format("0x{:x}", a.address)));
			o->Set("name", dataio::Node::MakeString(a.name));
			o->Set("comment", dataio::Node::MakeString(a.comment));
			annotations->Push(o);
		}
		root->Set("annotations", annotations);
	}
	return JsonString(root, 2);
}

std::string BuildMarkdownReport(const Binary &binary, const BinaryAnalysis &analysis, const Project *project) {
	std::string out;
	out += "# Rapport REA — " + (binary.Path().empty() ? std::string("(mémoire)") : binary.Path()) + "\n\n";
	out += std::format("- **Format** : {} ({})\n", FormatName(binary.Format()), binary.FormatDetail());
	out += std::format("- **Architecture** : {} · {} bits · {}\n", binary.ArchNameString(), binary.Bits(), binary.LittleEndian() ? "petit-boutiste" : "grand-boutiste");
	out += std::format("- **Point d'entrée** : 0x{:x} · base 0x{:x} · taille {} octets\n", binary.EntryPoint(), binary.BaseAddress(), binary.Raw().size());
	out += std::format("- **Langage / outil** : {} · {}\n", analysis.identity.language, analysis.identity.toolchain.empty() ? "?" : analysis.identity.toolchain);
	out += std::format("- **Liaison** : {} · {}\n", binary.StaticLinked() ? "statique" : "dynamique", binary.Stripped() ? "stripé" : "symboles présents");
	out += std::format("- **Entropie** : {:.3f} bits/octet{}\n", analysis.entropy, analysis.highEntropy ? " (élevée)" : "");
	if (!analysis.packer.empty())
		out += std::format("- **Packer détecté** : {}\n", analysis.packer);
	out += "\n## Empreintes\n\n";
	out += std::format("- MD5 : `{}`\n- SHA-1 : `{}`\n- SHA-256 : `{}`\n- CRC32 : `{}`\n", binary.Hashes().md5, binary.Hashes().sha1, binary.Hashes().sha256, binary.Hashes().crc32);

	const SecurityReport &sec = binary.Security();
	out += "\n## Durcissement\n\n";
	out += std::format("| Protection | État |\n|---|---|\n| PIE/ASLR | {} |\n| NX/DEP | {} |\n| RELRO | {} |\n| Canari de pile | {} |\n| Fortification | {} |\n| CFG | {} |\n| Signature | {} {} |\n",
					   (sec.pie || sec.aslr) ? "oui" : "non", (sec.nx || sec.dep) ? "oui" : "non", sec.fullRelro ? "complet" : sec.relro ? "partiel" : "non", sec.stackCanary ? "oui" : "non",
					   sec.fortify ? "oui" : "non", sec.cfg ? "oui" : "non", sec.signedBinary ? "oui" : "non", sec.signer);
	if (!sec.buildId.empty())
		out += std::format("\n- Build ID : `{}`\n", sec.buildId);

	out += "\n## Sections\n\n| Nom | Adresse | Taille | Entropie | X |\n|---|---|---|---|---|\n";
	for (const BinarySection &s : binary.Sections())
		out += std::format("| {} | 0x{:x} | {} | {:.2f} | {} |\n", s.name, s.address, s.size, s.entropy, s.executable ? "X" : " ");
	if (!binary.Imports().empty()) {
		out += "\n## Imports (" + std::to_string(binary.Imports().size()) + ")\n\n";
		size_t n = 0;
		for (const BinaryImport &imp : binary.Imports()) {
			if (n++ >= 200) {
				out += "- …\n";
				break;
			}
			out += "- `" + imp.name + "`" + (imp.library.empty() ? "" : " (" + imp.library + ")") + "\n";
		}
	}
	if (!binary.Exports().empty()) {
		out += "\n## Exports (" + std::to_string(binary.Exports().size()) + ")\n\n";
		size_t n = 0;
		for (const BinaryExport &e : binary.Exports()) {
			if (n++ >= 200) {
				out += "- …\n";
				break;
			}
			out += std::format("- `{}` @ 0x{:x}{}\n", e.name, e.address, e.forwarded ? " → " + e.forwardTarget : "");
		}
	}
	if (!binary.Entities().empty()) {
		out += "\n## Entités (" + std::to_string(binary.Entities().size()) + ")\n\n";
		size_t n = 0;
		for (const BinaryEntity &e : binary.Entities()) {
			if (n++ >= 200) {
				out += "- …\n";
				break;
			}
			out += std::format("- **{}** `{}`{}\n", e.kind, e.name, e.detail.empty() ? std::string() : " — " + e.detail);
		}
	}
	if (!binary.Metadata().empty()) {
		out += "\n## Métadonnées\n\n";
		for (const BinaryMetadata &m : binary.Metadata())
			out += std::format("- `{}` / `{}` : {}\n", m.group, m.key, m.value);
	}
	if (!analysis.functions.empty()) {
		out += "\n## Fonctions (" + std::to_string(analysis.functions.size()) + ")\n\n";
		size_t n = 0;
		for (const AnalyzedFunction &f : analysis.functions) {
			if (n++ >= 200) {
				out += "- …\n";
				break;
			}
			out += std::format("- `{}` @ 0x{:x} ({} octets, {} instruction(s), {} appel(s), {} appelant(s))\n", f.name, f.address, f.size, f.instructions.size(), f.calls.size(),
							   f.callers.size());
		}
	}
	if (!analysis.signatures.empty()) {
		out += "\n## Signatures d'algorithmes\n\n";
		for (const ByteSignatureMatch &m : analysis.signatures)
			out += std::format("- {} @ 0x{:x} — {}\n", m.name, m.address, m.description);
	}
	if (!analysis.yara.empty()) {
		out += "\n## Règles YARA\n\n";
		for (const YaraMatch &m : analysis.yara)
			out += std::format("- **{}** ({} occurrence(s))\n", m.rule, m.strings.size());
	}
	if (!analysis.strings.empty()) {
		out += "\n## Chaînes (" + std::to_string(analysis.strings.size()) + ")\n\n```\n";
		size_t n = 0;
		for (const StringRef &s : analysis.strings) {
			if (n++ >= 300) {
				out += "…\n";
				break;
			}
			out += std::format("0x{:x}  {}\n", s.address, s.text);
		}
		out += "```\n";
	}
	if (project && !project->annotations.empty()) {
		out += "\n## Annotations\n\n";
		for (const Annotation &a : project->annotations)
			out += std::format("- 0x{:x} :{} {}\n", a.address, a.name.empty() ? "" : " `" + a.name + "`", a.comment);
	}
	return out;
}

Result<size_t, String> ExportReport(const Binary &binary, const BinaryAnalysis &analysis, const std::filesystem::path &path, std::string_view format, const Project *project) {
	std::string fmt(format);
	if (fmt.empty()) {
		const std::string ext = path.extension().string();
		fmt = ext == ".json" ? "json" : "md";
	}
	const std::string content = fmt == "json" ? BuildJsonReport(binary, analysis, project) : BuildMarkdownReport(binary, analysis, project);
	std::error_code ec;
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), ec);
	std::ofstream out(path, std::ios::binary);
	if (!out)
		return Err(String(std::format("impossible d'écrire « {} »", path.string())));
	out.write(content.data(), std::streamsize(content.size()));
	if (!out)
		return Err(String(std::format("écriture incomplète de « {} »", path.string())));
	return Ok(content.size());
}

} // namespace rea
