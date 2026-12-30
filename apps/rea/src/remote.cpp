// API JSON distante de REA pour les programmes, scripts et IA (via apps/pilot).
// Les textes de l'API sont en anglais : ils décrivent un protocole à des programmes.
#include "reaapp/app.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>

#include <remote/api.hpp>
#include <remote_ui/driver.hpp>

namespace reaapp {

using remote::Args;
using remote::Array;
using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::List;
using remote::Object;
using remote::Put;
using remote::Reply;
using remote::Strings;

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kSummary = "A reverse-engineering workbench: opens any compiled program (ELF, PE/.NET, Mach-O, WebAssembly, Java/JAR, DEX/APK, Python/Lua/Erlang bytecode, console ROM/firmware, archives), lists symbols, functions, entities, strings, imports/exports, hardening, entropy, algorithm signatures and YARA matches, decompiles x86-64 functions to C, exports reports and drives external tools (Ghidra, JADX, apktool, Frida, ADB).";

constexpr std::string_view kGuide = R"(# How REA works
- One analyzed file at a time. document.open loads an absolute path and runs every native analysis; app.state tells what is loaded.
- The format is detected from bytes: ELF 32/64, PE/.NET, Mach-O and universal binaries, WebAssembly, Java class/JAR, DEX/APK, Python/Lua/Erlang bytecode, console ROM/firmware, archives (ZIP, 7z, RAR, TAR, ISO…).
- Functions of stripped x86-64 binaries are discovered from the symbol table, exports, entry point, call targets and endbr64 prologues. function.get returns instructions, callers, data references and decompiled C when x86-64.
- Format-specific information lives in entities (classes, methods, fields, resources, imports, WASM exports, Android components), metadata (key/value per format), sections and segments.
- binary.info, functions.list, function.get, strings.list, imports.list, exports.list, entities.list, metadata.get, security.get, signatures.list, entropy.get are read-only and cheap. Use query / offset / limit to page.
- report.export writes a complete Markdown or JSON report. project.annotate renames or comments an address; project.save persists annotations to a JSON project file.
- tools.list shows Ghidra, JADX, apktool, Frida, ADB and other installed external tools (including those in re-tools); tools.run launches one on the loaded file or a given input. Long analyses need a larger timeout.
- Paths are absolute. report.export, project.save and tools.run refuse to overwrite unless overwrite=true.
- Prefer exact methods to ui gestures. The interface has no retained widget tree (ui.tree is mostly empty), but ui.screenshot captures the whole window and view.show / function.select update the visible view.

# Working method
1. app.state, then document.open if nothing is loaded.
2. binary.info, security.get, entities.list or functions.list to map the program.
3. function.get on interesting functions (decompiled + instructions), strings.list / metadata.get for clues.
4. signatures.list / entropy.get / tools.list for packers, algorithms and external capabilities.
5. Report findings with report.export; call tools.run for deep decompilation (Ghidra/JADX/apktool).
)";

std::string Hex(uint64_t value) { return std::format("0x{:x}", value); }

std::optional<uint64_t> ParseAddress(const Json &node) {
	if (!node || node->IsNone())
		return std::nullopt;
	if (node->IsInt())
		return node->AsInt() >= 0 ? std::optional<uint64_t>(uint64_t(node->AsInt())) : std::nullopt;
	if (node->IsFloat())
		return node->AsNumber() >= 0 ? std::optional<uint64_t>(uint64_t(node->AsNumber())) : std::nullopt;
	if (node->IsString()) {
		const std::string text(node->AsString().data(), node->AsString().size());
		const char *p = text.c_str();
		int base = 10;
		if (text.starts_with("0x") || text.starts_with("0X")) {
			base = 16;
			p += 2;
		}
		char *end = nullptr;
		const unsigned long long value = std::strtoull(p, &end, base);
		if (end != p && *end == '\0')
			return uint64_t(value);
	}
	return std::nullopt;
}

Json SecurityJson(const rea::SecurityReport &sec) {
	return Object({{"pie", sec.pie},
					{"nx", sec.nx || sec.dep},
					{"relro", sec.relro},
					{"full_relro", sec.fullRelro},
					{"stack_canary", sec.stackCanary},
					{"fortify", sec.fortify},
					{"aslr", sec.aslr || sec.pie},
					{"dep", sec.dep || sec.nx},
					{"cfg", sec.cfg},
					{"seh", sec.seh},
					{"signed", sec.signedBinary},
					{"signer", sec.signer},
					{"build_id", sec.buildId}});
}

Json FunctionSummaryJson(const rea::AnalyzedFunction &f, const rea::Project &project) {
	std::string display = f.name;
	if (const rea::Annotation *a = project.Find(f.address); a && !a->name.empty())
		display = a->name;
	return Object({{"name", f.name},
				   {"display_name", display},
				   {"address", Hex(f.address)},
				   {"size", f.size},
				   {"kind", f.kind},
				   {"instruction_count", f.instructions.size()},
				   {"call_count", f.calls.size()},
				   {"caller_count", f.callers.size()},
				   {"decompilable", f.decompilable}});
}

} // namespace

// Petit utilitaire local (évite d'exposer un formateur d'octets dans l'en-tête public).
std::string HexBytes(const std::vector<uint8_t> &bytes) {
	std::string out;
	out.reserve(bytes.size() * 2);
	for (uint8_t b : bytes)
		out += std::format("{:02x}", b);
	return out;
}

