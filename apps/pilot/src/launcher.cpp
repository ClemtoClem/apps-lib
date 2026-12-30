#include "pilot/launcher.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>

#if defined(__unix__) || defined(__APPLE__)
#define PILOT_UNIX 1
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace pilot {

namespace fs = std::filesystem;
using remote::Error;
using remote::ErrorCode;

std::vector<std::string> CleanEnvironment(const std::vector<std::string> &variables) {
	std::map<std::string, std::string> all;
	for (const std::string &v : variables)
		if (const size_t equal = v.find('='); equal != std::string::npos)
			all[v.substr(0, equal)] = v.substr(equal + 1);
	if (!all.contains("SNAP"))
		return variables;
	// VS Code garde les valeurs d'avant le paquet dans `NOM_VSCODE_SNAP_ORIG` (vide : la variable n'existait pas).
	constexpr std::string_view kSaved = "_VSCODE_SNAP_ORIG";
	std::map<std::string, std::string> clean;
	for (const auto &[name, value] : all)
		if (!name.ends_with(kSaved) && !name.starts_with("SNAP"))
			clean[name] = value;
	for (const auto &[name, value] : all)
		if (name.ends_with(kSaved)) {
			const std::string original = name.substr(0, name.size() - kSaved.size());
			if (value.empty())
				clean.erase(original);
			else
				clean[original] = value;
		}
	std::vector<std::string> out;
	for (const auto &[name, value] : clean) {
		if (value.find("/snap/") == std::string::npos) {
			out.push_back(name + '=' + value);
			continue;
		}
		std::string kept; // listes de chemins : seuls ceux du paquet partent
		for (size_t at = 0; at <= value.size();) {
			const size_t end = std::min(value.find(':', at), value.size());
			const std::string_view item = std::string_view(value).substr(at, end - at);
			if (item.find("/snap/") == std::string_view::npos && !item.empty())
				kept += (kept.empty() ? "" : ":") + std::string(item);
			at = end + 1;
		}
		if (!kept.empty())
			out.push_back(name + '=' + kept);
	}
	return out;
}

fs::path BinaryDirectory(std::string_view argv0) {
	std::error_code ec;
	if (const fs::path self = fs::read_symlink("/proc/self/exe", ec); !ec)
		return self.parent_path();
	return fs::absolute(fs::path(argv0), ec).parent_path();
}

#if PILOT_UNIX

namespace {

/// Fin du texte de sortie d'une application qui n'a pas démarré.
std::string Tail(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	const std::string text((std::istreambuf_iterator<char>(in)), {});
	return text.size() > 1500 ? "…" + text.substr(text.size() - 1500) : text;
}

} // namespace

Result<remote::Instance, Error> Launch(const LaunchRequest &request) {
	if (std::ranges::find(kApps, std::string_view(request.app), &AppInfo::name) == std::end(kApps)) {
		std::vector<std::string> names;
		for (const AppInfo &a : kApps)
			names.emplace_back(a.name);
		return Err(Error{ErrorCode::NotFound, std::format("unknown application '{}'", request.app), remote::Object({{"applications", remote::Strings(names)}})});
	}
	const fs::path binary = request.binaries / request.app;
	if (::access(binary.c_str(), X_OK) != 0)
		return Err(Error{ErrorCode::NotFound, std::format("{} is missing: build it with 'cpp-maker build {}'", binary.string(), request.app)});

	std::error_code ec;
	fs::create_directories(request.sockets.parent_path(), ec);
	(void)::mkdir(request.sockets.c_str(), 0700); // l'application en vérifie le propriétaire et les droits
	const fs::path log = request.sockets / (request.app + ".log");

	std::vector<std::string> arguments = {binary.string(), "--remote=" + request.sockets.string()};
	arguments.insert(arguments.end(), request.arguments.begin(), request.arguments.end());
	std::vector<std::string> variables;
	for (char **v = environ; v && *v; ++v)
		variables.emplace_back(*v);
	variables = CleanEnvironment(variables);
	const auto pointers = [](std::vector<std::string> &texts) {
		std::vector<char *> out;
		for (std::string &t : texts)
			out.push_back(t.data());
		out.push_back(nullptr);
		return out;
	};
	const std::vector<char *> argv = pointers(arguments), envp = pointers(variables);

	// Entrée et sorties séparées des nôtres : la sortie du service est un protocole, un texte étranger le casserait.
	posix_spawn_file_actions_t files;
	posix_spawn_file_actions_init(&files);
	posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_addopen(&files, STDOUT_FILENO, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
	posix_spawn_file_actions_adddup2(&files, STDOUT_FILENO, STDERR_FILENO);
	posix_spawnattr_t attributes;
	posix_spawnattr_init(&attributes);
	sigset_t defaults;
	sigemptyset(&defaults);
	sigaddset(&defaults, SIGPIPE);
	sigaddset(&defaults, SIGINT);
	posix_spawnattr_setsigdefault(&attributes, &defaults);
	posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF); // survit au terminal et au service
	pid_t pid = 0;
	const int failure = posix_spawn(&pid, binary.c_str(), &files, &attributes, argv.data(), envp.data());
	posix_spawnattr_destroy(&attributes);
	posix_spawn_file_actions_destroy(&files);
	if (failure != 0)
		return Err(Error{ErrorCode::Failed, std::format("{} could not be started: {}", binary.string(), std::strerror(failure))});

	const auto deadline = std::chrono::steady_clock::now() + request.timeout;
	while (std::chrono::steady_clock::now() < deadline) {
		for (remote::Instance &i : remote::Discover(request.sockets))
			if (i.pid == int64_t(pid)) {
				std::thread([pid] { (void)::waitpid(pid, nullptr, 0); }).detach(); // sa fin ne laisse pas de processus zombie
				return Ok(std::move(i));
			}
		if (int status = 0; ::waitpid(pid, &status, WNOHANG) == pid)
			return Err(Error{ErrorCode::Failed, std::format("{} stopped while starting; its last output: {}", request.app, Tail(log))});
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	return Err(Error{ErrorCode::Timeout, std::format("{} (pid {}) runs but does not accept requests after {} s", request.app, pid, request.timeout.count() / 1000)});
}

#else

Result<remote::Instance, Error> Launch(const LaunchRequest &) { return Err(Error{ErrorCode::Failed, "launching applications is only supported on Unix systems"}); }

#endif

} // namespace pilot
