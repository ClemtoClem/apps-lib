#include <cpp-maker/test.hpp>

#include <string>
#include <string_view>
#include <vector>

#include <core/text_break.hpp>

namespace {
std::vector<std::string> Segments(std::string_view text) {
	std::vector<std::string> out;
	for (size_t i = 0; i < text.size();) {
		if (text[i] == ' ' || text[i] == '\n') {
			++i;
			continue;
		}
		const size_t end = unicode::SegmentEnd(text, i);
		out.emplace_back(text.substr(i, end - i));
		i = end;
	}
	return out;
}
} // namespace

TEST(TextBreak_LatinOnlyAtSpaces) {
	CHECK(Segments("Créer un monde") == (std::vector<std::string>{"Créer", "un", "monde"}));
	CHECK(Segments("l'été, déjà") == (std::vector<std::string>{"l'été,", "déjà"}));
}

TEST(TextBreak_CjkKinsoku) {
	// Coupure entre idéogrammes, jamais avant « 。 » ni « っ », jamais après « 「 ».
	CHECK(Segments("世界。") == (std::vector<std::string>{"世", "界。"}));
	CHECK(Segments("「世界」") == (std::vector<std::string>{"「世", "界」"}));
	CHECK(Segments("待って") == (std::vector<std::string>{"待っ", "て"}));
	CHECK(Segments("サーバー") == (std::vector<std::string>{"サー", "バー"}));
	// Mot latin dans une phrase : insécable.
	CHECK(Segments("按F10键") == (std::vector<std::string>{"按", "F10", "键"}));
}

TEST(TextBreak_CharBoundary) {
	const std::string_view s = "é世a";
	CHECK_EQ(unicode::CharBoundary(s, 1), size_t(0));
	CHECK_EQ(unicode::CharBoundary(s, 2), size_t(2));
	CHECK_EQ(unicode::CharBoundary(s, 4), size_t(2));
	CHECK_EQ(unicode::CharBoundary(s, 5), size_t(5));
	CHECK_EQ(unicode::CharBoundary(s, 99), s.size());
}

TEST(TextBreak_FoldForSearch) {
	CHECK_EQ(unicode::FoldForSearch("Épée d'ACIER"), std::string("epee d'acier"));
	CHECK_EQ(unicode::FoldForSearch("Œuf, naïf, Straße"), std::string("oeuf, naif, strasse"));
	CHECK_EQ(unicode::FoldForSearch("e\u0301"), std::string("e"));
	CHECK_EQ(unicode::FoldForSearch("ＡＢ１"), std::string("ab1"));
	CHECK_EQ(unicode::FoldForSearch("カタカナ"), unicode::FoldForSearch("かたかな"));
	CHECK_EQ(unicode::FoldForSearch("石头"), std::string("石头"));
}
