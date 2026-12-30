#pragma once
// Texte français affiché pour un message du noyau (clé ou `sandbox::Phrase`).
#include <string_view>

#include <ui/i18n.hpp>

inline String Shown(std::string_view text) {
	static bool loaded = false;
	if (!loaded || ui::CurrentLanguage() != "fr") // un autre test a pu changer la langue
		loaded = i18n::Setup({.appName = "sandbox", .source = "fr", .fallback = "fr", .language = "fr"}).ok;
	return String(i18n::Localize(ui::Tr(text)));
}
