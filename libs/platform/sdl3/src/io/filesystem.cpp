// Définitions de sdl3/filesystem.hpp
#include "sdl3/io/filesystem.hpp"

#include <filesystem>
#include <string>

#include <core/paths.hpp>

namespace sdl3 {

namespace filesystem {

String BasePath() {
    const char *p = SDL_GetBasePath();
    return String(p ? p : "");
}

std::filesystem::path LocateResource(std::string_view relative) {
	namespace fs = std::filesystem;
	const fs::path rel(relative);
	if (rel.empty() || rel.is_absolute())
		return rel;
	std::error_code ec;
	auto search = [&](fs::path dir) -> std::optional<fs::path> {
		for (int depth = 0; depth < 8 && !dir.empty(); ++depth) {
			if (fs::exists(dir / rel, ec))
				return (dir / rel).lexically_normal();
			const fs::path parent = dir.parent_path();
			if (parent == dir)
				break;
			dir = parent;
		}
		return std::nullopt;
	};
	if (auto found = search(fs::current_path(ec)))
		return *found == fs::current_path(ec) / rel ? rel : *found; // chemin court quand il suffit
	if (const String base = BasePath(); !base.IsEmpty())
		if (auto found = search(fs::path(base.CStr()).lexically_normal()))
			return *found;
	return rel;
}

Option<String> PrefPath(const String &org, const String &app) {
    char *p = SDL_GetPrefPath(org.c_str(), app.c_str());
    if (!p)
        return NONE;
    String s(p);
    SDL_free(p);
    return Some(s);
}

String AppDataDir(StringView app) {
    std::filesystem::path dir = core::AppDataDir(std::string_view(app.data(), app.size()));
#if defined(SDL_PLATFORM_ANDROID)
    // Stockage interne exact de l'application (utilisateur secondaire, profil professionnel…).
    if (const char *internal = SDL_GetAndroidInternalStoragePath(); internal && *internal)
        dir = std::filesystem::path(internal) / "apps-lib" / std::string(app.data(), app.size());
#endif
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return String((dir.string() + "/").c_str());
}

String AppConfigDir(StringView app) {
#if defined(SDL_PLATFORM_WINDOWS) || defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_EMSCRIPTEN)
    return AppDataDir(app);
#else
    std::filesystem::path base;
    if (const char *xdg = SDL_getenv("XDG_CONFIG_HOME"); xdg && *xdg == '/')
        base = xdg;
    else if (const char *home = SDL_getenv("HOME"); home && *home)
        base = std::filesystem::path(home) / ".config";
    else
        return AppDataDir(app);
    const std::filesystem::path dir = base / "apps-lib" / std::string(app.data(), app.size());
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
        return AppDataDir(app);
    return String((dir.string() + "/").c_str());
#endif
}

String AppConfigFile(StringView app, StringView name) {
    const std::string file(name.data(), name.size());
    const std::filesystem::path target = std::filesystem::path(AppConfigDir(app).c_str()) / file;
    const std::filesystem::path legacy = std::filesystem::path(AppDataDir(app).c_str()) / file;
    std::error_code ec;
    if (legacy != target && !std::filesystem::exists(target, ec) && std::filesystem::is_regular_file(legacy, ec)) {
        std::filesystem::rename(legacy, target, ec);
        if (ec) { // autre système de fichiers : copie puis suppression de l'ancien
            ec.clear();
            if (std::filesystem::copy_file(legacy, target, ec) && !ec)
                std::filesystem::remove(legacy, ec);
        }
    }
    return String(target.string().c_str());
}

String CurrentDirectory() {
    char *p = SDL_GetCurrentDirectory();
    String s(p ? p : "");
    if (p)
        SDL_free(p);
    return s;
}

bool EnumerateDirectory(const String &path, std::function<bool(const char *, const char *)> fn) {
    struct Ctx {
        std::function<bool(const char *, const char *)> fn;
    };
    Ctx ctx{std::move(fn)};
    auto cb = [](void *ud, const char *dirname, const char *fname) -> SDL_EnumerationResult {
        auto *c = static_cast<Ctx *>(ud);
        return c->fn(dirname, fname) ? SDL_ENUM_CONTINUE : SDL_ENUM_SUCCESS;
    };
    return SDL_EnumerateDirectory(path.c_str(), cb, &ctx);
}

bool Rename(const String &oldPath, const String &newPath) {
    return SDL_RenamePath(oldPath.c_str(), newPath.c_str());
}

bool CopyFile(const String &oldPath, const String &newPath) {
    return SDL_CopyFile(oldPath.c_str(), newPath.c_str());
}

Option<sdl3::PathInfo> PathInfo(const String &path) {
    SDL_PathInfo info{};
    if (!SDL_GetPathInfo(path.c_str(), &info))
        return NONE;
    return Some(sdl3::PathInfo(info));
}

std::vector<String> Glob(const String &path, const String &pattern, bool caseInsensitive) {
    int count = 0;
    char **items =
        SDL_GlobDirectory(path.IsEmpty() ? nullptr : path.c_str(), pattern.IsEmpty() ? nullptr : pattern.c_str(),
                          caseInsensitive ? SDL_GLOB_CASEINSENSITIVE : 0, &count);
    if (!items)
        return {};
    std::vector<String> out;
    out.reserve(size_t(count));
    for (int i = 0; i < count; ++i)
        out.emplace_back(items[i]);
    SDL_free(items);
    return out;
}

} // namespace filesystem

} // namespace sdl3
