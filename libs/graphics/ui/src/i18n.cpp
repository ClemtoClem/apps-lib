// Définitions de ui/i18n.hpp — adaptateur SDL3 de foundation.i18n.
#include "ui/i18n.hpp"

#include <sdl3/core/locale.hpp>

namespace ui {

std::vector<std::string> SystemLanguages() {
	std::vector<std::string> out;
	for (const sdl3::Locale &l : sdl3::locale::Preferred()) {
		if (l.language.CStr() && *l.language.CStr())
			out.emplace_back(l.language.CStr());
	}
	if (out.empty())
		out = i18n::SystemLanguages();
	return out;
}

} // namespace ui
