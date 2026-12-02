// Exécution des commandes scriptx : fichiers, commandes, projets, modules, console.
#include "scriptx/runner.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <sstream>

#include "scriptx/project.hpp"

namespace scriptx {

namespace fs = std::filesystem;

namespace {

/// Interpréteur en cours d'exécution (cible de Ctrl+C), nul entre deux exécutions.
std::atomic<script::Interpreter *> g_active{nullptr};

struct ActiveScope {
	explicit ActiveScope(script::Interpreter &vm) { g_active.store(&vm); }
	~ActiveScope() { g_active.store(nullptr); }
	ActiveScope(const ActiveScope &) = delete;
	ActiveScope &operator=(const ActiveScope &) = delete;
};

constexpr int kExitInterrupted = 130; // convention des shells : 128 + SIGINT

Result<std::string, std::string> ReadFile(const fs::path &path) {
	std::error_code ec;
	if (fs::is_directory(path, ec))
		return Err(std::format("{} est un dossier", path.string()));
	std::ifstream f(path, std::ios::binary);
	if (!f)
		return Err(std::format("fichier introuvable : {}", path.string()));
	std::ostringstream ss;
	ss << f.rdbuf();
	return Ok(std::move(ss).str());
}

/// Ligne `line` (1 = première) de `source`.
std::string_view LineOf(std::string_view source, int line) {
	size_t start = 0;
	for (int l = 1; l < line; ++l) {
		const size_t nl = source.find('\n', start);
		if (nl == std::string_view::npos)
			return {};
		start = nl + 1;
	}
	const size_t end = source.find('\n', start);
	return source.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
}

/// Dossiers listés dans SCRIPTX_PATH (séparés par « : », comme PYTHONPATH).
std::vector<fs::path> EnvironmentPaths() {
	std::vector<fs::path> out;
	const char *env = std::getenv("SCRIPTX_PATH");
	if (!env)
		return out;
	std::string_view rest(env);
	while (!rest.empty()) {
		const size_t sep = rest.find(':');
		if (const std::string_view p = rest.substr(0, sep); !p.empty())
			out.emplace_back(p);
		rest = sep == std::string_view::npos ? std::string_view() : rest.substr(sep + 1);
	}
	return out;
}

/// Représentation d'un résultat dans la console : les chaînes entre guillemets.
std::string Repr(const script::Value &v) {
	if (!v.IsString())
		return v.ToString();
	std::string out = "\"";
	for (const char c : v.AsString()) {
		switch (c) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\t': out += "\\t"; break;
		default: out += c; break;
		}
	}
	return out + "\"";
}

std::string_view Trim(std::string_view s) {
	while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
		s.remove_prefix(1);
	while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
		s.remove_suffix(1);
	return s;
}

constexpr std::string_view kReplHelp = R"(Commandes de la console :
  :help                 cette aide
  :quit                 quitte (aussi Ctrl+D)
  :modules              modules natifs importables
  :vars                 variables globales définies dans la session
  :symbols [sorte]      fonctions, méthodes et classes avec leur adresse
                        (sorte : function, method, class, builtin ou all)
  :load fichier         exécute un fichier dans la session
  :time                 affiche (ou non) la durée de chaque entrée
Une entrée incomplète (bloc, liste ou chaîne non refermés) continue sur la ligne suivante ;
une ligne vide force l'évaluation. Ctrl+C interrompt l'exécution en cours.
)";

} // namespace

bool IsIncomplete(std::string_view code) {
	int depth = 0;
	char quote = 0;
	for (size_t i = 0; i < code.size(); ++i) {
		const char c = code[i];
		if (quote) {
			if (c == '\\')
				++i;
			else if (c == quote)
				quote = 0;
			continue;
		}
		if (c == '"' || c == '\'')
			quote = c;
		else if (c == '#' || code.substr(i, 2) == "//") {
			const size_t nl = code.find('\n', i);
			if (nl == std::string_view::npos)
				break;
			i = nl;
		} else if (code.substr(i, 2) == "/*") {
			const size_t end = code.find("*/", i + 2);
			if (end == std::string_view::npos)
				return true;
			i = end + 1;
		} else if (c == '(' || c == '[' || c == '{')
			++depth;
		else if (c == ')' || c == ']' || c == '}')
			--depth;
	}
	return quote != 0 || depth > 0;
}

