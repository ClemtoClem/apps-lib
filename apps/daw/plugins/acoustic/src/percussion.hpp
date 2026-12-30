#pragma once
// Percussions du monde : quatre ensembles de peaux, bois, métaux, hochets et gongs.
#include "common.hpp"

namespace {

enum class Kind : uint8_t {
	Skin,	///< membrane : une fondamentale qui glisse, des modes brefs
	Wood,	///< bloc, claves
	Metal,	///< cloche, agogô
	Bell,	///< triangle, enclume : modes hauts et longs
	Gong,	///< plaque : modes serrés qui gonflent
	Rattle, ///< bruit seul : hochets, râpes, fouets
	Tone,	///< hauteur tenue : sifflet, cuíca
};

struct Pad {
	Kind kind;
	float hz, seconds;							  ///< fondamentale et sa durée
	float tone, noise;							  ///< niveaux
	float noiseHz = 3000.f, noiseSeconds = 0.01f; ///< couleur et durée du bruit
	float bend = 0.f, bendSeconds = 0.05f;		  ///< demi-tons au départ, ramenés à zéro
	float place = 0.f;							  ///< panorama
	int repeats = 1;							  ///< coups d'un hochet ou d'une râpe
	float gap = 0.02f;							  ///< secondes entre deux coups
	int choke = 0;								  ///< les pads de même numéro s'étouffent
};

/// Chaque touche joue un instrument de l'ensemble choisi. La batterie de rock est l'instrument « drums ».
struct Percussion final : Instrument {
	static constexpr std::string_view kId = "percussion", kCategory = "drums";
	static constexpr std::string_view kKits[] = {"latin", "african", "asian", "orchestral"};
	/// Touches 54 à 81 de la norme General MIDI.
	static constexpr Pad kLatin[] = {
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.8f, 7500.f, 0.09f, 0.f, 0.05f, 0.3f, 3, 0.022f},		 // tambourin
		{Kind::Skin, 72.f, 0.9f, 1.f, 0.25f, 900.f, 0.02f, 2.f, 0.05f, -0.1f},					 // surdo ouvert
		{Kind::Metal, 560.f, 0.32f, 0.8f, 0.2f, 3000.f, 0.006f, 0.f, 0.05f, 0.15f},				 // cloche à vache
		{Kind::Skin, 78.f, 0.16f, 0.9f, 0.4f, 700.f, 0.03f, 1.f, 0.04f, -0.1f},					 // surdo étouffé
		{Kind::Rattle, 2300.f, 0.5f, 0.f, 0.7f, 3100.f, 0.012f, 0.f, 0.05f, 0.35f, 22, 0.021f},	 // vibraslap
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.6f, 5200.f, 0.05f, 0.f, 0.05f, -0.4f, 2, 0.05f},		 // caxixi
		{Kind::Skin, 420.f, 0.14f, 0.9f, 0.4f, 3800.f, 0.006f, 1.f, 0.02f, 0.3f},				 // bongo aigu
		{Kind::Skin, 310.f, 0.2f, 0.9f, 0.35f, 3000.f, 0.007f, 1.f, 0.02f, 0.2f},				 // bongo grave
		{Kind::Skin, 235.f, 0.07f, 0.8f, 0.7f, 2600.f, 0.014f, 0.5f, 0.02f, -0.2f},				 // conga étouffée
		{Kind::Skin, 225.f, 0.38f, 1.f, 0.3f, 2200.f, 0.008f, 1.f, 0.03f, -0.2f},				 // conga ouverte
		{Kind::Skin, 165.f, 0.45f, 1.f, 0.3f, 1800.f, 0.009f, 1.f, 0.03f, -0.35f},				 // conga grave
		{Kind::Skin, 390.f, 0.42f, 0.8f, 0.6f, 5200.f, 0.012f, 0.6f, 0.02f, 0.4f},				 // timbale aiguë
		{Kind::Skin, 270.f, 0.5f, 0.8f, 0.55f, 4400.f, 0.012f, 0.6f, 0.02f, 0.3f},				 // timbale grave
		{Kind::Metal, 1180.f, 0.42f, 0.8f, 0.1f, 5000.f, 0.004f, 0.f, 0.05f, 0.35f},			 // agogô aigu
		{Kind::Metal, 790.f, 0.5f, 0.8f, 0.1f, 4000.f, 0.004f, 0.f, 0.05f, 0.25f},				 // agogô grave
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.75f, 6800.f, 0.05f, 0.f, 0.05f, -0.35f, 3, 0.014f},	 // cabasa
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.7f, 5600.f, 0.035f, 0.f, 0.05f, -0.45f},				 // maracas
		{Kind::Tone, 2350.f, 0.14f, 0.6f, 0.12f, 2500.f, 0.14f, 0.f, 0.05f, 0.1f, 1, 0.02f, 1},	 // sifflet court
		{Kind::Tone, 2300.f, 0.5f, 0.6f, 0.12f, 2500.f, 0.5f, 0.f, 0.05f, 0.1f, 1, 0.02f, 1},	 // sifflet long
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.7f, 2900.f, 0.006f, 0.f, 0.05f, 0.4f, 9, 0.009f, 2},	 // güiro court
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.7f, 2700.f, 0.007f, 0.f, 0.05f, 0.4f, 26, 0.013f, 2},	 // güiro long
		{Kind::Wood, 2480.f, 0.075f, 1.f, 0.1f, 5000.f, 0.002f, 0.f, 0.05f, -0.15f},			 // claves
		{Kind::Wood, 1050.f, 0.09f, 0.9f, 0.2f, 3000.f, 0.003f, 0.f, 0.05f, 0.25f},				 // wood-block aigu
		{Kind::Wood, 720.f, 0.11f, 0.9f, 0.2f, 2400.f, 0.003f, 0.f, 0.05f, 0.15f},				 // wood-block grave
		{Kind::Tone, 520.f, 0.12f, 0.7f, 0.1f, 1500.f, 0.05f, -5.f, 0.05f, -0.25f, 1, 0.02f, 3}, // cuíca étouffée
		{Kind::Tone, 430.f, 0.34f, 0.7f, 0.1f, 1500.f, 0.12f, 7.f, 0.12f, -0.25f, 1, 0.02f, 3},	 // cuíca ouverte
		{Kind::Bell, 1280.f, 0.09f, 0.6f, 0.05f, 9000.f, 0.002f, 0.f, 0.05f, 0.4f, 1, 0.02f, 4}, // triangle étouffé
		{Kind::Bell, 1280.f, 2.6f, 0.6f, 0.05f, 9000.f, 0.002f, 0.f, 0.05f, 0.4f, 1, 0.02f, 4},	 // triangle ouvert
	};
	/// Les autres ensembles partent de la touche 36.
	static constexpr Pad kAfrican[] = {
		{Kind::Skin, 68.f, 0.55f, 1.1f, 0.3f, 900.f, 0.014f, 2.f, 0.04f},						// djembé, basse
		{Kind::Skin, 205.f, 0.2f, 0.9f, 0.45f, 2400.f, 0.008f, 0.8f, 0.02f, 0.05f},				// djembé, ton
		{Kind::Skin, 330.f, 0.12f, 0.6f, 0.95f, 4200.f, 0.012f, 0.5f, 0.02f, 0.05f},			// djembé, claqué
		{Kind::Skin, 62.f, 0.85f, 1.1f, 0.2f, 700.f, 0.016f, 1.5f, 0.05f, -0.2f},				// dundun
		{Kind::Skin, 88.f, 0.6f, 1.f, 0.25f, 900.f, 0.014f, 1.5f, 0.05f, -0.1f},				// sangban
		{Kind::Skin, 124.f, 0.45f, 1.f, 0.3f, 1200.f, 0.012f, 1.5f, 0.04f, 0.1f},				// kenkeni
		{Kind::Skin, 180.f, 0.4f, 1.f, 0.2f, 1800.f, 0.008f, -5.f, 0.12f, 0.25f, 1, 0.02f, 1},	// tambour parlant, montant
		{Kind::Skin, 170.f, 0.42f, 1.f, 0.2f, 1800.f, 0.008f, 6.f, 0.14f, 0.25f, 1, 0.02f, 1},	// tambour parlant, descendant
		{Kind::Skin, 84.f, 0.4f, 1.f, 0.12f, 500.f, 0.03f, -7.f, 0.07f, -0.3f},					// udu, grave
		{Kind::Skin, 290.f, 0.13f, 0.8f, 0.3f, 1500.f, 0.01f, 1.f, 0.02f, -0.25f},				// udu, aigu
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.75f, 4600.f, 0.06f, 0.f, 0.05f, -0.45f, 3, 0.02f},		// shékéré
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.7f, 3800.f, 0.04f, 0.f, 0.05f, 0.45f, 2, 0.045f},		// calebasse à graines
		{Kind::Metal, 610.f, 0.36f, 0.8f, 0.15f, 3500.f, 0.005f, 0.f, 0.05f, 0.35f},			// gankogui grave
		{Kind::Metal, 905.f, 0.32f, 0.8f, 0.15f, 4200.f, 0.005f, 0.f, 0.05f, 0.35f},			// gankogui aigu
		{Kind::Wood, 210.f, 0.2f, 1.f, 0.25f, 1100.f, 0.006f, 0.f, 0.05f, -0.35f},				// tambour de bois, grave
		{Kind::Wood, 315.f, 0.16f, 1.f, 0.25f, 1400.f, 0.006f, 0.f, 0.05f, -0.3f},				// tambour de bois, aigu
	};
	static constexpr Pad kAsian[] = {
		{Kind::Skin, 48.f, 1.5f, 1.2f, 0.35f, 600.f, 0.03f, 2.f, 0.06f},						// ō-daiko
		{Kind::Skin, 86.f, 0.7f, 1.1f, 0.4f, 1100.f, 0.018f, 1.5f, 0.05f, -0.15f},				// nagado-daiko
		{Kind::Skin, 390.f, 0.16f, 0.9f, 0.6f, 3400.f, 0.01f, 0.5f, 0.02f, 0.2f},				// shime-daiko
		{Kind::Wood, 860.f, 0.05f, 0.8f, 0.5f, 2600.f, 0.004f, 0.f, 0.05f, -0.1f},				// bord du taiko
		{Kind::Wood, 1900.f, 0.12f, 1.f, 0.2f, 4500.f, 0.003f, 0.f, 0.05f, 0.1f},				// hyōshigi
		{Kind::Metal, 1650.f, 0.28f, 0.7f, 0.2f, 6000.f, 0.004f, 0.f, 0.05f, 0.3f},				// atarigane
		{Kind::Skin, 318.f, 0.55f, 0.9f, 0.4f, 3800.f, 0.006f, 0.f, 0.02f, 0.15f},				// tabla, na
		{Kind::Skin, 285.f, 0.8f, 1.f, 0.15f, 2400.f, 0.006f, 0.f, 0.02f, 0.15f},				// tabla, tun
		{Kind::Skin, 95.f, 0.6f, 1.1f, 0.15f, 700.f, 0.014f, -5.f, 0.12f, -0.15f, 1, 0.02f, 1}, // tabla, ge
		{Kind::Skin, 120.f, 0.06f, 0.6f, 0.8f, 900.f, 0.014f, 0.f, 0.02f, -0.15f, 1, 0.02f, 1}, // tabla, ke
		{Kind::Metal, 360.f, 0.9f, 0.9f, 0.3f, 2600.f, 0.01f, -3.f, 0.16f, 0.35f},				// petit gong d'opéra, montant
		{Kind::Metal, 240.f, 1.3f, 0.9f, 0.3f, 1800.f, 0.012f, 3.f, 0.25f, -0.35f},				// gong d'opéra, descendant
		{Kind::Gong, 62.f, 7.f, 1.f, 0.25f, 1400.f, 0.5f, 0.f, 0.05f, 0.1f},					// gong ageng
		{Kind::Bell, 720.f, 3.5f, 0.6f, 0.05f, 5000.f, 0.003f, 0.f, 0.05f, 0.4f},				// cloche de temple
		{Kind::Wood, 480.f, 0.13f, 1.f, 0.15f, 1800.f, 0.004f, 0.f, 0.05f, -0.4f},				// muyu
		{Kind::Rattle, 0.f, 0.1f, 0.4f, 0.6f, 5800.f, 0.16f, 0.f, 0.05f, 0.45f},				// cymbales bo
	};
	static constexpr Pad kOrchestral[] = {
		{Kind::Skin, 46.f, 1.9f, 1.2f, 0.25f, 400.f, 0.04f, 1.f, 0.06f},						  // grosse caisse
		{Kind::Skin, 210.f, 0.2f, 0.6f, 1.f, 4600.f, 0.07f, 0.5f, 0.02f, 0.05f},				  // caisse claire
		{Kind::Skin, 210.f, 0.1f, 0.3f, 0.8f, 4600.f, 0.05f, 0.f, 0.02f, 0.05f, 20, 0.032f},	  // roulement
		{Kind::Skin, 130.f, 0.35f, 0.9f, 0.6f, 2600.f, 0.05f, 0.5f, 0.03f, -0.1f},				  // tambour militaire
		{Kind::Gong, 88.f, 8.f, 0.9f, 0.5f, 2600.f, 1.1f, 0.f, 0.05f, 0.2f},						  // tam-tam
		{Kind::Gong, 310.f, 3.5f, 0.6f, 0.55f, 5200.f, 0.6f, 0.f, 0.05f, 0.4f},					  // cymbale suspendue
		{Kind::Gong, 270.f, 2.4f, 0.6f, 0.75f, 4200.f, 0.45f, 0.f, 0.05f, -0.3f},					  // cymbales frappées
		{Kind::Bell, 1280.f, 3.4f, 0.6f, 0.05f, 9000.f, 0.002f, 0.f, 0.05f, 0.4f, 1, 0.02f, 1},	  // triangle
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.8f, 7500.f, 0.08f, 0.f, 0.05f, 0.25f, 3, 0.022f},		  // tambour de basque
		{Kind::Wood, 1250.f, 0.05f, 1.f, 0.4f, 3600.f, 0.004f, 0.f, 0.05f, -0.25f, 2, 0.028f},	  // castagnettes
		{Kind::Rattle, 0.f, 0.1f, 0.f, 1.3f, 2300.f, 0.028f, 0.f, 0.05f, 0.f},					  // fouet
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.6f, 8200.f, 0.045f, 0.f, 0.05f, 0.45f, 5, 0.03f},		  // grelots
		{Kind::Wood, 640.f, 0.14f, 1.f, 0.15f, 1900.f, 0.004f, 0.f, 0.05f, -0.4f},				  // temple block
		{Kind::Bell, 1850.f, 0.9f, 0.7f, 0.3f, 6500.f, 0.004f, 0.f, 0.05f, 0.3f},				  // enclume
		{Kind::Rattle, 0.f, 0.1f, 0.f, 0.8f, 1900.f, 0.007f, 0.f, 0.05f, -0.45f, 24, 0.028f, 2},  // crécelle
		{Kind::Bell, 3100.f, 1.4f, 0.4f, 0.f, 9000.f, 0.002f, 5.f, 0.05f, 0.35f, 14, 0.055f},	  // carillon à tubes
	};
	struct Kit {
		std::span<const Pad> pads;
		int first;
	};
	static constexpr Kit kSets[] = {{kLatin, 54}, {kAfrican, 36}, {kAsian, 36}, {kOrchestral, 36}};
	static_assert(std::size(kSets) == std::size(kKits));
	static_assert(std::size(kLatin) == 81 - 54 + 1);

	enum : size_t { kKit, kTune, kDecay, kHardness, kNoise, kHuman, kRoom, kRoomSize, kWidth, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"kit", 0.f, float(std::size(kKits) - 1), 0.f, Scale::Choice, Unit::None, kKits},
		{"tune", -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones},
		{"sustain_time", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None},
		{"hardness", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
		{"noise", 0.f, 2.f, 1.f, Scale::Linear, Unit::Percent},
		{"humanize", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent},
		{"room", 0.f, 1.f, 0.25f, Scale::Linear, Unit::Percent},
		{"room_size", 0.f, 1.f, 0.4f, Scale::Linear, Unit::Percent},
		{"width", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent},
		{"velocity", 0.f, 1.f, 0.9f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
	};

	void Prepare() override { m_room.Prepare(Rate()); }
	void Reset() noexcept override {
		for (Hit &h : m_hits)
			h.active = false;
		m_room.Reset();
		m_random = Random(1212);
		m_noise = audio::Noise(audio::NoiseColor::White, 83);
		m_next = 0;
	}
	void NoteOff(const Note &) noexcept override {}
	void AllOff() noexcept override {}
	[[nodiscard]] size_t Voices() const noexcept override { return size_t(std::ranges::count_if(m_hits, &Hit::active)); }

	void NoteOn(const Note &note) noexcept override {
		const Kit &kit = kSets[std::min(size_t(Int(kKit)), std::size(kSets) - 1)];
		const int count = int(kit.pads.size());
		const Pad &p = kit.pads[size_t(((note.key - kit.first) % count + count) % count)]; // au-delà des touches de l'ensemble, il recommence
		if (p.choke > 0)
			for (Hit &h : m_hits)
				if (h.active && h.pad->choke == p.choke)
					h.choke = true;
		const float human = P(kHuman), force = std::clamp((1.f + P(kVelocity) * (note.velocity - 1.f)) * (1.f + 0.12f * human * m_random.Signed()), 0.f, 1.2f);
		Hit &h = m_hits[m_next++ % m_hits.size()];
		const audio::StereoGain side = audio::Pan(std::clamp(note.pan + p.place * P(kWidth), -1.f, 1.f));
		h.pad = &p;
		h.active = true;
		h.choke = false;
		h.left = side.left;
		h.right = side.right;
		h.gain = force;
		h.pitch = audio::PitchRatio(P(kTune) + 0.2f * human * m_random.Signed());
		h.phase = h.trill = h.age = 0.f;
		h.level = h.noise = 0.f;
		h.wait = 0.f;
		h.strokes = p.repeats;
		h.rise = p.kind == Kind::Gong ? 0.f : 1.f;
		h.filter.Reset();
		const float hz = p.kind == Kind::Tone || p.kind == Kind::Skin ? std::clamp(p.noiseHz * (0.6f + 0.8f * P(kHardness)), 100.f, 14000.f) : p.noiseHz;
		h.filter.Design(p.kind == Kind::Skin && p.noiseHz < 1000.f ? audio::BiQuadKind::LowPass : audio::BiQuadKind::BandPass, Rate(), hz, p.kind == Kind::Rattle ? 0.9f : 0.6f);
		h.modes.Clear();
		Modes(h);
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		std::array<float, kBlock> left{}, right{};
		const float mute = std::exp(-1.f / (0.008f * Rate())), swell = 1.f - std::exp(-1.f / (0.06f * Rate()));
		for (Hit &h : m_hits) {
			if (!h.active)
				continue;
			const Pad &p = *h.pad;
			const float tone = std::exp(-6.9078f / (std::max(p.seconds * P(kDecay), 0.004f) * Rate())), hiss = std::exp(-1.f / (p.noiseSeconds * (p.noiseSeconds > 0.2f ? P(kDecay) : 1.f) * Rate()));
			const bool lead = p.kind == Kind::Skin || p.kind == Kind::Tone;
			for (size_t i = 0; i < n; ++i) {
				if (h.strokes > 0 && (h.wait -= 1.f) <= 0.f) {
					// Un hochet perd de sa force ; un roulement ou une râpe la garde.
					const float part = p.repeats <= 1 ? 1.f : p.repeats < 8 ? std::exp2(-0.7f * float(p.repeats - h.strokes)) * 1.15f : p.repeats == 22 ? float(h.strokes) / 22.f : 0.75f + 0.25f * m_random.Unit();
					h.noise = p.noise * P(kNoise) * part;
					h.level = std::max(h.level, p.tone * (p.repeats > 1 ? 0.8f : 1.f));
					if (p.repeats > 1 && h.strokes < p.repeats && (p.kind == Kind::Wood || p.kind == Kind::Bell)) {
						h.modes.Clear();
						h.pitch *= p.bend > 0.f ? 0.965f : 1.03f; // chaque tube du carillon est un peu plus grave
						Modes(h);
					}
					--h.strokes;
					h.wait += p.gap * Rate() * (1.f + 0.25f * m_random.Signed());
				}
				float a = 0.f, b = 0.f;
				h.modes.Step(a, b);
				h.rise += (1.f - h.rise) * swell;
				float x = h.filter.Step(m_noise.Next()) * h.noise * h.rise * 1.6f;
				h.noise *= hiss;
				if (lead) {
					const float slide = p.bend * std::exp(-h.age / (p.bendSeconds * Rate()));
					h.trill += 24.f / Rate(); // la bille d'un sifflet
					const float warble = p.kind == Kind::Tone && p.bend == 0.f ? 0.75f + 0.25f * Sine(h.trill) : 1.f;
					h.phase += p.hz * h.pitch * (1.f + slide * (0.05946f + slide * 0.00177f)) / Rate();
					h.phase -= std::floor(h.phase);
					x += Sine(h.phase) * h.level * warble * 0.8f;
				}
				h.age += 1.f;
				h.level *= tone;
				if (h.choke)
					h.gain *= mute;
				left[i] += (a * h.rise + x * h.left) * h.gain;
				right[i] += (b * h.rise + x * h.right) * h.gain;
			}
			h.active = h.gain > 1e-4f && (h.strokes > 0 || h.modes.Energy() > 3e-5f || h.noise > 1e-4f || (lead && h.level > 1e-4f));
		}
		const float level = P(kLevel);
		for (size_t i = 0; i < n; ++i) {
			left[i] = audio::SoftClip(left[i], 1.2f) * level;
			right[i] = audio::SoftClip(right[i], 1.2f) * level;
		}
		m_room.Add(left.data(), right.data(), l, r, n, P(kRoom) * 0.4f, P(kRoomSize), 0.45f);
	}

private:
	struct Hit {
		ModalBank<48> modes;
		audio::BiQuad filter;
		const Pad *pad = kLatin;
		float left = 0.7f, right = 0.7f, gain = 1.f, pitch = 1.f;
		float phase = 0.f, trill = 0.f, age = 0.f, level = 0.f, noise = 0.f, rise = 1.f, wait = 0.f;
		int strokes = 0; ///< coups restants
		bool active = false, choke = false;
	};
	/// Partiels du corps frappé ; la fondamentale d'une peau est tenue à part, pour pouvoir glisser.
	void Modes(Hit &h) noexcept {
		const Pad &p = *h.pad;
		const float base = p.hz * h.pitch, seconds = p.seconds * P(kDecay), bright = 0.4f + 1.2f * P(kHardness);
		const auto add = [&](std::span<const float> ratios, float level, float slope, float damp) {
			for (size_t k = 0; k < ratios.size(); ++k) {
				const float gain = p.tone * level * std::pow(slope, float(k)) * (k == 0 ? 1.f : bright);
				h.modes.Add(Rate(), base * ratios[k], seconds / (1.f + damp * float(k)), gain * h.left, gain * h.right);
			}
		};
		switch (p.kind) {
		case Kind::Skin: {
			constexpr float kRatios[] = {1.593f, 2.136f, 2.296f, 2.653f, 2.918f, 3.501f};
			for (size_t k = 0; k < std::size(kRatios); ++k) {
				const float gain = p.tone * 0.3f * bright / float(k + 1);
				h.modes.Add(Rate(), base * kRatios[k], seconds * 0.45f / (1.f + 0.4f * float(k)), gain * h.left, gain * h.right);
			}
			break;
		}
		case Kind::Wood: {
			constexpr float kRatios[] = {1.f, 1.52f, 2.63f, 4.1f};
			add(kRatios, 0.7f, 0.42f, 0.7f);
			break;
		}
		case Kind::Metal: {
			constexpr float kRatios[] = {1.f, 1.483f, 2.54f, 3.41f, 4.62f, 6.1f};
			add(kRatios, 0.42f, 0.68f, 0.45f);
			break;
		}
		case Kind::Bell: {
			constexpr float kRatios[] = {1.f, 2.42f, 3.67f, 4.21f, 5.36f, 6.74f, 8.1f};
			add(kRatios, 0.24f, 0.86f, 0.18f);
			break;
		}
		case Kind::Gong: {
			Random shape(uint32_t(p.hz) * 7919u + 29u); // même gong à chaque coup
			for (int k = 0; k < 44; ++k) {
				const float ratio = 1.f + 0.34f * float(k) * (0.7f + 0.6f * shape.Unit()), gain = p.tone * 0.2f * (0.4f + 0.6f * shape.Unit()) / (1.f + 0.05f * float(k)) * (k > 6 ? bright * 0.8f : 1.f);
				const float side = 0.35f * shape.Signed() * P(kWidth);
				h.modes.Add(Rate(), base * ratio, seconds * (0.4f + 0.6f * shape.Unit()) / (1.f + 0.06f * float(k)), gain * h.left * (1.f - side), gain * h.right * (1.f + side), shape.Unit());
			}
			break;
		}
		case Kind::Rattle:
		case Kind::Tone: break;
		}
	}

	std::array<Hit, 24> m_hits{};
	Room m_room;
	Random m_random{1212};
	audio::Noise m_noise{audio::NoiseColor::White, 83};
	size_t m_next = 0;
};

} // namespace
