// Tests de scriptx : ligne de commande, exécution des modes, projets, console, interruption.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

#include <unistd.h>

#include "scriptx/cli.hpp"
#include "scriptx/project.hpp"
#include "scriptx/runner.hpp"

#include <i18n/i18n.hpp>

using namespace scriptx;

namespace {
/// Les tests vérifient les messages français : force la langue des sources.
struct FrenchCatalog {
	FrenchCatalog() {
		i18n::SetupOptions setup;
		setup.appName = "scriptx";
		setup.language = "fr";
		setup.source = "fr";
		(void)i18n::Setup(setup);
	}
} g_frenchCatalog;
} // namespace

namespace {

namespace fs = std::filesystem;

Result<CommandLine, std::string> Parse(std::initializer_list<std::string_view> args) {
	return ParseCommandLine(std::span<const std::string_view>(args.begin(), args.size()));
}

/// Exécution capturée : code de sortie, sorties standard et d'erreur.
struct Outcome {
	int code = -1;
	std::string out, err;
};

Outcome Exec(std::initializer_list<std::string_view> args, std::string input = {}) {
	Outcome o;
	auto cl = Parse(args);
	if (!cl) {
		o.err = cl.Error();
		o.code = kExitUsage;
		return o;
	}
	std::istringstream in(std::move(input));
	Io io;
	io.out = [&o](std::string_view s) { o.out += s; };
	io.err = [&o](std::string_view s) { o.err += s; };
	io.in = &in;
	Runner runner(cl.Value(), io);
	o.code = runner.Run();
	return o;
}

struct TempDir {
	fs::path path;
	explicit TempDir(std::string_view name) : path(fs::temp_directory_path() / std::format("scriptx-test-{}-{}", name, ::getpid())) {
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempDir() { fs::remove_all(path); }
	void Write(const fs::path &rel, std::string_view text) const {
		fs::create_directories((path / rel).parent_path());
		std::ofstream(path / rel) << text;
	}
};

} // namespace

TEST(Cli_Modes) {
	CHECK(Parse({}).Value().mode == Mode::Repl);
	CHECK(Parse({"--version"}).Value().mode == Mode::Version);
	CHECK(Parse({"-h"}).Value().mode == Mode::Help);
	auto c = Parse({"--no-gui", "-I", "lib", "-Ivendor", "-c", "print(1)", "a", "--b"});
	REQUIRE(c.IsOk());
	CHECK(c.Value().mode == Mode::Command);
	CHECK_EQ(c.Value().target, std::string("print(1)"));
	CHECK_EQ(c.Value().args.size(), size_t(2)); // les options après la cible appartiennent au programme
	CHECK_EQ(c.Value().args[1], std::string("--b"));
	CHECK(!c.Value().gui);
	CHECK_EQ(c.Value().paths.size(), size_t(2));
	auto f = Parse({"-i", "--time", "outil.script", "-v"});
	CHECK(f.Value().mode == Mode::File && f.Value().interactive && f.Value().timing);
	CHECK_EQ(f.Value().args[0], std::string("-v"));
	CHECK(Parse({"-m", "net.http"}).Value().mode == Mode::Module);
	CHECK(Parse({"-"}).Value().mode == Mode::Stdin);
	CHECK(Parse({fs::temp_directory_path().string()}).Value().mode == Mode::Project);
	CHECK_EQ(Parse({"--max-steps", "1000", "x.script"}).Value().maxSteps, uint64_t(1000));
	CHECK(!Parse({"--max-steps", "beaucoup"}).IsOk());
	CHECK(!Parse({"-c"}).IsOk());
	CHECK(!Parse({"--inconnue"}).IsOk());
	CHECK(Usage().find("--check") != std::string::npos);
}

TEST(Repl_IncompleteInput) {
	CHECK(IsIncomplete("fn f(x) {"));
	CHECK(IsIncomplete("let l = [1, 2,"));
	CHECK(IsIncomplete("let s = \"début"));
	CHECK(IsIncomplete("/* commentaire"));
	CHECK(!IsIncomplete("let s = \"{\" # {"));
	CHECK(!IsIncomplete("fn f(x) { return x }"));
	CHECK(!IsIncomplete("print(')')"));
}

TEST(Run_CommandArgsAndExit) {
	auto o = Exec({"-c", "const sys = import \"sys\" ; print(len(sys.args), sys.args[1])", "un", "deux"});
	CHECK_EQ(o.code, 0);
	CHECK_EQ(o.out, std::string("2 deux\n"));
	CHECK_EQ(Exec({"-c", "const sys = import \"sys\" ; sys.exit(7) ; print(\"non\")"}).code, 7);
	CHECK_EQ(Exec({"-c", "const sys = import \"sys\" ; sys.exit()"}).code, 0);
	auto e = Exec({"-c", "let a = 1\nlet b = a + inconnue"});
	CHECK_EQ(e.code, kExitError);
	CHECK(e.err.find("<commande>:2:") != std::string::npos);
	CHECK(e.err.find(" 2 | let b = a + inconnue") != std::string::npos); // ligne fautive
	CHECK(e.err.find("^") != std::string::npos);
	CHECK_EQ(Exec({"-c", "print(1"}).code, kExitError); // erreur de syntaxe
	CHECK_EQ(Exec({"--check", "-c", "print(1"}).code, kExitError);
	auto chk = Exec({"--check", "-c", "print(\"jamais affiché\")"});
	CHECK_EQ(chk.code, 0);
	CHECK(chk.out.empty());
	CHECK(Exec({"--modules"}).out.find("json") != std::string::npos);
}

TEST(Run_FilesStdinAndModules) {
	TempDir dir("files");
	dir.Write("lib/outils.script", "fn carre(x) { return x * x }\n");
	dir.Write("prog.script", "#!/usr/bin/env scriptx\nconst outils = import \"outils\"\nprint(outils.carre(7))\n");
	dir.Write("casse.script", "const outils = import \"outils\"\noutils.absente()\n");
	dir.Write("lib/mauvais.script", "fn f() {\n  return 1 +\n}\n");
	dir.Write("importe_mauvais.script", "import \"mauvais\"\n");
	const std::string prog = (dir.path / "prog.script").string();
	const std::string lib = (dir.path / "lib").string();

	CHECK_EQ(Exec({prog}).code, kExitError); // outils introuvable sans -I
	auto ok = Exec({"-I", lib, prog});
	CHECK_EQ(ok.code, 0);
	CHECK_EQ(ok.out, std::string("49\n"));
	CHECK(Exec({"-I", lib, (dir.path / "casse.script").string()}).err.find("casse.script:2:") != std::string::npos);
	// Erreur dans un module importé : la ligne fautive vient du module.
	auto bad = Exec({"-I", lib, (dir.path / "importe_mauvais.script").string()});
	CHECK_EQ(bad.code, kExitError);
	CHECK(bad.err.find("mauvais") != std::string::npos);
	CHECK_EQ(Exec({(dir.path / "absent.script").string()}).code, kExitUsage);

	auto in = Exec({"-"}, "print(\"lu\", 1 + 1)\n");
	CHECK_EQ(in.out, std::string("lu 2\n"));
	CHECK_EQ(Exec({}, "print(3)\n").out, std::string("3\n")); // entrée redirigée sans terminal : un programme

	auto m = Exec({"-I", lib, "-m", "outils"});
	CHECK_EQ(m.code, 0);
	CHECK_EQ(Exec({"-m", "../evasion"}).code, kExitUsage);
	CHECK_EQ(Exec({"-m", "introuvable"}).code, kExitUsage);
}

TEST(Run_Projects) {
	TempDir dir("project");
	const fs::path app = dir.path / "app";
	auto created = CreateProject(app);
	REQUIRE(created.IsOk());
	CHECK_EQ(created.Value().size(), size_t(4));
	CHECK(!CreateProject(app).IsOk()); // dossier non vide

	auto p = LoadProject(app);
	REQUIRE(p.IsOk());
	CHECK_EQ(p.Value().name, std::string("app"));
	CHECK_EQ(p.Value().entry.filename().string(), std::string("main.script"));
	CHECK_EQ(p.Value().paths.size(), size_t(1));

	auto run = Exec({app.string(), "ada"});
	CHECK_EQ(run.code, 0);
	CHECK_EQ(run.out, std::string("Bonjour, Ada !\n"));
	CHECK_EQ(Exec({"--check", app.string()}).code, 0);

	// Sans manifeste : main.script à la racine, arguments par défaut absents.
	const fs::path simple = dir.path / "simple";
	fs::create_directories(simple);
	std::ofstream(simple / "main.script") << "const u = import \"util\"\nprint(u.V)\n";
	std::ofstream(simple / "util.script") << "let V = \"ok\"\n";
	CHECK_EQ(Exec({simple.string()}).out, std::string("ok\n"));

	// Manifeste : arguments par défaut, gui désactivée, chemins hors du projet refusés.
	const fs::path conf = dir.path / "conf";
	fs::create_directories(conf / "code");
	std::ofstream(conf / "scriptx.toml") << "[project]\nname = \"Conf\"\nentry = \"code/go.script\"\nargs = [\"x\", \"y\"]\ngui = false\n";
	std::ofstream(conf / "code" / "go.script") << "const sys = import \"sys\"\nprint(len(sys.args))\nconst gui = import \"gui\"\ngui.run({}, nil)\n";
	auto c = Exec({conf.string()});
	CHECK_EQ(c.code, kExitError);
	CHECK(c.out.starts_with("2\n"));
	CHECK(c.err.find("désactivée") != std::string::npos);
	CHECK_EQ(LoadProject(conf).Value().name, std::string("Conf"));
	std::ofstream(conf / "scriptx.toml") << "[project]\nentry = \"../../etc/passwd\"\n";
	CHECK(!LoadProject(conf).IsOk());
	CHECK(!LoadProject(dir.path / "vide").IsOk());
}

TEST(Repl_SessionAndCommands) {
	CommandLine cl;
	Outcome o;
	Io io;
	io.out = [&o](std::string_view s) { o.out += s; };
	io.err = [&o](std::string_view s) { o.err += s; };
	Runner runner(cl, io);
	std::istringstream in("let x = 20\n"
						  "x + 1\n"
						  "fn f(n) {\n"
						  "  return n * 2\n"
						  "}\n"
						  "f(x)\n"
						  "x = 3\n"
						  "\"texte\"\n"
						  ":vars\n"
						  "inconnue\n"
						  ":help\n"
						  ":unknown\n"
						  "print(x)\n"
						  ":quit\n"
						  "print(\"après la sortie\")\n");
	CHECK_EQ(runner.Repl(in), 0);
	CHECK(o.out.starts_with("21\n40\n\"texte\"\nf x \nCommandes de la console :")); // l'affectation n'affiche rien
	CHECK(o.out.find(":symbols") != std::string::npos);
	CHECK(o.out.ends_with("\n3\n"));
	CHECK(o.err.find("variable inconnue 'inconnue'") != std::string::npos);
	CHECK(o.err.find("commande inconnue") != std::string::npos);

	// :symbols : fonctions, méthodes et classes avec leur adresse.
	auto sym = Exec({"-i", "-c", "fn f(n) { return n * 2 }\nclass A { fn m() { } }"}, "f\n:symbols\n:symbols class\n");
	CHECK(sym.out.starts_with("<function 0x"));
	const std::string address = sym.out.substr(std::string("<function ").size(), 2 + sizeof(void *) * 2);
	CHECK(sym.out.find(address + "  function  f  <commande>:1") != std::string::npos);
	CHECK(sym.out.find("method    A.m") != std::string::npos);
	CHECK(sym.out.find("class     A") != std::string::npos);

	// -i : la console reprend les variables du programme ; sys.exit la termine.
	auto i = Exec({"-i", "-c", "let y = 5"}, "y * 2\nconst sys = import \"sys\"\nsys.exit(4)\ny\n");
	CHECK_EQ(i.code, 4);
	CHECK_EQ(i.out, std::string("10\n"));
}

TEST(Run_InterruptAndStepLimit) {
	CHECK_EQ(Exec({"--max-steps", "10000", "-c", "while (true) { }"}).code, kExitError);
	// Ctrl+C (simulé depuis un autre fil) arrête une boucle infinie ; la session reste utilisable.
	CommandLine cl;
	Outcome o;
	Io io;
	io.out = [&o](std::string_view s) { o.out += s; };
	io.err = [&o](std::string_view s) { o.err += s; };
	Runner runner(cl, io);
	std::jthread ctrlC([] {
		for (int k = 0; k < 500 && !IsRunning(); ++k)
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		InterruptActive();
	});
	std::istringstream in("let n = 0\nwhile (true) { n += 1 }\nn > 0\n");
	CHECK_EQ(runner.Repl(in), 0);
	CHECK(o.err.find("interrompu") != std::string::npos);
	CHECK_EQ(o.out, std::string("true\n"));
	CHECK(!IsRunning());
}