Runner::Runner(CommandLine cl, Io io) : m_cl(std::move(cl)), m_io(std::move(io)) {}

Runner::~Runner() {
	// L'interpréteur (et ses tâches) disparaît avant la session qu'il référence.
	m_vm.reset();
}

void Runner::Out(std::string_view s) const {
	if (m_io.out)
		m_io.out(s);
	else {
		std::fwrite(s.data(), 1, s.size(), stdout);
		std::fflush(stdout);
	}
}

void Runner::Err(std::string_view s) const {
	if (m_io.err)
		m_io.err(s);
	else {
		std::fflush(stdout); // garde l'ordre des messages quand les deux flux vont au terminal
		std::fwrite(s.data(), 1, s.size(), stderr);
	}
}

script::Interpreter &Runner::Vm() {
	if (!m_vm)
		Setup({}, m_cl.args, {fs::current_path()}, m_cl.gui);
	return *m_vm;
}

void Runner::Setup(fs::path script, std::vector<std::string> args, std::vector<fs::path> roots, bool gui) {
	m_vm = std::make_unique<script::Interpreter>();
	stdlib::Options o;
	o.args = std::move(args);
	o.script = std::move(script);
	o.gui = gui;
	o.out = [this](std::string_view s) { Out(s); };
	o.err = [this](std::string_view s) { Err(s); };
	m_session = stdlib::Install(*m_vm, std::move(o));
	m_vm->SetStepLimit(m_cl.maxSteps);
	m_builtins.clear();
	for (std::string &g : m_vm->GlobalNames())
		m_builtins.insert(std::move(g));

	// Ordre de recherche des imports : -I, dossiers du programme, SCRIPTX_PATH.
	std::vector<fs::path> all = m_cl.paths;
	all.insert(all.end(), roots.begin(), roots.end());
	for (fs::path &p : EnvironmentPaths())
		all.push_back(std::move(p));
	auto loader = stdlib::ProjectLoader(std::move(all));
	m_vm->SetModuleLoader([this, loader = std::move(loader)](std::string_view name) {
		auto r = loader(name);
		if (r)
			m_sources.insert_or_assign(std::string(name), r.Value()); // erreurs : ligne fautive du module
		return r;
	});
}

int Runner::Report(const script::ScriptError &error) {
	if (stdlib::IsExit(error))
		return m_session && m_session->exitCode ? *m_session->exitCode : kExitOk;
	if (error.message == script::Interpreter::kInterruptedMessage) {
		Err("\ninterrompu (Ctrl+C)\n");
		return kExitInterrupted;
	}
	std::string text = std::format("erreur : {}\n", error.Format());
	if (const auto it = m_sources.find(error.file); it != m_sources.end() && error.line > 0) {
		const std::string_view line = LineOf(it->second, error.line);
		if (!line.empty()) {
			const std::string number = std::to_string(error.line);
			text += std::format(" {} | {}\n", number, line);
			if (error.column > 0) {
				// Le curseur suit les tabulations de la ligne pour rester aligné.
				std::string pad;
				for (int c = 1; c < error.column && static_cast<size_t>(c - 1) < line.size(); ++c)
					pad += line[static_cast<size_t>(c - 1)] == '\t' ? '\t' : ' ';
				text += std::format(" {} | {}^\n", std::string(number.size(), ' '), pad);
			}
		}
	}
	Err(text);
	return kExitError;
}