void ReaApp::SetupRemote() {
	m_service = std::make_unique<remote::AppService>(*this, "rea", std::string(kSummary));
	remote::Api &api = m_service->Methods();
	std::string guide(kGuide);
	guide += "\n";
	guide += remote::UiDriver::Guide();
	api.SetGuide(std::move(guide));
	RegisterRemoteMethods();
	api.onCall = [this](const remote::Method &m) {
		if (m.effect != remote::Effect::Change || m.name.starts_with("ui.") || m.name.starts_with("app."))
			return;
		m_remoteTouched = true;
	};
}

void ReaApp::RegisterRemoteMethods() {
	remote::Api &api = m_service->Methods();

	const auto stateJson = [this]() -> Json {
		const rea::Binary *bin = BinaryPtr();
		Json selected = nullptr;
		if (bin && m_selected >= 0 && size_t(m_selected) < m_analysis.functions.size())
			selected = FunctionSummaryJson(m_analysis.functions[size_t(m_selected)], m_project);
		Json out = Object({{"loaded", m_loaded},
						   {"path", m_path},
						   {"project_path", m_projectPath},
						   {"error", m_error},
						   {"info", m_info},
						   {"tool_message", m_toolMessage},
						   {"selected_function", selected},
						   {"remote", Object({{"active", RemoteActive()}, {"clients", RemoteClients()}})}});
		if (bin) {
			Put(out, "format", std::string(rea::FormatName(bin->Format())));
			Put(out, "format_detail", bin->FormatDetail());
			Put(out, "architecture", bin->ArchNameString());
			Put(out, "entry_point", Hex(bin->EntryPoint()));
			Put(out, "function_count", m_analysis.functions.size());
			Put(out, "string_count", m_analysis.strings.size());
			Put(out, "entity_count", bin->Entities().size());
		}
		return out;
	};

	const auto pathError = [](const std::string &path, ErrorCode code, std::string message) {
		return Error{code, std::move(message), Object({{"path", path}})};
	};

	// ── Application ─────────────────────────────────────────────────────────
	api.Read("app.state", "Current document: loaded, path, detected format/architecture, entry point, counts, selected function, error and remote status.", {}, [stateJson](const Args &) -> Reply { return stateJson(); });

	api.Read("app.actions",
			 "Lists notable actions and whether they are available (open, save, report export, external tools).", {},
			 [this](const Args &) -> Reply {
				 std::vector<Json> actions;
				 const auto add = [&](const char *id, const char *label, bool enabled) { actions.push_back(Object({{"id", id}, {"label", label}, {"enabled", enabled}})); };
				 add("document.open", "Open a compiled program", true);
				 add("document.reload", "Reload the current file", m_loaded);
				 add("report.export", "Export a Markdown or JSON analysis report", m_loaded);
				 add("project.save", "Save annotations to a JSON project", m_loaded);
				 add("tools.run", "Run Ghidra, JADX, apktool, Frida or ADB", m_loaded);
				 add("app.quit", "Quit REA", true);
				 Json out = Object();
				 Put(out, "actions", List(actions, [](const Json &j) { return j; }));
				 return out;
			 });

	api.Change("app.quit", "Quits REA. 'discard' is accepted for pilot compatibility.", {remote::Flag("discard", "Accepted for compatibility").Default(false)}, [this](const Args &) -> Reply {
		m_remoteQuit = 3;
		return Object({{"quitting", true}});
	});

	// ── Document ────────────────────────────────────────────────────────────
	api.Change("document.open", "Loads and analyzes a compiled program from an absolute path. Replaces the current document; annotations of the previous document are discarded.",
			   {remote::Text("path", "Absolute path of the file to analyze").Required()}, [this, stateJson, pathError](const Args &a) -> Reply {
				   const std::string path = a.Str("path");
				   std::error_code ec;
				   if (!fs::path(path).is_absolute())
					   return pathError(path, ErrorCode::InvalidParams, "path must be absolute");
				   if (!fs::is_regular_file(path, ec))
					   return pathError(path, ErrorCode::NotFound, "file not found");
				   if (!Load(path))
					   return Error{ErrorCode::Failed, m_error, stateJson()};
				   return stateJson();
			   });

	api.Change("document.reload", "Reloads the current file and re-runs all analyses, keeping annotations.", {}, [this, stateJson](const Args &) -> Reply {
		if (m_path.empty())
			return Error{ErrorCode::Refused, "no document is open"};
		if (!Load(m_path, true))
			return Error{ErrorCode::Failed, m_error, stateJson()};
		return stateJson();
	});

	api.Change("document.close", "Forgets the current document.", {}, [this, stateJson](const Args &) -> Reply {
		CloseDocument();
		return stateJson();
	});

	// ── Informations binaires ──────────────────────────────────────────────
	api.Read("binary.info", "Complete header facts: format, architecture, entry/base, hashes, entropy, packer, language/toolchain, security flags and counts.", {}, [this](const Args &) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		return Object({{"file", bin->Path()},
					   {"format", std::string(rea::FormatName(bin->Format()))},
					   {"format_detail", bin->FormatDetail()},
					   {"architecture", bin->ArchNameString()},
					   {"bits", int64_t(bin->Bits())},
					   {"little_endian", bin->LittleEndian()},
					   {"fat", bin->IsFat()},
					   {"entry_point", Hex(bin->EntryPoint())},
					   {"base_address", Hex(bin->BaseAddress())},
					   {"size", int64_t(bin->Raw().size())},
					   {"entropy", m_analysis.entropy},
					   {"high_entropy", m_analysis.highEntropy},
					   {"packer", m_analysis.packer},
					   {"stripped", bin->Stripped()},
					   {"static_linked", bin->StaticLinked()},
					   {"interpreter", bin->Interpreter()},
					   {"language", m_analysis.identity.language},
					   {"toolchain", m_analysis.identity.toolchain},
					   {"has_debug_info", m_analysis.hasDebugInfo},
					   {"hashes", Object({{"md5", bin->Hashes().md5}, {"sha1", bin->Hashes().sha1}, {"sha256", bin->Hashes().sha256}, {"crc32", bin->Hashes().crc32}})},
					   {"security", SecurityJson(bin->Security())},
					   {"counts", Object({{"sections", int64_t(bin->Sections().size())},
										  {"segments", int64_t(bin->Segments().size())},
										  {"symbols", int64_t(bin->Symbols().size())},
										  {"functions", int64_t(m_analysis.functions.size())},
										  {"strings", int64_t(m_analysis.strings.size())},
										  {"imports", int64_t(bin->Imports().size())},
										  {"exports", int64_t(bin->Exports().size())},
										  {"dependencies", int64_t(bin->Dependencies().size())},
										  {"entities", int64_t(bin->Entities().size())},
										  {"metadata", int64_t(bin->Metadata().size())}})}});
	});

	api.Read("security.get", "Hardening report (PIE/ASLR, NX/DEP, RELRO, canary, fortify, CFG, SEH, signature, build-id).", {}, [this](const Args &) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		return SecurityJson(bin->Security());
	});

	api.Read("sections.list", "Sections with address, file offset, size, flags and Shannon entropy.",
			 {remote::Int("offset", "Start index").AtLeast(0).Default(0), remote::Int("limit", "Maximum items").Between(1, 5000).Default(500)}, [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
				 const auto &secs = bin->Sections();
				 Json items = Array();
				 for (size_t i = offset; i < secs.size() && i - offset < limit; ++i) {
					 const rea::BinarySection &s = secs[i];
					 items->Push(Object({{"name", s.name},
										 {"address", Hex(s.address)},
										 {"offset", int64_t(s.offset)},
										 {"size", int64_t(s.size)},
										 {"file_size", int64_t(s.fileSize)},
										 {"executable", s.executable},
										 {"writable", s.writable},
										 {"readable", s.readable},
										 {"entropy", s.entropy}}));
				 }
				 return Object({{"total", secs.size()}, {"offset", offset}, {"items", items}});
			 });

	api.Read("segments.list", "Program segments/memory ranges.", {}, [this](const Args &) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		return Object({{"items", List(bin->Segments(), [](const rea::BinarySegment &s) {
							return Object({{"name", s.name},
										   {"type", int64_t(s.type)},
										   {"vaddr", Hex(s.vaddr)},
										   {"offset", int64_t(s.offset)},
										   {"filesz", int64_t(s.filesz)},
										   {"memsz", int64_t(s.memsz)},
										   {"readable", s.readable},
										   {"writable", s.writable},
										   {"executable", s.executable}});
						})}});
	});

	api.Read("symbols.list", "Symbols table (functions, objects, imports, exports). Filter with 'query' and 'kind'.",
			 {remote::Text("query", "Substring of the symbol name (case ignored)"), remote::Text("kind", "all, functions, objects, imports or exports").OneOf({"all", "functions", "objects", "imports", "exports"}).Default("all"),
			  remote::Int("offset", "Start index").AtLeast(0).Default(0), remote::Int("limit", "Maximum items").Between(1, 5000).Default(500)}, [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const std::string query = a.Str("query"), kind = a.Str("kind", "all");
				 const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
				 std::vector<const rea::BinarySymbol *> filtered;
				 for (const rea::BinarySymbol &s : bin->Symbols()) {
					 if (kind == "functions" && !s.isFunction) continue;
					 if (kind == "objects" && !s.isObject) continue;
					 if (kind == "imports" && !s.isImported) continue;
					 if (kind == "exports" && !s.isExported) continue;
					 if (!query.empty()) {
						 std::string lower = s.name;
						 for (char &c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
						 std::string q = query;
						 for (char &c : q) c = char(std::tolower(static_cast<unsigned char>(c)));
						 if (lower.find(q) == std::string::npos) continue;
					 }
					 filtered.push_back(&s);
				 }
				 Json items = Array();
				 for (size_t i = offset; i < filtered.size() && i - offset < limit; ++i) {
					 const rea::BinarySymbol &s = *filtered[i];
					 items->Push(Object({{"name", s.name}, {"address", Hex(s.address)}, {"size", int64_t(s.size)}, {"function", s.isFunction}, {"object", s.isObject}, {"imported", s.isImported}, {"exported", s.isExported}}));
				 }
				 return Object({{"total", filtered.size()}, {"offset", offset}, {"items", items}});
			 });

	api.Read("functions.list", "Analyzed functions with address, size, kind, instruction/call/caller counts. Page with offset/limit, filter with query.",
			 {remote::Text("query", "Substring of the function name (case ignored)"), remote::Int("offset", "Start index").AtLeast(0).Default(0), remote::Int("limit", "Maximum items").Between(1, 2000).Default(200)},
			 [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 std::string q = a.Str("query");
				 for (char &c : q) c = char(std::tolower(static_cast<unsigned char>(c)));
				 const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
				 std::vector<Json> filtered;
				 for (const rea::AnalyzedFunction &f : m_analysis.functions) {
					 if (!q.empty()) {
						 std::string lower = f.name;
						 for (char &c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
						 if (lower.find(q) == std::string::npos) continue;
					 }
					 filtered.push_back(FunctionSummaryJson(f, m_project));
				 }
				 Json items = Array();
				 for (size_t i = offset; i < filtered.size() && i - offset < limit; ++i)
					 items->Push(filtered[i]);
				 return Object({{"total", filtered.size()}, {"offset", offset}, {"items", items}});
			 });

	api.Read("function.get", "One function in detail: summary, disassembly instructions, callers, calls, data references and decompiled C when x86-64. Select by 'name' or 'address'.",
			 {remote::Text("name", "Function name (symbol or renamed display name)"), remote::Anything("address", "Function address (hex string or integer)"),
			  remote::Flag("decompile", "Include decompiled C when available").Default(true), remote::Int("max_instructions", "Instruction limit").Between(1, 5000).Default(1000)},
			 [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 int found = -1;
				 if (a.Has("address")) {
					 const auto addr = ParseAddress(a.Node("address"));
					 if (!addr)
						 return Error{ErrorCode::InvalidParams, "address must be a hex string like 0x401000 or an integer"};
					 for (size_t i = 0; i < m_analysis.functions.size(); ++i)
						 if (m_analysis.functions[i].address == *addr) {
							 found = int(i);
							 break;
						 }
					 if (found < 0)
						 for (size_t i = 0; i < m_analysis.functions.size(); ++i) {
							 const rea::AnalyzedFunction &f = m_analysis.functions[i];
							 if (*addr >= f.address && *addr < f.address + std::max<uint64_t>(f.size, 1)) {
								 found = int(i);
								 break;
							 }
						 }
				 } else if (a.Has("name")) {
					 const std::string name = a.Str("name");
					 for (size_t i = 0; i < m_analysis.functions.size(); ++i)
						 if (m_analysis.functions[i].name == name || DisplayName(m_analysis.functions[i]) == name) {
							 found = int(i);
							 break;
						 }
				 } else {
					 return Error{ErrorCode::InvalidParams, "give 'name' or 'address'"};
				 }
				 if (found < 0) {
					 std::vector<std::string> names;
					 for (const rea::AnalyzedFunction &f : m_analysis.functions) {
						 names.push_back(f.name);
						 if (names.size() >= 5000)
							 break;
					 }
					 return Error{ErrorCode::NotFound, "no function matches", Object({{"closest", Strings(remote::Closest(a.Str("name"), names))}})};
				 }
				 const rea::AnalyzedFunction &f = m_analysis.functions[size_t(found)];
				 Json out = FunctionSummaryJson(f, m_project);
				 if (const rea::Annotation *ann = m_project.Find(f.address)) {
					 Put(out, "annotation", Object({{"name", ann->name}, {"comment", ann->comment}}));
				 }
				 const size_t maxInsns = size_t(a.Int("max_instructions"));
				 Json insns = Array();
				 for (size_t i = 0; i < f.instructions.size() && i < maxInsns; ++i) {
					 const rea::Instruction &insn = f.instructions[i];
					 insns->Push(Object({{"address", Hex(insn.address)},
										 {"size", insn.length},
										 {"bytes", HexBytes(insn.bytes)},
										 {"mnemonic", insn.mnemonic},
										 {"operands", insn.operands},
										 {"call", insn.isCall},
										 {"branch", insn.isBranch},
										 {"conditional", insn.isConditional},
										 {"ret", insn.isReturn},
										 {"target", insn.hasTarget ? Hex(insn.target) : std::string()}}));
				 }
				 Put(out, "instructions", insns);
				 Put(out, "total_instructions", f.instructions.size());
				 Json calls = Array(), callers = Array();
				 for (size_t i = 0; i < f.calls.size(); ++i)
					 calls->Push(Object({{"name", i < f.callNames.size() ? f.callNames[i] : std::string()}, {"address", Hex(f.calls[i])}}));
				 for (size_t i = 0; i < f.callers.size(); ++i)
					 callers->Push(Object({{"name", i < f.callerNames.size() ? f.callerNames[i] : std::string()}, {"address", Hex(f.callers[i])}}));
				 Put(out, "calls", calls);
				 Put(out, "callers", callers);
				 Put(out, "data_refs", List(f.dataRefs, [](const rea::DataRef &r) { return Object({{"from", Hex(r.from)}, {"target", Hex(r.target)}, {"what", r.what}}); }));
				 if (a.Bool("decompile", true) && f.decompilable && !f.instructions.empty()) {
					 rea::Function fn;
					 fn.name = DisplayName(f);
					 fn.address = f.address;
					 fn.instructions = f.instructions;
					 Put(out, "decompiled", std::string(rea::LiftFunction(fn).View()));
				 } else if (!f.decompilable) {
					 Put(out, "decompiled", remote::Value(nullptr));
				 }
				 return out;
			 });

	api.Change("function.select", "Selects a function (by name or address) in the interface and opens the Code tab.",
			   {remote::Text("name", "Function name"), remote::Anything("address", "Function address")}, [this, stateJson](const Args &a) -> Reply {
				   bool ok = false;
				   if (a.Has("address")) {
					   const auto addr = ParseAddress(a.Node("address"));
					   if (!addr)
						   return Error{ErrorCode::InvalidParams, "address must be a hex string or integer"};
					   ok = SelectFunction(*addr);
				   } else if (a.Has("name")) {
					   ok = SelectFunctionByName(a.Str("name"));
				   } else {
					   return Error{ErrorCode::InvalidParams, "give 'name' or 'address'"};
				   }
				   if (!ok)
					   return Error{ErrorCode::NotFound, "no such function"};
				   return stateJson();
			   });

	api.Read("disassemble", "Disassembles raw bytes at a virtual address with the binary architecture or an explicit one.",
			 {remote::Anything("address", "Virtual address to start from (hex string or integer)").Required(), remote::Int("size", "Maximum bytes to decode").Between(1, 4096).Default(64),
			  remote::Text("arch", "Optional architecture override (x86_64, x86, arm, thumb, aarch64, mips32, riscv32, riscv64)")},
			 [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const auto addr = ParseAddress(a.Node("address"));
				 if (!addr)
					 return Error{ErrorCode::InvalidParams, "address must be a hex string or integer"};
				 rea::Arch arch = bin->Architecture() != rea::Arch::Unknown ? bin->Architecture() : rea::Arch::X86_64;
				 if (a.Has("arch")) {
					 const auto parsed = rea::ArchFromName(a.Str("arch"));
					 if (!parsed)
						 return Error{ErrorCode::InvalidParams, "unknown architecture"};
					 arch = *parsed;
				 }
				 uint64_t off = 0;
				 if (!bin->AddressToOffset(*addr, off)) {
					 if (bin->Format() == rea::BinaryFormat::Raw && *addr >= bin->BaseAddress() && *addr - bin->BaseAddress() < bin->Raw().size())
						 off = *addr - bin->BaseAddress();
					 else
						 return Error{ErrorCode::NotFound, "address is not mapped in the file"};
				 }
				 const size_t size = std::min<size_t>(size_t(a.Int("size")), bin->Raw().size() - size_t(std::min<uint64_t>(off, bin->Raw().size())));
				 const std::string_view bytes = bin->BytesAt(off, size);
				 std::vector<rea::Line> lines;
				 size_t cursor = 0;
				 while (cursor < bytes.size()) {
					 std::string_view chunk = bytes.substr(cursor);
					 auto res = rea::Decode(reinterpret_cast<const uint8_t *>(chunk.data()), chunk.size(), *addr + cursor, arch);
					 if (res.IsError())
						 break;
					 lines.push_back(std::move(res.Value()));
					 if (lines.back().size == 0)
						 break;
					 cursor += lines.back().size;
				 }
				 return Object({{"address", Hex(*addr)}, {"architecture", std::string(rea::ArchName(arch))}, {"lines", List(lines, [](const rea::Line &l) {
						 return Object({{"address", Hex(l.address)}, {"size", l.size}, {"mnemonic", l.mnemonic}, {"operands", l.operands}});
					 })}});
			 });

	api.Read("strings.list", "Extracted ASCII strings with section, address and offset. Filter with query; page with offset/limit.",
			 {remote::Text("query", "Substring to search (case ignored)"), remote::Int("min_length", "Minimum string length").Between(1, 128).Default(4),
			  remote::Int("offset", "Start index").AtLeast(0).Default(0), remote::Int("limit", "Maximum items").Between(1, 2000).Default(200)}, [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const size_t minLen = size_t(a.Int("min_length", 4));
				 const std::vector<rea::StringRef> extracted = minLen == 4 ? m_analysis.strings : bin->Strings(minLen);
				 std::string q = a.Str("query");
				 for (char &c : q) c = char(std::tolower(static_cast<unsigned char>(c)));
				 const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
				 Json items = Array();
				 size_t total = 0;
				 for (const rea::StringRef &s : extracted) {
					 if (!q.empty()) {
						 std::string lower = s.text;
						 for (char &c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
						 if (lower.find(q) == std::string::npos) continue;
					 }
					 if (total >= offset && total - offset < limit)
						 items->Push(Object({{"text", s.text}, {"section", s.section}, {"address", Hex(s.address)}, {"offset", int64_t(s.offset)}}));
					 ++total;
				 }
				 return Object({{"total", total}, {"offset", offset}, {"items", items}});
			 });

	api.Read("imports.list", "Imported symbols/functions with library when known.", {remote::Int("limit", "Maximum items").Between(1, 5000).Default(500), remote::Int("offset", "Start index").AtLeast(0).Default(0)}, [this](const Args &a) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		const auto &imports = bin->Imports();
		const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
		Json items = Array();
		for (size_t i = offset; i < imports.size() && i - offset < limit; ++i)
			items->Push(Object({{"name", imports[i].name}, {"library", imports[i].library}, {"address", Hex(imports[i].address)}, {"by_ordinal", imports[i].byOrdinal}, {"ordinal", int64_t(imports[i].ordinal)}}));
		return Object({{"total", imports.size()}, {"items", items}});
	});

	api.Read("exports.list", "Exported symbols/functions with address, ordinal and forward targets.", {remote::Int("limit", "Maximum items").Between(1, 5000).Default(500), remote::Int("offset", "Start index").AtLeast(0).Default(0)}, [this](const Args &a) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		const auto &exports = bin->Exports();
		const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
		Json items = Array();
		for (size_t i = offset; i < exports.size() && i - offset < limit; ++i)
			items->Push(Object({{"name", exports[i].name}, {"address", Hex(exports[i].address)}, {"ordinal", int64_t(exports[i].ordinal)}, {"forwarded", exports[i].forwarded}, {"forward_target", exports[i].forwardTarget}}));
		return Object({{"total", exports.size()}, {"items", items}});
	});

	api.Read("dependencies.list", "Declared dependencies: shared libraries, .NET assemblies, P/Invoke libraries, WASM imports.", {}, [this](const Args &) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		return Object({{"items", List(bin->Dependencies(), [](const rea::BinaryDependency &d) { return Object({{"name", d.name}, {"kind", d.kind}}); })}});
	});

	api.Read("entities.list", "Format-specific entities: classes, methods, fields, resources, components, WASM functions/exports, archive files, Android permissions…",
			 {remote::Text("kind", "Only this entity kind (e.g. class, method, field, resource, permission, file, function)"), remote::Text("query", "Substring of kind/name/detail"),
			  remote::Int("offset", "Start index").AtLeast(0).Default(0), remote::Int("limit", "Maximum items").Between(1, 5000).Default(500)}, [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const std::string kind = a.Str("kind");
				 std::string q = a.Str("query");
				 for (char &c : q) c = char(std::tolower(static_cast<unsigned char>(c)));
				 const size_t offset = size_t(a.Int("offset")), limit = size_t(a.Int("limit"));
				 Json items = Array();
				 size_t total = 0;
				 for (const rea::BinaryEntity &e : bin->Entities()) {
					 if (!kind.empty() && e.kind != kind)
						 continue;
					 if (!q.empty()) {
						 std::string hay = e.kind + " " + e.name + " " + e.detail;
						 for (char &c : hay) c = char(std::tolower(static_cast<unsigned char>(c)));
						 if (hay.find(q) == std::string::npos)
							 continue;
					 }
					 if (total >= offset && total - offset < limit)
						 items->Push(Object({{"kind", e.kind}, {"name", e.name}, {"address", Hex(e.address)}, {"size", int64_t(e.size)}, {"detail", e.detail}}));
					 ++total;
				 }
				 return Object({{"total", total}, {"offset", offset}, {"items", items}});
			 });

	api.Read("metadata.get", "Format metadata as key/value entries grouped by domain (elf, pe, dotnet, macho, wasm, apk, dex, java, pyc, beam, firmware, archive…).",
			 {remote::Text("group", "Only this group")}, [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const std::string group = a.Str("group");
				 std::vector<const rea::BinaryMetadata *> entries;
				 for (const rea::BinaryMetadata &m : bin->Metadata())
					 if (group.empty() || m.group == group)
						 entries.push_back(&m);
				 return Object({{"items", List(entries, [](const rea::BinaryMetadata *m) { return Object({{"group", m->group}, {"key", m->key}, {"value", m->value}}); })}});
			 });

	api.Read("signatures.list", "Algorithm byte signatures and YARA-lite rule matches.", {}, [this](const Args &) -> Reply {
		const rea::Binary *bin = BinaryPtr();
		if (!bin)
			return Error{ErrorCode::Refused, "no document is open"};
		return Object({{"signatures", List(m_analysis.signatures, [](const rea::ByteSignatureMatch &m) {
							return Object({{"name", m.name}, {"offset", Hex(m.offset)}, {"address", Hex(m.address)}, {"description", m.description}});
						})},
					   {"yara", List(m_analysis.yara, [](const rea::YaraMatch &m) {
							return Object({{"rule", m.rule}, {"tags", Strings(m.tags)}, {"match_count", m.strings.size()}, {"strings", List(m.strings, [](const rea::YaraStringMatch &s) {
													 return Object({{"id", s.id}, {"offset", Hex(s.offset)}, {"length", int64_t(s.length)}});
												 })}});
						})}});
	});

	api.Read("entropy.get", "Overall Shannon entropy and per-section or per-block entropy regions.", {}, [this](const Args &) -> Reply {
		if (!m_binary)
			return Error{ErrorCode::Refused, "no document is open"};
		return Object({{"overall", m_analysis.entropy},
					   {"high_entropy", m_analysis.highEntropy},
					   {"regions", List(m_analysis.entropyRegions, [](const rea::EntropyRegion &r) {
							return Object({{"name", r.name}, {"offset", Hex(r.offset)}, {"size", int64_t(r.size)}, {"entropy", r.entropy}, {"executable", r.executable}});
						})}});
	});

	api.Read("yara.scan", "Matches caller-supplied YARA-lite rules (text and hex patterns with wildcards, any/all/N of them, and/or/not) against the loaded file.",
			 {remote::Text("rules", "YARA-lite rule text").Required(), remote::Int("max_matches", "Occurrences retained per pattern").Between(1, 1000).Default(100)}, [this](const Args &a) -> Reply {
				 const rea::Binary *bin = BinaryPtr();
				 if (!bin)
					 return Error{ErrorCode::Refused, "no document is open"};
				 const std::string text = a.Str("rules");
				 auto parsed = rea::ParseYaraRules(text);
				 if (parsed.IsError())
					 return Error{ErrorCode::InvalidParams, std::string(parsed.Error().View())};
				 const auto matches = rea::MatchYaraRules(*bin, parsed.Value(), size_t(a.Int("max_matches", 100)));
				 return Object({{"rules_loaded", parsed.Value().size()}, {"matches", List(matches, [](const rea::YaraMatch &m) {
							return Object({{"rule", m.rule}, {"match_count", m.strings.size()}, {"strings", List(m.strings, [](const rea::YaraStringMatch &s) {
													 return Object({{"id", s.id}, {"offset", Hex(s.offset)}, {"length", int64_t(s.length)}});
												 })}});
						})}});
			 });

	// ── Projet / annotations ───────────────────────────────────────────────
	api.Read("project.annotations", "User annotations (renames and comments) of the current project.", {}, [this](const Args &) -> Reply {
		return Object({{"project_path", m_projectPath},
					   {"items", List(m_project.annotations, [](const rea::Annotation &a) { return Object({{"address", Hex(a.address)}, {"name", a.name}, {"comment", a.comment}}); })}});
	});

	api.Change("project.annotate", "Renames or comments the address of a function/symbol in memory. Call project.save to persist.",
			   {remote::Anything("address", "Address to annotate (hex string or integer)").Required(), remote::Text("name", "New function name"), remote::Text("comment", "Comment attached to the address")}, [this](const Args &a) -> Reply {
				   if (!m_binary)
					   return Error{ErrorCode::Refused, "no document is open"};
				   const auto addr = ParseAddress(a.Node("address"));
				   if (!addr)
					   return Error{ErrorCode::InvalidParams, "address must be a hex string or integer"};
				   const bool hasName = a.Has("name"), hasComment = a.Has("comment");
				   if (!hasName && !hasComment)
					   return Error{ErrorCode::InvalidParams, "give 'name' and/or 'comment'"};
				   if (hasName)
					   m_project.Rename(*addr, a.Str("name"));
				   if (hasComment)
					   m_project.Comment(*addr, a.Str("comment"));
				   m_remoteTouched = true;
				   const rea::Annotation *ann = m_project.Find(*addr);
				   return Object({{"address", Hex(*addr)}, {"name", ann ? ann->name : std::string()}, {"comment", ann ? ann->comment : std::string()}});
			   });

	api.Change("project.save", "Saves the project (binary path, architecture, annotations) to a JSON file. Absolute path; refuses to overwrite unless overwrite=true.",
			   {remote::Text("path", "Absolute path of the .json project file").Required(), remote::Flag("overwrite", "Replace an existing file").Default(false)}, [this](const Args &a) -> Reply {
				   const fs::path path = a.Str("path");
				   if (const auto problem = remote::CheckOutputPath(path, a.Bool("overwrite")))
					   return *problem;
				   m_project.binaryPath = m_path;
				   if (!m_project.Save(path))
					   return Error{ErrorCode::Failed, "could not write the project file"};
				   SetProjectPath(path.string());
				   return Object({{"path", path.string()}, {"annotations", m_project.annotations.size()}});
			   });

	api.Change("project.open", "Opens a JSON project file and loads its binary if present.", {remote::Text("path", "Absolute path of the project file").Required()}, [this, stateJson](const Args &a) -> Reply {
		const fs::path path = a.Str("path");
		std::error_code ec;
		if (!path.is_absolute())
			return Error{ErrorCode::InvalidParams, "path must be absolute"};
		if (!fs::is_regular_file(path, ec))
			return Error{ErrorCode::NotFound, "project file not found"};
		OpenProject(path.string());
		if (!m_loaded && !m_project.binaryPath.empty())
			return Error{ErrorCode::Failed, m_error, stateJson()};
		return stateJson();
	});

	// ── Rapports ───────────────────────────────────────────────────────────
	api.Change("report.export", "Writes the complete analysis report (Markdown or JSON) to an absolute path. Refuses to overwrite unless overwrite=true.",
			   {remote::Text("path", "Absolute output path").Required(), remote::Text("format", "md or json (default: from extension)").OneOf({"md", "json"}),
				remote::Flag("overwrite", "Replace an existing file").Default(false)}, [this](const Args &a) -> Reply {
				   if (!m_binary)
					   return Error{ErrorCode::Refused, "no document is open"};
				   const fs::path path = a.Str("path");
				   if (const auto problem = remote::CheckOutputPath(path, a.Bool("overwrite")))
					   return *problem;
				   const std::string format = a.Has("format") ? a.Str("format") : (path.extension() == ".json" ? "json" : "md");
				   const auto written = rea::ExportReport(*m_binary, m_analysis, path, format, &m_project);
				   if (written.IsError())
					   return Error{ErrorCode::Failed, std::string(written.Error().View())};
				   return Object({{"path", path.string()}, {"format", format}, {"bytes", int64_t(written.Value())}});
			   });

	// ── Outils externes ────────────────────────────────────────────────────
	api.Read("tools.list", "Installed external reverse-engineering tools (Ghidra headless, JADX, apktool, Frida, ADB, objdump, readelf, rizin, dotnet, il2cppdumper…).", {}, [this](const Args &) -> Reply {
		return Object({{"items", List(m_tools, [](const rea::ExternalTool &t) {
							return Object({{"id", t.id}, {"name", t.name}, {"category", t.category}, {"available", t.available}, {"path", t.path}, {"version", t.version}, {"role", t.role}});
						})}});
	});

	api.Change("tools.run",
			   "Runs an external tool on the loaded file or 'input': jadx (APK/DEX/JAR -> folder), apktool (APK -> folder), ghidra (decompile all -> output file), frida (trace), adb (devices). Absolute paths; long tools may take minutes (use timeout).",
			   {remote::Text("tool", "Tool to run").OneOf({"jadx", "apktool", "ghidra", "frida", "adb"}).Required(), remote::Text("input", "Absolute input file (default: loaded file)"),
				remote::Text("output", "Absolute output folder for jadx/apktool, output file for ghidra/frida (ignored by adb)"), remote::Flag("overwrite", "Allow an existing output folder/file").Default(false),
				remote::Int("timeout", "Longest run in seconds").Between(1, 3600).Default(600)}, [this, pathError](const Args &a) -> Reply {
				   const std::string tool = a.Str("tool");
				   const std::string inputText = a.Has("input") ? a.Str("input") : m_path;
				   const fs::path input = inputText;
				   std::error_code ec;
				   if (inputText.empty())
					   return Error{ErrorCode::InvalidParams, "give 'input' or open a document first"};
				   if (!input.is_absolute())
					   return pathError(inputText, ErrorCode::InvalidParams, "input path must be absolute");
				   if (!fs::is_regular_file(input, ec))
					   return pathError(inputText, ErrorCode::NotFound, "input file not found");
				   const int timeoutMs = int(std::min<int64_t>(a.Int("timeout", 600), 3600) * 1000);
				   const bool overwrite = a.Bool("overwrite");
				   if (tool == "adb") {
					   const rea::ToolCommand cmd = rea::BuildAdbDevicesCommand();
					   rea::ProcessResult result = rea::RunProcess(cmd.arguments, {}, timeoutMs);
					   if (!result.started)
						   return Error{ErrorCode::Failed, "could not start adb"};
					   if (result.timedOut)
						   return Error{ErrorCode::Timeout, "adb timed out"};
					   return Object({{"tool", tool}, {"exit_code", result.exitCode}, {"stdout", result.stdoutText.substr(0, 8000)}, {"stderr", result.stderrText.substr(0, 4000)}, {"timed_out", result.timedOut}});
				   }
				   const std::string outputText = a.Str("output");
				   if (outputText.empty())
					   return Error{ErrorCode::InvalidParams, "give an absolute 'output' path for " + tool};
				   const fs::path output = outputText;
				   if (!output.is_absolute())
					   return pathError(outputText, ErrorCode::InvalidParams, "output path must be absolute");
				   if (tool == "jadx" || tool == "apktool") {
					   if (fs::exists(output, ec)) {
						   if (!fs::is_directory(output, ec))
							   return pathError(outputText, ErrorCode::InvalidParams, "output must be a folder");
						   if (!overwrite && !fs::is_empty(output, ec))
							   return pathError(outputText, ErrorCode::Refused, "output folder is not empty; pass overwrite=true");
					   }
					   fs::create_directories(output, ec);
					   if (ec)
						   return pathError(outputText, ErrorCode::Failed, "cannot create output folder");
					   auto result = tool == "jadx" ? rea::DecompileWithJadx(input, output, timeoutMs) : rea::DecodeApkWithApktool(input, output, timeoutMs);
					   if (result.IsError())
						   return Error{ErrorCode::Failed, std::string(result.Error().View())};
					   return Object({{"tool", tool}, {"input", input.string()}, {"output", output.string()}, {"exit_code", result.Value().exitCode}, {"stdout", result.Value().stdoutText.substr(0, 4000)}, {"stderr", result.Value().stderrText.substr(0, 4000)}});
				   }
				   if (const auto problem = remote::CheckOutputPath(output, overwrite))
					   return *problem;
				   if (tool == "ghidra") {
					   const fs::path workDir = output.string() + ".work";
					   auto result = rea::DecompileWithGhidra(input, workDir, output, timeoutMs);
					   if (result.IsError())
						   return Error{ErrorCode::Failed, std::string(result.Error().View())};
					   return Object({{"tool", tool}, {"input", input.string()}, {"output", output.string()}, {"work_dir", workDir.string()}, {"exit_code", result.Value().exitCode}, {"stderr", result.Value().stderrText.substr(0, 4000)}});
				   }
				   // frida
				   const rea::ToolCommand cmd = rea::BuildFridaTraceCommand(input, output);
				   rea::ProcessResult result = rea::RunProcess(cmd.arguments, {}, timeoutMs);
				   if (!result.started)
					   return Error{ErrorCode::Failed, "could not start frida-trace"};
				   if (result.timedOut)
					   return Error{ErrorCode::Timeout, "frida-trace timed out"};
				   return Object({{"tool", tool}, {"input", input.string()}, {"output", output.string()}, {"exit_code", result.exitCode}, {"stdout", result.stdoutText.substr(0, 4000)}, {"stderr", result.stderrText.substr(0, 4000)}});
			   });

	// ── Interface ──────────────────────────────────────────────────────────
	const std::vector<std::string> tabs = {"symbols", "sections", "code", "entites", "entropie", "apercu", "graphe", "appels", "references", "metadonnees", "externes", "chaines", "octets", "securite", "signatures", "outils", "entete"};
	api.Change("view.show", "Brings a dock tab to the front: symbols, sections, code, entites, entropie, apercu, graphe, appels, references, metadonnees, externes, chaines, octets, securite, signatures, outils or entete.",
			   {remote::Text("tab", "Tab identifier").OneOf(tabs).Required()}, [this](const Args &a) -> Reply {
				   const std::string tab = a.Str("tab");
				   if (!ShowTab(tab))
					   return Error{ErrorCode::NotFound, "unknown tab"};
				   return Object({{"tab", tab}, {"shown", true}});
			   });
}

} // namespace reaapp
