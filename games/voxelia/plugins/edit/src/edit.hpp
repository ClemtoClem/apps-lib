#pragma once
/**
 * @file edit.hpp
 * @brief Plugin « edit » : édition de structures, à la manière des mods Minetest « edit » et « mathplot ».
 *
 *   operations   sélection, presse-papiers, annulations, remplissage
 *   shapes       formes et formules
 *   library      fichiers du monde et du dossier d'échange
 *   forms        formulaires
 *   main         outils, aperçu du collage, commande /edit
 *
 * Le moteur fournit les opérations (structure::*, world::Fill, world::Replace) ; ce plugin les relie aux joueurs.
 * Les limites de taille sont des réglages du plugin, par monde. Chaque action rend le message à afficher.
 */
#include <map>

#include <voxelia/plugins/sdk.hpp>

namespace edit {

using namespace voxelia::sdk;
using structure::Box;

inline constexpr std::string_view kAirName = "vanilla:air", kDefaultBlock = "vanilla:stone";
inline constexpr std::array<std::string_view, 4> kFormats{"vxs.json", "json", "we", "mts"};
inline constexpr std::array<std::string_view, 5> kFillModes{"all", "hollow", "walls", "outline", "keep"};
inline constexpr std::array<std::string_view, 12> kShapes{"line", "circle", "ellipse", "rectangle", "parallelepiped", "sphere", "ellipsoid", "cylinder", "cone", "pyramid", "dome", "torus"};
inline constexpr std::array<std::string_view, 4> kPlotKinds{"implicit", "curve", "surface", "solid"};
inline constexpr std::array<std::string_view, 7> kExamples{"hemisphere", "solid_hemisphere", "tunnel", "saddle", "helix", "torus", "ball"};

// ── Joueurs, réglages ───────────────────────────────────────────────────────

/// Zone copiée avant une modification.
struct Snapshot {
	std::string clip;
	Box box;
};
using Step = std::vector<Snapshot>;

struct Editor {
	std::optional<Cell> pos1, pos2;
	std::vector<Step> undo, redo;
	int serial = 0;
	std::optional<Cell> at; ///< cellule visée à l'ouverture d'un formulaire
	bool keepAir = true;
};
[[nodiscard]] Editor &EditorOf(Entity p);
[[nodiscard]] std::string PlayerKey(Entity p);
[[nodiscard]] std::string Clipboard(Entity p);
[[nodiscard]] bool Allowed();
[[nodiscard]] std::string Forbidden();
[[nodiscard]] int Setting(std::string_view id);
[[nodiscard]] Cell CopyLimits();
[[nodiscard]] Cell ShapeLimits();

[[nodiscard]] std::string SizeText(Cell size);
[[nodiscard]] int Volume(Cell size);
/// Message d'erreur si `size` dépasse `limit` ; vide sinon.
[[nodiscard]] std::string TooBig(Cell size, Cell limit, const std::string &what);
/// « stone » → « vanilla:stone » ; vide si le bloc est inconnu.
[[nodiscard]] std::string BlockName(std::string_view id);
[[nodiscard]] std::string UnknownBlock(std::string_view id);
[[nodiscard]] std::string Names(std::span<const std::string_view> ids);
/// Cellule devant la face visée.
[[nodiscard]] std::optional<Cell> TargetCell(Entity p);

// ── Opérations ──────────────────────────────────────────────────────────────

[[nodiscard]] std::optional<Box> Selection(Entity p);
std::string SetCorner(Entity p, int which, Cell at);
std::string ClearSelection(Entity p);
/// À appeler avant de modifier ces zones.
void Remember(Entity p, std::initializer_list<Box> boxes);
std::string Undo(Entity p);
std::string Redo(Entity p);

std::string Copy(Entity p, bool cut);
std::string Paste(Entity p, Cell at);
std::string MoveTo(Entity p, Cell at);
std::string RotateClipboard(Entity p, double degrees);
std::string FlipClipboard(Entity p, std::string_view axis);
std::string Fill(Entity p, std::string_view block, std::string_view mode);
std::string Delete(Entity p);
std::string Replace(Entity p, std::string_view from, std::string_view to);

// ── Formes et formules ──────────────────────────────────────────────────────

struct Shape {
	std::string kind, block, axis = "y";
	Cell size{9, 9, 9}, to{10, 0, 0}; ///< `to` : extrémité d'une ligne
	bool hollow = false;
};
std::string PlaceShape(Entity p, Cell at, const Shape &shape);
/// `v` : champs du formulaire « edit:formula » (kind, expression, bornes, x, y, z, block, scale, z_up, hollow).
std::string PlaceFormula(Entity p, Cell at, const Value &v);
/// Nombre ou expression (« 2pi ») ; `fallback` si le champ est vide, rien s'il est faux.
[[nodiscard]] std::optional<double> ReadNumber(const Value &raw, std::optional<double> fallback);

// ── Bibliothèque ────────────────────────────────────────────────────────────

std::string SaveClipboard(Entity p, std::string_view name);
std::string SaveSelection(Entity p, std::string_view name);
std::string LoadFile(Entity p, std::string_view file);
std::string DeleteFile(std::string_view file);
std::string Export(Entity p, std::string_view name, std::string_view format);
std::string Import(Entity p, std::string_view file, std::string_view name);

// ── Formulaires ─────────────────────────────────────────────────────────────

/// Ouvre un formulaire : « fill », « replace », « paste », « shape », « formula » ou « library ».
void OpenForm(Entity p, std::string_view form);
void RegisterForms();

} // namespace edit
