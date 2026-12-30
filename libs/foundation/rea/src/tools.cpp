// Découverte d'outils externes et exécution contrôlée de processus (POSIX).
#include "rea/tools.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <format>
#include <map>

#if defined(__unix__) || defined(__APPLE__)
#define REA_POSIX 1
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace rea {

namespace fs = std::filesystem;

namespace {

bool ExecutableFile(const fs::path &path) {
	std::error_code ec;
	if (!fs::is_regular_file(path, ec))
		return false;
#ifdef REA_POSIX
	return ::access(path.c_str(), X_OK) == 0;
#else
	return true;
#endif
}

std::string EnvString(const char *name) {
	const char *v = std::getenv(name);
	return v ? std::string(v) : std::string();
}

std::string ReadSmallFile(const fs::path &path, size_t maxBytes = 4096) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return {};
	std::string data;
	data.resize(maxBytes);
	in.read(data.data(), std::streamsize(maxBytes));
	data.resize(size_t(in.gcount()));
	return data;
}

/// Cherche un fichier sous `root` (profondeur bornée), pour les installations Ghidra.
fs::path FindUnder(const fs::path &root, std::string_view filename, int maxDepth) {
	std::error_code ec;
	if (root.empty() || !fs::is_directory(root, ec))
		return {};
	std::vector<fs::path> dirs{root};
	for (int depth = 0; depth < maxDepth && !dirs.empty(); ++depth) {
		std::vector<fs::path> next;
		for (const fs::path &dir : dirs) {
			const fs::path direct = dir / filename;
			if (ExecutableFile(direct) || fs::is_regular_file(direct, ec))
				return direct;
			std::error_code iterEc;
			for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, iterEc), end; !iterEc && it != end; it.increment(iterEc)) {
				std::error_code typeEc;
				if (it->is_directory(typeEc))
					next.push_back(it->path());
			}
		}
		dirs = std::move(next);
	}
	return {};
}

std::string JadxVersion(const fs::path &root) {
	// re-tools/jadx/.version existe à côté de bin/.
	const std::string v = ReadSmallFile(root / ".version");
	if (!v.empty()) {
		std::string out = v;
		while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
			out.pop_back();
		return out;
	}
	return {};
}

std::string GhidraVersion(const fs::path &headless) {
	// <ghidra>/support/analyzeHeadless -> <ghidra>/Ghidra/application.properties
	fs::path root = headless.parent_path().parent_path();
	for (const fs::path &candidate : {root / "Ghidra" / "application.properties", root / "application.properties"}) {
		std::ifstream in(candidate);
		if (!in)
			continue;
		std::string line;
		while (std::getline(in, line))
			if (line.starts_with("application.version="))
				return line.substr(std::strlen("application.version="));
	}
	return {};
}

} // namespace

fs::path FindReToolsDirectory() {
	if (const std::string env = EnvString("RE_TOOLS_DIR"); !env.empty()) {
		std::error_code ec;
		if (fs::is_directory(env, ec))
			return fs::path(env);
	}
	for (const fs::path &candidate : {fs::path("/home/clement/development/re-tools"), fs::path("/opt/re-tools"), fs::path("/usr/local/share/re-tools")}) {
		std::error_code ec;
		if (fs::is_directory(candidate, ec))
			return candidate;
	}
	return {};
}

std::string FindExecutable(std::string_view name) {
	if (name.empty())
		return {};
	const fs::path reTools = FindReToolsDirectory();
	if (name.find('/') != std::string_view::npos) {
		const fs::path p(name);
		if (ExecutableFile(p))
			return p.string();
		return {};
	}
	if (!reTools.empty()) {
		const fs::path bin = reTools / "bin" / std::string(name);
		if (ExecutableFile(bin))
			return bin.string();
	}
	const std::string pathEnv = EnvString("PATH");
	for (size_t start = 0; start <= pathEnv.size();) {
		const size_t end = std::min(pathEnv.find(':', start), pathEnv.size());
		const std::string dir = pathEnv.substr(start, end - start);
		if (!dir.empty()) {
			const fs::path candidate = fs::path(dir) / std::string(name);
			if (ExecutableFile(candidate))
				return candidate.string();
		}
		start = end + 1;
	}
	return {};
}

