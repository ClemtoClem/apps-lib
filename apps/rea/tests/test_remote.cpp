// Application REA sans écran, pilotée par la socket JSON comme le ferait une IA via pilot.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <thread>

#include <cpp-maker/test.hpp>

#include <SDL3/SDL_hints.h>
#include <unistd.h>

#include "reaapp/app.hpp"

namespace fs = std::filesystem;
using remote::ErrorCode;
using remote::Json;
using remote::Object;

namespace {

struct Variable {
	const char *name;
	bool existed = false;
	std::string before{};
	Variable(const char *n, const std::string &value) : name(n) {
		if (const char *v = std::getenv(n)) {
			existed = true;
			before = v;
		}
		::setenv(n, value.c_str(), 1);
	}
	~Variable() {
		if (existed)
			::setenv(name, before.c_str(), 1);
		else
			::unsetenv(name);
	}
};

struct Client {
	std::optional<remote::Connection> link;

	bool Open(const fs::path &folder, const std::atomic<bool> &ended) {
		while (!ended) {
			if (const auto all = remote::Discover(folder); !all.empty())
				if (auto opened = remote::Connection::Open(all.front().path)) {
					link.emplace(std::move(opened.Value()));
					return true;
				}
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		return false;
	}
	Json Ask(std::string_view method, const Json &params = nullptr) {
		const remote::Outcome out = link->Call(method, params);
		if (!out)
			std::printf("  %s : %s\n", std::string(method).c_str(), out.Error().message.c_str());
		CHECK(out.IsOk());
		return out ? *out : Object();
	}
	void Refused(std::string_view method, const Json &params, ErrorCode code) {
		const remote::Outcome out = link->Call(method, params);
		CHECK(out.IsError());
		if (out.IsError())
			CHECK(out.Error().code == code);
	}
};

std::string Str(const Json &object, std::string_view path) {
	return std::string(object->At(StringView(path.data(), path.size()))->AsString());
}

std::string ReadFile(const fs::path &path) {
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

std::string CompileFixture(const fs::path &dir) {
	fs::create_directories(dir);
	const fs::path src = dir / "fixture.c";
	const fs::path bin = dir / "fixture";
	{
		std::ofstream f(src);
		f << "#include <stdio.h>\n"
			 "int add(int a, int b) { return a + b; }\n"
			 "int mul(int a, int b) { return a * b; }\n"
			 "int main(void) { printf(\"somme=%d\\n\", add(2, 3)); return mul(4, 5); }\n";
	}
	const std::string cmd = std::format("gcc -O0 -fstack-protector-all -o {} {}", bin.string(), src.string());
	if (std::system(cmd.c_str()) != 0)
		return {};
	return bin.string();
}

} // namespace

TEST(ReaRemote, DrivesApplication) {
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
	const fs::path folder = fs::temp_directory_path() / std::format("rea-remote-{}", ::getpid());
	fs::create_directories(folder);
	const std::string fixture = CompileFixture(folder / "src");
	if (fixture.empty())
		SKIP("gcc indisponible");
	std::atomic<bool> ended = false;
	int status = 0;
	{
		const Variable config("XDG_CONFIG_HOME", (folder / "config").string()), data("XDG_DATA_HOME", (folder / "data").string());
		reaapp::LaunchOptions launch;
		launch.language = "fr";
		launch.remote = true;
		launch.remoteFolder = folder / "socket";
		reaapp::ReaApp app(std::move(launch));
		app::AppConfig window;
		window.width = 1200;
		window.height = 800;
		window.customFrame = true;
		window.vsync = false;
		window.fixedFrameSeconds = 1.0 / 60.0;
		std::thread client([&] {
			Client c;
			if (!c.Open(folder / "socket", ended))
				return;
			Json state = c.Ask("app.state");
			CHECK(!(*state)["loaded"]->AsBool(true));
			c.Refused("document.open", Object({{"path", "fixture"}}), ErrorCode::InvalidParams);
			c.Refused("document.open", Object({{"path", (folder / "absent").string()}}), ErrorCode::NotFound);
			state = c.Ask("document.open", Object({{"path", fixture}}));
			CHECK((*state)["loaded"]->AsBool());
			CHECK_EQ(Str(state, "format"), std::string("ELF"));
			CHECK_EQ(Str(state, "architecture"), std::string("x86_64"));
			CHECK((*state)["function_count"]->AsInt() > 0);
			const Json info = c.Ask("binary.info");
			CHECK_EQ(Str(info, "format"), std::string("ELF"));
			CHECK_EQ(Str(info, "language"), std::string("C"));
			CHECK(Str(info, "toolchain").find("GCC") != std::string::npos);
			CHECK_EQ(std::string((*(*info)["hashes"])["sha256"]->AsString()).size(), size_t(64));
			CHECK((*(*info)["security"])["nx"]->AsBool());
			CHECK((*(*info)["counts"])["sections"]->AsInt() > 0);
			// Fonctions.
			const Json funcs = c.Ask("functions.list", Object({{"query", "main"}, {"limit", 20}}));
			CHECK((*funcs)["total"]->AsInt() >= 1);
			const Json first = (*(*funcs)["items"])[size_t(0)];
			CHECK_EQ(Str(first, "name"), std::string("main"));
			const std::string mainAddr = Str(first, "address");
			const Json fn = c.Ask("function.get", Object({{"name", "main"}}));
			CHECK((*fn)["total_instructions"]->AsInt() > 0);
			CHECK(Str(fn, "decompiled").find("main(") != std::string::npos);
			bool callsAdd = false;
			for (const Json &call : (*fn)["calls"]->AsArray())
				callsAdd = callsAdd || std::string((*call)["name"]->AsString()) == "add";
			CHECK(callsAdd);
			const Json byAddr = c.Ask("function.get", Object({{"address", mainAddr}}));
			CHECK_EQ(Str(byAddr, "name"), std::string("main"));
			c.Refused("function.get", Object(), ErrorCode::InvalidParams);
			c.Refused("function.get", Object({{"name", "fonction_absente"}}), ErrorCode::NotFound);
			// Désassemblage brut.
			const Json dis = c.Ask("disassemble", Object({{"address", mainAddr}, {"size", 16}}));
			CHECK(!(*dis)["lines"]->AsArray().empty());
			// Chaînes, imports, sections, métadonnées.
			const Json strings = c.Ask("strings.list", Object({{"query", "somme"}}));
			CHECK((*strings)["total"]->AsInt() >= 1);
			const Json imports = c.Ask("imports.list");
			bool hasPrintf = false;
			for (const Json &imp : (*imports)["items"]->AsArray())
				hasPrintf = hasPrintf || std::string((*imp)["name"]->AsString()) == "printf";
			CHECK(hasPrintf);
			const Json sections = c.Ask("sections.list");
			bool hasText = false;
			for (const Json &s : (*sections)["items"]->AsArray())
				hasText = hasText || std::string((*s)["name"]->AsString()) == ".text";
			CHECK(hasText);
			const Json meta = c.Ask("metadata.get", Object({{"group", "elf"}}));
			CHECK(!(*meta)["items"]->AsArray().empty());
			CHECK((*c.Ask("security.get"))["nx"]->AsBool());
			const Json sigs = c.Ask("signatures.list");
			CHECK((*sigs)["signatures"]->IsArray());
			CHECK((*sigs)["yara"]->IsArray());
			const Json ent = c.Ask("entropy.get");
			CHECK((*ent)["overall"]->AsNumber() > 0.0);
			CHECK(!(*ent)["regions"]->AsArray().empty());
			// YARA personnalisé.
			const Json yr = c.Ask("yara.scan", Object({{"rules", "rule Test { strings: $a = \"somme\" condition: any of them }"}}));
			CHECK_EQ((*yr)["rules_loaded"]->AsInt(), int64_t(1));
			CHECK(!(*yr)["matches"]->AsArray().empty());
			// Outils.
			const Json tools = c.Ask("tools.list");
			bool hasGhidra = false, hasJadx = false;
			for (const Json &t : (*tools)["items"]->AsArray()) {
				const std::string id((*t)["id"]->AsString());
				hasGhidra = hasGhidra || id == "ghidra";
				hasJadx = hasJadx || id == "jadx";
			}
			CHECK(hasGhidra);
			CHECK(hasJadx);
			// Annotations et projet.
			const Json ann = c.Ask("project.annotate", Object({{"address", mainAddr}, {"name", "renamed_main"}, {"comment", "point d'entrée"}}));
			CHECK_EQ(Str(ann, "name"), std::string("renamed_main"));
			const Json renamed = c.Ask("function.get", Object({{"name", "renamed_main"}, {"decompile", false}}));
			CHECK_EQ(Str(renamed, "display_name"), std::string("renamed_main"));
			const fs::path projectFile = folder / "projet.json";
			c.Ask("project.save", Object({{"path", projectFile.string()}}));
			CHECK(fs::exists(projectFile));
			c.Refused("project.save", Object({{"path", projectFile.string()}}), ErrorCode::Refused);
			c.Ask("project.open", Object({{"path", projectFile.string()}}));
			const Json annotations = c.Ask("project.annotations");
			CHECK_EQ((*annotations)["items"]->Size(), size_t(1));
			// Rapports.
			const fs::path reportMd = folder / "rapport.md";
			const Json report = c.Ask("report.export", Object({{"path", reportMd.string()}}));
			CHECK((*report)["bytes"]->AsInt() > 100);
			CHECK(ReadFile(reportMd).find("# Rapport REA") != std::string::npos);
			c.Refused("report.export", Object({{"path", reportMd.string()}}), ErrorCode::Refused);
			c.Ask("report.export", Object({{"path", reportMd.string()}, {"overwrite", true}, {"format", "json"}}));
			CHECK(ReadFile(reportMd).find("\"format_name\"") != std::string::npos);
			// Interface.
			CHECK((*c.Ask("view.show", Object({{"tab", "securite"}})))["shown"]->AsBool());
			c.Refused("view.show", Object({{"tab", "inconnu"}}), ErrorCode::InvalidParams);
			CHECK((*c.Ask("function.select", Object({{"name", "add"}})))["selected_function"]->IsObject());
			// Fermeture.
			CHECK((*c.Ask("app.quit"))["quitting"]->AsBool());
			if (!ended) {
				// Rien : l'application se ferme d'elle-même après app.quit.
			}
		});
		status = app.Run(window);
		ended = true;
		client.join();
	}
	std::error_code ec;
	fs::remove_all(folder, ec);
	CHECK_EQ(status, 0);
}

TEST(ReaHeadless, Report) {
	const fs::path folder = fs::temp_directory_path() / std::format("rea-headless-{}", ::getpid());
	const std::string fixture = CompileFixture(folder);
	if (fixture.empty())
		SKIP("gcc indisponible");
	const fs::path out = folder / "report.json";
	const auto written = reaapp::RunHeadlessReport(fixture, out, "json");
	REQUIRE(written.IsOk());
	CHECK(written.Value() > 100);
	const std::string text = ReadFile(out);
	CHECK(text.find("\"format_name\": \"ELF\"") != std::string::npos);
	CHECK(text.find("\"decompiled\"") != std::string::npos);
	std::error_code ec;
	fs::remove_all(folder, ec);
}
