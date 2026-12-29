#include "core/text_break.hpp"

#include <algorithm>

#include "core/string.hpp"

namespace unicode {

bool IsCjk(char32_t cp) noexcept {
	return (cp >= 0x2E80 && cp <= 0x312F) ||   // radicaux, ponctuation, hiragana, katakana, bopomofo
		   (cp >= 0x3190 && cp <= 0x4DBF) ||   // kanbun, katakana phonétique, extension A
		   (cp >= 0x4E00 && cp <= 0x9FFF) ||   // idéogrammes unifiés
		   (cp >= 0xF900 && cp <= 0xFAFF) ||   // idéogrammes de compatibilité
		   (cp >= 0xFE30 && cp <= 0xFE4F) ||   // formes verticales
		   (cp >= 0xFF00 && cp <= 0xFFEF) ||   // pleine et demi-chasse
		   (cp >= 0x20000 && cp <= 0x3FFFF);   // extensions B et suivantes
}

bool ForbiddenAtLineStart(char32_t cp) noexcept {
	static constexpr std::u32string_view kSet = U"、。，．・：；？！）］｝〕〉》」』】〙〗〟’”»…‥ー々ゝゞヽヾ゛゜～〜％‰℃"
												U"ぁぃぅぇぉっゃゅょゎゕゖァィゥェォッャュョヮヵヶ"
												U",.:;?!)]}%";
	return kSet.find(cp) != std::u32string_view::npos;
}

bool ForbiddenAtLineEnd(char32_t cp) noexcept {
	static constexpr std::u32string_view kSet = U"（［｛〔〈《「『【〘〖〝‘“«([{￥＄";
	return kSet.find(cp) != std::u32string_view::npos;
}

bool CanBreakBetween(char32_t before, char32_t after) noexcept {
	if (!IsCjk(before) && !IsCjk(after))
		return false;
	return !ForbiddenAtLineEnd(before) && !ForbiddenAtLineStart(after);
}

size_t SegmentEnd(std::string_view text, size_t from) noexcept {
	size_t i = from;
	char32_t previous = 0;
	while (i < text.size()) {
		if (text[i] == ' ' || text[i] == '\n')
			return i;
		size_t next = i;
		const char32_t cp = DecodeUtf8(text, next);
		if (i > from && CanBreakBetween(previous, cp))
			return i;
		previous = cp;
		i = next;
	}
	return text.size();
}

std::string FoldForSearch(std::string_view text) {
	struct Group {
		std::u32string_view letters;
		std::string_view base;
	};
	static constexpr Group kGroups[] = {
		{U"ÀÁÂÃÄÅàáâãäåĀāĂăĄą", "a"}, {U"ÇçĆćĈĉĊċČč", "c"}, {U"ĎďĐđÐð", "d"},	{U"ÈÉÊËèéêëĒēĔĕĖėĘęĚě", "e"}, {U"ĜĝĞğĠġĢģ", "g"},
		{U"ÌÍÎÏìíîïĨĩĪīĬĭĮįİı", "i"}, {U"ĹĺĻļĽľŁł", "l"},	{U"ÑñŃńŅņŇň", "n"}, {U"ÒÓÔÕÖØòóôõöøŌōŎŏŐő", "o"}, {U"ŔŕŖŗŘř", "r"},
		{U"ŚśŜŝŞşŠš", "s"},			  {U"ŢţŤťŦŧ", "t"},		{U"ÙÚÛÜùúûüŨũŪūŬŭŮůŰűŲų", "u"}, {U"ÝýÿŸŶŷ", "y"},	 {U"ŹźŻżŽž", "z"},
		{U"Œœ", "oe"},				  {U"Ææ", "ae"},		{U"ß", "ss"},
	};
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size();) {
		char32_t cp = DecodeUtf8(text, i);
		if (cp >= 0xFF01 && cp <= 0xFF5E)
			cp -= 0xFEE0;
		if (cp < 0x80) {
			out.push_back(cp >= U'A' && cp <= U'Z' ? char(cp + 32) : char(cp));
			continue;
		}
		if (cp >= 0x300 && cp <= 0x36F) // accent combinant
			continue;
		if (cp <= 0x17F) {
			const auto group = std::ranges::find_if(kGroups, [cp](const Group &g) { return g.letters.contains(cp); });
			if (group != std::end(kGroups)) {
				out += group->base;
				continue;
			}
		} else if (cp >= 0x30A1 && cp <= 0x30F6) {
			cp -= 0x60;
		} else if (cp >= 0x410 && cp <= 0x42F) {
			cp += 0x20;
		}
		AppendUtf8(out, cp);
	}
	return out;
}

std::string FileSlug(std::string_view name, std::string_view fallback) {
	std::string out;
	for (const char c : FoldForSearch(name)) {
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			out.push_back(c);
		else if (!out.empty() && out.back() != '-')
			out.push_back('-');
	}
	while (!out.empty() && out.back() == '-')
		out.pop_back();
	return out.empty() ? std::string(fallback) : out;
}

size_t CharBoundary(std::string_view text, size_t at) noexcept {
	at = std::min(at, text.size());
	while (at > 0 && at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80)
		--at;
	return at;
}

} // namespace unicode