std::vector<ExternalTool> DetectTools() {
	std::vector<ExternalTool> tools;
	const fs::path reTools = FindReToolsDirectory();
	const auto add = [&](std::string id, std::string name, std::string category, std::string found, std::string version, std::string role) {
		ExternalTool t;
		t.id = std::move(id);
		t.name = std::move(name);
		t.category = std::move(category);
		t.available = !found.empty();
		t.path = std::move(found);
		t.version = std::move(version);
		t.role = std::move(role);
		tools.push_back(std::move(t));
	};

	// Ghidra : chercher analyzeHeadless dans re-tools/ghidra puis PATH.
	fs::path ghidra = FindExecutable("analyzeHeadless");
	if (ghidra.empty() && !reTools.empty())
		ghidra = FindUnder(reTools / "ghidra", "analyzeHeadless", 5);
	std::string ghidraVersion;
	if (!ghidra.empty())
		ghidraVersion = GhidraVersion(ghidra);
	add("ghidra", "Ghidra (headless)", "decompiler", ghidra.empty() ? std::string() : ghidra.string(), ghidraVersion, "analyse et décompilation multi-architectures (projets éphémères)");

	// JADX.
	fs::path jadx = FindExecutable("jadx");
	if (jadx.empty() && !reTools.empty()) {
		for (const fs::path &candidate : {reTools / "jadx" / "bin" / "jadx", reTools / "jadx" / "jadx" / "bin" / "jadx"})
			if (ExecutableFile(candidate)) {
				jadx = candidate;
				break;
			}
	}
	std::string jadxVersion;
	if (!jadx.empty())
		jadxVersion = JadxVersion(jadx.parent_path().parent_path());
	add("jadx", "JADX", "android", jadx.empty() ? std::string() : jadx.string(), jadxVersion, "décompilation Java/Kotlin d'APK, DEX, JAR et classes");

	// apktool, Frida, ADB et outils système.
	const auto findOr = [&](const char *name, std::initializer_list<fs::path> candidates) {
		std::string found = FindExecutable(name);
		if (!found.empty())
			return found;
		for (const fs::path &candidate : candidates)
			if (ExecutableFile(candidate))
				return candidate.string();
		return std::string();
	};
	add("apktool", "apktool", "android", findOr("apktool", {reTools / "bin" / "apktool"}), {}, "décodage des ressources et du manifeste APK");
	add("frida", "Frida", "debugger", findOr("frida", {reTools / "bin" / "frida"}), {}, "instrumentation dynamique de processus");
	add("frida-trace", "frida-trace", "debugger", findOr("frida-trace", {reTools / "bin" / "frida-trace"}), {}, "traçage dynamique d'appels");
	add("adb", "Android Debug Bridge", "android", FindExecutable("adb"), {}, "transfert et diagnostic sur appareil Android");
	add("objdump", "objdump", "binary", FindExecutable("objdump"), {}, "désassemblage et en-têtes GNU binutils");
	add("readelf", "readelf", "binary", FindExecutable("readelf"), {}, "inspection ELF GNU binutils");
	add("nm", "nm", "binary", FindExecutable("nm"), {}, "table des symboles");
	add("strings", "strings", "binary", FindExecutable("strings"), {}, "extraction de chaînes");
	add("gdb", "GDB", "debugger", FindExecutable("gdb"), {}, "débogueur symbolique");
	add("lldb", "LLDB", "debugger", FindExecutable("lldb"), {}, "débogueur LLVM");
	add("rizin", "Rizin", "decompiler", FindExecutable("rizin"), {}, "analyse binaire et désassemblage");
	add("radare2", "radare2", "decompiler", FindExecutable("radare2"), {}, "analyse binaire et désassemblage");
	add("yara", "YARA", "binary", FindExecutable("yara"), {}, "moteur de règles de détection");
	add("binwalk", "binwalk", "firmware", FindExecutable("binwalk"), {}, "analyse et extraction de firmware");
	add("unblob", "unblob", "firmware", FindExecutable("unblob"), {}, "extraction de conteneurs et firmwares");
	add("upx", "UPX", "binary", FindExecutable("upx"), {}, "décompression d'exécutables UPX");
	add("dotnet", "dotnet", "runtime", FindExecutable("dotnet"), {}, "runtime .NET (Il2CppDumper, outils gérés)");
	add("python3", "Python 3", "runtime", FindExecutable("python3"), {}, "scripts d'analyse");
	add("java", "Java", "runtime", FindExecutable("java"), {}, "exécution de JADX, apktool et scripts Ghidra");
	add("file", "file", "binary", FindExecutable("file"), {}, "identification de type de fichier");
	if (!reTools.empty()) {
		const std::string il2cpp = FindUnder(reTools / "il2cppdumper", "Il2CppDumper.dll", 4).string();
		add("il2cppdumper", "Il2CppDumper", "android", il2cpp, {}, "dump des métadonnées Unity IL2CPP");
		const std::string cpp2il = FindUnder(reTools / "cpp2il", "Cpp2IL", 4).string();
		add("cpp2il", "Cpp2IL", "android", cpp2il, {}, "analyse des binaires Unity IL2CPP");
	}
	return tools;
}

