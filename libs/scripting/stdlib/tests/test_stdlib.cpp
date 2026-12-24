// Bibliothèque standard du script : chaque module exercé par des scripts.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>

#include <stdlib/stdlib.hpp>

namespace {

namespace fs = std::filesystem;

/// Interpréteur muni de la bibliothèque ; la sortie de `print` est capturée.
struct Fixture {
	script::Interpreter vm;
	std::string out, err;
	std::shared_ptr<stdlib::Session> session;
	explicit Fixture(std::vector<std::string> args = {}, bool gui = false) {
		stdlib::Options o;
		o.args = std::move(args);
		o.gui = gui;
		o.out = [this](std::string_view s) { out += s; };
		o.err = [this](std::string_view s) { err += s; };
		session = stdlib::Install(vm, std::move(o));
		vm.SetStepLimit(0);
	}
	/// Exécute `src` ; rend la valeur (nil et message dans `error` en cas d'échec).
	script::Value Run(std::string_view src) {
		auto r = vm.Run(src, "<test>");
		if (!r) {
			error = r.Error().Format();
			return {};
		}
		error.clear();
		return r.Value();
	}
	std::string error;
};

/// Dossier temporaire propre au test (supprimé à la destruction).
struct TempDir {
	fs::path path;
	explicit TempDir(std::string_view name) : path(fs::temp_directory_path() / std::format("stdlib-test-{}-{}", name, ::getpid())) {
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempDir() { fs::remove_all(path); }
	[[nodiscard]] std::string Str() const { return path.string(); }
};

} // namespace

TEST(Stdlib_ModulesAreImportable) {
	Fixture f;
	for (const stdlib::ModuleInfo &m : stdlib::Modules()) {
		if (m.name == "storage")
			continue; // offert seulement avec un dossier (Options::storage)
		auto v = f.Run(std::format("const m = import \"{}\" ; type(m)", m.name));
		CHECK_EQ(v.ToString(), std::string("map"));
		CHECK(f.error.empty());
	}
	CHECK_EQ(f.vm.NativeModuleNames().size(), stdlib::Modules().size() - 1);
}

TEST(Stdlib_SandboxedProfile) {
	script::Interpreter vm;
	std::string printed;
	vm.SetPrint([&](std::string_view s) { printed += s; });
	stdlib::Options o;
	o.profile = stdlib::Profile::Sandboxed;
	auto session = stdlib::Install(vm, o);
	// Calcul et données : disponibles.
	for (std::string_view name : stdlib::SandboxedModules())
		CHECK(vm.Run(std::format("[import \"{}\"] ; 1", name)).IsOk());
	CHECK_EQ(vm.Run("const array = import \"array\" ; array.range(0, 4).sum()").Value().AsNumber(), 6.0);
	// Système : absent (fichiers, processus, sortie du programme, fenêtres, archives…).
	for (std::string_view name : {"fs", "path", "process", "sys", "gui", "sql", "archive", "pdf", "image", "storage"}) {
		auto r = vm.Run(std::format("[import \"{}\"] ; 1", name));
		CHECK(!r.IsOk());
	}
	CHECK(!vm.Run("const time = import \"time\" ; time.sleep(5)").IsOk()); // figerait l'hôte
	(void)vm.Run("print(\"garde le print de l'hôte\")");
	CHECK_EQ(printed, std::string("garde le print de l'hôte"));
	// Liste blanche explicite (profil complet).
	script::Interpreter only;
	stdlib::Options w;
	w.modules = {"json"};
	auto s2 = stdlib::Install(only, w);
	CHECK(only.Run("[import \"json\"] ; 1").IsOk());
	CHECK(!only.Run("[import \"fs\"] ; 1").IsOk());
	CHECK(!stdlib::Allowed(w, "text"));
}

TEST(Stdlib_Storage) {
	TempDir dir("storage");
	script::Interpreter vm;
	stdlib::Options o;
	o.profile = stdlib::Profile::Sandboxed;
	o.storage = dir.path / "data";
	o.storageQuota = 1000;
	auto session = stdlib::Install(vm, o);
	auto run = [&](std::string_view src) { return vm.Run(src); };
	REQUIRE(run("const storage = import \"storage\" ; 1").IsOk());
	CHECK(run("storage.read(\"absent.txt\")").Value().IsNil());
	CHECK_EQ(run("storage.read(\"absent.txt\", \"défaut\")").Value().ToString(), std::string("défaut"));
	CHECK(run("storage.write(\"notes/a.txt\", \"bonjour\") ; storage.append(\"notes/a.txt\", \"!\")").IsOk());
	CHECK_EQ(run("storage.read(\"notes/a.txt\")").Value().ToString(), std::string("bonjour!"));
	CHECK(fs::is_regular_file(dir.path / "data" / "notes" / "a.txt"));
	CHECK(run("storage.save(\"etat.json\", {score: 12, noms: [\"a\", \"b\"]})").IsOk());
	CHECK_EQ(run("storage.load(\"etat.json\").noms[1]").Value().ToString(), std::string("b"));
	CHECK_EQ(run("storage.load(\"rien.json\", {n: 1}).n").Value().AsInt(), 1);
	CHECK_EQ(run("len(storage.list())").Value().AsInt(), 2);
	CHECK_EQ(run("storage.list()[1]").Value().ToString(), std::string("notes/a.txt"));
	// Confinement : aucun nom ne sort du dossier.
	for (std::string_view bad : {"../evasion.txt", "/etc/passwd", "a/../../b", "a//b", "", "a/", "./a", "é.txt", "a:b", "a b"})
		CHECK(!run(std::format("storage.write(\"{}\", \"x\")", bad)).IsOk());
	CHECK(!fs::exists(dir.path / "evasion.txt"));
	// Quota : 1000 octets au total.
	CHECK(!run("const text = import \"text\" ; storage.write(\"gros.txt\", text.repeat(\"x\", 2000))").IsOk());
	CHECK(run("storage.remove(\"notes/a.txt\")").Value().Truthy());
	CHECK(!run("storage.exists(\"notes/a.txt\")").Value().Truthy());
}

TEST(Stdlib_SysArgsPrintAndExit) {
	Fixture f({"un", "deux"});
	CHECK_EQ(f.Run("const sys = import \"sys\" ; len(sys.args)").AsInt(), 2);
	f.Run("print(\"bonjour\", 42)");
	CHECK(f.out.find("bonjour") != std::string::npos);
	f.Run("sys.write(\"a\") ; sys.write(\"b\")");
	CHECK(f.out.ends_with("ab"));
	CHECK_EQ(f.Run("sys.env(\"VARIABLE_INEXISTANTE_XYZ\", \"défaut\")").ToString(), std::string("défaut"));
	auto r = f.vm.Run("sys.exit(3) ; print(\"jamais\")", "<test>");
	CHECK(!r.IsOk());
	CHECK(stdlib::IsExit(r.Error()));
	CHECK_EQ(f.session->exitCode.value_or(-1), 3);
	CHECK(f.out.find("jamais") == std::string::npos);
}

TEST(Stdlib_TimeAndRandom) {
	Fixture f;
	CHECK_GT(f.Run("const time = import \"time\" ; time.now()").AsNumber(), 1.7e9);
	CHECK_EQ(f.Run("time.date(0).year").AsInt() >= 1969, true);
	CHECK_EQ(f.Run("len(time.format(\"%Y-%m-%d\", 86400 * 365))").AsInt(), 10);
	f.Run("const random = import \"random\" ; random.seed(7) ; let a = random.int(1, 6) ; random.seed(7) ; let b = random.int(1, 6)");
	CHECK(f.Run("a == b").Truthy()); // reproductible
	CHECK(f.Run("let x = random.random() ; x >= 0 and x < 1").Truthy());
	CHECK_EQ(f.Run("len(random.shuffle([1, 2, 3, 4]))").AsInt(), 4);
	CHECK_EQ(f.Run("len(random.sample([1, 2, 3, 4], 2))").AsInt(), 2);
}

TEST(Stdlib_FilesAndPaths) {
	Fixture f;
	TempDir dir("fs");
	f.Run(std::format("const fs = import \"fs\" ; const path = import \"path\" ; let d = \"{}\"", dir.Str()));
	CHECK(f.error.empty());
	f.Run("fs.write(path.join(d, \"a\", \"b.txt\"), \"ligne 1\\nligne 2\\n\")"); // dossiers créés
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("len(fs.read_lines(path.join(d, \"a\", \"b.txt\")))").AsInt(), 2);
	f.Run("fs.append(path.join(d, \"a\", \"b.txt\"), \"ligne 3\")");
	CHECK(f.Run("fs.read(path.join(d, \"a\", \"b.txt\"))").AsString().ends_with("ligne 3"));
	CHECK_EQ(f.Run("fs.walk(d)[0]").ToString(), std::string("a/b.txt"));
	CHECK(f.Run("fs.is_dir(path.join(d, \"a\")) and fs.is_file(path.join(d, \"a\", \"b.txt\"))").Truthy());
	f.Run("fs.write_bytes(path.join(d, \"o.bin\"), [0, 255, 7])");
	CHECK_EQ(f.Run("fs.read_bytes(path.join(d, \"o.bin\"))[1]").AsInt(), 255);
	CHECK_EQ(f.Run("len(fs.glob(path.join(d, \"*.bin\")))").AsInt(), 1);
	CHECK(f.Run("fs.copy(path.join(d, \"a\"), path.join(d, \"c\")) and fs.exists(path.join(d, \"c\", \"b.txt\"))").Truthy());
	CHECK_GT(f.Run("fs.remove(path.join(d, \"c\"))").AsNumber(), 1.0);
	CHECK(!f.Run("fs.exists(path.join(d, \"c\"))").Truthy());
	f.Run("fs.read(path.join(d, \"absent.txt\"))");
	CHECK(f.error.find("lecture impossible") != std::string::npos); // erreur du script, pas un arrêt
	CHECK_EQ(f.Run("path.ext(\"x/y/z.tar\")").ToString(), std::string(".tar"));
	CHECK_EQ(f.Run("path.stem(\"x/y/z.tar\")").ToString(), std::string("z"));
	CHECK_EQ(f.Run("path.normalize(\"a/./b/../c\")").ToString(), std::string("a/c"));
	CHECK_EQ(f.Run("path.with_ext(\"a/b.txt\", \".md\")").ToString(), std::string("a/b.md"));
}

