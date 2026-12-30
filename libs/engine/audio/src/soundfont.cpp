#include "audio/soundfont.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <tuple>

namespace audio {

namespace {

constexpr size_t kPresetHeader = 38, kBag = 4, kModulator = 10, kGenerator = 4, kInstrumentHeader = 22, kSampleHeader = 46;
/// Bornes d'un programme : au-delà, le fichier est abîmé ou malveillant.
constexpr size_t kMaxRegions = 1 << 15, kMaxFrames = size_t(1) << 27, kMaxTables = size_t(1) << 28;
constexpr size_t kTail = 46; ///< silence exigé par la norme après chaque enregistrement

constexpr uint16_t kRomSample = 0x8000, kCompressedSample = 0x10;

[[nodiscard]] uint16_t U16(const std::byte *p) noexcept { return uint16_t(uint16_t(p[0]) | uint16_t(p[1]) << 8); }
[[nodiscard]] uint32_t U32(const std::byte *p) noexcept { return uint32_t(U16(p)) | uint32_t(U16(p + 2)) << 16; }
[[nodiscard]] uint32_t Tag(const char (&text)[5]) noexcept {
	return uint32_t(uint8_t(text[0])) | uint32_t(uint8_t(text[1])) << 8 | uint32_t(uint8_t(text[2])) << 16 | uint32_t(uint8_t(text[3])) << 24;
}
/// Texte de longueur fixe : coupé au premier zéro, caractères de contrôle remplacés. Les octets hors
/// ASCII qui ne forment pas de l'UTF-8 sont lus en Latin-1, usage courant des vieilles banques.
[[nodiscard]] std::string Text(std::span<const std::byte> bytes) {
	std::string raw;
	for (const std::byte b : bytes) {
		if (b == std::byte{0})
			break;
		raw += uint8_t(b) < 32 || uint8_t(b) == 127 ? ' ' : char(b);
	}
	const auto valid = [&] {
		for (size_t i = 0; i < raw.size();) {
			const auto c = uint8_t(raw[i]);
			const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : 0;
			if (n == 0 || i + n > raw.size())
				return false;
			for (size_t k = 1; k < n; ++k)
				if ((uint8_t(raw[i + k]) & 0xC0) != 0x80)
					return false;
			i += n;
		}
		return true;
	};
	if (!valid()) {
		std::string wide;
		for (const char ch : raw) {
			const auto c = uint8_t(ch);
			if (c < 0x80) {
				wide += ch;
			} else {
				wide += char(0xC0 | c >> 6);
				wide += char(0x80 | (c & 0x3F));
			}
		}
		raw = std::move(wide);
	}
	const size_t first = raw.find_first_not_of(' '), last = raw.find_last_not_of(' ');
	return first == std::string::npos ? std::string() : raw.substr(first, last - first + 1);
}

struct GenRange {
	int min, max, def;
};
/// Bornes et défaut de chaque générateur ; {0, 0, 0} : sans usage ici.
[[nodiscard]] constexpr std::array<GenRange, kSfGenerators> MakeRanges() {
	std::array<GenRange, kSfGenerators> r{};
	const auto set = [&](SfGen g, int min, int max, int def) { r[size_t(g)] = {min, max, def}; };
	for (const SfGen g : {SfGen::StartOffset, SfGen::EndOffset, SfGen::LoopStartOffset, SfGen::LoopEndOffset, SfGen::StartCoarse, SfGen::EndCoarse, SfGen::LoopStartCoarse, SfGen::LoopEndCoarse})
		set(g, -32768, 32767, 0);
	for (const SfGen g : {SfGen::ModLfoToPitch, SfGen::VibLfoToPitch, SfGen::ModEnvToPitch, SfGen::ModLfoToFilter, SfGen::ModEnvToFilter})
		set(g, -12000, 12000, 0);
	set(SfGen::FilterCutoff, 1500, 13500, 13500);
	set(SfGen::FilterQ, 0, 960, 0);
	set(SfGen::ModLfoToVolume, -960, 960, 0);
	set(SfGen::ChorusSend, 0, 1000, 0);
	set(SfGen::ReverbSend, 0, 1000, 0);
	set(SfGen::Pan, -500, 500, 0);
	set(SfGen::ModLfoRate, -16000, 4500, 0);
	set(SfGen::VibLfoRate, -16000, 4500, 0);
	for (const SfGen g : {SfGen::ModLfoDelay, SfGen::VibLfoDelay, SfGen::ModEnvDelay, SfGen::VolEnvDelay, SfGen::ModEnvHold, SfGen::VolEnvHold})
		set(g, -32768, 5000, -12000);
	for (const SfGen g : {SfGen::ModEnvAttack, SfGen::ModEnvDecay, SfGen::ModEnvRelease, SfGen::VolEnvAttack, SfGen::VolEnvDecay, SfGen::VolEnvRelease})
		set(g, -32768, 8000, -12000);
	set(SfGen::ModEnvSustain, 0, 1000, 0);
	set(SfGen::VolEnvSustain, 0, 1440, 0);
	for (const SfGen g : {SfGen::KeyToModHold, SfGen::KeyToModDecay, SfGen::KeyToVolHold, SfGen::KeyToVolDecay})
		set(g, -1200, 1200, 0);
	set(SfGen::KeyNumber, -1, 127, -1);
	set(SfGen::Velocity, -1, 127, -1);
	set(SfGen::Attenuation, -1440, 1440, 0); // négatif hors norme, mais courant : un renfort (cf. `kBoost`)
	set(SfGen::CoarseTune, -120, 120, 0);
	set(SfGen::FineTune, -99, 99, 0);
	set(SfGen::SampleModes, 0, 3, 0);
	set(SfGen::ScaleTuning, 0, 1200, 100);
	set(SfGen::ExclusiveClass, 0, 127, 0);
	set(SfGen::RootKey, -1, 127, -1);
	return r;
}
constexpr std::array<GenRange, kSfGenerators> kRanges = MakeRanges();

[[nodiscard]] constexpr bool Used(size_t g) noexcept { return g < kSfGenerators && (kRanges[g].min != 0 || kRanges[g].max != 0); }
/// Réglages propres à l'instrument : un préréglage n'y ajoute rien (norme, § 8.5).
[[nodiscard]] constexpr bool InstrumentOnly(size_t g) noexcept {
	switch (SfGen(g)) {
	case SfGen::StartOffset: case SfGen::EndOffset: case SfGen::LoopStartOffset: case SfGen::LoopEndOffset: case SfGen::StartCoarse: case SfGen::EndCoarse:
	case SfGen::LoopStartCoarse: case SfGen::LoopEndCoarse: case SfGen::KeyNumber: case SfGen::Velocity: case SfGen::SampleModes: case SfGen::ExclusiveClass: case SfGen::RootKey:
		return true;
	default: return false;
	}
}

/// Liens implicites de la norme (§ 8.4) auxquels ce moteur donne une source : vélocité et expression →
/// volume, molette → vibrato. « Vélocité → filtre » est omis, comme le font les lecteurs de référence :
/// les banques qui le veulent le déclarent.
constexpr std::array<SoundModulator, 3> kDefaultModulators = {{
	{0x0502, uint16_t(SfGen::Attenuation), 960, 0, 0},
	{0x0081, uint16_t(SfGen::VibLfoToPitch), 50, 0, 0},
	{0x058B, uint16_t(SfGen::Attenuation), 960, 0, 0},
}};

struct Chunk {
	uint64_t at = 0, size = 0;
};

/// Une zone du fichier : générateurs écrits, plages et liens.
struct Zone {
	std::array<int16_t, kSfGenerators> values{};
	std::array<bool, kSfGenerators> set{};
	uint8_t keyLow = 0, keyHigh = 127, velocityLow = 0, velocityHigh = 127;
	std::vector<SoundModulator> modulators;
	int target = -1; ///< instrument ou enregistrement ; -1 : zone globale
	bool keyRangeImplicit = true, velocityRangeImplicit = true;

