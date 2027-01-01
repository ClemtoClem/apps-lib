// Définitions de mute/core/rules.hpp
#include "mute/core/rules.hpp"

#include <algorithm>
#include <cmath>

namespace mute {

namespace {

constexpr std::array<RuleSpec, kRules> kSpecs = {{
	{"speed", 0.3f, 2.f, 0.05f, 100.f, " %"},
	{"hearing", 0.f, 2.f, 0.05f, 100.f, " %"},
	{"light", 0.f, 2.f, 0.05f, 100.f, " %"},
	{"motion", 0.f, 2.f, 0.05f, 100.f, " %"},
	{"reaction", 0.1f, 2.f, 0.05f, 100.f, " %"},
	{"damage", 0.f, 2.f, 0.05f, 100.f, " %"},
	{"voice", 0.f, 2.f, 0.05f, 100.f, " %"},
	{"start", 0.f, 6.f, 1.f},
	{"most", 1.f, 10.f, 1.f},
	{"hunters", 1.f, 6.f, 1.f},
	{"grace", 0.f, 180.f, 5.f, 1.f, " s"},
	{"interval", 20.f, 300.f, 5.f, 1.f, " s"},
	{"stalk", 0.f, 1.f, 0.05f, 100.f, " %"},
	{"quiet", 20.f, 240.f, 5.f, 1.f, " s"},
	{"rest", 5.f, 90.f, 5.f, 1.f, " s"},
	{"finds", 0.f, 1.f, 0.05f, 100.f, " %"},
	{"quota", 0.1f, 0.8f, 0.01f, 100.f, " %"},
	{"minutes", 5.f, 40.f, 1.f, 1.f, " min"},
	{"spares", 0.f, 5.f, 1.f},
	{"shelter", 0.f, 1.f, 1.f},
	{"carry", 5.f, 120.f, 5.f, 1.f, " kg"},
	{"cart_load", 30.f, 500.f, 10.f, 1.f, " kg"},
	{"tools", 0.f, 6.f, 1.f},
}};

constexpr std::array<Scale, kRobotTraits> kRobotScales = {{
	{"speed", 1.9f, 4.9f},
	{"stealth", 64.f, 24.f},
	{"endurance", 2.f, 12.f},
	{"toughness", 40.f, 160.f},
	{"strength", 2.4f, 0.f},
	{"lamp", 5.f, 25.f},
}};

constexpr std::array<Scale, kMonsterTraits> kMonsterScales = {{
	{"speed", 1.f, 7.f},
	{"hearing", 80.f, 20.f},
	{"light", 0.f, 30.f},
	{"motion", 0.f, 20.f},
	{"reaction", 0.f, 2.f},
	{"strength", 0.f, 60.f},
}};

constexpr size_t kPacked = kRules * 2 + kRobotTraits + kSpecies * kMonsterTraits; ///< octets, sans le nom
constexpr float kDeaf = 1000.f; ///< seuil d'une créature sourde (dB)

// Vitesse, ouïe, lumière, vue, réactivité, coups, voix | départ, plus, chasse, sursis, intervalle, rôde, calme, répit, fouille, quota, minutes, secours, abri | robot, chariot (kg), outils de rechange
constexpr std::array<float, kRules> kCalm = {0.8f, 0.5f, 0.6f, 0.65f, 0.6f, 0.6f, 0.7f, 1, 2, 1, 60, 150, 0.f, 120, 45, 0.1f, 0.25f, 22, 2, 1, 40, 150, 3};
constexpr std::array<float, kRules> kStandard = {0.9f, 0.75f, 0.8f, 0.85f, 0.8f, 0.8f, 0.9f, 1, 3, 1, 45, 105, 0.05f, 75, 35, 0.2f, 0.32f, 20, 1, 1, 40, 150, 2};
constexpr std::array<float, kRules> kHard = {1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 2, 5, 2, 25, 75, 0.15f, 45, 25, 0.4f, 0.38f, 17, 1, 1, 40, 150, 1};
constexpr std::array<float, kRules> kNightmare = {1.1f, 1.25f, 1.2f, 1.15f, 1.3f, 1.15f, 1.15f, 3, 6, 2, 10, 55, 0.3f, 35, 15, 0.6f, 0.42f, 16, 0, 1, 40, 150, 0};

float Rounded(float value, float low, float high, float step) noexcept {
	if (!std::isfinite(value))
		value = low;
	return std::clamp(low + std::round((std::clamp(value, low, high) - low) / step) * step, low, high);
}
float RoundedScore(float score) noexcept { return Rounded(score, 0.f, 100.f, 1.f); }

/// Étapes depuis la borne basse : ce qui circule sur le réseau.
uint16_t StepOf(const RuleSpec &s, float value) noexcept { return uint16_t(std::lround((value - s.low) / s.step)); }

Rules Make(const std::array<float, kRules> &values, float stealth) {
	Rules r;
	r.values = values;
	r.robot[size_t(RobotTrait::Stealth)] = stealth;
	r.Snap();
	return r;
}

} // namespace

const RuleSpec &SpecOf(Rule rule) noexcept { return kSpecs[std::min(size_t(rule), kRules - 1)]; }
const Scale &ScaleOf(RobotTrait trait) noexcept { return kRobotScales[std::min(size_t(trait), kRobotTraits - 1)]; }
const Scale &ScaleOf(MonsterTrait trait) noexcept { return kMonsterScales[std::min(size_t(trait), kMonsterTraits - 1)]; }

const MonsterChart &NatureOf(Species species) noexcept {
	static const std::array<MonsterChart, kSpecies> kAll = [] {
		std::array<MonsterChart, kSpecies> all{};
		for (size_t i = 0; i < kSpecies; ++i) {
			const SpeciesDefinition &d = SpeciesDef(Species(i));
			const std::array<float, kMonsterTraits> real = {d.chaseSpeed, d.hearingDb, d.lightRange, d.sight, d.alert, d.damage};
			for (size_t t = 0; t < kMonsterTraits; ++t)
				all[i][t] = RoundedScore(kMonsterScales[t].Score(real[t]));
		}
		return all;
	}();
	return kAll[std::min(size_t(species), kSpecies - 1)];
}

Rules::Rules() noexcept : values(kStandard) {
	robot.fill(50.f);
	for (size_t i = 0; i < kSpecies; ++i)
		monsters[i] = NatureOf(Species(i));
	Snap();
}

SpeciesDefinition Rules::Tuned(Species species) const noexcept {
	SpeciesDefinition d = SpeciesDef(species);
	const MonsterChart &chart = monsters[size_t(species)], &nature = NatureOf(species);
	const Rules &r = *this;
	// Un axe laissé à sa nature garde la valeur exacte de la fiche, pas celle de la note arrondie.
	const auto real = [&](MonsterTrait t, float own) { return chart[size_t(t)] == nature[size_t(t)] ? own : ScaleOf(t).At(chart[size_t(t)]); };

	const float chase = real(MonsterTrait::Speed, d.chaseSpeed), pace = chase / d.chaseSpeed * r[Rule::Speed];
	d.patrolSpeed *= pace;
	d.searchSpeed *= pace;
	d.chaseSpeed *= pace;

	const float threshold = real(MonsterTrait::Hearing, d.hearingDb);
	const bool deaf = chart[size_t(MonsterTrait::Hearing)] <= 0.f || r[Rule::Hearing] <= 0.f;
	const float shift = deaf ? kDeaf : threshold - d.hearingDb - 20.f * std::log10(r[Rule::Hearing]); // deux fois plus loin : 6 dB
	d.hearingDb += shift;
	d.chargeDb += shift;

	d.lightRange = real(MonsterTrait::Light, d.lightRange) * r[Rule::Light];
	d.sight = real(MonsterTrait::Motion, d.sight) * r[Rule::Motion];
	d.alert = real(MonsterTrait::Reaction, d.alert) * r[Rule::Reaction];
	d.damage = real(MonsterTrait::Strength, d.damage) * r[Rule::Damage];
	return d;
}

MonsterChart Rules::Effective(Species species) const noexcept {
	const SpeciesDefinition d = Tuned(species);
	const std::array<float, kMonsterTraits> real = {d.chaseSpeed, d.hearingDb, d.lightRange, d.sight, d.alert, d.damage};
	MonsterChart out{};
	for (size_t t = 0; t < kMonsterTraits; ++t)
		out[t] = std::clamp(kMonsterScales[t].Score(real[t]), 0.f, 100.f);
	return out;
}

float Rules::StepDb(bool crouched, bool sprinting) const noexcept { return Of(RobotTrait::Stealth) + (crouched ? -14.f : sprinting ? 12.f : 0.f); }

void Rules::Snap() noexcept {
	for (size_t i = 0; i < kRules; ++i)
		values[i] = Rounded(values[i], kSpecs[i].low, kSpecs[i].high, kSpecs[i].step);
	for (float &v : robot)
		v = RoundedScore(v);
	for (MonsterChart &chart : monsters)
		for (float &v : chart)
			v = RoundedScore(v);
}

const Rules &RulesOf(Difficulty difficulty) noexcept {
	static const std::array<Rules, size_t(Difficulty::Count)> kAll = {Make(kCalm, 60.f), Make(kStandard, 50.f), Make(kHard, 45.f), Make(kNightmare, 40.f), Make(kStandard, 50.f)};
	return kAll[std::min(size_t(difficulty), kAll.size() - 1)];
}

void Rules::Campaign(uint8_t campaignLevel, uint8_t lunarPhase) noexcept {
	if (campaignLevel == 0 && lunarPhase == 0)
		return;
	const float level = std::min(float(campaignLevel), 20.f);
	// Pression économique : la part de valeur à extraire monte avec les paliers.
	(*this)[Rule::Quota] = std::min(0.80f, (*this)[Rule::Quota] * (1.f + 0.012f * level));
	// Menaces : réactivité et dégâts croissent, davantage de poursuites simultanées.
	(*this)[Rule::Damage] = std::min(2.f, (*this)[Rule::Damage] * (1.f + 0.025f * level));
	(*this)[Rule::Reaction] = std::min(2.f, (*this)[Rule::Reaction] * (1.f + 0.02f * level));
	(*this)[Rule::Speed] = std::min(2.f, (*this)[Rule::Speed] * (1.f + 0.012f * level));
	(*this)[Rule::Hunters] = std::min(6.f, (*this)[Rule::Hunters] + std::floor((level + 1.f) / 3.f));
	(*this)[Rule::Most] = std::min(10.f, (*this)[Rule::Most] + std::floor((level + 2.f) / 4.f));
	(*this)[Rule::Start] = std::min(6.f, (*this)[Rule::Start] + std::floor(level / 4.f));
	(*this)[Rule::Interval] = std::max(20.f, (*this)[Rule::Interval] * (1.f - 0.018f * level));
	(*this)[Rule::Rest] = std::max(5.f, (*this)[Rule::Rest] * (1.f - 0.02f * level));
	(*this)[Rule::Quiet] = std::max(20.f, (*this)[Rule::Quiet] * (1.f - 0.015f * level));
	(*this)[Rule::CartLoad] = std::max(30.f, (*this)[Rule::CartLoad] * (1.f - 0.01f * level));
	if (lunarPhase == 4) {
		(*this)[Rule::Damage] = std::min(2.f, (*this)[Rule::Damage] * 1.06f);
		(*this)[Rule::Reaction] = std::min(2.f, (*this)[Rule::Reaction] * 1.05f);
	} else if (lunarPhase == 0 && campaignLevel > 0) {
		(*this)[Rule::Damage] = std::max(0.f, (*this)[Rule::Damage] * 0.97f);
	}
	Snap();
}

std::string CleanModeName(std::string_view text) {
	std::string out;
	for (const char c : text)
		if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7f)
			out.push_back(c);
	if (out.size() > kMaxModeName) {
		size_t end = kMaxModeName;
		while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80)
			--end;
		out.resize(end);
	}
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	out.erase(0, std::min(out.find_first_not_of(' '), out.size()));
	return out;
}