TEST(Stdlib_JsonAndCsv) {
	Fixture f;
	f.Run("const json = import \"json\" ; let v = json.parse(\"{\\\"a\\\": [1, 2.5, true], \\\"b\\\": {\\\"c\\\": null}}\")");
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("v.a[1]").AsNumber(), 2.5);
	CHECK(f.Run("v.a[2]").Truthy());
	CHECK_EQ(f.Run("json.stringify({x: 1, y: [1, \"z\"]})").ToString(), std::string(R"({"x":1,"y":[1,"z"]})"));
	CHECK_EQ(f.Run("json.parse(json.stringify({t: \"é\\n\"})).t").ToString(), std::string("é\n"));
	f.Run("json.parse(\"{faux\")");
	CHECK(f.error.find("JSON invalide") != std::string::npos);

	f.Run("const csv = import \"csv\" ; let rows = csv.parse(\"a,b\\n1,\\\"x, \\\"\\\"y\\\"\\\"\\\"\\n\")");
	CHECK_EQ(f.Run("rows[1][1]").ToString(), std::string("x, \"y\""));
	CHECK_EQ(f.Run("csv.records(\"nom;age\\nAda;36\", \";\")[0].age").ToString(), std::string("36"));
	CHECK_EQ(f.Run("csv.format([[\"a\", \"b,c\"], [1, 2]])").ToString(), std::string("a,\"b,c\"\n1,2\n"));
	CHECK_EQ(f.Run("csv.format([{n: \"x\", v: 1}])").ToString(), std::string("n,v\nx,1\n"));
}