ProcessResult RunProcess(const std::vector<std::string> &arguments, std::string_view stdinText, int timeoutMs) {
	ProcessResult result;
	if (arguments.empty())
		return result;
#ifdef REA_POSIX
	int inPipe[2] = {-1, -1}, outPipe[2] = {-1, -1}, errPipe[2] = {-1, -1};
	if (::pipe(inPipe) != 0 || ::pipe(outPipe) != 0 || ::pipe(errPipe) != 0) {
		for (int *fd : {&inPipe[0], &inPipe[1], &outPipe[0], &outPipe[1], &errPipe[0], &errPipe[1]})
			if (*fd >= 0)
				::close(*fd);
		return result;
	}
	std::vector<char *> argv;
	argv.reserve(arguments.size() + 1);
	for (const std::string &a : arguments)
		argv.push_back(const_cast<char *>(a.c_str()));
	argv.push_back(nullptr);
	const pid_t pid = ::fork();
	if (pid < 0) {
		for (int *fd : {&inPipe[0], &inPipe[1], &outPipe[0], &outPipe[1], &errPipe[0], &errPipe[1]})
			::close(*fd);
		return result;
	}
	if (pid == 0) {
		::setpgid(0, 0);
		::dup2(inPipe[0], STDIN_FILENO);
		::dup2(outPipe[1], STDOUT_FILENO);
		::dup2(errPipe[1], STDERR_FILENO);
		::close(inPipe[0]);
		::close(inPipe[1]);
		::close(outPipe[0]);
		::close(outPipe[1]);
		::close(errPipe[0]);
		::close(errPipe[1]);
		::execvp(argv[0], argv.data());
		::_exit(127);
	}
	::setpgid(pid, pid);
	result.started = true;
	::close(inPipe[0]);
	::close(outPipe[1]);
	::close(errPipe[1]);
	for (int fd : {inPipe[1], outPipe[0], errPipe[0]}) {
		const int flags = ::fcntl(fd, F_GETFL, 0);
		if (flags >= 0)
			(void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	}
	size_t written = 0;
	bool inOpen = !stdinText.empty();
	if (!inOpen)
		::close(inPipe[1]);
	const auto start = std::chrono::steady_clock::now();
	const auto deadline = start + std::chrono::milliseconds(std::max(1, timeoutMs));
	bool outOpen = true, errOpen = true;
	int status = 0;
	bool childDone = false;
	constexpr size_t kMaxCapture = size_t(8) << 20;
	char buffer[8192];
	while ((inOpen || outOpen || errOpen) && !result.timedOut) {
		if (!childDone && ::waitpid(pid, &status, WNOHANG) == pid)
			childDone = true;
		struct pollfd fds[3];
		nfds_t count = 0;
		int inIdx = -1, outIdx = -1, errIdx = -1;
		if (inOpen) {
			inIdx = int(count);
			fds[count++] = {inPipe[1], POLLOUT, 0};
		}
		if (outOpen) {
			outIdx = int(count);
			fds[count++] = {outPipe[0], POLLIN, 0};
		}
		if (errOpen) {
			errIdx = int(count);
			fds[count++] = {errPipe[0], POLLIN, 0};
		}
		const auto now = std::chrono::steady_clock::now();
		if (now >= deadline) {
			result.timedOut = true;
			break;
		}
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
		const int ready = ::poll(fds, count, int(std::min<long long>(remaining, 200)));
		if (ready < 0 && errno != EINTR)
			break;
		if (inIdx >= 0 && (fds[inIdx].revents & (POLLOUT | POLLERR | POLLHUP)) != 0) {
			const ssize_t n = ::write(inPipe[1], stdinText.data() + written, stdinText.size() - written);
			if (n > 0)
				written += size_t(n);
			if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
				::close(inPipe[1]);
				inOpen = false;
			} else if (written >= stdinText.size()) {
				::close(inPipe[1]);
				inOpen = false;
			}
		}
		auto drain = [&](int idx, int fd, std::string &dest, bool &open) {
			if (idx < 0 || (fds[idx].revents & (POLLIN | POLLHUP | POLLERR)) == 0)
				return;
			for (;;) {
				const ssize_t n = ::read(fd, buffer, sizeof(buffer));
				if (n > 0) {
					if (dest.size() < kMaxCapture)
						dest.append(buffer, size_t(std::min<size_t>(size_t(n), kMaxCapture - dest.size())));
				} else if (n == 0) {
					::close(fd);
					open = false;
					return;
				} else {
					if (errno == EAGAIN || errno == EWOULDBLOCK)
						return;
					::close(fd);
					open = false;
					return;
				}
			}
		};
		drain(outIdx, outPipe[0], result.stdoutText, outOpen);
		drain(errIdx, errPipe[0], result.stderrText, errOpen);
		if (childDone && !outOpen && !errOpen)
			break;
	}
	if (inOpen)
		::close(inPipe[1]);
	if (outOpen)
		::close(outPipe[0]);
	if (errOpen)
		::close(errPipe[0]);
	if (result.timedOut) {
		::kill(-pid, SIGKILL);
		::kill(pid, SIGKILL);
	}
	if (!childDone) {
		while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
		}
	}
	if (WIFEXITED(status))
		result.exitCode = WEXITSTATUS(status);
	else if (WIFSIGNALED(status))
		result.exitCode = 128 + WTERMSIG(status);
	return result;
