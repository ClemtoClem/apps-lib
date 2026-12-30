#pragma once
/**
 * @file meters.hpp
 * @brief Widgets de contrôle et de mesure du signal, pour la fabrique retenue : fader vertical,
 *        vumètre stéréo, oscilloscope, analyseur de spectre, forme d'onde, clavier de piano et
 *        rangée de pas. Les données sont lues à chaque image par des fonctions de l'application ;
 *        les couleurs viennent du thème du contexte immédiat (`Ui::SetImmediateContext`).
 */
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "builder.hpp"

namespace ui {

/// Fader vertical : `get` / `set` sur 0…1, glissé relatif (Maj : précision ×10), double-clic pour
/// la valeur par défaut. `ticks` : graduations (position 0…1, texte).
struct FaderOptions {
	std::function<float()> get;
	std::function<void(float)> set;
	float defaultValue = 0.75f;
	std::vector<std::pair<float, std::string>> ticks = {};
};
[[nodiscard]] WidgetBuilder Fader(FaderOptions options);

/// Niveaux linéaires (1 : 0 dBFS).
struct LevelReading {
	float peakLeft = 0.f, peakRight = 0.f, rmsLeft = 0.f, rmsRight = 0.f;
	bool clipped = false;
};
/// Vumètre stéréo : barre RMS, trait de crête, échelle −60…+6 dB, voyant d'écrêtage remis à zéro
/// au clic. Vertical, ou horizontal si `horizontal`.
struct LevelMeterOptions {
	std::function<LevelReading()> read;
	std::function<void()> onResetClip = {};
	bool horizontal = false;
};
[[nodiscard]] WidgetBuilder LevelMeter(LevelMeterOptions options);

/// Oscilloscope : `fill` remplit le tampon (`samples` valeurs) à chaque image. Le tracé est calé
/// sur un passage montant par zéro : une onde périodique reste immobile.
[[nodiscard]] WidgetBuilder Oscilloscope(std::function<void(std::span<float>)> fill, size_t samples = 2048);
/// Spectre : `read` remplit fréquences (Hz) et niveaux (dB).
[[nodiscard]] WidgetBuilder SpectrumAnalyzer(std::function<void(std::vector<float> &hz, std::vector<float> &db)> read, float minDb = -90.f, float maxDb = 0.f);
/// Jauge horizontale d'une valeur entre `min` et `max`, avec son texte ; `fromRight` : la barre part du
/// maximum (réduction de gain).
struct GaugeOptions {
	std::function<float()> read;
	float min = 0.f, max = 1.f;
	std::function<std::string(float)> text = {};
	bool fromRight = false;
};
[[nodiscard]] WidgetBuilder Gauge(GaugeOptions options);
/// Figure de phase : `read` remplit `pairs` couples (x, y) dans [−1, 1], du plus ancien au plus récent.
[[nodiscard]] WidgetBuilder PhaseScope(std::function<void(std::span<float>)> read, size_t pairs = 256);
/// Courbe de réponse d'un filtre : `gainDb` évalué par pixel sur 20 Hz…20 kHz.
[[nodiscard]] WidgetBuilder ResponseCurve(std::function<float(float hz)> gainDb, float rangeDb = 24.f);

/// Forme d'onde : tranches minimum / maximum de `low` / `high`, de `from` à `to` (fractions 0…1).
void PaintWaveform(sdl3::Canvas &c, const sdl3::FRect &r, std::span<const float> low, std::span<const float> high, float from, float to, Color color);
/// Forme d'onde avec bornes de lecture déplaçables (`start`, `end` : 0…1).
struct WaveformOptions {
	std::function<std::pair<std::span<const float>, std::span<const float>>()> peaks; ///< (min, max)
	std::function<std::pair<float, float>()> range = {};
	std::function<void(float start, float end)> onRange = {};
	std::function<float()> playhead = {}; ///< < 0 : masqué
	std::string placeholder = {};
};
[[nodiscard]] WidgetBuilder WaveformView(WaveformOptions options);

/// Clavier de piano horizontal : cliquer ou glisser joue ; la vélocité suit la hauteur du clic.
struct PianoKeyboardOptions {
	int firstKey = 48, lastKey = 84;
	std::function<void(int key, float velocity)> onNote;
	std::function<void(int key)> onRelease;
	std::function<bool(int key)> held = {}; ///< touche allumée (note jouée ailleurs)
};
[[nodiscard]] WidgetBuilder PianoKeyboard(PianoKeyboardOptions options);
[[nodiscard]] constexpr bool IsBlackKey(int key) noexcept {
	const int k = ((key % 12) + 12) % 12;
	return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}
/// Nom d'une touche MIDI en notation internationale (60 : « C4 »).
[[nodiscard]] std::string KeyName(int key);

/// Rangée de pas d'une boîte à rythmes : clic ou glissé pour poser / retirer, Ctrl + molette ou glissé
/// vertical avec Maj pour la vélocité.
struct StepRowOptions {
	std::function<int()> steps;
	std::function<float(int step)> get;				///< vélocité 0…1 ; 0 : pas éteint
	std::function<void(int step, float value)> set; ///< pendant le geste
	std::function<void()> onCommit = {};			///< fin du geste
	std::function<int()> playing = {};				///< pas en cours de lecture, -1 sinon
	int group = 4;									///< pas par temps (alternance des teintes)
	Color color{0, 0, 0, 0};
};
[[nodiscard]] WidgetBuilder StepRow(StepRowOptions options);

} // namespace ui
