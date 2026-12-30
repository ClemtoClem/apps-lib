#pragma once
/**
 * @file sketch_controller.hpp
 * @brief Machine à états d'esquisse 2D pour l'éditeur, sans fenêtre ni GPU : reçoit des rayons
 *        de caméra (ou un point du plan), les accroche aux sommets existants et à l'origine,
 *        crée lignes, rectangles et cercles avec contraintes automatiques et cotes pilotantes,
 *        puis résout l'esquisse.
 *
 * Inspirations SketchUp / IngeTrazo reprises ici :
 *  - le premier clic sur l'origine (ou un sommet existant) s'y accroche ; un point créé sur
 *    l'origine est ancré (`fixed`), ce qui rend le profil immédiatement entièrement contraint ;
 *  - une ligne partant d'un sommet existant enchaîne les segments (clic suivant = segment
 *    suivant), et se verrouille sur l'horizontale/verticale près de ces axes (Maj : verrou
 *    explicite sur l'axe dominant), avec une inférence affichée ;
 *  - Ctrl + rectangle dessine depuis le centre (comme dans IngeTrazo) ;
 *  - les dimensions tapées (`120mm`, `100mm;60mm`, `2 * 50cm`, `5 pieds`) créent des paramètres
 *    pilotants (`largeur_1`, `hauteur_1`, `longueur_2`, `rayon_3`) que l'on peut modifier
 *    ensuite via `SetDimension`.
 *
 * Chaque clic/validation est transactionnel : en cas de conflit ou de saisie invalide, géométrie
 * et paramètres restent dans leur état précédent.
 */
#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

#include <math/math.hpp>
#include <sandbox/modeling/sketch/plane.hpp>
#include <sandbox/modeling/sketch/profile.hpp>
#include <sandbox/modeling/sketch/sketch.hpp>
#include <sandbox/modeling/units.hpp>

namespace sandbox {

enum class SketchToolKind : uint8_t { Select, Line, Rectangle, Circle };

[[nodiscard]] const char *SketchToolName(SketchToolKind kind) noexcept;

/// Aperçu pour la vue 3D : segments dans le repère du plan (double), sommets, consignes et cote
/// vivante. Les lignes comprennent les courbes déjà validées et le geste en cours.
struct SketchPreview {
	std::vector<std::pair<modeling::sketch::Vec3d, modeling::sketch::Vec3d>> lines;
	std::vector<std::pair<modeling::sketch::Vec3d, modeling::sketch::Vec3d>> guides;
	std::vector<modeling::sketch::Vec3d> vertices;
	String hint;
	String measure;
	String inference;
};

class SketchController {
public:
	explicit SketchController(modeling::sketch::PlaneFrame plane = {}, modeling::UnitSettings units = {});

	[[nodiscard]] modeling::sketch::Sketch &ActiveSketch() noexcept { return m_sketch; }
	[[nodiscard]] const modeling::sketch::Sketch &ActiveSketch() const noexcept { return m_sketch; }
	[[nodiscard]] modeling::parametric::ParameterTable &Parameters() noexcept { return m_parameters; }
	[[nodiscard]] const modeling::parametric::ParameterTable &Parameters() const noexcept { return m_parameters; }
	[[nodiscard]] const modeling::sketch::PlaneFrame &Plane() const noexcept { return m_plane; }
	[[nodiscard]] const modeling::UnitSettings &Units() const noexcept { return m_units; }
	/// Profils fermés de l'esquisse courante (calculés à la demande).
	[[nodiscard]] modeling::sketch::ProfileSet Profiles() const;
	/// Profil fermé sous un point du plan (trous exclus) ; si plusieurs se recouvrent, le plus
	/// petit l'emporte (la face intérieure d'un anneau, comme un clic SketchUp).
	[[nodiscard]] Option<size_t> ProfileAt(const modeling::sketch::Vec2d &point) const;
	[[nodiscard]] Option<size_t> ProfileAtRay(const math::FRay &ray) const;
	[[nodiscard]] double SnapTolerance() const noexcept { return m_snapTolerance; }
	void SetSnapTolerance(double meters) noexcept;

	void SetTool(SketchToolKind kind) noexcept;
	[[nodiscard]] SketchToolKind Tool() const noexcept { return m_tool; }
	/// Un geste est en cours (premier point posé, en attente du second ou d'une cote).
	[[nodiscard]] bool InProgress() const noexcept { return m_anchor.IsSome(); }
	/// Abandonne le geste en cours ; la géométrie déjà validée reste.
	void Cancel() noexcept;