TEST(Stdlib_TextAndRegex) {
	Fixture f;
	f.Run("const text = import \"text\" ; const re = import \"re\"");
	CHECK_EQ(f.Run("text.replace(\"a-b-c\", \"-\", \"+\")").ToString(), std::string("a+b+c"));
	CHECK_EQ(f.Run("text.replace(\"a-b-c\", \"-\", \"+\", 1)").ToString(), std::string("a+b-c"));
	CHECK_EQ(f.Run("len(text.split(\"  un  deux trois \"))").AsInt(), 3);
	CHECK_EQ(f.Run("text.split(\"a,b,,c\", \",\")[2]").ToString(), std::string(""));
	CHECK_EQ(f.Run("text.pad_left(\"7\", 3, \"0\")").ToString(), std::string("007"));
	CHECK_EQ(f.Run("text.center(\"ab\", 6, \"*\")").ToString(), std::string("**ab**"));
	CHECK_EQ(f.Run("text.length(\"été\")").AsInt(), 3); // points de code, pas octets
	CHECK_EQ(f.Run("text.slice(\"bonjour\", -4)").ToString(), std::string("jour"));
	CHECK_EQ(f.Run("text.count(\"banana\", \"an\")").AsInt(), 2);
	CHECK_EQ(f.Run("text.char(233)").ToString(), std::string("é"));
	CHECK(f.Run("re.test(\"^\\\\d+$\", \"12345\")").Truthy());
	CHECK_EQ(f.Run("re.match(\"(\\\\w+)@(\\\\w+)\", \"écrire à ada@exemple\")[2]").ToString(), std::string("exemple"));
	CHECK_EQ(f.Run("len(re.find_all(\"[0-9]+\", \"a1b22c333\"))").AsInt(), 3);
	CHECK_EQ(f.Run("re.replace(\"(\\\\d+)\", \"x12y3\", \"<$1>\")").ToString(), std::string("x<12>y<3>"));
	CHECK_EQ(f.Run("re.test(\"abc\", \"ABC\", \"i\")").Truthy(), true);
	// Motifs invalides : erreur du script, jamais un arrêt du programme.
	for (std::string_view bad : {"(ab", "a)", "[ab", "*a", "a{2"}) {
		f.Run(std::format("re.test(\"{}\", \"x\")", bad));
		CHECK(f.error.find("motif invalide") != std::string::npos);
	}
}