	/// Complète avec ce que la zone globale dit et que celle-ci tait.
	void Inherit(const Zone &global) {
		for (size_t g = 0; g < kSfGenerators; ++g)
			if (!set[g] && global.set[g]) {
				values[g] = global.values[g];
				set[g] = true;
			}
		if (keyRangeImplicit) {
			keyLow = global.keyLow;
			keyHigh = global.keyHigh;
		}
		if (velocityRangeImplicit) {
			velocityLow = global.velocityLow;
			velocityHigh = global.velocityHigh;
		}
		for (const SoundModulator &m : global.modulators)
			if (std::ranges::none_of(modulators, [&](const SoundModulator &own) { return own.Same(m); }))
				modulators.push_back(m);
	}
};

/// Répartition d'un programme à écrire : ce qui est commun à presque toutes les régions va dans la zone
/// globale, car le format compte générateurs et liens sur 16 bits.
struct Layout {
	std::array<int16_t, kSfGenerators> common{};
	size_t generators = 0, modulators = 0;

	explicit Layout(const SoundProgram &p) {
		for (size_t g = 0; g < kSfGenerators; ++g) {
			if (!Used(g))
				continue;
			std::map<int16_t, size_t> votes;
			for (const SoundRegion &r : p.regions)
				++votes[r.generators[g]];
			common[g] = votes.empty() ? int16_t(kRanges[g].def) : std::ranges::max_element(votes, {}, [](const auto &v) { return v.second; })->first;
			generators += Global(g) ? size_t{1} : size_t{0};
		}
		for (const SoundRegion &r : p.regions) {
			generators += Generators(r);
			modulators += Modulators(r);
		}
	}
	[[nodiscard]] bool Fits(const SoundProgram &p) const noexcept { return generators < 0xFFFF && modulators < 0xFFFF && p.regions.size() < 0xFFFE && p.recordings.size() < 0xFFFF; }
	[[nodiscard]] bool Global(size_t g) const noexcept { return Used(g) && common[g] != kRanges[g].def; }
	[[nodiscard]] bool Own(const SoundRegion &r, size_t g) const noexcept { return Used(g) && r.generators[g] != common[g]; }
	/// Lien à écrire : la relecture rétablit les liens implicites toute seule.
	[[nodiscard]] static bool Own(const SoundModulator &m) noexcept { return !std::ranges::contains(kDefaultModulators, m); }
	[[nodiscard]] size_t Generators(const SoundRegion &r) const noexcept {
		size_t n = 3; // deux plages et l'enregistrement
		for (size_t g = 0; g < kSfGenerators; ++g)
			n += Own(r, g) ? size_t{1} : size_t{0};
		return n;
	}
	[[nodiscard]] static size_t Modulators(const SoundRegion &r) noexcept { return size_t(std::ranges::count_if(r.modulators, [](const SoundModulator &m) { return Own(m); })); }
};

} // namespace

struct SoundFont::Tables {
	Reader read;
	std::string title;
	Chunk smpl, sm24;
	std::vector<std::byte> phdr, pbag, pmod, pgen, inst, ibag, imod, igen, shdr;
	std::vector<SoundFontPreset> presets;
	std::vector<uint32_t> order; ///< préréglage exposé → rang dans `phdr`