#else
	(void)stdinText;
	(void)timeoutMs;
	(void)result;
	return result;
#endif
}

ToolCommand BuildJadxCommand(const fs::path &input, const fs::path &outputDir) {
	ToolCommand cmd;
	cmd.tool = "jadx";
	cmd.description = "décompilation Java/Kotlin avec JADX";
	std::string exe = FindExecutable("jadx");
	if (exe.empty())
		exe = "jadx";
	cmd.arguments = {exe, "-d", fs::absolute(outputDir).string(), "--show-bad-code", fs::absolute(input).string()};
	cmd.outputs = {outputDir.string()};
	return cmd;
}

ToolCommand BuildApktoolCommand(const fs::path &input, const fs::path &outputDir) {
	ToolCommand cmd;
	cmd.tool = "apktool";
	cmd.description = "décodage des ressources et du manifeste APK avec apktool";
	std::string exe = FindExecutable("apktool");
	if (exe.empty())
		exe = "apktool";
	cmd.arguments = {exe, "d", "-f", "-o", fs::absolute(outputDir).string(), fs::absolute(input).string()};
	cmd.outputs = {outputDir.string()};
	return cmd;
}

ToolCommand BuildGhidraDecompileCommand(const fs::path &input, const fs::path &workDir, const fs::path &outputFile) {
	ToolCommand cmd;
	cmd.tool = "ghidra";
	cmd.description = "analyse et décompilation headless avec Ghidra";
	std::string exe = FindExecutable("analyzeHeadless");
	if (exe.empty()) {
		if (const fs::path reTools = FindReToolsDirectory(); !reTools.empty())
			exe = FindUnder(reTools / "ghidra", "analyzeHeadless", 5).string();
	}
	if (exe.empty())
		exe = "analyzeHeadless";
	const fs::path projectDir = workDir / "ghidra-project";
	cmd.arguments = {exe, fs::absolute(projectDir).string(), "ReaProject", "-import", fs::absolute(input).string(), "-scriptPath",
					 fs::absolute(workDir).string(), "-postScript", "DecompileAll.java", fs::absolute(outputFile).string(), "-analysisTimeoutPerFile", "300", "-deleteProject"};
	cmd.outputs = {outputFile.string()};
	return cmd;
}

