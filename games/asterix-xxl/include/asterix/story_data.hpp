#pragma once
// Métadonnées des scènes ; les textes sont dans games/asterix-xxl/i18n/<langue>.json
// (clés « story.<id>.<ligne> »), générées par tools/extract_story.py.
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

namespace asterix::story {

struct Scene {
	const char *id;
	const char *where;
	size_t count;
};

/// Clé i18n de la ligne `line` de la scène `sceneId`.
[[nodiscard]] inline std::string LineKey(std::string_view sceneId, size_t line) {
	return std::format("story.{}.{}", sceneId, line);
}

extern const Scene kScenes[];
extern const size_t kSceneCount;

} // namespace asterix::story
