// Modules `sys`, `time`, `random` et `process`.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <random>
#include <thread>

#include <sys/wait.h>
#include <unistd.h>

#include "internal.hpp"

namespace stdlib {

namespace {

Value LocalDate(double ts) {
	const auto t = static_cast<std::time_t>(std::floor(ts));
	std::tm tm{};
	localtime_r(&t, &tm);
	Map m;
	m.emplace("year", Value(tm.tm_year + 1900));
	m.emplace("month", Value(tm.tm_mon + 1));
	m.emplace("day", Value(tm.tm_mday));
	m.emplace("hour", Value(tm.tm_hour));
	m.emplace("minute", Value(tm.tm_min));
	m.emplace("second", Value(tm.tm_sec));
	m.emplace("weekday", Value(tm.tm_wday == 0 ? 7 : tm.tm_wday)); // 1 lundi … 7 dimanche
	m.emplace("yearday", Value(tm.tm_yday + 1));
	return Value(std::move(m));
}

std::string FormatTime(double ts, std::string_view fmt) {
	const auto t = static_cast<std::time_t>(std::floor(ts));
	std::tm tm{};
	localtime_r(&t, &tm);
	char buf[512];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral" // format choisi par le script (comme strftime en C)
	const size_t n = std::strftime(buf, sizeof buf, std::string(fmt).c_str(), &tm);
#pragma GCC diagnostic pop
	return std::string(buf, n);
}

double Now() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

} // namespace

void RegisterSys(Registrar &vm, const std::shared_ptr<Session> &session) {
	// ── sys ───────────────────────────────────────────────────────────────
	vm.RegisterNativeModule("sys", [session](script::Interpreter &interp) {
		List args;
		for (const std::string &a : session->options.args)
			args.emplace_back(a);
		List modules;
		for (const std::string &m : interp.NativeModuleNames())
			modules.emplace_back(m);
		return Table("sys")
			.Set("args", Value(std::move(args)))
			.Set("script", Value(session->options.script.string()))
			.Set("platform", Value("linux"))
			.Set("version", Value("1.0.0"))
			.Set("modules", Value(std::move(modules)))
			.Set("gui", Value(session->options.gui))
			.Fn("env", [](std::string name, std::optional<std::string> fallback) -> Value {
				const char *v = std::getenv(name.c_str());
				return v ? Value(std::string(v)) : (fallback ? Value(*fallback) : Value());
			})
			.Fn("setenv", [](std::string name, std::string value) { return setenv(name.c_str(), value.c_str(), 1) == 0; })
			.Fn("exit", [s = session.get()](std::optional<double> code) -> Result<Value, std::string> {
				s->exitCode = code ? static_cast<int>(*code) : 0;
				return Err(std::string(kExitMarker));
			})
			.Fn("write", [s = session.get()](Value v) { s->Out(v.ToString()); })
			.Fn("eprint", [s = session.get()](Value v) {
				s->Err(v.ToString());
				s->Err("\n");
			})
			.Fn("input", [s = session.get()](std::optional<std::string> prompt) -> Value {
				if (prompt)
					s->Out(*prompt);
				std::string line;
				if (!std::getline(std::cin, line))
					return Value(); // fin de l'entrée
				return Value(std::move(line));
			})
			.Fn("cpu_count", [] { return static_cast<double>(std::max(1u, std::thread::hardware_concurrency())); })
			.Fn("pid", [] { return static_cast<double>(getpid()); })
			.Build();
	});

	// ── time ──────────────────────────────────────────────────────────────
	vm.RegisterNativeModule("time", [session](script::Interpreter &) {
		static const auto start = std::chrono::steady_clock::now();
		return Table("time")
			.Fn("now", [] { return Now(); })
			.Fn("clock", [] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); })
			.Fn("ms", [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); })
			// Refusé en profil confiné : une pause figerait l'hôte (image d'un jeu, éditeur).
			.Fn("sleep", [session](double seconds) -> Result<Value, std::string> {
				if (session->options.profile == Profile::Sandboxed)
					return Err(std::string("time.sleep indisponible dans ce contexte (profil confiné)"));
				if (seconds > 0)
					std::this_thread::sleep_for(std::chrono::duration<double>(std::min(seconds, 86400.0)));
				return Ok(Value());
			})
			.Fn("date", [](std::optional<double> ts) { return LocalDate(ts ? *ts : Now()); })
			.Fn("format", [](std::string fmt, std::optional<double> ts) { return FormatTime(ts ? *ts : Now(), fmt); })
			.Fn("iso", [](std::optional<double> ts) { return FormatTime(ts ? *ts : Now(), "%Y-%m-%dT%H:%M:%S"); })
			.Build();
	});

	// ── random ────────────────────────────────────────────────────────────
	vm.RegisterNativeModule("random", [](script::Interpreter &) {
		auto rng = std::make_shared<std::mt19937_64>(std::random_device{}());
		return Table("random")
			.Fn("seed", [rng](double s) { rng->seed(static_cast<uint64_t>(s)); })
			.Fn("random", [rng] { return std::uniform_real_distribution<double>(0.0, 1.0)(*rng); })
			.Fn("uniform", [rng](double a, double b) { return std::uniform_real_distribution<double>(std::min(a, b), std::max(a, b))(*rng); })
			.Fn("int", [rng](double a, double b) { // bornes incluses
				const auto lo = static_cast<int64_t>(std::min(a, b)), hi = static_cast<int64_t>(std::max(a, b));
				return static_cast<double>(std::uniform_int_distribution<int64_t>(lo, hi)(*rng));
			})
			.Fn("gauss", [rng](std::optional<double> mean, std::optional<double> sigma) {
				return std::normal_distribution<double>(mean.value_or(0.0), std::max(0.0, sigma.value_or(1.0)))(*rng);
			})
			.Fn("choice", [rng](Value list) -> Value {
				const List *l = list.AsList();
				if (!l || l->empty())
					return Value();
				return (*l)[std::uniform_int_distribution<size_t>(0, l->size() - 1)(*rng)];
			})
			.Fn("shuffle", [rng](Value list) {
				if (List *l = list.AsList())
					std::shuffle(l->begin(), l->end(), *rng);
				return list;
			})
			.Fn("sample", [rng](Value list, double k) -> Value {
				List out;
				if (const List *l = list.AsList()) {
					out = *l;
					std::shuffle(out.begin(), out.end(), *rng);
					out.resize(std::min(out.size(), static_cast<size_t>(std::max(0.0, k))));
				}
				return Value(std::move(out));
			})
			.Build();
	});

	// ── process ───────────────────────────────────────────────────────────
	vm.RegisterNativeModule("process", [](script::Interpreter &) {
		return Table("process")
			// process.run(commande) → {code, out} : sortie standard et d'erreur capturées.
			.Fn("run", [](std::string cmd) -> Result<Value, std::string> {
				FILE *pipe = popen((cmd + " 2>&1").c_str(), "r");
				if (!pipe)
					return Err(std::format("impossible de lancer « {} »", cmd));
				std::string out;
				char buf[4096];
				size_t n;
				while ((n = std::fread(buf, 1, sizeof buf, pipe)) > 0)
					out.append(buf, n);
				const int status = pclose(pipe);
				Map m;
				m.emplace("code", Value(WIFEXITED(status) ? WEXITSTATUS(status) : -1));
				m.emplace("out", Value(std::move(out)));
				return Ok(Value(std::move(m)));
			})
			// process.shell(commande) → code de sortie ; la sortie va au terminal.
			.Fn("shell", [](std::string cmd) {
				const int status = std::system(cmd.c_str());
				return static_cast<double>(WIFEXITED(status) ? WEXITSTATUS(status) : -1);
			})
			.Fn("cwd", [] { return std::filesystem::current_path().string(); })
			.Fn("chdir", [](std::string dir) {
				std::error_code ec;
				std::filesystem::current_path(dir, ec);
				return !ec;
			})
			.Build();
	});
}

} // namespace stdlib