TEST(Stdlib_Arrays) {
	Fixture f;
	f.Run("const array = import \"array\" ; let a = array.range(1, 6) ; let b = array.full(5, 2)");
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("a.len()").AsInt(), 5);
	CHECK_EQ(f.Run("a.sum()").AsNumber(), 15.0);
	CHECK_EQ(f.Run("a.mul(b).sum()").AsNumber(), 30.0);
	CHECK_EQ(f.Run("a.add(10).get(-1)").AsNumber(), 15.0);
	CHECK_EQ(f.Run("a.dot(b)").AsNumber(), 30.0);
	CHECK_EQ(f.Run("a.reversed().to_list()[0]").AsNumber(), 5.0);
	CHECK_EQ(f.Run("a.cumsum().get(4)").AsNumber(), 15.0);
	CHECK_EQ(f.Run("array.linspace(0, 1, 5).get(2)").AsNumber(), 0.5);
	CHECK_EQ(f.Run("a.map(fn(x) { return x * x }).sum()").AsNumber(), 55.0);
	CHECK_EQ(f.Run("a.gt(2).sum()").AsNumber(), 3.0);
	CHECK_EQ(f.Run("array.from([3, 1, 2]).sorted().get(0)").AsNumber(), 1.0);
	// Grand tableau : chemin parallèle, somme compensée exacte.
	CHECK_EQ(f.Run("array.full(1000000, 0.5).mul(2).sum()").AsNumber(), 1e6);
	f.Run("a.add(array.zeros(3))");
	CHECK(f.error.find("tailles différentes") != std::string::npos);
	f.Run("a.get(99)");
	CHECK(f.error.find("hors du tableau") != std::string::npos);
}

TEST(Stdlib_Sql) {
	Fixture f;
	TempDir dir("sql");
	f.Run("const sql = import \"sql\" ; let db = sql.open()");
	f.Run("db.exec(\"CREATE TABLE gens (id INTEGER PRIMARY KEY, nom TEXT, age INTEGER)\")");
	CHECK(f.error.empty());
	f.Run("db.exec(\"INSERT INTO gens VALUES (?, ?, ?)\", 1, \"Ada\", 36) ; db.exec(\"INSERT INTO gens VALUES (?, ?, ?)\", 2, \"Alan\", 41)");
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("db.exec(\"SELECT nom FROM gens WHERE age > ?\", 40)[0].nom").ToString(), std::string("Alan"));
	CHECK_EQ(f.Run("len(db.tables())").AsInt(), 1);
	const std::string file = (dir.path / "base.db").string();
	CHECK(f.Run(std::format("db.save(\"{}\")", file)).Truthy());
	CHECK_EQ(f.Run(std::format("sql.open(\"{}\").exec(\"SELECT COUNT(*) FROM gens\")[0][\"COUNT(*)\"]", file)).AsInt(), 2);
	CHECK_EQ(f.error, std::string());
	f.Run("db.exec(\"SELECT * FROM inexistante\")");
	CHECK(!f.error.empty());
}

