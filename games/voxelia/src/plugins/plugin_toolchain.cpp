// Voxelia — compilation des plugins (fiches plugin.toml) par cpp-maker.
#include "voxelia/plugins/plugin_toolchain.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>

#include <dataio/documents/toml.hpp>
#include <i18n/i18n.hpp>

namespace voxelia {

namespace fs = std::filesystem;

namespace {

/// Vrai si un fichier de `dir` (ou `dir` lui-même) est plus récent que `stamp`.
bool NewerThan(const fs::path &dir, fs::file_time_type stamp) {
	std::error_code ec;
	if (!fs::is_directory(dir, ec)) {
		const auto t = fs::last_write_time(dir, ec);
		return !ec && t > stamp;
	}
	for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code fileError;
		if (const auto t = it->last_write_time(fileError); !fileError && t > stamp) // un dossier change quand un fichier disparaît
			return true;
	}
	return false;
}

/// En-têtes du SDK : fournis avec le jeu, à côté du dossier `plugins`.
fs::path SdkDirectory(const fs::path &pluginDir) { return pluginDir.parent_path().parent_path() / "include" / "voxelia" / "plugins"; }

} // namespace

fs::path FindCppMaker() {
	if (const char *v = std::getenv("CPP_MAKER"); v && *v)
		return v;
	return "cpp-maker";
}

fs::path FindProjectRoot(const fs::path &from) {
	std::error_code ec;
	for (fs::path p = fs::weakly_canonical(from, ec); !p.empty(); p = p.parent_path()) {
		if (fs::is_regular_file(p / "project.toml", ec))
			return p;
		if (p == p.parent_path())
			break;
	}
	return {};
}

Result<PluginTarget, std::string> FindPluginTarget(const fs::path &pluginDir) {
	std::error_code ec;
	const fs::path dir = fs::weakly_canonical(pluginDir, ec);
	std::ifstream in(dir / "plugin.toml", std::ios::binary);
	if (!in)
		return Err(i18n::Msg("plugin.build.no_manifest", dir.string()));
	dataio::TomlDocument doc;
	if (auto error = doc.DecodeStr(std::string(std::istreambuf_iterator<char>(in), {})))
		return Err(i18n::Msg("plugin.build.bad_manifest", dir.string()));
	PluginTarget t;
	t.directory = dir;
	t.name = dir.filename().string();
	t.projectRoot = FindProjectRoot(dir);
	if (t.projectRoot.empty())
		return Err(i18n::Msg("plugin.build.no_project", dir.string()));
	std::string out((*(*doc.GetRoot())["plugin"])["out"]->AsString());
	t.library = t.projectRoot / (out.empty() ? "plugins" : out) / (t.name + ".so");
	return Ok(std::move(t));
}

std::string PluginToml(const fs::path &pluginDir) {
	std::error_code ec;
	const fs::path dir = fs::weakly_canonical(pluginDir, ec), root = FindProjectRoot(dir);
	const fs::path bin = dir.parent_path().parent_path() / "plugins_bin";
	return std::format(R"([plugin]
name = "{}"
version = "0.1.0"
language = "c++"
cxx_standard = "c++23"
out = "{}"

[sources]
dirs = ["src"]

[include]
private = ["src", "include", "../../include"]

[dependencies]
modules = ["foundation.core", "foundation.math"]

[flags]
cxxflags = ["-fexceptions", "-O2", "-fno-gnu-unique"]
)",
					   dir.filename().string(), root.empty() ? "plugins_bin" : bin.lexically_relative(root).generic_string());
}

bool PluginUpToDate(const PluginTarget &t) {
	std::error_code ec;
	const auto stamp = fs::last_write_time(t.library, ec);
	if (ec)
		return false;
	for (const fs::path &p : {t.directory / "plugin.toml", t.directory / "src", t.directory / "include", SdkDirectory(t.directory)})
		if (NewerThan(p, stamp))
			return false;
	return true;
}

sdl3::ProcessOptions CppMakerCommand(const fs::path &projectRoot, const std::vector<std::string> &args) {
	sdl3::ProcessOptions o;
	o.args = {FindCppMaker().string(), "--no-color", "-C", projectRoot.string()};
	o.args.insert(o.args.end(), args.begin(), args.end());
	return o;
}

PluginBuildResult BuildPluginLibrary(const fs::path &pluginDir) {
	PluginBuildResult r;
	auto target = FindPluginTarget(pluginDir);
	if (!target) {
		r.log = target.Error();
		return r;
	}
	r.library = target.Value().library;
	if (PluginUpToDate(target.Value())) {
		r.ok = true;
		return r;
	}
	std::error_code ec;
	auto run = sdl3::Process::Run(CppMakerCommand(target.Value().projectRoot, {"build", target.Value().name}));
	if (!run) { // jeu installé sans cpp-maker : la bibliothèque livrée suffit
		r.ok = fs::is_regular_file(r.library, ec);
		r.log = i18n::Msg("plugin.build.no_cpp_maker", FindCppMaker().string(), run.Error());
		return r;
	}
	const sdl3::ProcessOutput &out = run.Value();
	r.log.assign(out.data.begin(), out.data.end());
	r.ok = out.exitCode == 0 && fs::is_regular_file(r.library, ec);
	if (r.ok) // rien à refaire selon cpp-maker : la date de la bibliothèque le retient
		fs::last_write_time(r.library, fs::file_time_type::clock::now(), ec);
	return r;
}