int Runner::Execute(std::string source, const std::string &name) {
	if (source.starts_with("#!")) // ligne shebang : « #!/usr/bin/env scriptx » (déjà un commentaire, gardée pour les numéros de ligne)
		source[0] = '#';
	m_sources.insert_or_assign(name, source);
	if (m_cl.checkOnly) {
		auto r = Vm().Check(source, name);
		return r ? kExitOk : Report(r.Error());
	}
	const auto start = std::chrono::steady_clock::now();
	Result<script::Value, script::ScriptError> r = [&] {
		ActiveScope active(Vm());
		return Vm().Run(source, name);
	}();
	if (m_cl.timing)
		Err(std::format("durée : {:.3f} s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()));
	if (!r)
		return Report(r.Error());
	return m_session->exitCode.value_or(kExitOk);
}

int Runner::RunProject() {
	auto p = LoadProject(m_cl.target);
	if (!p) {
		Err(std::format("erreur : {}\n", p.Error()));
		return kExitUsage;
	}
	const Project &project = p.Value();
	std::vector<std::string> args = m_cl.args.empty() ? project.args : m_cl.args;
	Setup(project.entry, std::move(args), project.paths, m_cl.gui && project.gui);
	if (m_cl.checkOnly) { // tous les fichiers du projet
		int code = kExitOk;
		std::error_code ec;
		for (auto it = fs::recursive_directory_iterator(project.root, fs::directory_options::skip_permission_denied, ec);
			 it != fs::recursive_directory_iterator(); it.increment(ec)) {
			if (ec)
				break;
			if (it->is_regular_file(ec) && it->path().extension() == ".script")
				if (auto src = ReadFile(it->path()); src)
					code = std::max(code, Execute(src.Value(), it->path().lexically_relative(project.root).string()));
		}
		return code;
	}
	auto src = ReadFile(project.entry);
	if (!src) {
		Err(std::format("erreur : {}\n", src.Error()));
		return kExitUsage;
	}
	return Execute(src.Value(), project.entry.lexically_relative(project.root).string());
}

int Runner::RunModule() {
	// « net.http » → net/http.script, puis net/http/main.script, puis net/http/init.script.
	std::string rel = m_cl.target;
	for (char &c : rel)
		if (c == '.')
			c = '/';
	if (rel.empty() || rel.find("..") != std::string::npos || rel.front() == '/') {
		Err(std::format("erreur : nom de module invalide : {}\n", m_cl.target));
		return kExitUsage;
	}
	std::vector<fs::path> roots = m_cl.paths;
	roots.push_back(fs::current_path());
	for (fs::path &p : EnvironmentPaths())
		roots.push_back(std::move(p));
	std::error_code ec;
	for (const fs::path &root : roots) {
		const fs::path candidates[] = {root / (rel + ".script"), root / rel / "main.script", root / rel / "init.script"};
		for (const fs::path &candidate : candidates)
			if (fs::is_regular_file(candidate, ec)) {
				auto src = ReadFile(candidate);
				if (!src)
					break;
				Setup(candidate, m_cl.args, {candidate.parent_path(), fs::current_path()}, m_cl.gui);
				return Execute(src.Value(), candidate.string());
			}
	}
	Err(std::format("erreur : module introuvable : {}\n", m_cl.target));
	return kExitUsage;
}

int Runner::Run() {
	std::istream &in = m_io.in ? *m_io.in : std::cin;
	int code = kExitOk;
	switch (m_cl.mode) {
	case Mode::Help: Out(Usage()); return kExitOk;
	case Mode::Version: Out(VersionText() + "\n"); return kExitOk;
	case Mode::Modules:
		for (const stdlib::ModuleInfo &m : stdlib::Modules())
			Out(std::format("  {:<9} {}\n", m.name, m.summary));
		return kExitOk;
	case Mode::New: {
		auto files = CreateProject(m_cl.target);
		if (!files) {
			Err(std::format("erreur : {}\n", files.Error()));
			return kExitUsage;
		}
		for (const fs::path &f : files.Value())
			Out(std::format("  + {}\n", f.string()));
		Out(std::format("Projet créé. Lancement : scriptx {}\n", m_cl.target));
		return kExitOk;
	}
	case Mode::Repl:
		if (!m_io.tty) { // entrée redirigée (« scriptx < prog.script ») : un programme entier
			std::ostringstream ss;
			ss << in.rdbuf();
			code = Execute(std::move(ss).str(), "<stdin>");
			break;
		}
		return Repl(in);
	case Mode::Stdin: {
		std::ostringstream ss;
		ss << in.rdbuf();
		code = Execute(std::move(ss).str(), "<stdin>");
		break;
	}
	case Mode::Command: code = Execute(m_cl.target, "<commande>"); break;
	case Mode::File: {
		auto src = ReadFile(m_cl.target);
		if (!src) {
			Err(std::format("erreur : {}\n", src.Error()));
			return kExitUsage;
		}
		const fs::path path(m_cl.target);
		std::error_code ec;
		const fs::path dir = fs::absolute(path, ec).parent_path();
		Setup(path, m_cl.args, {dir}, m_cl.gui);
		code = Execute(src.Value(), m_cl.target);
		break;
	}
	case Mode::Project: code = RunProject(); break;
	case Mode::Module: code = RunModule(); break;
	}
	// -i : la console reprend la session (sauf sys.exit, Ctrl+C ou erreur d'utilisation).
	if (m_cl.interactive && !m_cl.checkOnly && code != kExitUsage && !(m_session && m_session->exitCode) && code != kExitInterrupted)
		return Repl(in);
	return code;
}

int Runner::Repl(std::istream &in) {
	script::Interpreter &vm = Vm();
	if (m_io.tty)
		Out(std::format("{} — :help pour l'aide, Ctrl+D pour quitter\n", VersionText()));
	std::string buffer;
	bool timing = m_cl.timing;
	for (;;) {
		if (m_io.tty)
			Out(buffer.empty() ? ">>> " : "... ");
		std::string line;
		if (!std::getline(in, line)) {
			if (m_io.tty)
				Out("\n");
			break;
		}
		if (buffer.empty()) {
			const std::string_view cmd = Trim(line);
			if (cmd.empty())
				continue;
			if (cmd.front() == ':') {
				const size_t sp = cmd.find(' ');
				const std::string_view name = cmd.substr(0, sp);
				const std::string_view arg = sp == std::string_view::npos ? std::string_view() : Trim(cmd.substr(sp + 1));
				if (name == ":quit")
					break;
				if (name == ":help")
					Out(kReplHelp);
				else if (name == ":modules")
					for (const stdlib::ModuleInfo &m : stdlib::Modules())
						Out(std::format("  {:<9} {}\n", m.name, m.summary));
				else if (name == ":vars") {
					std::string names;
					for (const std::string &g : vm.GlobalNames())
						if (!m_builtins.contains(g))
							names += g + " ";
					Out(names.empty() ? "(aucune)\n" : names + "\n");
				} else if (name == ":symbols") {
					const std::vector<script::Value> symbols = vm.Symbols(arg);
					std::string table;
					for (const script::Value &d : symbols) {
						std::string label(d.Get("name").AsString());
						if (const script::Value cls = d.Get("class"); cls.IsString() && !cls.AsString().empty())
							label = std::format("{}.{}", cls.AsString(), label);
						std::string where;
						if (const script::Value file = d.Get("file"); file.IsString())
							where = std::format("  {}:{}", file.AsString(), d.Get("line").AsInt());
						table += std::format("  {}  {:<9} {}{}\n", d.Get("address").AsString(), d.Get("kind").AsString(), label, where);
					}
					Out(table.empty() ? "(aucun)\n" : table);
				} else if (name == ":time") {
					timing = !timing;
					Out(timing ? "durées affichées\n" : "durées masquées\n");
				} else if (name == ":load") {
					auto src = ReadFile(std::string(arg));
					if (!src)
						Err(std::format("erreur : {}\n", src.Error()));
					else {
						ActiveScope active(vm);
						if (auto r = vm.Run(src.Value(), std::string(arg)); !r) {
							m_sources.insert_or_assign(std::string(arg), src.Value());
							if (stdlib::IsExit(r.Error()))
								return Report(r.Error());
							Report(r.Error());
						}
					}
				} else
					Err(std::format("commande inconnue : {} (:help)\n", name));
				continue;
			}
		}
		buffer += line;
		buffer += '\n';
		if (!Trim(line).empty() && IsIncomplete(buffer))
			continue;
		const std::string source = std::move(buffer);
		buffer.clear();
		m_sources.insert_or_assign("<console>", source);
		const auto start = std::chrono::steady_clock::now();
		Result<script::Value, script::ScriptError> r = [&] {
			ActiveScope active(vm);
			return vm.Run(source, "<console>");
		}();
		if (timing)
			Err(std::format("durée : {:.3f} s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()));
		if (!r) {
			const int code = Report(r.Error());
			if (stdlib::IsExit(r.Error()))
				return code;
			continue;
		}
		if (!r.Value().IsNil())
			Out(Repr(r.Value()) + "\n");
	}
	return m_session && m_session->exitCode ? *m_session->exitCode : kExitOk;
}

void InterruptActive() noexcept {
	if (script::Interpreter *vm = g_active.load())
		vm->Interrupt();
}

bool IsRunning() noexcept { return g_active.load() != nullptr; }

} // namespace scriptx
