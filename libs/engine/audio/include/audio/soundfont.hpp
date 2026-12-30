#pragma once
/**
 * @file soundfont.hpp
 * @brief Banques de sons SoundFont 2 (`.sf2`) : lecture, extraction d'un programme, réécriture.
 *
 * `SoundFont::Open` ne lit que les tables ; les échantillons restent dans le fichier jusqu'à ce que
 * `Load` en tire un programme. Un `SoundProgram` se suffit à lui-même : il se joue avec l'instrument
 * `InstrumentKind::SoundFont` (`SampleBuffer::program`) et `EncodeSoundFont` le réécrit en une petite
 * banque standard, relisible par tout logiciel.
 *
 *   auto font = audio::SoundFont::Open(bytes);
 *   auto piano = font->Load(font->Find(0, 0));       // banque 0, programme 0
 *   auto sound = audio::MakeProgramSound(*piano);
 *   auto instrument = audio::MakeInstrument(audio::InstrumentKind::SoundFont, 48000.f, sound);
 *
 * Les fichiers sont tenus pour hostiles : tailles, rangs et bornes sont vérifiés avant tout usage.
 * Les variantes compressées (`.sf3`) sont refusées avec un message clair.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>

#include "audio/sample.hpp"

namespace audio {

/// Générateurs de la norme utiles à la lecture (SoundFont 2.04, § 8.1.3).
enum class SfGen : uint16_t {
	StartOffset = 0, EndOffset = 1, LoopStartOffset = 2, LoopEndOffset = 3, StartCoarse = 4,
	ModLfoToPitch = 5, VibLfoToPitch = 6, ModEnvToPitch = 7, FilterCutoff = 8, FilterQ = 9,
	ModLfoToFilter = 10, ModEnvToFilter = 11, EndCoarse = 12, ModLfoToVolume = 13, ChorusSend = 15, ReverbSend = 16, Pan = 17,
	ModLfoDelay = 21, ModLfoRate = 22, VibLfoDelay = 23, VibLfoRate = 24,
	ModEnvDelay = 25, ModEnvAttack = 26, ModEnvHold = 27, ModEnvDecay = 28, ModEnvSustain = 29, ModEnvRelease = 30, KeyToModHold = 31, KeyToModDecay = 32,
	VolEnvDelay = 33, VolEnvAttack = 34, VolEnvHold = 35, VolEnvDecay = 36, VolEnvSustain = 37, VolEnvRelease = 38, KeyToVolHold = 39, KeyToVolDecay = 40,
	Instrument = 41, KeyRange = 43, VelRange = 44, LoopStartCoarse = 45, KeyNumber = 46, Velocity = 47, Attenuation = 48,
	LoopEndCoarse = 50, CoarseTune = 51, FineTune = 52, SampleId = 53, SampleModes = 54, ScaleTuning = 56, ExclusiveClass = 57, RootKey = 58,
};
inline constexpr size_t kSfGenerators = 61;

/// Lien « source → générateur » (vélocité, touche, molette…), dans le codage du fichier.
struct SoundModulator {
	uint16_t source = 0, destination = 0;
	int16_t amount = 0;
	uint16_t amountSource = 0, transform = 0;
	bool operator==(const SoundModulator &) const = default;
	/// Même lien, à l'intensité près.
	[[nodiscard]] bool Same(const SoundModulator &o) const noexcept {
		return source == o.source && destination == o.destination && amountSource == o.amountSource && transform == o.transform;
	}
};

/// Enregistrement mono d'une banque.
struct SoundRecording {
	std::string name;
	float sampleRate = 44100.f;
	uint8_t rootKey = 60;
	int8_t correction = 0; ///< centièmes de demi-ton
	uint32_t loopStart = 0, loopEnd = 0;
	std::vector<float> data;
	bool operator==(const SoundRecording &) const = default;
};

/// Zone jouée par une plage de touches et de vélocités ; réglages de préréglage et d'instrument réunis.
struct SoundRegion {
	uint8_t keyLow = 0, keyHigh = 127, velocityLow = 0, velocityHigh = 127;
	uint32_t recording = 0; ///< rang dans `SoundProgram::recordings`
	std::array<int16_t, kSfGenerators> generators{};
	std::vector<SoundModulator> modulators;
	[[nodiscard]] int Get(SfGen g) const noexcept { return generators[size_t(g)]; }
	bool operator==(const SoundRegion &) const = default;
};

/// Un programme (« piano à queue », « batterie jazz »…) avec tous ses enregistrements.
struct SoundProgram {
	std::string name, font; ///< nom du programme et titre de sa banque d'origine
	int bank = 0, program = 0; ///< banque 128 : percussions
	std::vector<SoundRegion> regions;
	std::vector<SoundRecording> recordings;
	[[nodiscard]] size_t Bytes() const noexcept; ///< mémoire occupée par les enregistrements
	bool operator==(const SoundProgram &) const = default;
};
using ProgramPtr = std::shared_ptr<const SoundProgram>;

/// Son sans forme d'onde propre, qui porte un programme : se range et se partage comme un autre.
[[nodiscard]] SamplePtr MakeProgramSound(ProgramPtr program);

struct SoundFontPreset {
	std::string name;
	int bank = 0, program = 0;
};

class SoundFont {
public:
	/// Copie `out.size()` octets à partir de `offset` ; faux si le fichier ne les a pas.
	using Reader = std::function<bool(uint64_t offset, std::span<std::byte> out)>;

	/// `read` est gardé et rappelé par `Load`. `untitled` : titre d'une banque qui n'en déclare pas.
	/// L'erreur est un texte technique, en anglais.
	[[nodiscard]] static Result<SoundFont, std::string> Open(Reader read, uint64_t size, std::string_view untitled = {});
	[[nodiscard]] static Result<SoundFont, std::string> Open(std::vector<std::byte> bytes, std::string_view untitled = {});

	[[nodiscard]] const std::string &Title() const noexcept;
	/// Dans l'ordre des banques puis des programmes.
	[[nodiscard]] std::span<const SoundFontPreset> Presets() const noexcept;
	/// Rang du préréglage, `Presets().size()` s'il n'existe pas.
	[[nodiscard]] size_t Find(int bank, int program) const noexcept;
	/// Tire un programme et ses enregistrements du fichier. Sûr depuis plusieurs threads si `Reader` l'est.
	[[nodiscard]] Result<ProgramPtr, std::string> Load(size_t preset) const;

private:
	struct Tables;
	std::shared_ptr<const Tables> m_tables;
};

/// Banque standard d'un seul programme. `SoundFont::Open` puis `Load(0)` rendent un programme égal, au
/// pas de quantification près (16 bits si les données y tiennent, 24 sinon). Vide si le programme dépasse
/// les limites du format, ce qui n'arrive jamais à ceux que rend `Load`.
[[nodiscard]] std::vector<std::byte> EncodeSoundFont(const SoundProgram &program);

} // namespace audio