// ── Commandes en arrière-plan ───────────────────────────────────────────────

namespace {

/// Texte sans séquences d'échappement de terminal (couleurs) ni retours chariot.
std::string PlainText(std::string_view s) {
	std::string out;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
			for (i += 2; i < s.size() && (s[i] < '@' || s[i] > '~'); ++i) {
			}
			continue;
		}
		if (s[i] != '\r')
			out += s[i];
	}
	return out;
}

} // namespace

bool CommandRunner::Start(std::vector<Command> commands) {
	if (m_running)
		return false;
	Cancel();
	m_running = true;
	m_succeeded = false;
	m_finished = m_result = false;
	m_lastStart = m_lines.size();
	m_thread = std::jthread([this, commands = std::move(commands)](std::stop_token stop) { Run(stop, commands); });
	return true;
}

void CommandRunner::Cancel() {
	if (m_thread.joinable()) {
		m_thread.request_stop();
		m_thread.join();
	}
}

void CommandRunner::Run(std::stop_token stop, const std::vector<Command> &commands) {
	const auto send = [this](std::string line) {
		std::scoped_lock lock(m_mutex);
		m_received.push_back(std::move(line));
	};
	bool ok = true;
	for (const Command &command : commands) {
		send("$ " + command.title);
		auto process = sdl3::Process::Create(command.options);
		if (!process) {
			send(std::format("{} : {}", command.title, process.Error()));
			ok = false;
			break;
		}
		auto out = process.Value().StdoutStream();
		std::string pending;
		char buffer[4096];
		std::optional<int> exitCode;
		for (bool killed = false;;) {
			if (stop.stop_requested() && !killed)
				killed = process.Value().Kill(false);
			const size_t n = out ? out->Read(buffer, sizeof buffer) : 0; // ne bloque pas
			pending.append(buffer, n);
			for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1))
				send(PlainText(std::string_view(pending).substr(0, end)));
			if (n > 0)
				continue;
			if (exitCode) // terminé, et plus rien à lire
				break;
			if (const auto code = process.Value().Wait(false))
				exitCode = *code;
			else
				std::this_thread::sleep_for(std::chrono::milliseconds(15));
		}
		if (!pending.empty())
			send(PlainText(pending));
		if (ok = *exitCode == 0 && !stop.stop_requested(); !ok)
			break;
	}
	std::scoped_lock lock(m_mutex);
	m_finished = true;
	m_result = ok;
}

bool CommandRunner::Poll() {
	if (!m_running)
		return false;
	bool finished = false;
	{
		std::scoped_lock lock(m_mutex);
		m_revision += m_received.size();
		std::ranges::move(m_received, std::back_inserter(m_lines));
		m_received.clear();
		finished = m_finished;
		m_succeeded = m_result;
	}
	if (constexpr size_t kMax = 20000; m_lines.size() > kMax) {
		const size_t drop = m_lines.size() - kMax;
		m_lines.erase(m_lines.begin(), m_lines.begin() + std::ptrdiff_t(drop));
		m_lastStart -= std::min(m_lastStart, drop);
	}
	if (finished)
		m_running = false;
	return finished;
}

std::string CommandRunner::LastOutput() const {
	std::string out;
	for (size_t i = m_lastStart; i < m_lines.size(); ++i)
		(out += m_lines[i]) += '\n';
	return out;
}

void CommandRunner::Print(std::string line) {
	m_lines.push_back(std::move(line));
	++m_revision;
}

void CommandRunner::Clear() {
	m_lines.clear();
	m_lastStart = 0;
	++m_revision;
}

std::vector<CommandRunner::Command> PluginBuildCommands(const std::vector<fs::path> &pluginDirs, bool test) {
	std::vector<CommandRunner::Command> out;
	std::string names;
	fs::path pluginsDir;
	for (const fs::path &dir : pluginDirs) {
		const auto target = FindPluginTarget(dir);
		if (!target)
			continue;
		const PluginTarget &t = target.Value();
		out.push_back({"cpp-maker build " + t.name, CppMakerCommand(t.projectRoot, {"build", t.name})});
		names += (names.empty() ? "" : ",") + t.name;
		pluginsDir = t.directory.parent_path();
	}
	std::error_code ec;
	const fs::path self = fs::read_symlink("/proc/self/exe", ec);
	if (test && !out.empty() && !ec) {
		sdl3::ProcessOptions o;
		o.args = {self.string(), "--plugins", pluginsDir.string(), "--test-plugins", names};
		out.push_back({"voxelia --test-plugins " + names, std::move(o)});
	}
	return out;
}

} // namespace voxelia
