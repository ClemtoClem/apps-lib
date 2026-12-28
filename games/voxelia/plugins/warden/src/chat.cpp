// Discussion : mots refusés (config.json, « warden.words »), répétitions, majuscules.
#include <cctype>

#include "warden_plugin.hpp"

namespace guard {

namespace {

struct Talk {
	std::string last;
	int repeats = 0;
	int64_t tick = 0;
};
struct Talks {
	std::map<std::string, Talk> byPlayer;
};

/// Minuscules sans accents courants ni signes : « B.i.d.u.l.e » se lit « bidule ».
std::string Plain(std::string_view text) {
	std::string out;
	for (const char c : text)
		if (const auto u = static_cast<unsigned char>(c); u >= 0x80 || std::isalnum(u))
			out += u < 0x80 ? char(std::tolower(u)) : c;
	return out;
}

bool Shouting(std::string_view text) {
	const auto upper = std::ranges::count_if(text, [](unsigned char c) { return std::isupper(c) != 0; });
	const auto lower = std::ranges::count_if(text, [](unsigned char c) { return std::islower(c) != 0; });
	return upper >= 12 && upper > 4 * lower;
}

/// Motif du refus (clé i18n) ; vide : le message passe.
std::string_view Reason(std::string_view name, std::string_view text) {
	const std::string plain = Plain(text);
	const Value words = content::Config("warden.words");
	for (const Value &w : words.Items())
		if (const std::string word = Plain(w.AsString()); !word.empty() && plain.contains(word))
			return "plugin.warden.reason.word";
	if (Shouting(text))
		return "plugin.warden.reason.shouting";
	Talk &t = State<Talks>().byPlayer[std::string(name)];
	const int64_t now = game::Tick();
	t.repeats = plain == t.last && now - t.tick < 20 * 60 ? t.repeats + 1 : 0;
	t.last = plain;
	t.tick = now;
	return t.repeats >= 3 ? "plugin.warden.reason.spam" : std::string_view();
}

} // namespace

void RegisterChat() {
	voxel::On("player_chat", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		const std::string name = ev.Str("name");
		if (Trusted(p) || !voxel::Setting("filter").Truthy())
			return true;
		const std::string_view reason = Reason(name, ev.Str("text"));
		if (reason.empty())
			return true;
		game::Say(p, i18n::Msg("plugin.warden.msg.chat.refused", i18n::Msg(reason)));
		(void)warden::Warn(name, i18n::Msg(reason));
		return false;
	});
}

} // namespace guard