	/// Zones `first`…`last` d'une table de sacs. Les rangs hors table sont ignorés.
	[[nodiscard]] std::vector<Zone> Zones(bool instrument, size_t first, size_t last) const {
		const std::vector<std::byte> &bags = instrument ? ibag : pbag, &gens = instrument ? igen : pgen, &mods = instrument ? imod : pmod;
		const size_t bagCount = bags.size() / kBag, genCount = gens.size() / kGenerator, modCount = mods.size() / kModulator;
		const SfGen link = instrument ? SfGen::SampleId : SfGen::Instrument;
		std::vector<Zone> out;
		Zone global;
		bool hasGlobal = false;
		for (size_t b = first; b < last && b + 1 < bagCount && out.size() < kMaxRegions; ++b) {
			const std::byte *bag = bags.data() + b * kBag;
			Zone z;
			for (size_t g = U16(bag); g < U16(bag + kBag) && g < genCount; ++g) {
				const uint16_t id = U16(gens.data() + g * kGenerator), raw = U16(gens.data() + g * kGenerator + 2);
				if (id == uint16_t(link)) { // toujours le dernier de sa zone
					z.target = raw;
					break;
				}
				if (id == uint16_t(SfGen::KeyRange) || id == uint16_t(SfGen::VelRange)) {
					const bool key = id == uint16_t(SfGen::KeyRange);
					const auto low = uint8_t(std::min(raw & 0xFF, 127)), high = uint8_t(std::min(raw >> 8, 127));
					(key ? z.keyLow : z.velocityLow) = std::min(low, high);
					(key ? z.keyHigh : z.velocityHigh) = std::max(low, high);
					(key ? z.keyRangeImplicit : z.velocityRangeImplicit) = false;
				} else if (Used(id)) {
					z.values[id] = int16_t(raw);
					z.set[id] = true;
				}
			}
			for (size_t m = U16(bag + 2); m < U16(bag + kBag + 2) && m < modCount; ++m) {
				const std::byte *p = mods.data() + m * kModulator;
				const SoundModulator mod{U16(p), U16(p + 2), int16_t(U16(p + 4)), U16(p + 6), U16(p + 8)};
				if (!Used(mod.destination)) // lien enchaîné ou destination inconnue
					continue;
				if (const auto same = std::ranges::find_if(z.modulators, [&](const SoundModulator &o) { return o.Same(mod); }); same != z.modulators.end())
					*same = mod;
				else if (z.modulators.size() < 64)
					z.modulators.push_back(mod);
			}
			if (z.target < 0) { // seule la première zone peut être globale
				if (b == first) {
					global = z;
					hasGlobal = true;
				}
				continue;
			}
			if (hasGlobal)
				z.Inherit(global);
			out.push_back(std::move(z));
		}
		return out;
	}
};

size_t SoundProgram::Bytes() const noexcept {
	size_t bytes = 0;
	for (const SoundRecording &r : recordings)
		bytes += r.data.size() * sizeof(float);
	return bytes;
}

SamplePtr MakeProgramSound(ProgramPtr program) {
	SampleBuffer sound;
	sound.program = std::move(program);
	return std::make_shared<const SampleBuffer>(std::move(sound));
}

// ── Lecture ─────────────────────────────────────────────────────────────────

const std::string &SoundFont::Title() const noexcept { return m_tables->title; }
std::span<const SoundFontPreset> SoundFont::Presets() const noexcept { return m_tables->presets; }

size_t SoundFont::Find(int bank, int program) const noexcept {
	const auto it = std::ranges::find_if(m_tables->presets, [&](const SoundFontPreset &p) { return p.bank == bank && p.program == program; });
	return size_t(it - m_tables->presets.begin());
}

Result<SoundFont, std::string> SoundFont::Open(std::vector<std::byte> bytes, std::string_view untitled) {
	const auto data = std::make_shared<const std::vector<std::byte>>(std::move(bytes));
	return Open(
		[data](uint64_t offset, std::span<std::byte> out) {
			if (offset > data->size() || out.size() > data->size() - offset)
				return false;
			std::ranges::copy(std::span(*data).subspan(size_t(offset), out.size()), out.begin());
			return true;
		},
		data->size(), untitled);
}

Result<SoundFont, std::string> SoundFont::Open(Reader read, uint64_t size, std::string_view untitled) {
	const auto tables = std::make_shared<Tables>();
	Tables &t = *tables;
	t.read = std::move(read);
	const auto fail = [](const char *text) { return Err(std::string(text)); };

	std::array<std::byte, 12> head;
	if (size < head.size() || !t.read(0, head) || U32(head.data()) != Tag("RIFF") || U32(head.data() + 8) != Tag("sfbk"))
		return fail("not a SoundFont file");
	const uint64_t end = std::min<uint64_t>(size, uint64_t(U32(head.data() + 4)) + 8);
	/// Parcourt les blocs de `[at, stop)` ; un bloc qui dépasse est ramené à ce qui existe.
	const auto each = [&](uint64_t at, uint64_t stop, auto &&visit) {
		for (std::array<std::byte, 8> h; at + 8 <= stop && t.read(at, h);) {
			const uint64_t length = std::min<uint64_t>(U32(h.data() + 4), stop - at - 8);
			visit(U32(h.data()), Chunk{at + 8, length});
			at += 8 + length + (length & 1);
		}
	};
	std::map<uint32_t, Chunk> found;
	each(12, end, [&](uint32_t id, Chunk list) {
		std::array<std::byte, 4> type;
		if (id != Tag("LIST") || list.size < 4 || !t.read(list.at, type))
			return;
		each(list.at + 4, list.at + list.size, [&](uint32_t inner, Chunk c) { found.emplace(inner, c); });
	});
	const auto take = [&](uint32_t id, std::vector<std::byte> &out, uint64_t limit) {
		const auto it = found.find(id);
		if (it == found.end() || it->second.size > limit)
			return false;
		out.resize(size_t(it->second.size));
		return t.read(it->second.at, out);
	};
	std::vector<std::byte> small;
	if (take(Tag("ifil"), small, 64) && small.size() >= 4 && U16(small.data()) >= 3)
		return fail("compressed SoundFont (SF3) is not supported: convert it to SF2");
	if (take(Tag("INAM"), small, 65536))
		t.title = Text(small);
	if (t.title.empty())
		t.title = untitled;
	const std::pair<uint32_t, std::vector<std::byte> *> parts[] = {{Tag("phdr"), &t.phdr}, {Tag("pbag"), &t.pbag}, {Tag("pmod"), &t.pmod}, {Tag("pgen"), &t.pgen}, {Tag("inst"), &t.inst},
																	   {Tag("ibag"), &t.ibag}, {Tag("imod"), &t.imod}, {Tag("igen"), &t.igen}, {Tag("shdr"), &t.shdr}};
	for (const auto &[id, out] : parts)
		if (!take(id, *out, kMaxTables) && id != Tag("pmod") && id != Tag("imod"))
			return fail("damaged SoundFont: missing tables");
	if (const auto it = found.find(Tag("smpl")); it != found.end())
		t.smpl = it->second;
	else
		return fail("SoundFont without samples");
	if (const auto it = found.find(Tag("sm24")); it != found.end() && it->second.size >= t.smpl.size / 2)
		t.sm24 = it->second;

	// Le dernier en-tête de chaque table n'est qu'une borne.
	const size_t count = t.phdr.size() / kPresetHeader;
	for (size_t i = 0; i + 1 < count; ++i)
		t.order.push_back(uint32_t(i));
	const auto key = [&](uint32_t i) {
		const std::byte *p = t.phdr.data() + size_t(i) * kPresetHeader;
		return std::pair(U16(p + 22), U16(p + 20));
	};
	std::ranges::stable_sort(t.order, {}, key);
	for (const uint32_t i : t.order) {
		const auto [bank, program] = key(i);
		t.presets.push_back({Text(std::span(t.phdr).subspan(size_t(i) * kPresetHeader, 20)), bank, program});
	}
	if (t.presets.empty())
		return fail("SoundFont without presets");
	SoundFont font;
	font.m_tables = tables;
	return Ok(std::move(font));
}

Result<ProgramPtr, std::string> SoundFont::Load(size_t preset) const {
	const Tables &t = *m_tables;
	if (preset >= t.presets.size())
		return Err(std::string("unknown preset"));
	auto out = std::make_shared<SoundProgram>();
	out->name = t.presets[preset].name;
	out->font = t.title;
	out->bank = t.presets[preset].bank;
	out->program = t.presets[preset].program;

	const size_t sampleCount = t.shdr.size() / kSampleHeader, instrumentCount = t.inst.size() / kInstrumentHeader;
	const uint64_t frames = t.smpl.size / 2;
	std::map<int, int> loaded; ///< rang dans le fichier → rang dans le programme ; -1 : inutilisable
	std::map<int, std::vector<Zone>> instruments;
	size_t total = 0;
	std::string problem;
	const auto recording = [&](int id) {
		if (const auto it = loaded.find(id); it != loaded.end())
			return it->second;
		int &slot = loaded.emplace(id, -1).first->second;
		if (size_t(id) + 1 >= sampleCount)
			return slot;
		const std::byte *h = t.shdr.data() + size_t(id) * kSampleHeader;
		const uint64_t start = U32(h + 20), end = std::min<uint64_t>(U32(h + 24), frames);
		const uint16_t type = U16(h + 44);
		if (type & kCompressedSample) {
			problem = "compressed SoundFont (SF3) is not supported: convert it to SF2";
			return slot;
		}
		if ((type & kRomSample) || start >= end)
			return slot;
		const auto length = size_t(end - start);
		if (length > kMaxFrames - total) {
			problem = "preset too large";
			return slot;
		}
		std::vector<std::byte> raw(length * 2), low;
		if (!t.read(t.smpl.at + start * 2, raw)) {
			problem = "cannot read the samples";
			return slot;
		}
		if (t.sm24.size > 0) {
			low.resize(length);
			if (start + length > t.sm24.size || !t.read(t.sm24.at + start, low))
				low.clear();
		}
		SoundRecording r;
		r.name = Text(std::span(h, 20));
		r.sampleRate = float(std::clamp<uint32_t>(U32(h + 36), 400, 384000));
		r.rootKey = uint8_t(h[40]) <= 127 ? uint8_t(h[40]) : uint8_t(60);
		r.correction = int8_t(uint8_t(h[41]));
		const uint64_t loopStart = U32(h + 28), loopEnd = U32(h + 32);
		r.loopStart = uint32_t(std::clamp(loopStart, start, end) - start);
		r.loopEnd = uint32_t(std::clamp(loopEnd, start, end) - start);
		r.data.resize(length);
		for (size_t i = 0; i < length; ++i)
			r.data[i] = low.empty() ? float(int16_t(U16(raw.data() + i * 2))) / 32768.f : float(int32_t(int16_t(U16(raw.data() + i * 2))) * 256 + int32_t(low[i])) / 8388608.f;
		total += length;
		slot = int(out->recordings.size());
		out->recordings.push_back(std::move(r));
		return slot;
	};

	const std::byte *header = t.phdr.data() + size_t(t.order[preset]) * kPresetHeader;
	for (const Zone &pz : t.Zones(false, U16(header + 24), U16(header + 24 + kPresetHeader))) {
		if (size_t(pz.target) + 1 >= instrumentCount)
			continue;
		auto it = instruments.find(pz.target);
		if (it == instruments.end()) {
			const std::byte *h = t.inst.data() + size_t(pz.target) * kInstrumentHeader;
			it = instruments.emplace(pz.target, t.Zones(true, U16(h + 20), U16(h + 20 + kInstrumentHeader))).first;
		}
		for (const Zone &iz : it->second) {
			SoundRegion region;
			region.keyLow = std::max(pz.keyLow, iz.keyLow);
			region.keyHigh = std::min(pz.keyHigh, iz.keyHigh);
			region.velocityLow = std::max(pz.velocityLow, iz.velocityLow);
			region.velocityHigh = std::min(pz.velocityHigh, iz.velocityHigh);
			if (region.keyLow > region.keyHigh || region.velocityLow > region.velocityHigh)
				continue;
			const int sound = recording(iz.target);
			if (!problem.empty())
				return Err(std::move(problem));
			if (sound < 0)
				continue;
			region.recording = uint32_t(sound);
			for (size_t g = 0; g < kSfGenerators; ++g) {
				if (!Used(g))
					continue;
				const int value = (iz.set[g] ? iz.values[g] : kRanges[g].def) + (pz.set[g] && !InstrumentOnly(g) ? pz.values[g] : 0);
				region.generators[g] = int16_t(std::clamp(value, kRanges[g].min, kRanges[g].max));
			}
			region.modulators.assign(kDefaultModulators.begin(), kDefaultModulators.end());
			const auto merge = [&](const SoundModulator &m, bool add) {
				const auto same = std::ranges::find_if(region.modulators, [&](const SoundModulator &o) { return o.Same(m); });
				if (same == region.modulators.end())
					region.modulators.push_back(m);
				else
					same->amount = int16_t(std::clamp((add ? int(same->amount) : 0) + m.amount, -32768, 32767));
			};
			for (const SoundModulator &m : iz.modulators)
				merge(m, false);
			for (const SoundModulator &m : pz.modulators)
				merge(m, true);
			out->regions.push_back(std::move(region));
			if (out->regions.size() >= kMaxRegions)
				return Err(std::string("preset too complex"));
		}
	}
	if (out->regions.empty())
		return Err(std::string("empty preset"));
	if (!Layout(*out).Fits(*out)) // il faut pouvoir le réécrire
		return Err(std::string("preset too complex"));
	return Ok(ProgramPtr(std::move(out)));
}

// ── Écriture ────────────────────────────────────────────────────────────────

namespace {

class ByteWriter {
public:
	std::vector<std::byte> bytes;
	void U8(unsigned v) { bytes.push_back(std::byte(uint8_t(v))); }
	void U16(unsigned v) {
		U8(v & 0xFF);
		U8(v >> 8 & 0xFF);
	}
	void U32(uint32_t v) {
		U16(v & 0xFFFF);
		U16(v >> 16);
	}
	void Id(const char (&text)[5]) {
		for (size_t i = 0; i < 4; ++i)
			U8(uint8_t(text[i]));
	}
	/// Texte de longueur fixe, complété de zéros et jamais coupé au milieu d'un caractère UTF-8.
	void Name(std::string_view text, size_t width) {
		size_t n = std::min(text.size(), width); // sans zéro final s'il remplit le champ, comme dans la plupart des banques
		while (n > 0 && n < text.size() && (uint8_t(text[n]) & 0xC0) == 0x80)
			--n;
		for (size_t i = 0; i < width; ++i)
			U8(i < n ? uint8_t(text[i]) : 0u);
	}
	/// Ouvre un bloc ; `End` en écrit la taille et complète à un nombre pair d'octets.
	[[nodiscard]] size_t Begin(const char (&id)[5]) {
		Id(id);
		U32(0);
		return bytes.size();
	}
	void End(size_t at) {
		const auto size = uint32_t(bytes.size() - at);
		for (size_t i = 0; i < 4; ++i)
			bytes[at - 4 + i] = std::byte(uint8_t(size >> (8 * i)));
		if (size & 1)
			U8(0);
	}
};

} // namespace

std::vector<std::byte> EncodeSoundFont(const SoundProgram &program) {
	const Layout layout(program);
	if (!layout.Fits(program))
		return {};
	ByteWriter w;
	const auto fits = [](float v) {
		const float scaled = v * 32768.f;
		return scaled >= -32768.f && scaled <= 32767.f && scaled == std::trunc(scaled);
	};
	const bool wide = !std::ranges::all_of(program.recordings, [&](const SoundRecording &r) { return std::ranges::all_of(r.data, fits); });
	size_t frames = 0;
	for (const SoundRecording &r : program.recordings)
		frames += r.data.size() + kTail;
	w.bytes.reserve(frames * (wide ? 3 : 2) + 4096 + program.regions.size() * 256);
	const auto quantize = [&](float v) { return int32_t(std::clamp(std::lround(double(v) * 8388608.0), -8388608L, 8388607L)); };

	const size_t riff = w.Begin("RIFF");
	w.Id("sfbk");
	const size_t info = w.Begin("LIST");
	w.Id("INFO");
	size_t at = w.Begin("ifil");
	w.U16(2);
	w.U16(wide ? 4 : 1);
	w.End(at);
	at = w.Begin("isng");
	w.Name("EMU8000", 8);
	w.End(at);
	at = w.Begin("INAM");
	w.Name(program.font, std::min<size_t>(program.font.size() + 2 - program.font.size() % 2, 256));
	w.End(at);
	w.End(info);

	const size_t sdta = w.Begin("LIST");
	w.Id("sdta");
	at = w.Begin("smpl");
	for (const SoundRecording &r : program.recordings) {
		for (const float v : r.data)
			w.U16(uint16_t(wide ? quantize(v) >> 8 : int32_t(v * 32768.f)));
		for (size_t i = 0; i < kTail; ++i)
			w.U16(0);
	}
	w.End(at);
	if (wide) {
		at = w.Begin("sm24");
		for (const SoundRecording &r : program.recordings) {
			for (const float v : r.data)
				w.U8(unsigned(quantize(v)) & 0xFF);
			for (size_t i = 0; i < kTail; ++i)
				w.U8(0);
		}
		w.End(at);
	}
	w.End(sdta);

	// Un préréglage, un instrument, une zone par région.
	const size_t pdta = w.Begin("LIST");
	w.Id("pdta");
	const auto preset = [&](std::string_view name, unsigned number, unsigned bank, unsigned bag) {
		w.Name(name, 20);
		w.U16(number);
		w.U16(bank);
		w.U16(bag);
		w.U32(0);
		w.U32(0);
		w.U32(0);
	};
	at = w.Begin("phdr");
	preset(program.name, unsigned(program.program), unsigned(program.bank), 0);
	preset("EOP", 0, 0, 1);
	w.End(at);
	at = w.Begin("pbag");
	for (const unsigned gen : {0u, 1u}) {
		w.U16(gen);
		w.U16(0);
	}
	w.End(at);
	at = w.Begin("pmod");
	for (size_t i = 0; i < kModulator; ++i)
		w.U8(0);
	w.End(at);
	at = w.Begin("pgen");
	w.U16(uint16_t(SfGen::Instrument));
	w.U16(0);
	w.U32(0);
	w.End(at);
	at = w.Begin("inst");
	w.Name(program.name, 20);
	w.U16(0);
	w.Name("EOI", 20);
	w.U16(unsigned(program.regions.size() + 1)); // la zone globale en tête
	w.End(at);

	at = w.Begin("ibag");
	size_t gens = 0, mods = 0;
	const auto bag = [&] {
		w.U16(unsigned(gens));
		w.U16(unsigned(mods));
	};
	bag();
	for (size_t g = 0; g < kSfGenerators; ++g)
		gens += layout.Global(g) ? size_t{1} : size_t{0};
	for (const SoundRegion &r : program.regions) {
		bag();
		gens += layout.Generators(r);
		mods += Layout::Modulators(r);
	}
	bag();
	w.End(at);
	at = w.Begin("imod");
	for (const SoundRegion &r : program.regions)
		for (const SoundModulator &m : r.modulators)
			if (Layout::Own(m)) {
				w.U16(m.source);
				w.U16(m.destination);
				w.U16(uint16_t(m.amount));
				w.U16(m.amountSource);
				w.U16(m.transform);
			}
	for (size_t i = 0; i < kModulator; ++i)
		w.U8(0);
	w.End(at);
	at = w.Begin("igen");
	const auto generator = [&](size_t g, int value) {
		w.U16(unsigned(g));
		w.U16(uint16_t(value));
	};
	for (size_t g = 0; g < kSfGenerators; ++g)
		if (layout.Global(g))
			generator(g, layout.common[g]);
	for (const SoundRegion &r : program.regions) {
		generator(size_t(SfGen::KeyRange), int(r.keyLow) | int(r.keyHigh) << 8);
		generator(size_t(SfGen::VelRange), int(r.velocityLow) | int(r.velocityHigh) << 8);
		for (size_t g = 0; g < kSfGenerators; ++g)
			if (layout.Own(r, g))
				generator(g, r.generators[g]);
		generator(size_t(SfGen::SampleId), int(r.recording));
	}
	w.U32(0);
	w.End(at);
	at = w.Begin("shdr");
	uint32_t start = 0;
	for (const SoundRecording &r : program.recordings) {
		const auto length = uint32_t(r.data.size());
		w.Name(r.name, 20);
		w.U32(start);
		w.U32(start + length);
		w.U32(start + r.loopStart);
		w.U32(start + r.loopEnd);
		w.U32(uint32_t(std::lround(r.sampleRate)));
		w.U8(r.rootKey);
		w.U8(uint8_t(r.correction));
		w.U16(0);
		w.U16(1); // mono
		start += length + uint32_t(kTail);
	}
	w.Name("EOS", 20);
	for (size_t i = 0; i < kSampleHeader - 20; ++i)
		w.U8(0);
	w.End(at);
	w.End(pdta);
	w.End(riff);
	return std::move(w.bytes);
}

} // namespace audio
