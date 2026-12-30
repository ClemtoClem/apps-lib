#pragma once
/**
 * @file timeline.hpp
 * @brief Éditeurs posés sur un axe du temps partagé, pour la fabrique retenue : règle, pistes
 *        d'extraits, grille de notes (« piano roll »), courbe à points et barre de défilement.
 *
 * L'application garde un modèle par éditeur (`ClipLanesModel`, `NoteGridModel`, `CurveModel`) : il
 * porte les éléments affichés, la sélection et le geste en cours, survit aux reconstructions de
 * l'arbre et prévient par `onCommit` à la fin d'un geste. Les positions sont en ticks entiers.
 *
 *   ui::TimeAxis axis;
 *   ui::NoteGridModel notes{.axis = &axis};
 *   notes.onCommit = [&] { document.SetNotes(notes.notes); };
 *   ui::Column().Children({ui::TimeRuler(axis, {.inset = ui::kKeyColumnWidth}), ui::NoteGrid(notes).Grow(), ui::TimeScrollbar(axis)});
 *
 * Partout : Ctrl + molette zoome sous la souris, Maj + molette défile dans le temps.
 */
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <math/curve.hpp>

#include "builder.hpp"

namespace ui {

struct Theme;

/// Fenêtre de temps visible, partagée par la règle et les éditeurs d'un même panneau.
struct TimeAxis {
	double scroll = 0.0; ///< tick du bord gauche
	double scale = 0.8;	 ///< pixels par tick
	double minScale = 0.02, maxScale = 16.0;
	int64_t ticksPerBeat = 48;
	int beatsPerBar = 4;
	int64_t snap = 48;		 ///< pas d'aimantation ; ≤ 1 : libre
	bool magnet = true;		 ///< faux : aimantation suspendue, `snap` ne règle plus que la grille dessinée
	int64_t length = 192 * 8; ///< fin du contenu (barre de défilement)

	[[nodiscard]] int64_t TicksPerBar() const noexcept { return ticksPerBeat * beatsPerBar; }
	[[nodiscard]] float X(double tick, const sdl3::FRect &area) const noexcept { return area.x + float((tick - scroll) * scale); }
	[[nodiscard]] double TickAt(float x, const sdl3::FRect &area) const noexcept { return scroll + double(x - area.x) / scale; }
	/// Pas effectif des gestes : `snap`, ou 1 tick si l'aimantation est suspendue.
	[[nodiscard]] int64_t Step() const noexcept { return magnet && snap > 1 ? snap : 1; }
	/// Position lisible, comptée depuis 1 : « 3.2.24 », mesure 3, 2e temps, 24e tick.
	[[nodiscard]] std::string Format(int64_t tick, int barDigits = 1) const;
	/// Lit « mesure », « mesure.temps » ou « mesure.temps.tick » (point, virgule, deux-points ou espace) ;
	/// un temps ou un tick de trop déborde sur la suite. Rien si ce n'est pas une position.
	[[nodiscard]] std::optional<int64_t> Parse(std::string_view text) const;
	/// Tick aimanté le plus proche, ou précédent (`SnapDown`) ; jamais négatif.
	[[nodiscard]] int64_t Snap(double tick) const noexcept;
	[[nodiscard]] int64_t SnapDown(double tick) const noexcept;
	/// Zoom d'un facteur autour de l'abscisse `x`.
	void Zoom(double factor, float x, const sdl3::FRect &area) noexcept;
	void Pan(float pixels) noexcept;
	/// Amène `tick` dans la vue, par pages (suivi de la lecture).
	void Follow(double tick, float width) noexcept;
	/// Tout le contenu dans `width` pixels.
	void Fit(float width) noexcept;
	/// Traite la molette d'un évènement ; vrai si elle a servi.
	bool HandleWheel(const PointerEvent &e, const sdl3::FRect &area) noexcept;
};

/// Grille verticale (mesures, temps, subdivisions selon le zoom), mesures alternées.
void PaintTimeGrid(sdl3::Canvas &c, const sdl3::FRect &area, const TimeAxis &axis, const Theme &theme);

struct TimeRulerOptions {
	float inset = 0.f;							 ///< colonne laissée à gauche (clavier, en-têtes)
	std::function<double()> playhead = {};		 ///< < 0 : masquée
	std::function<void(int64_t)> onSeek = {};	 ///< clic ou glissé
	std::function<bool(int64_t &, int64_t &)> loop = {}; ///< zone de boucle ; faux : inactive
	std::function<void(int64_t, int64_t)> onLoop = {};	 ///< zone changée, pendant le geste
	std::function<void()> onLoopDone = {};				 ///< fin du geste, si la zone a changé
};
/// Règle graduée en mesures : clic pour placer la lecture ; glisser un marqueur de la zone pour le
/// déplacer ; clic droit, glissé ou non, pour amener le marqueur le plus proche ; Maj + glisser pour
/// tracer une nouvelle zone.
[[nodiscard]] WidgetBuilder TimeRuler(TimeAxis &axis, TimeRulerOptions options);
/// Barre de défilement horizontale de l'axe.
[[nodiscard]] WidgetBuilder TimeScrollbar(TimeAxis &axis, float inset = 0.f);

// ── Pistes d'extraits ───────────────────────────────────────────────────────

struct ClipItem {
	uint64_t id = 0;
	int lane = 0;
	int64_t start = 0, length = 0;
	int64_t trimmed = 0; ///< ticks retirés au début depuis le bord gauche (rempli au `onCommit`)
	Color color{74, 144, 255, 255};
	std::string label;
	bool selected = false, muted = false;
};

struct ClipLanesModel {
	enum class Tool : uint8_t { Edit, Select, Split, Erase };
	TimeAxis *axis = nullptr;
	std::vector<ClipItem> clips;
	int lanes = 0;
	float laneHeight = 64.f;
	Tool tool = Tool::Edit;
	int activeLane = -1; ///< surlignée