TEST(Stdlib_ArchivePdfImage) {
	Fixture f;
	TempDir dir("docs");
	f.Run(std::format("const fs = import \"fs\" ; const archive = import \"archive\" ; let d = \"{}\"", dir.Str()));
	f.Run("fs.write(d .. \"/src/a.txt\", \"alpha\") ; fs.write(d .. \"/src/sub/b.txt\", \"bêta\")");
	CHECK_GT(f.Run("archive.pack(d .. \"/src\", d .. \"/out.zip\")").AsNumber(), 1.0);
	CHECK(f.error.empty());
	CHECK(f.Run("len(archive.list(d .. \"/out.zip\")) >= 2").Truthy());
	CHECK_EQ(f.Run("archive.extract(d .. \"/out.zip\", d .. \"/dst\")").AsInt(), 2);
	CHECK_EQ(f.Run("fs.read(d .. \"/dst/src/sub/b.txt\")").ToString(), std::string("bêta"));
	CHECK_EQ(f.error, std::string());

	f.Run("const pdf = import \"pdf\" ; let doc = pdf.new() ; doc.page() ; doc.text(50, 80, \"Bonjour\", 24, \"#204080\") ; "
		  "doc.rect(50, 100, 200, 40, \"tomato\") ; doc.line(50, 160, 250, 160, [0, 0, 0]) ; doc.page(300, 300) ; doc.ellipse(20, 20, 100, 60, \"teal\")");
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("doc.page_count()").AsInt(), 2);
	CHECK_GT(f.Run("doc.save(d .. \"/doc.pdf\")").AsNumber(), 200.0);
	CHECK(f.Run("fs.read(d .. \"/doc.pdf\")").AsString().starts_with("%PDF"));
	f.Run("pdf.new().text(0, 0, \"x\")");
	CHECK(f.error.find("aucune page") != std::string::npos);

	f.Run("const image = import \"image\" ; let img = image.new(64, 32, \"#ffffff\") ; img.rect(0, 0, 32, 32, [255, 0, 0]) ; img.circle(48, 16, 8, \"blue\")");
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("img.get(5, 5)[0]").AsInt(), 255);
	CHECK_EQ(f.Run("img.get(48, 16)[2]").AsInt(), 255);
	CHECK(f.Run("img.save(d .. \"/i.png\")").Truthy());
	CHECK(f.error.empty());
	CHECK_EQ(f.Run("image.load(d .. \"/i.png\").width()").AsInt(), 64);
	CHECK_EQ(f.Run("img.resize(16, 8).height()").AsInt(), 8);
}

TEST(Stdlib_DspNoiseProcess) {
	Fixture f;
	f.Run("const dsp = import \"dsp\" ; let s = dsp.tone(\"sine\", 1000, 0.1, 8000)");
	CHECK_EQ(f.Run("len(s)").AsInt(), 800);
	CHECK(f.Run("dsp.peak(s) <= 0.51").Truthy());
	f.Run("let spec = dsp.spectrum(dsp.window([1, 0, 1, 0, 1, 0, 1, 0], \"hann\"))");
	CHECK_EQ(f.Run("len(spec)").AsInt(), 4);
	f.Run("dsp.spectrum([1, 2, 3])");
	CHECK(f.error.find("puissance de 2") != std::string::npos);
	CHECK(f.Run("dsp.rms(dsp.filter(s, \"lowpass\", 100, 8000)) < dsp.rms(s)").Truthy());
	f.Run("const noise = import \"noise\" ; noise.seed(3) ; let n1 = noise.noise2(0.3, 0.7) ; noise.seed(3)");
	CHECK(f.Run("n1 == noise.noise2(0.3, 0.7) and n1 >= -1 and n1 <= 1").Truthy());
	f.Run("const process = import \"process\" ; let r = process.run(\"echo bonjour\")");
	CHECK_EQ(f.Run("r.code").AsInt(), 0);
	CHECK(f.Run("r.out").AsString().starts_with("bonjour"));
}

TEST(Stdlib_GuiDisabledAndProjectLoader) {
	Fixture f; // gui = false
	f.Run("const gui = import \"gui\" ; gui.run({frames: 1}, nil)");
	CHECK(f.error.find("désactivée") != std::string::npos);

	TempDir dir("project");
	std::ofstream(dir.path / "outils.script") << "fn Double(x) { return x * 2 }\n";
	fs::create_directories(dir.path / "net");
	std::ofstream(dir.path / "net" / "init.script") << "let PORT = 8080\n";
	script::Interpreter vm;
	vm.SetModuleLoader(stdlib::ProjectLoader({dir.path}));
	auto r = vm.Run("const o = import \"outils\" ; const n = import \"net\" ; o.Double(n.PORT)");
	REQUIRE(r.IsOk());
	CHECK_EQ(r.Value().AsInt(), 16160);
	CHECK(!vm.Run("import \"absent\" ; 1").IsOk());
	CHECK(!vm.Run("import \"../evasion\" ; 1").IsOk());
}
