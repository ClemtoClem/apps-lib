// Définitions de sdl3/filesystem.hpp
#include "sdl3/io/filesystem.hpp"

#include <filesystem>
#include <string>

namespace sdl3 {

namespace filesystem {

String BasePath() {
    const char *p = SDL_GetBasePath();
    return String(p ? p : "");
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
    if (auto pref = PrefPath("apps-lib", String(app)))
        return *pref;
    return String("data/") + String(app) + "/";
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