	// ── Entrées souris (rayons caméra, repère du monde) ─────────────────
	void Hover(const math::FRay &ray, bool shift = false, bool ctrl = false);
	/// Met à jour le survol puis pose/valide le point courant ; vrai si la géométrie a changé.
	bool Click(const math::FRay &ray, bool shift = false, bool ctrl = false);
	/// Même chose depuis un point déjà projeté sur le plan (scripts, tests sans caméra).
	bool ClickAt(const modeling::sketch::Vec2d &point, bool shift = false, bool ctrl = false);

	// ── Boîte de mesures ─────────────────────────────────────────────────
	/// Valide le geste en cours avec une cote tapée : longueur (ligne), `largeur;hauteur`
	/// (rectangle, champ vide = cote du curseur), rayon (cercle). Vrai si la géométrie a changé.
	bool ApplyTyped(const String &text);

	/// Évalue une cote de longueur (unités, expression, paramètres de l'esquisse) sans rien modifier.
	[[nodiscard]] Result<modeling::Quantity, String> EvaluateLength(const String &text) const;
	/// Change l'expression du paramètre pilotant une contrainte dimensionnelle et résout.
	bool SetDimension(modeling::sketch::ConstraintId constraint, const String &expression);
	/// Resynchronise les cotes depuis les paramètres et résout (après édition directe de la table).
	bool Solve();

	[[nodiscard]] const String &Status() const noexcept { return m_status; }
	[[nodiscard]] bool StatusIsError() const noexcept { return m_statusError; }
	[[nodiscard]] SketchPreview Preview() const;

private:
	enum class AxisLock : uint8_t { None, Horizontal, Vertical };

	struct Snap {
		modeling::sketch::Vec2d point;
		Option<modeling::sketch::PointId> existing = NONE;
		bool origin = false;
		String label;
	};

	struct Anchor {
		modeling::sketch::Vec2d point;
		Option<modeling::sketch::PointId> existing = NONE;
		bool origin = false;
		bool fromCenter = false;
	};

	struct HoverState {
		bool valid = false;
		bool shift = false;
		bool ctrl = false;
		modeling::sketch::Vec2d cursor;
		Option<modeling::sketch::PointId> existing = NONE;
		bool origin = false;
		AxisLock axis = AxisLock::None;
		String inference;
	};

	[[nodiscard]] Snap ResolveSnap(const modeling::sketch::Vec2d &raw) const;
	void UpdateHover(const modeling::sketch::Vec2d &raw, bool shift, bool ctrl);
	[[nodiscard]] modeling::sketch::Constraint MakeConstraint(
		modeling::sketch::ConstraintKind kind, std::vector<modeling::sketch::PointId> points,
		std::vector<modeling::sketch::CurveId> curves,
		modeling::parametric::ParameterId parameter = modeling::parametric::kNoParameter);
	bool CommitClick();
	bool CommitLine(const modeling::sketch::Vec2d &endPoint, Option<modeling::sketch::PointId> endExisting,
					bool endOrigin, AxisLock axis, Option<modeling::parametric::ParameterId> lengthParameter);
	bool CommitRectangle(double width, double height, bool fromCenter);
	bool CommitCircle(const modeling::sketch::Vec2d &rimPoint, Option<modeling::sketch::PointId> rimExisting,
					  bool rimOrigin);
	/// Ajoute un paramètre de longueur nommé `prefix_index` avec sa valeur en mètres.
	[[nodiscard]] Option<modeling::parametric::ParameterId> AddLengthParameter(const String &prefix, uint32_t index,
																				double meters);
	[[nodiscard]] bool ShapeIndexFree(uint32_t index, std::initializer_list<String> prefixes) const;
	/// Évalue un champ de cote en longueur (mètres) ; NONE + statut d'erreur si invalide.
	[[nodiscard]] Option<double> ParseLengthField(const String &field);
	bool ApplyTypedMutation(const String &text);
	void SetStatus(String text, bool error = false);
	/// Synchronise les cotes et résout ; en cas d'échec, l'appelant restaure ses copies.
	bool Finish(const String &message);

	modeling::sketch::PlaneFrame m_plane;
	modeling::sketch::Sketch m_sketch;
	modeling::UnitSettings m_units;
	modeling::parametric::ParameterTable m_parameters;
	SketchToolKind m_tool = SketchToolKind::Select;
	Option<Anchor> m_anchor = NONE;
	HoverState m_hover;
	String m_status;
	bool m_statusError = false;
	uint32_t m_nextIndex = 1;
	double m_snapTolerance = 1e-3; // 1 mm
};

} // namespace sandbox