	std::function<double()> playhead = {};
	std::function<bool(int64_t &, int64_t &)> loop = {};
	/// Contenu d'un extrait dans `body` (sous son titre), déjà rogné.
	std::function<void(sdl3::Canvas &, const sdl3::FRect &body, const ClipItem &)> paint = {};
	/// Extraits déplacés ou redimensionnés ; `copies` : ce sont des doubles à créer (Ctrl + glissé).
	std::function<void(std::span<const ClipItem> changed, bool copies)> onCommit = {};
	std::function<void(uint64_t id)> onOpen = {};				   ///< double-clic
	std::function<void(int lane, int64_t tick)> onCreate = {};	   ///< double-clic dans le vide
	std::function<void(uint64_t id, int64_t tick)> onSplit = {};
	std::function<void(uint64_t id)> onErase = {};
	std::function<void()> onSelect = {};						   ///< sélection changée
	std::function<void(int lane)> onLane = {};					   ///< piste cliquée
	/// Un extrait peut-il aller sur cette piste ? (types de pistes)
	std::function<bool(const ClipItem &, int lane)> accepts = {};

	[[nodiscard]] const ClipItem *Find(uint64_t id) const noexcept;
	void SelectAll(bool on) noexcept;
	[[nodiscard]] std::vector<uint64_t> Selection() const;
	/// Piste et tick sous un point de la fenêtre (dépôt d'un fichier) ; -1 hors des pistes.
	[[nodiscard]] int LaneAt(sdl3::FPoint p) const noexcept;
	[[nodiscard]] int64_t TickAt(sdl3::FPoint p) const noexcept;