ToolCommand BuildFridaTraceCommand(const fs::path &program, const fs::path &outputFile) {
	ToolCommand cmd;
	cmd.tool = "frida-trace";
	cmd.description = "traçage dynamique avec frida-trace";
	std::string exe = FindExecutable("frida-trace");
	if (exe.empty())
		exe = "frida-trace";
	cmd.arguments = {exe, "-f", fs::absolute(program).string()};
	if (!outputFile.empty()) {
		cmd.arguments.push_back("-o");
		cmd.arguments.push_back(fs::absolute(outputFile).string());
		cmd.outputs.push_back(outputFile.string());
	}
	return cmd;
}

ToolCommand BuildAdbDevicesCommand() {
	ToolCommand cmd;
	cmd.tool = "adb";
	cmd.description = "liste des appareils Android connectés";
	std::string exe = FindExecutable("adb");
	if (exe.empty())
		exe = "adb";
	cmd.arguments = {exe, "devices", "-l"};
	return cmd;
}

namespace {

constexpr std::string_view kGhidraScript = R"(// DecompileAll.java — script Ghidra headless : décompile toutes les fonctions vers un fichier C.
// @category REA
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionManager;
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

public class DecompileAll extends GhidraScript {
	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		File output = new File(args.length > 0 ? args[0] : "decompiled.c");
		DecompInterface iface = new DecompInterface();
		iface.openProgram(currentProgram);
		try (PrintWriter out = new PrintWriter(new FileWriter(output))) {
			FunctionManager fm = currentProgram.getFunctionManager();
			for (Function f : fm.getFunctions(true)) {
				out.println("/* " + f.getName() + " @ " + f.getEntryPoint() + " */");
				DecompileResults r = iface.decompileFunction(f, 60, monitor);
				if (r != null && r.decompileCompleted() && r.getDecompiledFunction() != null)
					out.println(r.getDecompiledFunction().getC());
				else
					out.println("/* décompilation indisponible */");
			}
		}
		iface.dispose();
	}
}
)";

Result<ProcessResult, String> EnsureAndRun(const ToolCommand &cmd, int timeoutMs, const char *toolName) {
	std::error_code ec;
	for (const std::string &out : cmd.outputs) {
		const fs::path parent = fs::path(out).parent_path();
		if (!parent.empty())
			fs::create_directories(parent, ec);
	}
	if (!cmd.arguments.empty() && !ExecutableFile(cmd.arguments[0]))
		return Err(String(std::format("outil {} introuvable : {}", toolName, cmd.arguments[0])));
	ProcessResult result = RunProcess(cmd.arguments, {}, timeoutMs);
	if (!result.started)
		return Err(String(std::format("impossible de lancer {}", toolName)));
	if (result.timedOut)
		return Err(String(std::format("{} a dépassé le délai de {} ms", toolName, timeoutMs)));
	if (result.exitCode != 0)
		return Err(String(std::format("{} a échoué (code {}) : {}", toolName, result.exitCode, result.stderrText.substr(0, 400))));
	return Ok(std::move(result));
}

} // namespace

Result<ProcessResult, String> DecompileWithGhidra(const fs::path &input, const fs::path &workDir, const fs::path &outputFile, int timeoutMs) {
	std::error_code ec;
	fs::create_directories(workDir, ec);
	if (ec)
		return Err(String(std::format("création de « {} » impossible : {}", workDir.string(), ec.message())));
	{
		std::ofstream script(workDir / "DecompileAll.java", std::ios::binary);
		if (!script)
			return Err("écriture du script Ghidra impossible");
		script << kGhidraScript;
	}
	return EnsureAndRun(BuildGhidraDecompileCommand(input, workDir, outputFile), timeoutMs, "Ghidra");
}

Result<ProcessResult, String> DecompileWithJadx(const fs::path &input, const fs::path &outputDir, int timeoutMs) {
	return EnsureAndRun(BuildJadxCommand(input, outputDir), timeoutMs, "JADX");
}

Result<ProcessResult, String> DecodeApkWithApktool(const fs::path &input, const fs::path &outputDir, int timeoutMs) {
	return EnsureAndRun(BuildApktoolCommand(input, outputDir), timeoutMs, "apktool");
}

} // namespace rea
