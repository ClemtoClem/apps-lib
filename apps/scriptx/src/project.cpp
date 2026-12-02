// Projets scriptx : lecture du manifeste et création d'un squelette.
#include "scriptx/project.hpp"

#include <format>
#include <fstream>
#include <system_error>

#include <dataio/documents/toml.hpp>

namespace scriptx {

namespace fs = std::filesystem;

namespace {

std::string Text(const dataio::NodePtr &table, const char *key, std::string fallback = {}) {
	if (!table || !table->Has(key))
		return fallback;
	const dataio::NodePtr v = table->Get(key);
	return v && v->IsString() ? std::string(v->AsString()) : fallback;
}

std::vector<std::string> Texts(const dataio::NodePtr &table, const char *key) {
	std::vector<std::string> out;
	if (!table || !table->Has(key))
		return out;
	if (const dataio::NodePtr v = table->Get(key); v && v->IsArray())
		for (const dataio::NodePtr &x : v->AsArray())
			if (x && x->IsString())
				out.emplace_back(x->AsString());
	return out;
}

/// Chemin du manifeste rendu absolu et normalisé, contenu dans le projet.
Result<fs::path, std::string> Inside(const fs::path &root, const std::string &rel, std::string_view what) {
	const fs::path p = (root / rel).lexically_normal();
	const auto [rootEnd, pEnd] = std::mismatch(root.begin(), root.end(), p.begin(), p.end());
	if (rootEnd != root.end())
		return Err(std::format("{} « {} » sort du dossier du projet", what, rel));
	return Ok(p);
}

bool WriteFile(const fs::path &path, std::string_view text) {
	std::error_code ec;
	fs::create_directories(path.parent_path(), ec);
	std::ofstream f(path, std::ios::binary);
	f << text;
	return static_cast<bool>(f);
}

} // namespace

Result<Project, std::string> LoadProject(const fs::path &dir) {
	std::error_code ec;
	if (!fs::is_directory(dir, ec))
		return Err(std::format("dossier de projet introuvable : {}", dir.string()));
	Project p;
	p.root = fs::weakly_canonical(fs::absolute(dir, ec), ec).lexically_normal();
	if (p.root.has_filename() == false)
		p.root = p.root.parent_path();
	p.name = p.root.filename().string();

	std::string entry;
	std::vector<std::string> paths;
	const fs::path manifest = p.root / kManifest;
	if (fs::is_regular_file(manifest, ec)) {
		dataio::TomlDocument doc;
		if (auto e = doc.DecodeFile(manifest.string().c_str()); e.IsSome())
			return Err(std::format("{} : {}", manifest.string(), e.Value().Format().CStr()));
		const dataio::NodePtr root = doc.GetRoot();
		const dataio::NodePtr table = root && root->Has("project") ? root->Get("project") : root;
		p.name = Text(table, "name", p.name);
		p.version = Text(table, "version");
		p.description = Text(table, "description");
		entry = Text(table, "entry");
		paths = Texts(table, "paths");
		p.args = Texts(table, "args");
		if (table && table->Has("gui"))
			if (const dataio::NodePtr g = table->Get("gui"); g && g->IsBool())
				p.gui = g->AsBool();
	}

	if (entry.empty()) {
		for (const char *candidate : {"main.script", "src/main.script"})
			if (fs::is_regular_file(p.root / candidate, ec)) {
				entry = candidate;
				break;
			}
		if (entry.empty())
			return Err(std::format("aucun point d'entrée dans {} : ajoutez main.script ou « entry » dans {}", p.root.string(), kManifest));
	}
	auto e = Inside(p.root, entry, "le point d'entrée");
	if (!e)
		return Err(e.Error());
	p.entry = e.Value();
	if (!fs::is_regular_file(p.entry, ec))
		return Err(std::format("point d'entrée introuvable : {}", p.entry.string()));

	if (paths.empty()) {
		p.paths.push_back(p.entry.parent_path());
		if (p.entry.parent_path() != p.root)
			p.paths.push_back(p.root);
	}
	for (const std::string &rel : paths) {
		auto d = Inside(p.root, rel, "le dossier d'import");
		if (!d)
			return Err(d.Error());
		p.paths.push_back(d.Value());
	}
	return Ok(std::move(p));
}

Result<std::vector<fs::path>, std::string> CreateProject(const fs::path &dir) {
	std::error_code ec;
	if (fs::exists(dir, ec) && !(fs::is_directory(dir, ec) && fs::is_empty(dir, ec)))
		return Err(std::format("{} existe déjà et n'est pas un dossier vide", dir.string()));
	const std::string name = fs::absolute(dir, ec).lexically_normal().filename().string();

	const std::pair<const char *, std::string> files[] = {
		{"scriptx.toml", std::format(R"([project]
name = "{}"
version = "0.1.0"
description = ""
entry = "src/main.script"
paths = ["src"]
)",
									 name)},
		{"src/main.script", std::format(R"(# Point d'entrée de « {} ». Lancement : scriptx {} [arguments]
const sys = import "sys"
const salutations = import "salutations"

fn main(args) {{
    let qui = "monde"
    if (len(args) > 0) {{ qui = args[0] }}
    print(salutations.bonjour(qui))
    return 0
}}

sys.exit(main(sys.args))
)",
										name, name)},
		{"src/salutations.script", R"(# Module du projet : importé par `import "salutations"`.
const text = import "text"

fn bonjour(nom) {
    return "Bonjour, " .. text.capitalize(nom) .. " !"
}
)"},
		{"README.md", std::format(R"(# {}

```sh
scriptx {}            # exécute src/main.script
scriptx {} Ada        # arguments transmis à sys.args
scriptx -i {}         # puis console interactive
```
)",
								  name, name, name, name)},
	};
	std::vector<fs::path> created;
	for (const auto &[rel, text] : files) {
		const fs::path p = dir / rel;
		if (!WriteFile(p, text))
			return Err(std::format("écriture impossible : {}", p.string()));
		created.push_back(p);
	}
	return Ok(std::move(created));
}

} // namespace scriptx
