#include "audio/parameter.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>

#include <core/string.hpp>

#include "audio/dsp.hpp"

namespace audio {

namespace {

/// Course d'un fader : de −60 dB (juste au-dessus du silence) au gain maximal.
constexpr float kFaderFloorDb = -60.f;

} // namespace

int StepCount(const ParamInfo &info) noexcept { return info.scale == ParamScale::Steps ? std::bit_width(uint32_t(std::max(info.max, 0.f))) : 0; }

float ClampParam(const ParamInfo &info, float value) noexcept {
	if (!std::isfinite(value))
		return info.def;
	switch (info.scale) {
	case ParamScale::Integer:
	case ParamScale::Steps:
	case ParamScale::Choice: value = std::round(value); break;
	case ParamScale::Toggle: value = value >= 0.5f ? 1.f : 0.f; break;
	default: break;
	}
	return std::clamp(value, info.min, info.max);
}

float ToNormalized(const ParamInfo &info, float value) noexcept {
	value = ClampParam(info, value);
	if (info.max <= info.min)
		return 0.f;
	if (info.scale == ParamScale::Logarithmic && info.min > 0.f)
		return std::log(value / info.min) / std::log(info.max / info.min);
	if (info.scale == ParamScale::Fader) {
		const float top = ToDb(info.max, kFaderFloorDb), db = ToDb(value, kFaderFloorDb);
		return std::clamp((db - kFaderFloorDb) / std::max(top - kFaderFloorDb, 1e-3f), 0.f, 1.f);
	}
	return (value - info.min) / (info.max - info.min);
}

float FromNormalized(const ParamInfo &info, float position) noexcept {
	const float t = std::isfinite(position) ? std::clamp(position, 0.f, 1.f) : 0.f;
	if (info.scale == ParamScale::Logarithmic && info.min > 0.f)
		return ClampParam(info, info.min * std::pow(info.max / info.min, t));
	if (info.scale == ParamScale::Fader) {
		if (t <= 0.f)
			return info.min;
		const float top = ToDb(info.max, kFaderFloorDb);
		return ClampParam(info, FromDb(kFaderFloorDb + t * (top - kFaderFloorDb)));
	}
	return ClampParam(info, info.min + t * (info.max - info.min));
}

namespace {
/// Valeur arrondie à `scale` parties par unité, sans zéro négatif (« -0.0 dB »).
float Rounded(float value, float scale) noexcept {
	const float r = std::round(value * scale) / scale;
	return r == 0.f ? 0.f : r;
}
} // namespace

std::string FormatParam(const ParamInfo &info, float value) {
	value = ClampParam(info, value);
	if (info.scale == ParamScale::Choice) {
		const size_t i = size_t(value);
		return i < info.choices.size() ? std::string(info.choices[i]) : std::format("{}", i);
	}
	if (info.scale == ParamScale::Steps)
		return std::format("{}/{}", std::popcount(uint32_t(value)), StepCount(info));
	switch (info.unit) {
	case ParamUnit::Decibel: return std::format("{:+.1f} dB", Rounded(value, 10.f));
	case ParamUnit::Gain: return value <= 1e-3f ? std::string("−∞ dB") : std::format("{:+.1f} dB", Rounded(ToDb(value), 10.f));
	case ParamUnit::Hertz: return value >= 1000.f ? std::format("{:.2f} kHz", value / 1000.f) : std::format("{:.{}f} Hz", value, value < 20.f ? 2 : 0);
	case ParamUnit::Seconds: return value >= 1.f ? std::format("{:.2f} s", value) : std::format("{:.{}f} ms", value * 1000.f, value < 0.01f ? 1 : 0);
	case ParamUnit::Percent: return std::format("{:.0f} %", Rounded(value * 100.f, 1.f));
	case ParamUnit::Semitones: return std::format("{:+.0f} st", Rounded(value, 1.f));
	case ParamUnit::Cents: return std::format("{:+.0f} ct", Rounded(value, 1.f));
	case ParamUnit::Ratio: return std::format("{:.1f}:1", value);
	case ParamUnit::Bpm: return std::format("{:.1f} BPM", value);
	case ParamUnit::Pan: {
		const int p = int(std::lround(value * 100.f));
		return p == 0 ? std::string("C") : std::format("{} {}", std::abs(p), p < 0 ? "L" : "R");
	}
	case ParamUnit::Key: {
		static constexpr std::string_view kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
		const int key = int(std::lround(value));
		return key < 0 ? std::string("—") : std::format("{}{}", kNames[key % 12], key / 12 - 1);
	}
	case ParamUnit::Count: return std::format("{:.0f}", Rounded(value, 1.f));
	case ParamUnit::Degrees: return std::format("{:.0f}°", value);
	case ParamUnit::None: break;
	}
	return info.scale == ParamScale::Integer || info.scale == ParamScale::Toggle ? std::format("{:.0f}", value) : std::format("{:.2f}", Rounded(value, 100.f));
}

namespace {
/// Minuscules sans espaces, virgule décimale en point, signe moins et infini typographiques en ASCII.
std::string Simplified(std::string_view text) {
	static constexpr std::pair<std::string_view, std::string_view> kSigns[] = {{"−", "-"}, {"–", "-"}, {"∞", "inf"}, {"\u00A0", ""}, {"\u202F", ""}, {",", "."}, {" ", ""}, {"\t", ""}, {"♯", "#"}};
	std::string out;
	for (size_t i = 0; i < text.size();) {
		const auto *sign = std::ranges::find_if(kSigns, [&](const auto &s) { return text.substr(i).starts_with(s.first); });
		if (sign != std::end(kSigns)) {
			out += sign->second;
			i += sign->first.size();
			continue;
		}
		const char c = text[i++];
		out += c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
	}
	return out;
}
/// Nombre en tête de `text`, qui en est retiré ; rien s'il n'y en a pas.
std::optional<float> TakeNumber(std::string_view &text) {
	std::string_view rest = text;
	if (rest.starts_with('+'))
		rest.remove_prefix(1);
	const core::FloatParse n = core::ParseFloat(rest.data(), rest.data() + rest.size());
	if (!n.ok || n.end == rest.data() || std::isnan(n.value))
		return std::nullopt;
	text = rest.substr(size_t(n.end - rest.data()));
	return n.value;
}
/// Note (« c#4 », « eb3 ») en numéro MIDI ; do 4 = 60, comme `FormatParam`.
std::optional<float> NoteNumber(std::string_view text) {
	static constexpr std::string_view kLetters = "c.d.ef.g.a.b";
	const size_t letter = text.empty() || text[0] == '.' ? std::string_view::npos : kLetters.find(text[0]);
	if (letter == std::string_view::npos)
		return std::nullopt;
	text.remove_prefix(1);
	int key = int(letter);
	if (text.starts_with('#') || text.starts_with('b')) {
		key += text[0] == '#' ? 1 : -1;
		text.remove_prefix(1);
	}
	const auto octave = TakeNumber(text);
	if (!octave || !text.empty() || *octave != std::round(*octave) || std::abs(*octave) > 12.f)
		return std::nullopt;
	return float(key) + (*octave + 1.f) * 12.f;
}
} // namespace

std::optional<float> ParseParam(const ParamInfo &info, std::string_view typed, float current) {
	const std::string simple = Simplified(typed);
	std::string_view text = simple;
	if (text.empty() || info.scale == ParamScale::Steps)
		return std::nullopt;
	if (info.scale == ParamScale::Choice) {
		const auto it = std::ranges::find(info.choices, text);
		return it == info.choices.end() ? std::nullopt : std::optional(float(it - info.choices.begin()));
	}
	if (info.unit == ParamUnit::Key) {
		if (const auto key = NoteNumber(text))
			return ClampParam(info, *key);
		if (text == "—")
			return ClampParam(info, -1.f);
	}
	float side = 0.f; // « 30 l », « l30 » : côté du panoramique
	if (info.unit == ParamUnit::Pan) {
		if (text == "c")
			return ClampParam(info, 0.f);
		for (const auto &[letter, sign] : {std::pair('l', -1.f), std::pair('r', 1.f)}) {
			if (text.starts_with(letter))
				text.remove_prefix(1);
			else if (text.ends_with(letter))
				text.remove_suffix(1);
			else
				continue;
			side = sign;
			break;
		}
	}
	const auto number = TakeNumber(text);
	if (!number)
		return std::nullopt;
	const float n = *number;
	const std::string_view unit = text; // ce qui suit le nombre
	if (!std::isfinite(n)) // seul le silence s'écrit avec un infini
		return info.unit == ParamUnit::Gain && n < 0.f && (unit.empty() || unit == "db") ? std::optional(ClampParam(info, 0.f)) : std::nullopt;
	const auto one = [&](std::string_view name, float factor = 1.f) -> std::optional<float> {
		return unit.empty() || unit == name ? std::optional(ClampParam(info, n * factor)) : std::nullopt;
	};
	/// Deux unités possibles : celle affichée d'abord, l'autre si la valeur n'y tient pas.
	const auto either = [&](float shown, float other) {
		const auto fits = [&](float v) { return v >= info.min && v <= info.max; };
		return ClampParam(info, !fits(n * shown) && fits(n * other) ? n * other : n * shown);
	};
	switch (info.unit) {
	case ParamUnit::Gain:
		if (unit == "%")
			return ClampParam(info, n / 100.f);
		return unit.empty() || unit == "db" ? std::optional(ClampParam(info, FromDb(n))) : std::nullopt;
	case ParamUnit::Hertz:
		if (unit == "khz" || unit == "k")
			return ClampParam(info, n * 1000.f);
		if (unit.empty())
			return current >= 1000.f ? either(1000.f, 1.f) : either(1.f, 1000.f);
		return one("hz");
	case ParamUnit::Seconds:
		if (unit == "ms")
			return ClampParam(info, n / 1000.f);
		if (unit.empty())
			return current >= 1.f ? either(1.f, 0.001f) : either(0.001f, 1.f);
		return one("s");
	case ParamUnit::Pan:
		if (!unit.empty() && unit != "%")
			return std::nullopt;
		return ClampParam(info, (side != 0.f ? std::abs(n) * side : n) / 100.f);
	case ParamUnit::Decibel: return one("db");
	case ParamUnit::Percent: return one("%", 0.01f);
	case ParamUnit::Semitones: return one("st");
	case ParamUnit::Cents: return one("ct");
	case ParamUnit::Ratio: return one(":1");
	case ParamUnit::Bpm: return one("bpm");
	case ParamUnit::Degrees: return one("°");
	case ParamUnit::Key:
	case ParamUnit::Count:
	case ParamUnit::None: break;
	}
	return one("");
}

ParamSet::ParamSet(std::span<const ParamInfo> infos) : m_infos(infos), m_slots(std::make_unique<Slot[]>(infos.size())) {
	for (size_t i = 0; i < infos.size(); ++i)
		m_slots[i].base.store(ClampParam(infos[i], infos[i].def), std::memory_order_relaxed);
}

int ParamSet::Find(std::string_view id) const noexcept {
	for (size_t i = 0; i < m_infos.size(); ++i)
		if (m_infos[i].id == id)
			return int(i);
	return -1;
}

void ParamSet::Set(size_t i, float value) noexcept {
	if (i < m_infos.size())
		m_slots[i].base.store(ClampParam(m_infos[i], value), std::memory_order_relaxed);
}

bool ParamSet::Set(std::string_view id, float value) noexcept {
	const int i = Find(id);
	if (i >= 0)
		Set(size_t(i), value);
	return i >= 0;
}

void ParamSet::Automate(size_t i, float value) noexcept {
	if (i >= m_infos.size())
		return;
	m_slots[i].automation.store(ClampParam(m_infos[i], value), std::memory_order_relaxed);
	m_slots[i].automated.store(true, std::memory_order_release);
}

OutputSet::OutputSet(std::span<const OutputInfo> infos) : m_infos(infos) {
	size_t total = 0;
	for (const OutputInfo &info : infos) {
		m_offsets.push_back(total);
		total += info.size;
	}
	m_values = std::make_unique<std::atomic<float>[]>(total);
}

void OutputSet::Write(size_t output, std::span<const float> values) noexcept {
	if (output >= m_infos.size())
		return;
	const size_t n = std::min(values.size(), m_infos[output].size);
	for (size_t i = 0; i < n; ++i)
		m_values[m_offsets[output] + i].store(std::isfinite(values[i]) ? values[i] : m_infos[output].min, std::memory_order_relaxed);
}

float OutputSet::Get(size_t output) const noexcept {
	float value = 0.f;
	Read(output, {&value, 1});
	return value;
}

void OutputSet::Read(size_t output, std::span<float> values) const noexcept {
	std::ranges::fill(values, 0.f);
	if (output >= m_infos.size())
		return;
	const size_t n = std::min(values.size(), m_infos[output].size);
	for (size_t i = 0; i < n; ++i)
		values[i] = m_values[m_offsets[output] + i].load(std::memory_order_relaxed);
}

} // namespace audio