	// Geste en cours (interne au widget).
	enum class Drag : uint8_t { None, Move, TrimLeft, TrimRight, Band, Erase };
	Drag drag = Drag::None;
	bool dragCopies = false, dragMoved = false;
	uint64_t dragId = 0;
	std::vector<ClipItem> origin;
	double dragTick = 0.0;
	int dragLane = 0;
	sdl3::FPoint bandFrom{}, bandTo{};
	sdl3::FRect area{};
	[[nodiscard]] int Hit(sdl3::FPoint p) const noexcept;
	/// Abscisse sur la poignée de début ou de fin (`right`) de l'extrait.
	[[nodiscard]] bool OnEdge(const ClipItem &c, float x, bool right) const noexcept;
	void Handle(const PointerEvent &e);
	/// Curseur du geste en cours, sinon de celui qu'un appui commencerait en `p`.
	[[nodiscard]] sdl3::SystemCursor CursorAt(sdl3::FPoint p) const noexcept;
	void Paint(Context &u);
};
/// Hauteur naturelle : `lanes × laneHeight` ; à placer dans un `Scroll` avec les en-têtes de pistes.
[[nodiscard]] WidgetBuilder ClipLanes(ClipLanesModel &model);

// ── Grille de notes ─────────────────────────────────────────────────────────

inline constexpr float kKeyColumnWidth = 58.f;

struct NoteItem {
	int64_t start = 0, length = 48;
	int key = 60;
	float velocity = 0.8f, pan = 0.f;
	bool selected = false;
};

struct NoteGridModel {
	enum class Tool : uint8_t { Draw, Select, Erase };
	TimeAxis *axis = nullptr;
	std::vector<NoteItem> notes;
	std::vector<NoteItem> ghosts; ///< notes d'autres pistes, en transparence
	Tool tool = Tool::Draw;
	int64_t newLength = 48; ///< durée de la prochaine note (celle de la dernière modifiée)
	int64_t clipLength = 0; ///< fin de l'extrait édité (au-delà : assombri) ; 0 : aucune
	float keyHeight = 14.f, scrollY = -1.f; ///< défilement vertical ; < 0 : à centrer
	float velocityHeight = 72.f;
	Color color{0, 0, 0, 0}; ///< transparente : accent du thème
	std::string placeholder; ///< affiché quand `enabled` est faux
	bool enabled = true;

	std::function<double()> playhead = {};
	std::function<void()> onCommit = {}; ///< notes modifiées (fin de geste ou commande)
	std::function<void(int key, float velocity)> onPreview = {};
	std::function<void(int key)> onPreviewEnd = {};
	std::function<bool(int key)> held = {};
	std::function<std::string(int key)> keyLabel = {}; ///< nom d'un fût ; vide : nom de la note

	// ── Commandes ───────────────────────────────────────────────────────
	// Sur la sélection, ou sur tout si rien n'est sélectionné (sauf `EraseSelection`).
	void SelectAll(bool on) noexcept;
	[[nodiscard]] bool AnySelected() const noexcept;
	void EraseSelection();
	/// Cale les débuts (et les durées si `lengths`) sur le pas `grid`.
	void Quantize(int64_t grid, bool lengths = false);
	void Transpose(int semitones);
	void Nudge(int64_t ticks);
	void ScaleVelocity(float factor);
	[[nodiscard]] std::vector<NoteItem> Selection() const;
	/// Colle `items` (débuts relatifs) à `at` et les sélectionne.
	void Paste(std::span<const NoteItem> items, int64_t at);
	/// Fin de la dernière note.
	[[nodiscard]] int64_t End() const noexcept;
	/// Centre la vue sur les notes (ou le do central).
	void Center() noexcept { scrollY = -1.f; }

