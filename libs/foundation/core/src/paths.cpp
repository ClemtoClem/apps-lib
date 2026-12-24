#include "core/paths.hpp"

#include <cstdlib>
#include <fstream>
#include <system_error>

#if !defined(_WIN32)
#include <pwd.h>
#include <unistd.h>
#endif

namespace core {

namespace fs = std::filesystem;

fs::path UserDataRoot(Platform platform, const EnvLookup &env, std::string_view package) {
	auto under = [&](const char *name, const char *sub = "") -> fs::path {
		const std::string base = env(name);
		return base.empty() ? fs::path() : fs::path(base) / sub;
	};
	fs::path base;
	switch (platform) {
	case Platform::Windows:
		base = under("APPDATA");
		if (base.empty())
			base = under("USERPROFILE", "AppData/Roaming");
		break;
	case Platform::Android:
		if (!package.empty())
			base = fs::path("/data/data") / package / "files";
		break;
	case Platform::Apple: base = under("HOME", "Library/Application Support"); break;
	case Platform::Linux:
		if (const std::string xdg = env("XDG_DATA_HOME"); xdg.starts_with('/')) // relatif : ignoré (norme XDG)
			base = xdg;
		else
			base = under("HOME", ".local/share");
		break;
	}
	return base.empty() ? fs::path() : base / "apps-lib";
}

fs::path UserDataRoot() {
	auto env = [](const char *name) -> std::string {
		const char *v = std::getenv(name);
		if (v && *v)
			return v;
#if !defined(_WIN32)
		if (std::string_view(name) == "HOME") // variable absente (service, cron) : compte de l'utilisateur
			if (const passwd *user = getpwuid(getuid()); user && user->pw_dir)
				return user->pw_dir;
#endif
		return {};
	};
	std::string package;
#if defined(__ANDROID__)
	// Le nom du processus est celui du paquet (suivi de « :service » pour un processus annexe).
	std::getline(std::ifstream("/proc/self/cmdline"), package, '\0');
	package = package.substr(0, package.find(':'));
#endif
	if (fs::path root = UserDataRoot(CurrentPlatform(), env, package); !root.empty())
		return root;
	std::error_code ec;
	return fs::temp_directory_path(ec) / "apps-lib";
}

fs::path AppDataDir(std::string_view app) { return UserDataRoot() / app; }

} // namespace core