std::vector<uint8_t> PackMode(const CustomMode &mode) {
	std::vector<uint8_t> out;
	out.reserve(kPacked + kMaxModeName);
	for (size_t i = 0; i < kRules; ++i) {
		const uint16_t n = StepOf(kSpecs[i], mode.rules.values[i]);
		out.push_back(uint8_t(n));
		out.push_back(uint8_t(n >> 8));
	}
	for (const float v : mode.rules.robot)
		out.push_back(uint8_t(v));
	for (const MonsterChart &chart : mode.rules.monsters)
		for (const float v : chart)
			out.push_back(uint8_t(v));
	out.insert(out.end(), mode.name.begin(), mode.name.begin() + ptrdiff_t(std::min(mode.name.size(), kMaxModeName)));
	return out;
}

std::optional<CustomMode> UnpackMode(std::span<const uint8_t> bytes) {
	if (bytes.size() < kPacked || bytes.size() > kPacked + kMaxModeName)
		return std::nullopt;
	CustomMode out;
	size_t at = 0;
	for (size_t i = 0; i < kRules; ++i, at += 2)
		out.rules.values[i] = kSpecs[i].low + float(bytes[at] | bytes[at + 1] << 8) * kSpecs[i].step;
	for (float &v : out.rules.robot)
		v = float(bytes[at++]);
	for (MonsterChart &chart : out.rules.monsters)
		for (float &v : chart)
			v = float(bytes[at++]);
	out.rules.Snap();
	out.name = CleanModeName(std::string(bytes.begin() + ptrdiff_t(at), bytes.end())); // écrit par quelqu'un d'autre
	return out;
}

} // namespace mute
