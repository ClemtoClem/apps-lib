#include "sdl3/render/font_catalog.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <utility>

#include <core/log.hpp>

#include "sdl3/io/filesystem.hpp"

namespace sdl3 {
namespace {

constexpr std::string_view kRegular[] = {
	"assets/fonts/Noto/Sans/NotoSans-Regular.ttf",
	"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
	"/usr/share/fonts/noto/NotoSans-Regular.ttf",
	"/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
	"/system/fonts/Roboto-Regular.ttf", // Android
	"/system/fonts/RobotoStatic-Regular.ttf",
	"/system/fonts/DroidSans.ttf",
	"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
	"/usr/share/fonts/TTF/DejaVuSans.ttf",
	"/usr/share/fonts/dejavu/DejaVuSans.ttf",
	"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
	"/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
	"/System/Library/Fonts/Supplemental/Arial.ttf",
	"/Library/Fonts/Arial.ttf",
	"C:/Windows/Fonts/segoeui.ttf",
	"C:/Windows/Fonts/arial.ttf",
};

constexpr std::string_view kMono[] = {
	"assets/fonts/JetBrainsMono/NoLigatures/JetBrainsMonoNLMono-Regular.ttf",
	"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
	"/usr/share/fonts/TTF/DejaVuSansMono.ttf",
	"/usr/share/fonts/dejavu/DejaVuSansMono.ttf",
	"/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
	"/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
	"/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
	"/system/fonts/DroidSansMono.ttf", // Android
	"/system/fonts/CutiveMono.ttf",
	"C:/Windows/Fonts/consola.ttf",
	"/System/Library/Fonts/Menlo.ttc",
};

constexpr std::string_view kSymbols[] = {
	"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
	"/usr/share/fonts/TTF/DejaVuSans.ttf",
	"/usr/share/fonts/dejavu/DejaVuSans.ttf",
	"/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",
	"/usr/share/fonts/noto/NotoSansSymbols2-Regular.ttf",
	"/usr/share/fonts/truetype/noto/NotoSansSymbols-Regular.ttf",
	"/system/fonts/NotoSansSymbols-Regular-Subsetted.ttf", // Android
	"/system/fonts/NotoSansSymbols-Regular-Subsetted2.ttf",
	"C:/Windows/Fonts/seguisym.ttf",
	"/System/Library/Fonts/Apple Symbols.ttf",
};

constexpr std::string_view kJapanese = "assets/fonts/Noto/CJK/NotoSansJP-Regular.otf";
constexpr std::string_view kSimplified = "assets/fonts/Noto/CJK/NotoSansSC-Regular.otf";
/// Collections couvrant chinois, japonais et coréen (faces JP, KR, SC, TC pour Noto Sans CJK).
constexpr std::string_view kCjk[] = {
	"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
	"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
	"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
	"/system/fonts/NotoSansCJK-Regular.ttc", // Android
	"/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
	"C:/Windows/Fonts/msyh.ttc",
	"C:/Windows/Fonts/msgothic.ttc",
	"C:/Windows/Fonts/malgun.ttf",
	"/System/Library/Fonts/PingFang.ttc",
};

constexpr std::string_view kThai[] = {
	"/usr/share/fonts/truetype/noto/NotoSansThai-Regular.ttf",
	"/usr/share/fonts/noto/NotoSansThai-Regular.ttf",
	"/usr/share/fonts/google-noto/NotoSansThai-Regular.ttf",
	"/system/fonts/NotoSansThai-Regular.ttf", // Android
	"C:/Windows/Fonts/leelawui.ttf",
	"/System/Library/Fonts/Thonburi.ttc",
};

/// Chemin utilisable d'un candidat ; vide s'il n'existe pas.
std::string Resolve(std::string_view candidate) {
	std::error_code ec;
	const std::filesystem::path path = filesystem::LocateResource(candidate);
	return !candidate.empty() && std::filesystem::is_regular_file(path, ec) ? path.string() : std::string();
}

std::string FromEnvironment(const char *variable) {
	const char *value = std::getenv(variable);
	return value ? Resolve(value) : std::string();
}

/// Face de Noto Sans CJK pour une langue (0 : japonais).
int CjkFace(std::string_view language) noexcept {
	if (language.starts_with("ko"))
		return 1;
	if (!language.starts_with("zh"))
		return 0;
	return language.starts_with("zh-T") || language.starts_with("zh-H") ? 3 : 2;
}

std::string gLanguage;
uint64_t gLanguageVersion = 0;

} // namespace

std::string FirstFont(std::span<const std::string_view> candidates) {
	for (const std::string_view candidate : candidates)
		if (std::string path = Resolve(candidate); !path.empty())
			return path;
	return {};
}

std::string DeriveBold(std::string_view regular) {
	static constexpr std::pair<std::string_view, std::string_view> kPairs[] = {
		{"-Regular.", "-Bold."},	{"-Regular.", "-SemiBold."},	{"-R.ttf", "-B.ttf"},		{"DejaVuSans.ttf", "DejaVuSans-Bold.ttf"},
		{"DejaVuSansMono.ttf", "DejaVuSansMono-Bold.ttf"},			{"consola.ttf", "consolab.ttf"}, {"segoeui.ttf", "segoeuib.ttf"},
		{"arial.ttf", "arialbd.ttf"}, {"Arial.ttf", "Arial Bold.ttf"}, {"msyh.ttc", "msyhbd.ttc"}, {"malgun.ttf", "malgunbd.ttf"},
	};
	for (const auto &[from, to] : kPairs) {
		const size_t at = regular.rfind(from);
		if (at == std::string_view::npos)
			continue;
		std::string path(regular);
		path.replace(at, from.size(), to);
		if (path = Resolve(path); !path.empty())
			return path;
	}
	return {};
}

CanvasFontSet DefaultFontSet() {
	static const CanvasFontSet set = [] {
		CanvasFontSet s;
		s.regular = FromEnvironment("APPS_LIB_FONT");
		if (s.regular.empty())
			s.regular = FirstFont(kRegular);
		s.bold = DeriveBold(s.regular);
		s.mono = FromEnvironment("APPS_LIB_MONO_FONT");
		if (s.mono.empty())
			s.mono = FirstFont(kMono);
		s.icons = Resolve("assets/fonts/MaterialIcons-Regular.otf");
		return s;
	}();
	return set;
}

void SetTextLanguage(std::string_view code) {
	if (gLanguage == code)
		return;
	gLanguage = code;
	++gLanguageVersion;
}

const std::string &TextLanguage() noexcept { return gLanguage; }
uint64_t TextLanguageVersion() noexcept { return gLanguageVersion; }

const std::vector<FallbackFont> &FallbackChain() {
	static std::vector<FallbackFont> chain;
	static std::optional<uint64_t> version;
	if (version == gLanguageVersion)
		return chain;
	version = gLanguageVersion;
	chain.clear();
	const auto add = [](std::string path, int face = 0) {
		if (path.empty() || std::ranges::find(chain, path, &FallbackFont::path) != chain.end())
			return false;
		std::string bold = DeriveBold(path);
		chain.push_back({std::move(path), face, std::move(bold)});
		return true;
	};
	add(DefaultFontSet().mono); // flèches, filets et symboles usuels
	for (const std::string_view candidate : kSymbols)
		add(Resolve(candidate));
	// Variante de la langue d'abord ; l'autre complète les caractères qui lui manquent.
	const bool chinese = gLanguage.starts_with("zh");
	bool cjk = add(Resolve(chinese ? kSimplified : kJapanese));
	cjk |= add(Resolve(chinese ? kJapanese : kSimplified));
	for (const std::string_view candidate : kCjk)
		cjk |= add(Resolve(candidate), candidate.contains("NotoSansCJK") ? CjkFace(gLanguage) : 0);
	for (const std::string_view candidate : kThai)
		add(Resolve(candidate));
	if (!cjk)
		core::log::Warn("aucune police chinoise ou japonaise : installer « Noto Sans CJK » (paquet fonts-noto-cjk)");
	return chain;
}

} // namespace sdl3