	// Geste en cours (interne au widget).
	enum class Drag : uint8_t { None, Move, Resize, Band, Erase, Velocity, Keys, Copy };
	Drag drag = Drag::None;
	bool dragMoved = false;
	size_t dragNote = 0;
	std::vector<NoteItem> origin;
	double dragTick = 0.0;
	int dragKey = 0, sounding = -1;
	sdl3::FPoint bandFrom{}, bandTo{};
	sdl3::FRect grid{}, keys{}, velocity{};
	[[nodiscard]] int KeyAt(float y) const noexcept;
	[[nodiscard]] float KeyY(int key) const noexcept { return grid.y + float(127 - key) * keyHeight - scrollY; }
	[[nodiscard]] int Hit(sdl3::FPoint p) const noexcept;
	/// Abscisse sur la poignée de fin de la note (durée).
	[[nodiscard]] bool OnEnd(const NoteItem &n, float x) const noexcept;
	void Sound(int key, float velocity);
	void Commit();
	void Handle(const PointerEvent &e);
	/// Curseur du geste en cours, sinon de celui qu'un appui commencerait en `p`.
	[[nodiscard]] sdl3::SystemCursor CursorAt(sdl3::FPoint p) const noexcept;
	void Paint(Context &u);
};
/// Colonne de touches, grille, puis bande des vélocités. Crayon : clic pour poser (glisser fixe la
/// durée), bord droit pour allonger, clic droit pour effacer, Maj + glissé pour encadrer, Ctrl +
/// glissé pour copier. Molette : hauteurs ; Alt + molette : hauteur des lignes.
[[nodiscard]] WidgetBuilder NoteGrid(NoteGridModel &model);

// ── Courbe à points ─────────────────────────────────────────────────────────

struct CurvePoint {
	int64_t tick = 0;
	float value = 0.f; ///< 0…1 (haut)
	math::CurveKeyKind kind = math::CurveKeyKind::Linear; ///< forme jusqu'au point suivant
	bool selected = false;
};
struct CurveModel {
	TimeAxis *axis = nullptr;
	std::vector<CurvePoint> points; ///< triés
	math::CurveKeyKind newKind = math::CurveKeyKind::Linear;
	int64_t clipLength = 0;
	bool enabled = true;
	std::string placeholder;
	Color color{0, 0, 0, 0};
	std::function<double()> playhead = {};
	std::function<void()> onCommit = {};
	/// Hauteur réelle de la courbe à un tick (échelle logarithmique…) ; par défaut, interpolation de `value`.
	std::function<float(double tick)> evaluate = {};
	std::function<std::string(float value)> format = {}; ///< infobulle d'un point et graduations
	/// Motif répété `[début, fin)` ; faux : aucun. Au-delà de sa fin, la courbe montre ses reprises, estompées.
	std::function<bool(int64_t &, int64_t &)> loop = {};
	/// Double-clic sur un point : son rang et sa boîte à l'écran, où accrocher une saisie (`EntryBubble`).
	std::function<void(int index, sdl3::FRect at)> onEdit = {};

	/// Place le point `index` à des valeurs exactes, sans aimantation, au besoin de l'autre côté de ses
	/// voisins. Faux, et rien ne change, si un autre point occupe déjà ce tick.
	bool Place(int index, int64_t tick, float value);
	/// Points sélectionnés, ticks comptés depuis le premier.
	[[nodiscard]] std::vector<CurvePoint> Selection() const;
	/// Pose des points à partir de `at`, à la place de ceux de cet intervalle ; ils deviennent la sélection.
	void Paste(std::span<const CurvePoint> items, int64_t at);
	/// De la première position sélectionnée à celle où `DuplicateSelection` poserait la copie ; vide si
	/// moins de deux points sont choisis.
	[[nodiscard]] std::pair<int64_t, int64_t> SelectionSpan() const;
	/// Répète la sélection à la suite, sur la graduation suivante de la grille (au temps si elle est libre).
	void DuplicateSelection();
	void EraseSelection();
	void SelectAll(bool on) noexcept;
	/// Donne la forme `kind` aux points sélectionnés (à tous si aucun) et aux prochains.
	void SetKind(math::CurveKeyKind kind);
	/// Hauteur de la courbe jouée à ce tick, reprises du motif comprises.
	[[nodiscard]] float ValueAt(double tick) const noexcept;
	[[nodiscard]] math::RepeatZone Motif() const;

	int drag = -1; ///< point saisi ; la sélection le suit
	bool erasing = false, moved = false, banding = false;
	bool sliding = false;			///< le geste a quitté l'aplomb du point : il change aussi sa position
	std::vector<CurvePoint> origin; ///< points au début du geste
	sdl3::FPoint mouse{}, pressed{};
	sdl3::FRect area{};
	[[nodiscard]] sdl3::FPoint At(const CurvePoint &p) const noexcept; ///< centre du point à l'écran
	[[nodiscard]] int Hit(sdl3::FPoint p) const noexcept;
	void Handle(const PointerEvent &e);
	/// Curseur du geste en cours, sinon de celui qu'un appui commencerait en `p`.
	[[nodiscard]] sdl3::SystemCursor CursorAt(sdl3::FPoint p) const noexcept;
	void Paint(Context &u);
};
/// Clic pour ajouter un point, glisser pour le déplacer avec la sélection (Ctrl : hauteur seule ; Alt :
/// sans aimantation), double-clic pour l'éditer (`onEdit`), clic droit pour l'effacer, Maj + clic ou
/// Maj + glissé pour sélectionner.
[[nodiscard]] WidgetBuilder CurveEditor(CurveModel &model);

} // namespace ui
