#include "sandbox/editor/editor.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>

#include <sdl3/render/mesh3d.hpp>

#include "sandbox/modeling/bevel.hpp"
#include "sandbox/modeling/io.hpp"
#include "sandbox/modeling/operations.hpp"
#include "sandbox/modeling/primitives.hpp"
#include "sandbox/modeling/sketch/extrude.hpp"
#include "sandbox/modeling/triangulate.hpp"

namespace sandbox {

namespace {

constexpr float kDeg = math::DEG2RAD;

math::FRay ToLocal(const math::FRay &ray, const math::FMatrix4 &inverse) {
	return {inverse.TransformPoint(ray.origin), inverse.TransformDirection(ray.dir).Normalized()};
}

bool IsModifyingTool(modeling::ToolKind k) { return k != modeling::ToolKind::SELECT && k != modeling::ToolKind::TAPE; }

const char *SketchExtrudeLabel(modeling::features::FeatureMode mode) noexcept {
	switch (mode) {
	case modeling::features::FeatureMode::Cut: return "sandbox.mode.cut";
	case modeling::features::FeatureMode::Add: return "sandbox.name.addition.2";
	case modeling::features::FeatureMode::Intersect: return "sandbox.name.intersection";
	case modeling::features::FeatureMode::NewBody: return "sandbox.name.extrusion";
	}
	return "sandbox.name.extrusion";
}

const char *SketchExtrudeNoun(modeling::features::FeatureMode mode) noexcept {
	return mode == modeling::features::FeatureMode::Cut ? "sandbox.msg.a.depth" : "sandbox.msg.a.height";
}

/// Nom libre dans la table : `rayon_1`, `rayon_2`…
String FreeParameterName(const modeling::parametric::ParameterTable &table, std::string_view stem) {
	uint32_t index = 1;
	String name;
	do
		name = String::Format("{}_{}", stem, index++);
	while (table.Find(std::string_view(name)).IsSome());
	return name;
}

} // namespace

// ── NavCamera ────────────────────────────────────────────────────────────────

NavCamera::NavCamera() {
	m_orbit.target = {0.f, 1.f, 0.f};
	m_orbit.distance = 16.f;
	m_orbit.yaw = 0.75f;
	m_orbit.pitch = 0.42f;
	m_orbit.minDistance = 0.2f;
	m_orbit.maxDistance = 2000.f;
	m_camera.fovY = 35.f * kDeg;
	m_camera.zNear = 0.05f;
	m_camera.zFar = 4000.f;
	Apply();
}

void NavCamera::Apply() {
	m_orbit.Apply(m_camera);
	// Projection parallèle : même cadrage apparent à la distance de la cible.
	m_camera.orthoHeight = 2.f * m_orbit.distance * std::tan(m_camera.fovY * 0.5f);
}

void NavCamera::Orbit(float dx, float dy) {
	m_orbit.Rotate(dx, dy);
	Apply();
}

void NavCamera::Pan(float dx, float dy, float viewportHeight) {
	// Un pixel = la hauteur visible à la distance de la cible divisée par la hauteur de l'image.
	const float worldPerPixel = 2.f * m_orbit.distance * std::tan(m_camera.fovY * 0.5f) / std::max(viewportHeight, 1.f);
	const math::FVector3 forward = (m_orbit.target - m_orbit.Eye()).Normalized();
	const math::FVector3 right = forward.Cross({0.f, 1.f, 0.f}).Normalized(), up = right.Cross(forward);
	m_orbit.target = m_orbit.target - right * (dx * worldPerPixel) + up * (dy * worldPerPixel);
	Apply();
}

void NavCamera::ZoomAt(float steps, const math::FVector3 &focus) {
	const float factor = std::pow(0.85f, steps);
	const float before = m_orbit.distance;
	m_orbit.Zoom(factor);
	// Le point visé reste sous le curseur : la cible glisse vers lui dans la même proportion.
	const float k = 1.f - m_orbit.distance / before;
	m_orbit.target = m_orbit.target + (focus - m_orbit.target) * k;
	Apply();
}

void NavCamera::ZoomExtents(const math::FAABB &box, float aspect) {
	if (box.min.x > box.max.x)
		return;
	const math::FVector3 center = box.Center();
	const float radius = std::max(0.5f, box.Extent().Length());
	const float halfFov = std::min(m_camera.fovY, m_camera.fovY * aspect) * 0.5f;
	m_orbit.target = center;
	m_orbit.distance = std::clamp(radius / std::sin(halfFov) * 1.05f, m_orbit.minDistance, m_orbit.maxDistance);
	Apply();
}

void NavCamera::SetView(StandardView view, const math::FAABB &box, float aspect) {
	switch (view) {
	case StandardView::Iso: m_orbit.yaw = 0.75f, m_orbit.pitch = 0.5f; break;
	case StandardView::Top: m_orbit.yaw = 0.f, m_orbit.pitch = 1.5f; break;
	case StandardView::Bottom: m_orbit.yaw = 0.f, m_orbit.pitch = -1.5f; break;
	case StandardView::Front: m_orbit.yaw = 0.f, m_orbit.pitch = 0.f; break;
	case StandardView::Back: m_orbit.yaw = math::PI, m_orbit.pitch = 0.f; break;
	case StandardView::Left: m_orbit.yaw = -math::PI * 0.5f, m_orbit.pitch = 0.f; break;
	case StandardView::Right: m_orbit.yaw = math::PI * 0.5f, m_orbit.pitch = 0.f; break;
	}
	Apply();
	ZoomExtents(box, aspect);
}

void NavCamera::SetOrthographic(bool on) {
	m_camera.orthographic = on;
	Apply();
}

void NavCamera::SetFov(float degrees) {
	m_camera.fovY = std::clamp(degrees, 10.f, 120.f) * kDeg;
	Apply();
}

SceneView NavCamera::Save(String name) const {
	return {std::move(name), m_camera.position, m_camera.target, m_camera.fovY / kDeg, m_camera.orthographic, m_camera.orthoHeight};
}

void NavCamera::Restore(const SceneView &v) {
	const math::FVector3 d = v.eye - v.target;
	m_orbit.target = v.target;
	m_orbit.distance = std::max(d.Length(), m_orbit.minDistance);
	m_orbit.pitch = std::asin(std::clamp(d.y / m_orbit.distance, -1.f, 1.f));
	m_orbit.yaw = std::atan2(d.x, d.z);
	m_camera.fovY = v.fovDegrees * kDeg;
	m_camera.orthographic = v.orthographic;
	Apply();
}

// ── Editor ───────────────────────────────────────────────────────────────────

Editor::Editor() : m_tool(modeling::MakeTool(modeling::ToolKind::SELECT)) {
	inference.pixelTolerance = 12.f;
}

void Editor::Reset(Document doc) {
	m_doc = std::move(doc);
	m_history.Clear();
	m_context = kRootId;
	m_selection.Clear();
	m_entities.clear();
	m_sketch = NONE;
	m_sketchId = 0;
	m_sketchTool = SketchToolKind::Select;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	m_tool = modeling::MakeTool(modeling::ToolKind::SELECT);
	m_measure.clear();
	m_status.clear();
	m_statusError = false;
	m_moveAnchor = m_moveOffset = NONE;
	m_modified = false;
	m_amendable = false;
	m_lastGroupMove = NONE;
	material = 0;
}

namespace {

/// Peint toutes les faces d'un modèle.
void PaintAll(modeling::Model &model, uint32_t material) {
	for (size_t f = 0; f < model.Faces().size(); ++f)
		if (model.IsAlive(modeling::FaceId(f)))
			modeling::Paint(model, modeling::FaceId(f), material);
	model.Touch();
}

/// Fin d'une opération : les autres instances du composant ouvert suivent.
struct InstanceSync {
	Editor &editor;
	~InstanceSync() {
		(void)editor.SyncInstances();
		(void)editor.Doc().RefreshModifiers();
	}
};

} // namespace

modeling::Model &Editor::ActiveModel() {
	if (modeling::Model *m = m_doc.ModelOf(m_context))
		return *m;
	m_context = kRootId; // groupe supprimé (annulation) : retour à la racine
	return m_doc.Root();
}

bool Editor::OpenGroup(EntityId id) {
	const Entity *e = m_doc.Find(id);
	if (!e || m_doc.IsLocked(*e))
		return false;
	if (m_sketch)
		EndSketch();
	m_tool->Reset();
	m_context = id;
	m_syncedRevision = e->Source().Revision();
	m_selection.Clear();
	m_entities.clear();
	SetStatus(Phrase("sandbox.msg.editing.esc.or.double.click.outside.to.leave", e->name));
	return true;
}

void Editor::CloseGroup() {
	if (m_sketch) {
		EndSketch();
		return;
	}
	if (m_context == kRootId)
		return;
	(void)SyncInstances();
	const EntityId was = m_context;
	m_tool->Reset();
	const Entity *e = m_doc.Find(was);
	m_context = e ? e->parent : kRootId; // groupe imbriqué : on remonte d'un niveau
	m_selection.Clear();
	m_entities = {was};
	if (m_context != kRootId)
		if (const Entity *p = m_doc.Find(m_context))
			m_syncedRevision = p->Source().Revision();
	SetStatus(m_context == kRootId ? String() : Phrase("sandbox.msg.editing", m_doc.Find(m_context)->name));
}

void Editor::Reveal(EntityId id) {
	if (!m_doc.Find(id))
		return;
	CloseAllGroups();
	std::vector<EntityId> chain; // ancêtres, du parent vers le haut
	for (const Entity *up = m_doc.Find(m_doc.Find(id)->parent); up; up = m_doc.Find(up->parent))
		chain.push_back(up->id);
	for (auto it = chain.rbegin(); it != chain.rend(); ++it)
		if (!OpenGroup(*it))
			break;
	SelectEntity(id);
}

bool Editor::Reparent(EntityId id, EntityId parent) {
	const Entity *e = m_doc.Find(id);
	if (!e || e->parent == parent || id == parent || (parent && m_doc.IsAncestor(id, parent)))
		return false;
	const Document before = m_doc;
	if (!m_doc.Reparent(id, parent))
		return false;
	CloseAllGroups();
	m_entities = {id};
	Commit(before, Phrase("sandbox.msg.change.parent"));
	return true;
}

void Editor::CloseAllGroups() {
	while (m_context != kRootId) {
		const EntityId before = m_context;
		CloseGroup();
		if (m_context == before)
			break;
	}
}

EntityId Editor::PickEntity(const math::FRay &ray, float *distance) const {
	EntityId best = 0;
	float bestT = 1e30f;
	for (const Entity &e : m_doc.Entities()) {
		// Comme SketchUp : seuls les groupes du niveau ouvert se choisissent ; toucher un
		// descendant choisit son ancêtre de ce niveau.
		const EntityId top = e.id == m_context ? 0 : m_doc.TopUnder(e.id, m_context);
		if (!top || !m_doc.IsVisible(e) || m_doc.IsLocked(*m_doc.Find(top)))
			continue;
		const math::FMatrix4 inv = e.transform.Inverse();
		const math::FRay local = ToLocal(ray, inv);
		if (const auto hit = modeling::Raycast(e.model, local)) {
			const float t = e.transform.TransformPoint(hit->point).Distance(ray.origin); // distance du monde
			if (t < bestT)
				bestT = t, best = top;
		}
	}
	if (distance)
		*distance = bestT;
	return best;
}

bool Editor::EmptyAt(const math::FRay &ray) const {
	if (m_context != kRootId)
		return false; // la sélection par cadre ne s'applique qu'aux groupes (à la racine)
	if (PickEntity(ray) != 0)
		return false;
	return !modeling::Raycast(m_doc.Root(), ray); // aucune face libre non plus
}

void Editor::LoadSketchFromDocument(bool keepTool) {
	m_sketch = NONE;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	SketchEntry *entry = m_sketchId != 0 ? m_doc.FindSketch(m_sketchId) : nullptr;
	if (!entry) {
		m_sketchId = 0;
		m_sketchTool = SketchToolKind::Select;
		return;
	}
	SketchController controller(entry->plane, m_doc.Units());
	controller.ActiveSketch() = entry->sketch;
	controller.Parameters() = entry->parameters;
	const SketchToolKind tool = keepTool ? m_sketchTool : SketchToolKind::Line;
	controller.SetTool(tool);
	m_sketchTool = tool;
	m_sketch = Some(std::move(controller));
	m_measure.clear();
	m_hover = {};
}

void Editor::StoreSketchInDocument() {
	if (!m_sketch)
		return;
	if (SketchEntry *entry = m_doc.FindSketch(m_sketchId)) {
		entry->sketch = m_sketch->ActiveSketch();
		entry->parameters = m_sketch->Parameters();
	}
}

void Editor::SyncSketchStatus() {
	if (!m_sketch)
		return;
	SetStatus(m_sketch->Status(), m_sketch->StatusIsError());
}

bool Editor::BeginSketch(modeling::sketch::PlaneFrame plane, String name) {
	if (m_sketch)
		EndSketch();
	CloseAllGroups();
	m_selection.Clear();
	m_entities.clear();
	m_tool = modeling::MakeTool(modeling::ToolKind::SELECT);
	m_amendable = false;
	m_lastGroupMove = NONE;
	m_measure.clear();
	m_moveAnchor = m_moveOffset = NONE;
	const Document before = m_doc;
	SketchEntry &entry = m_doc.AddSketch(std::move(name), plane);
	const SketchId id = entry.id;
	m_sketchId = id;
	SketchController controller(entry.plane, m_doc.Units());
	controller.ActiveSketch() = entry.sketch;
	controller.Parameters() = entry.parameters;
	controller.SetTool(SketchToolKind::Line);
	m_sketchTool = SketchToolKind::Line;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	m_sketch = Some(std::move(controller));
	Commit(before, "sandbox.msg.new.sketch");
	SetStatus(Phrase("sandbox.msg.sketch.line.rectangle.r.circle.c.esc.to.leave",
							 m_doc.FindSketch(id) ? m_doc.FindSketch(id)->name.c_str() : ""));
	return true;
}

bool Editor::OpenSketch(SketchId id) {
	if (!m_doc.FindSketch(id))
		return false;
	if (m_sketch)
		EndSketch();
	CloseAllGroups();
	m_selection.Clear();
	m_entities.clear();
	m_tool = modeling::MakeTool(modeling::ToolKind::SELECT);
	m_amendable = false;
	m_lastGroupMove = NONE;
	m_measure.clear();
	m_moveAnchor = m_moveOffset = NONE;
	m_sketchId = id;
	LoadSketchFromDocument(false);
	if (!m_sketch)
		return false;
	const SketchEntry *entry = m_doc.FindSketch(id);
	SetStatus(Phrase("sandbox.msg.sketch.line.rectangle.r.circle.c.esc.to.leave",
							 entry ? entry->name.c_str() : ""));
	return true;
}

void Editor::EndSketch() {
	if (!m_sketch)
		return;
	StoreSketchInDocument();
	m_sketch = NONE;
	m_sketchId = 0;
	m_sketchTool = SketchToolKind::Select;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	m_measure.clear();
	m_hover = {};
	SetStatus(Phrase("sandbox.msg.sketch.closed"));
}

void Editor::SetSketchTool(SketchToolKind kind) {
	if (!m_sketch)
		return;
	m_sketchExtrudePending = false;
	m_sketchTool = kind;
	m_sketch->SetTool(kind);
	m_measure.clear();
	SyncSketchStatus();
}

bool Editor::SetSketchDimension(modeling::sketch::ConstraintId constraint, const String &expression) {
	if (!m_sketch)
		return false;
	m_amendable = false;
	m_lastGroupMove = NONE;
	const Document before = m_doc;
	if (!m_sketch->SetDimension(constraint, expression)) {
		SyncSketchStatus();
		return false;
	}
	StoreSketchInDocument();
	// Les corps extrudés depuis cette esquisse suivent la nouvelle cote : en cas d'échec de
	// reconstruction, toute l'édition (esquisse comprise) est annulée.
	if (Option<String> error = m_doc.RebuildBodiesUsingSketch(m_sketchId)) {
		m_doc = before;
		LoadSketchFromDocument(true);
		SetStatus(error.Unwrap(), true);
		return false;
	}
	Commit(before, "sandbox.msg.edit.the.dimension");
	SyncSketchStatus();
	return true;
}

Result<EntityId, String> Editor::ExtrudeSketchProfile(size_t profileIndex, double height, String name, String expression) {
	if (!m_sketch)
		return Err(Phrase("sandbox.msg.extrusion.no.active.sketch"));
	if (std::fabs(height) <= 1e-9)
		return Err(Phrase("sandbox.msg.extrusion.zero.height.2"));
	m_sketch->Cancel();
	StoreSketchInDocument();
	const SketchEntry *entryCheck = m_doc.FindSketch(m_sketchId);
	if (!entryCheck)
		return Err(Phrase("sandbox.msg.extrusion.sketch.not.found"));
	const modeling::sketch::ProfileSet profiles = modeling::sketch::FindProfiles(entryCheck->sketch);
	if (profiles.profiles.empty())
		return Err(Phrase("sandbox.msg.extrusion.no.closed.profile"));
	if (profileIndex >= profiles.profiles.size())
		return Err(Phrase("sandbox.msg.extrusion.profile.not.found.closed.profile.s", profileIndex + 1,
								  profiles.profiles.size()));

	// L'extrusion devient une feature : sa profondeur est un paramètre de l'esquisse, si bien
	// qu'une expression comme « 2 * largeur_1 » reste liée aux cotes de l'esquisse.
	const String source = expression.Trim().IsEmpty() ? String::Format("{:.12g} m", height) : expression.Trim();
	const Document before = m_doc;
	SketchEntry *entry = m_doc.FindSketch(m_sketchId);
	const String parameterName = FreeParameterName(entry->parameters, DefaultName("sandbox.param.depth", "profondeur"));
	const Result<modeling::parametric::ParameterId, String> added =
		entry->parameters.Add(parameterName, source, modeling::MeasureKind::Length);
	if (added.IsError())
		return Err(Phrase("sandbox.msg.extrusion", added.Error()));
	const Option<modeling::Quantity> depthValue = entry->parameters.Get(added.Value());
	if (!depthValue || std::fabs(depthValue->si) <= 1e-9) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.extrusion.zero.height.2"));
	}

	const String groupName = name.IsEmpty() ? m_doc.UniqueName(DefaultName("sandbox.name.extrusion", "Extrusion")) : name;
	modeling::features::Body &body = m_doc.AddBody(groupName);
	modeling::features::ExtrudeFeature extrude;
	extrude.sketch = m_sketchId;
	extrude.profile = profileIndex;
	extrude.depth = added.Value();
	modeling::features::Feature feature;
	feature.id = body.nextFeature++;
	feature.name = DefaultName("sandbox.name.extrusion", "Extrusion");
	feature.data = extrude;
	body.timeline.push_back(std::move(feature));
	const BodyId bodyId = body.id;
	Entity &entity = m_doc.AddEntity(groupName, modeling::Model{});
	entity.bodyId = bodyId;
	const EntityId id = entity.id;

	if (Option<String> error = m_doc.RebuildBody(bodyId)) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.extrusion", error.Unwrap()));
	}
	Commit(before, "sandbox.msg.extrude.the.sketch");
	m_sketch = NONE;
	m_sketchId = 0;
	m_sketchTool = SketchToolKind::Select;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	m_measure.clear();
	m_hover = {};
	m_selection.Clear();
	m_entities = {id};
	SetStatus(Phrase("sandbox.msg.extrusion.created.group.selected", groupName,
							 modeling::FormatQuantity(depthValue.Unwrap(), m_doc.Units()), parameterName));
	return Ok(id);
}

bool Editor::SetExtrusionDepth(EntityId entityId, const String &expression, bool merge) {
	Entity *entity = m_doc.Find(entityId);
	if (!entity || entity->bodyId == 0) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.an.extruded.body"), true);
		return false;
	}
	const modeling::features::Body *body = m_doc.FindBody(entity->bodyId);
	if (!body || body->timeline.empty()) {
		SetStatus(Phrase("sandbox.msg.extruded.body.not.found"), true);
		return false;
	}
	return SetFeatureDepth(entityId, body->timeline[0].id, expression, merge);
}

namespace {

/// Paramètre pilotant d'une feature, et ce que l'interface en dit.
struct FeatureValue {
	SketchId sketch = 0;
	modeling::parametric::ParameterId parameter = modeling::parametric::kNoParameter;
	modeling::MeasureKind kind = modeling::MeasureKind::Length;
	const char *noun = "sandbox.depth"; ///< message d'état
	const char *label = "sandbox.msg.edit.the.depth";
	bool positive = false; ///< une extrusion négative part de l'autre côté ; un rayon, non
};

FeatureValue ValueOf(const modeling::features::Feature &feature) {
	using namespace modeling::features;
	if (const auto *extrude = std::get_if<ExtrudeFeature>(&feature.data))
		return {extrude->sketch, extrude->depth};
	if (const auto *revolve = std::get_if<RevolveFeature>(&feature.data))
		return {revolve->sketch, revolve->angle, modeling::MeasureKind::Angle, "sandbox.angle", "sandbox.msg.edit.the.angle", true};
	const EdgeFeature &blend = std::get<EdgeFeature>(feature.data);
	if (blend.round)
		return {blend.sketch, blend.size, modeling::MeasureKind::Length, "sandbox.msg.radius", "sandbox.msg.edit.the.radius", true};
	return {blend.sketch, blend.size, modeling::MeasureKind::Length, "sandbox.msg.chamfer.2", "sandbox.msg.edit.the.chamfer", true};
}

/// Rang d'une feature dans la timeline ; la taille de la timeline si elle n'y est pas.
size_t FeatureIndex(const modeling::features::Body &body, modeling::features::FeatureId feature) {
	return size_t(std::ranges::find(body.timeline, feature, &modeling::features::Feature::id) - body.timeline.begin());
}

} // namespace

bool Editor::SetFeatureDepth(EntityId entityId, modeling::features::FeatureId featureId, const String &expression, bool merge) {
	const Entity *entity = m_doc.Find(entityId);
	const modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	const size_t index = body ? FeatureIndex(*body, featureId) : 0;
	if (!body || index >= body->timeline.size() ||
		!std::holds_alternative<modeling::features::ExtrudeFeature>(body->timeline[index].data)) {
		SetStatus(String(body ? "sandbox.msg.extrusion.feature.not.found" : "sandbox.msg.this.group.is.not.an.extruded.body"), true);
		return false;
	}
	return SetFeatureValue(entityId, featureId, expression, merge);
}

bool Editor::SetFeatureAngle(EntityId entityId, modeling::features::FeatureId featureId, const String &expression, bool merge) {
	const Entity *entity = m_doc.Find(entityId);
	const modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	const size_t index = body ? FeatureIndex(*body, featureId) : 0;
	if (!body || index >= body->timeline.size() ||
		!std::holds_alternative<modeling::features::RevolveFeature>(body->timeline[index].data)) {
		SetStatus(String(body ? "sandbox.msg.revolve.feature.not.found" : "sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	return SetFeatureValue(entityId, featureId, expression, merge);
}

bool Editor::SetFeatureValue(EntityId entityId, modeling::features::FeatureId featureId, const String &expression, bool merge) {
	const Entity *entity = m_doc.Find(entityId);
	const modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	if (!body) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	const size_t index = FeatureIndex(*body, featureId);
	if (index >= body->timeline.size()) {
		SetStatus(Phrase("sandbox.msg.feature.not.found.in.the.timeline"), true);
		return false;
	}
	const FeatureValue target = ValueOf(body->timeline[index]);
	SketchEntry *entry = m_doc.FindSketch(target.sketch);
	if (!entry || target.parameter == modeling::parametric::kNoParameter) {
		SetStatus(Phrase("sandbox.msg.this.feature.has.no.driven.value", target.noun), true);
		return false;
	}
	const Document before = m_doc;
	if (Option<String> error = entry->parameters.Set(target.parameter, expression)) {
		SetStatus(error.Unwrap(), true);
		return false; // Set est transactionnel : le document n'a pas changé
	}
	const Option<modeling::Quantity> value = entry->parameters.Get(target.parameter);
	constexpr double fullTurn = 2.0 * 3.14159265358979323846;
	if (!value || value->kind != target.kind || (target.positive ? value->si <= 1e-9 : std::fabs(value->si) <= 1e-9) ||
		(target.kind == modeling::MeasureKind::Angle && value->si > fullTurn + 1e-6)) {
		m_doc = before;
		SetStatus(target.kind == modeling::MeasureKind::Angle
					  ? Phrase("sandbox.msg.angle.a.value.strictly.between.0.and.360.is")
					  : target.positive ? Phrase("sandbox.msg.a.positive.length.is.expected.2", target.noun) : Phrase("sandbox.msg.a.non.zero.length.is.expected", target.noun),
				  true);
		return false;
	}
	// Le paramètre peut piloter autre chose que cette feature : tout ce qui dépend de l'esquisse
	// suit, dans l'ordre de la timeline.
	if (Option<String> error = m_doc.RebuildBodiesUsingSketch(target.sketch)) {
		m_doc = before;
		if (m_sketch)
			LoadSketchFromDocument(true);
		SetStatus(Phrase("sandbox.msg.detail", target.noun, error.Unwrap()), true);
		return false;
	}
	if (m_sketch)
		LoadSketchFromDocument(true);
	m_selection.Clear(); // le maillage est neuf : les anciens identifiants ne veulent plus rien dire
	if (merge && m_history.CanUndo() && m_history.UndoLabel() == target.label) {
		m_modified = true;
		m_doc.Touch();
	} else {
		Commit(before, target.label);
	}
	SetStatus(Phrase("sandbox.msg.detail", target.noun, modeling::FormatQuantity(value.Unwrap(), m_doc.Units())));
	return true;
}

bool Editor::SetFeatureSegments(EntityId entityId, modeling::features::FeatureId featureId, int segments, bool merge) {
	const Entity *entity = m_doc.Find(entityId);
	modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	const size_t index = body ? FeatureIndex(*body, featureId) : 0;
	if (!body || index >= body->timeline.size())
		return false;
	const Document before = m_doc;
	const BodyId bodyId = body->id;
	if (auto *blend = std::get_if<modeling::features::EdgeFeature>(&body->timeline[index].data))
		blend->segments = std::clamp(segments, 1, 32);
	else if (auto *revolve = std::get_if<modeling::features::RevolveFeature>(&body->timeline[index].data))
		revolve->segments = std::clamp(segments, 3, 512);
	else
		return false;
	if (Option<String> error = m_doc.RebuildBody(bodyId, index)) {
		m_doc = before;
		SetStatus(error.Unwrap(), true);
		return false;
	}
	m_selection.Clear();
	if (merge && m_history.CanUndo() && m_history.UndoLabel() == "sandbox.msg.edit.the.smoothness") {
		m_modified = true;
		m_doc.Touch();
	} else {
		Commit(before, "sandbox.msg.edit.the.smoothness");
	}
	return true;
}

Result<size_t, String> Editor::BevelSelection(bool round, const String &size, int segments) {
	const std::string_view what = round ? "sandbox.msg.fillet.2" : "sandbox.msg.chamfer.2";
	const auto fail = [&](const String &message) -> Result<size_t, String> {
		SetStatus(message, true);
		return Err(message);
	};
	if (m_sketch)
		return fail(Phrase("sandbox.msg.finish.the.sketch.first", what));
	// Cible : le contexte ouvert s'il a une sélection, sinon le groupe sélectionné, sinon le contexte.
	const bool picked = !m_selection.faces.empty() || !m_selection.edges.empty();
	const EntityId target = !picked && m_entities.size() == 1 ? m_entities.front() : m_context;
	if (!picked && m_entities.size() > 1)
		return fail(Phrase("sandbox.msg.select.a.single.group.or.edges.of.an.open.group", what));
	const Entity *entity = m_doc.Find(target);
	if (entity && m_doc.IsLocked(*entity))
		return fail(Phrase("sandbox.msg.this.group.is.locked", what));
	modeling::Model *model = m_doc.ModelOf(target);
	if (!model)
		return fail(Phrase("sandbox.msg.no.geometry", what));
	std::vector<modeling::EdgeId> edges;
	if (picked) {
		edges = m_selection.edges;
		for (const modeling::FaceId f : m_selection.faces)
			for (const modeling::EdgeId e : model->EdgesOfFace(f))
				edges.push_back(e);
		std::ranges::sort(edges);
		edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
	} else {
		edges = modeling::SharpEdges(*model);
	}
	if (edges.empty())
		return fail(Phrase("sandbox.msg.no.sharp.edge", what));

	const Document before = m_doc;
	// Un refus pour cause de taille dit jusqu'où l'on peut aller.
	const auto explain = [&](String message) {
		if (std::string_view(message).find(".is.too.large.") != std::string_view::npos)
			if (const modeling::Model *m = before.Find(target) ? &before.Find(target)->Source() : &before.Root())
				if (const float most = modeling::MaxBevelSize(*m, edges, {.round = round, .segments = segments}); most > 0.f)
					message = Phrase("sandbox.msg.maximum.here", message, modeling::FormatLength(most));
		return message;
	};
	const auto parse = [&](const modeling::UnitSettings &units) { return modeling::ParseQuantity(size, modeling::MeasureKind::Length, units); };

	size_t treated = 0;
	if (entity && entity->bodyId != 0) {
		const BodyId bodyId = entity->bodyId;
		modeling::features::Body *body = m_doc.FindBody(bodyId);
		Result<std::vector<modeling::features::EdgeName>, String> names = modeling::features::NameEdges(*model, edges);
		if (names.IsError())
			return fail(Phrase("sandbox.msg.detail", what, names.Error()));
		modeling::features::EdgeFeature blend;
		blend.round = round;
		blend.segments = std::clamp(segments, 1, 32);
		blend.edges = std::move(names).Value();
		blend.sketch = body->timeline.empty() ? 0 : ValueOf(body->timeline.front()).sketch;
		SketchEntry *entry = m_doc.FindSketch(blend.sketch);
		if (!entry)
			return fail(Phrase("sandbox.msg.the.bodys.sketch.was.not.found", what));
		const String parameter = FreeParameterName(entry->parameters, round ? DefaultName("sandbox.param.radius", "rayon") : DefaultName("sandbox.param.chamfer", "chanfrein"));
		const auto added = entry->parameters.Add(parameter, size.Trim(), modeling::MeasureKind::Length);
		if (added.IsError()) {
			m_doc = before;
			return fail(Phrase("sandbox.msg.detail", what, added.Error()));
		}
		blend.size = added.Value();
		treated = modeling::TangentChain(*model, edges).size();
		modeling::features::Feature feature;
		feature.id = body->nextFeature++;
		feature.name = DefaultName(what, round ? "Congé" : "Chanfrein");
		feature.data = std::move(blend);
		const size_t index = body->timeline.size();
		body->timeline.push_back(std::move(feature));
		if (Option<String> error = m_doc.RebuildBody(bodyId, index)) {
			m_doc = before;
			return fail(explain(error.Unwrap())); // « congé : … », déjà précisé par le corps
		}
	} else {
		const auto value = parse(m_doc.Units());
		if (value.IsError())
			return fail(Phrase("sandbox.msg.detail", what, value.Error()));
		auto made = modeling::BevelEdges(*model, edges, {.size = float(value.Value().si), .round = round, .segments = segments});
		if (made.IsError()) {
			m_doc = before;
			return fail(explain(Phrase("sandbox.msg.detail", what, made.Error())));
		}
		treated = made.Value().edges;
	}
	m_selection.Clear();
	m_hover = {};
	Commit(before, round ? "sandbox.msg.fillet.2" : "sandbox.msg.chamfer.2");
	SetStatus(Phrase("sandbox.msg.of.on.edge.s", what, size.Trim(), treated));
	return Ok(treated);
}

bool Editor::ConvertToMesh(EntityId entity) {
	const Document before = m_doc;
	if (!m_doc.DetachBody(entity))
		return false;
	Commit(before, "sandbox.msg.convert.to.mesh");
	SetStatus(Phrase("sandbox.msg.body.converted.to.a.free.mesh.its.timeline.is"));
	return true;
}

bool Editor::SetStack(EntityId entity, modeling::modifiers::Stack stack, String label, bool merge) {
	const Entity *e = m_doc.Find(entity);
	if (!e || m_doc.IsLocked(*e)) {
		SetStatus(String(e ? "sandbox.msg.this.group.is.locked.2" : "sandbox.msg.group.not.found"), true);
		return false;
	}
	const Document before = m_doc;
	(void)m_doc.SetModifiers(entity, std::move(stack));
	if (merge && m_history.CanUndo() && m_history.UndoLabel() == label)
		m_modified = true;
	else
		Commit(before, std::move(label));
	if (const Entity *now = m_doc.Find(entity); now && !now->modifierErrors.empty())
		SetStatus(Phrase("sandbox.msg.modifier.skipped", now->modifierErrors.front().second), true);
	else
		SetStatus(String());
	return true;
}

modeling::modifiers::ModifierId Editor::AddModifier(EntityId entity, std::string_view kind) {
	const Entity *e = m_doc.Find(entity);
	const Option<modeling::modifiers::ModifierData> data = modeling::modifiers::MakeModifier(kind);
	if (!e || !data)
		return 0;
	modeling::modifiers::Stack stack = e->modifiers;
	modeling::modifiers::ModifierId id = 1;
	for (const modeling::modifiers::Modifier &m : stack)
		id = std::max(id, m.id + 1);
	stack.push_back({id, true, *data});
	// Réglages de départ à l'échelle du modèle : un congé de 2 cm n'a pas de sens sur une vis.
	const math::FAABB box = e->Source().Bounds();
	if (box.min.x <= box.max.x) {
		const math::FVector3 size = box.max - box.min;
		if (auto *bevel = std::get_if<modeling::modifiers::Bevel>(&stack.back().data))
			bevel->size = std::max(1e-4f, std::min({size.x, size.y, size.z}) * 0.08f);
		else if (auto *mirror = std::get_if<modeling::modifiers::Mirror>(&stack.back().data))
			mirror->offset = box.max.x; // le reflet se pose contre le modèle
		else if (auto *array = std::get_if<modeling::modifiers::Array>(&stack.back().data))
			array->center = {box.min.x - size.x, 0.f, (box.min.z + box.max.z) * 0.5f};
	}
	return SetStack(entity, std::move(stack), "sandbox.msg.add.a.modifier", false) ? id : 0;
}

bool Editor::SetModifier(EntityId entity, const modeling::modifiers::Modifier &modifier, bool merge) {
	const Entity *e = m_doc.Find(entity);
	if (!e)
		return false;
	modeling::modifiers::Stack stack = e->modifiers;
	const auto it = std::ranges::find(stack, modifier.id, &modeling::modifiers::Modifier::id);
	if (it == stack.end() || *it == modifier)
		return false;
	*it = modifier;
	return SetStack(entity, std::move(stack), "sandbox.msg.adjust.the.modifier", merge);
}

bool Editor::RemoveModifier(EntityId entity, modeling::modifiers::ModifierId modifier) {
	const Entity *e = m_doc.Find(entity);
	if (!e)
		return false;
	modeling::modifiers::Stack stack = e->modifiers;
	if (std::erase_if(stack, [&](const modeling::modifiers::Modifier &m) { return m.id == modifier; }) == 0)
		return false;
	return SetStack(entity, std::move(stack), "sandbox.msg.remove.the.modifier", false);
}

bool Editor::MoveModifier(EntityId entity, modeling::modifiers::ModifierId modifier, int direction) {
	const Entity *e = m_doc.Find(entity);
	if (!e)
		return false;
	modeling::modifiers::Stack stack = e->modifiers;
	const auto it = std::ranges::find(stack, modifier, &modeling::modifiers::Modifier::id);
	const std::ptrdiff_t to = (it - stack.begin()) + direction;
	if (it == stack.end() || direction == 0 || to < 0 || to >= std::ptrdiff_t(stack.size()))
		return false;
	std::iter_swap(it, stack.begin() + to);
	return SetStack(entity, std::move(stack), "sandbox.msg.reorder.the.modifiers", false);
}

bool Editor::ApplyModifiers(EntityId entity) {
	const Document before = m_doc;
	if (!m_doc.ApplyModifiers(entity))
		return false;
	m_selection.Clear();
	Commit(before, "sandbox.msg.apply.the.modifiers");
	SetStatus(Phrase("sandbox.msg.modifiers.applied.their.result.is.now.the"));
	return true;
}

bool Editor::BeginCutSketch(EntityId target) {
	Entity *entity = m_doc.Find(target);
	if (!entity || entity->bodyId == 0) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	const modeling::features::Body *body = m_doc.FindBody(entity->bodyId);
	if (!body || body->model.FaceCount() == 0) {
		SetStatus(Phrase("sandbox.msg.the.body.has.no.geometry.to.cut"), true);
		return false;
	}
	const math::FAABB box = body->model.Bounds();
	if (box.min.x > box.max.x) {
		SetStatus(Phrase("sandbox.msg.the.body.has.no.usable.bounding.box"), true);
		return false;
	}
	const String targetName = entity->name;
	// Esquisse sur le dessus du corps (plan horizontal à la hauteur maximale).
	const modeling::sketch::PlaneFrame plane = modeling::sketch::PlaneFrame::FromOriginNormal(
		{0.0, static_cast<double>(box.max.y), 0.0}, {0.0, 1.0, 0.0});
	if (!BeginSketch(plane, DefaultName("sandbox.name.cut", "Découpe — {}", targetName)))
		return false;
	m_sketchCutTarget = target;
	m_sketchFeatureMode = modeling::features::FeatureMode::Cut;
	SetStatus(Phrase("sandbox.msg.cutting.sketch.on.draw.a.profile.press.p.then", targetName));
	return true;
}

bool Editor::BeginAddSketch(EntityId target) {
	Entity *entity = m_doc.Find(target);
	if (!entity || entity->bodyId == 0) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	const modeling::features::Body *body = m_doc.FindBody(entity->bodyId);
	if (!body || body->model.FaceCount() == 0) {
		SetStatus(Phrase("sandbox.msg.the.body.has.no.geometry.to.add.to"), true);
		return false;
	}
	const math::FAABB box = body->model.Bounds();
	if (box.min.x > box.max.x) {
		SetStatus(Phrase("sandbox.msg.the.body.has.no.usable.bounding.box"), true);
		return false;
	}
	const String targetName = entity->name;
	const modeling::sketch::PlaneFrame plane = modeling::sketch::PlaneFrame::FromOriginNormal(
		{0.0, static_cast<double>(box.max.y), 0.0}, {0.0, 1.0, 0.0});
	if (!BeginSketch(plane, DefaultName("sandbox.name.addition", "Ajout — {}", targetName)))
		return false;
	m_sketchCutTarget = target;
	m_sketchFeatureMode = modeling::features::FeatureMode::Add;
	SetStatus(Phrase("sandbox.msg.adding.sketch.on.draw.a.profile.press.p.then", targetName));
	return true;
}

Result<modeling::features::FeatureId, String> Editor::AddExtrudeFeature(EntityId target, size_t profileIndex, double height,
																		 String expression,
																		 modeling::features::FeatureMode mode, String name) {
	if (!m_sketch)
		return Err(Phrase("sandbox.msg.extrusion.no.active.sketch"));
	if (std::fabs(height) <= 1e-9)
		return Err(Phrase("sandbox.msg.extrusion.zero.height.2"));
	Entity *targetCheck = m_doc.Find(target);
	if (!targetCheck || targetCheck->bodyId == 0)
		return Err(Phrase("sandbox.msg.extrusion.the.target.group.has.no.parametric"));
	const BodyId bodyId = targetCheck->bodyId;
	m_sketch->Cancel();
	StoreSketchInDocument();
	const SketchEntry *entryCheck = m_doc.FindSketch(m_sketchId);
	if (!entryCheck)
		return Err(Phrase("sandbox.msg.extrusion.sketch.not.found"));
	const modeling::sketch::ProfileSet profiles = modeling::sketch::FindProfiles(entryCheck->sketch);
	if (profiles.profiles.empty())
		return Err(Phrase("sandbox.msg.extrusion.no.closed.profile"));
	if (profileIndex >= profiles.profiles.size())
		return Err(Phrase("sandbox.msg.extrusion.profile.not.found.closed.profile.s", profileIndex + 1,
								  profiles.profiles.size()));

	const String source = expression.Trim().IsEmpty() ? String::Format("{:.12g} m", height) : expression.Trim();
	const Document before = m_doc;
	SketchEntry *entry = m_doc.FindSketch(m_sketchId);
	const String parameterName = FreeParameterName(entry->parameters, DefaultName("sandbox.param.depth", "profondeur"));
	const Result<modeling::parametric::ParameterId, String> added =
		entry->parameters.Add(parameterName, source, modeling::MeasureKind::Length);
	if (added.IsError())
		return Err(Phrase("sandbox.msg.extrusion", added.Error()));
	const Option<modeling::Quantity> depthValue = entry->parameters.Get(added.Value());
	if (!depthValue || std::fabs(depthValue->si) <= 1e-9) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.extrusion.zero.height.2"));
	}
	modeling::features::Body *body = m_doc.FindBody(bodyId);
	if (!body) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.extrusion.target.body.not.found"));
	}
	modeling::features::ExtrudeFeature extrude;
	extrude.sketch = m_sketchId;
	extrude.profile = profileIndex;
	extrude.depth = added.Value();
	extrude.mode = mode;
	modeling::features::Feature feature;
	feature.id = body->nextFeature++;
	feature.name = name.IsEmpty()
					   ? (mode == modeling::features::FeatureMode::Cut     ? DefaultName("sandbox.mode.cut", "Découpe")
						  : mode == modeling::features::FeatureMode::Add   ? DefaultName("sandbox.name.addition.2", "Ajout")
						  : mode == modeling::features::FeatureMode::Intersect ? DefaultName("sandbox.name.intersection", "Intersection")
																			   : DefaultName("sandbox.name.extrusion", "Extrusion"))
					   : name;
	feature.data = extrude;
	const modeling::features::FeatureId featureId = feature.id;
	const size_t featureIndex = body->timeline.size();
	body->timeline.push_back(std::move(feature));
	if (Option<String> error = m_doc.RebuildBody(bodyId, featureIndex)) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.extrusion", error.Unwrap()));
	}
	Commit(before, mode == modeling::features::FeatureMode::Cut ? "sandbox.msg.extruded.cut" : "sandbox.msg.extrusion.added");
	m_sketch = NONE;
	m_sketchId = 0;
	m_sketchTool = SketchToolKind::Select;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	m_measure.clear();
	m_hover = {};
	m_selection.Clear();
	m_entities = {target};
	const modeling::features::Body *rebuilt = m_doc.FindBody(bodyId);
	SetStatus(Phrase("sandbox.msg.added.feature.s", rebuilt ? rebuilt->timeline.back().name : String(),
							 rebuilt ? rebuilt->timeline.size() : 0,
							 modeling::FormatQuantity(depthValue.Unwrap(), m_doc.Units())));
	return Ok(featureId);
}

bool Editor::SetFeatureSuppressed(EntityId target, modeling::features::FeatureId featureId, bool suppressed) {
	Entity *entity = m_doc.Find(target);
	const modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	if (!body) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	const BodyId bodyId = body->id;
	size_t index = body->timeline.size();
	for (size_t i = 0; i < body->timeline.size(); ++i)
		if (body->timeline[i].id == featureId) {
			index = i;
			break;
		}
	if (index >= body->timeline.size()) {
		SetStatus(Phrase("sandbox.msg.feature.not.found.in.the.timeline"), true);
		return false;
	}
	// Copie complète du document pour un rollback simple (les instantanés sont déjà ainsi).
	const Document before = m_doc;
	modeling::features::Body *mutableBody = m_doc.FindBody(bodyId);
	mutableBody->timeline[index].suppressed = suppressed;
	if (Option<String> error = m_doc.RebuildBody(bodyId, index)) {
		m_doc = before;
		SetStatus(Phrase("sandbox.msg.timeline", error.Unwrap()), true);
		return false;
	}
	Commit(before, suppressed ? "sandbox.msg.suppress.the.feature" : "sandbox.msg.restore.the.feature");
	{
		const String &featureName = m_doc.FindBody(bodyId)->timeline[index].name;
		SetStatus(suppressed ? Phrase("sandbox.msg.feature.suppressed", featureName) : Phrase("sandbox.msg.feature.restored", featureName));
	}
	return true;
}

bool Editor::RemoveFeature(EntityId target, modeling::features::FeatureId featureId) {
	Entity *entity = m_doc.Find(target);
	const modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	if (!body) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	const BodyId bodyId = body->id;
	size_t index = body->timeline.size();
	for (size_t i = 0; i < body->timeline.size(); ++i)
		if (body->timeline[i].id == featureId) {
			index = i;
			break;
		}
	if (index >= body->timeline.size()) {
		SetStatus(Phrase("sandbox.msg.feature.not.found.in.the.timeline"), true);
		return false;
	}
	const String featureName = body->timeline[index].name;
	const Document before = m_doc;
	modeling::features::Body *mutableBody = m_doc.FindBody(bodyId);
	mutableBody->timeline.erase(mutableBody->timeline.begin() + static_cast<std::ptrdiff_t>(index));
	if (Option<String> error = m_doc.RebuildBody(bodyId, index)) {
		m_doc = before;
		SetStatus(Phrase("sandbox.msg.timeline", error.Unwrap()), true);
		return false;
	}
	Commit(before, "sandbox.msg.remove.the.feature");
	SetStatus(Phrase("sandbox.msg.feature.removed.left", featureName.c_str(),
							 m_doc.FindBody(bodyId)->timeline.size()));
	return true;
}

Result<EntityId, String> Editor::RevolveSketchProfile(size_t profileIndex, int segments,
														modeling::features::FeatureMode mode, String name,
														String angleExpression) {
	if (!m_sketch)
		return Err(Phrase("sandbox.msg.revolve.no.active.sketch"));
	m_sketch->Cancel();
	StoreSketchInDocument();
	const SketchEntry *entryCheck = m_doc.FindSketch(m_sketchId);
	if (!entryCheck)
		return Err(Phrase("sandbox.msg.revolve.sketch.not.found"));
	const modeling::sketch::ProfileSet profiles = modeling::sketch::FindProfiles(entryCheck->sketch);
	if (profiles.profiles.empty())
		return Err(Phrase("sandbox.msg.revolve.no.closed.profile"));
	if (profileIndex >= profiles.profiles.size())
		return Err(Phrase("sandbox.msg.revolve.profile.not.found.closed.profile.s", profileIndex + 1,
								  profiles.profiles.size()));
	const Document before = m_doc;
	SketchEntry *entry = m_doc.FindSketch(m_sketchId);
	const String angleName = FreeParameterName(entry->parameters, DefaultName("sandbox.param.angle", "angle"));
	const Result<modeling::parametric::ParameterId, String> added =
		entry->parameters.Add(angleName, angleExpression.Trim().IsEmpty() ? String("360°") : angleExpression.Trim(),
							  modeling::MeasureKind::Angle);
	if (added.IsError())
		return Err(Phrase("sandbox.msg.revolve", added.Error()));
	const Option<modeling::Quantity> angleValue = entry->parameters.Get(added.Value());
	constexpr double fullTurn = 2.0 * 3.14159265358979323846;
	if (!angleValue || angleValue->si <= 1e-9 || angleValue->si > fullTurn + 1e-6) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.revolve.an.angle.strictly.between.0.and.360.is"));
	}
	const String groupName = name.IsEmpty() ? m_doc.UniqueName(DefaultName("sandbox.name.revolution", "Révolution")) : name;
	modeling::features::Body &body = m_doc.AddBody(groupName);
	modeling::features::RevolveFeature revolve;
	revolve.sketch = m_sketchId;
	revolve.profile = profileIndex;
	revolve.segments = std::clamp(segments, 3, 512);
	revolve.angle = added.Value();
	revolve.mode = mode;
	modeling::features::Feature feature;
	feature.id = body.nextFeature++;
	feature.name = DefaultName("sandbox.name.revolution", "Révolution");
	feature.data = revolve;
	body.timeline.push_back(std::move(feature));
	const BodyId bodyId = body.id;
	Entity &entity = m_doc.AddEntity(groupName, modeling::Model{});
	entity.bodyId = bodyId;
	const EntityId id = entity.id;
	if (Option<String> error = m_doc.RebuildBody(bodyId, 0)) {
		m_doc = before;
		return Err(Phrase("sandbox.msg.revolve", error.Unwrap()));
	}
	Commit(before, "sandbox.msg.revolve.the.sketch");
	m_sketch = NONE;
	m_sketchId = 0;
	m_sketchTool = SketchToolKind::Select;
	m_sketchExtrudePending = false;
	m_sketchExtrudeProfile = 0;
	m_sketchCutTarget = 0;
	m_sketchFeatureMode = modeling::features::FeatureMode::NewBody;
	m_measure.clear();
	m_hover = {};
	m_selection.Clear();
	m_entities = {id};
	SetStatus(Phrase("sandbox.msg.revolution.created.group.selected", groupName));
	return Ok(id);
}

bool Editor::MoveFeature(EntityId target, modeling::features::FeatureId featureId, int direction) {
	Entity *entity = m_doc.Find(target);
	const modeling::features::Body *body = entity && entity->bodyId != 0 ? m_doc.FindBody(entity->bodyId) : nullptr;
	if (!body) {
		SetStatus(Phrase("sandbox.msg.this.group.is.not.a.parametric.body"), true);
		return false;
	}
	const BodyId bodyId = body->id;
	size_t index = body->timeline.size();
	for (size_t i = 0; i < body->timeline.size(); ++i)
		if (body->timeline[i].id == featureId) {
			index = i;
			break;
		}
	if (index >= body->timeline.size()) {
		SetStatus(Phrase("sandbox.msg.feature.not.found.in.the.timeline"), true);
		return false;
	}
	const int destination = static_cast<int>(index) + direction;
	if (direction == 0 || destination < 0 || destination >= static_cast<int>(body->timeline.size())) {
		SetStatus(Phrase("sandbox.msg.the.feature.cannot.be.moved.any.further"), true);
		return false;
	}
	const Document before = m_doc;
	modeling::features::Body *mutableBody = m_doc.FindBody(bodyId);
	std::swap(mutableBody->timeline[index], mutableBody->timeline[static_cast<size_t>(destination)]);
	const size_t from = std::min(index, static_cast<size_t>(destination));
	if (Option<String> error = m_doc.RebuildBody(bodyId, from)) {
		m_doc = before;
		SetStatus(Phrase("sandbox.msg.timeline", error.Unwrap()), true);
		return false;
	}
	Commit(before, "sandbox.msg.reorder.the.timeline");
	const modeling::features::Body *rebuilt = m_doc.FindBody(bodyId);
	SetStatus(Phrase("sandbox.msg.feature.moved.to.position",
							 rebuilt->timeline[static_cast<size_t>(destination)].name.c_str(), destination + 1,
							 rebuilt->timeline.size()));
	return true;
}

modeling::ToolKind Editor::EffectiveTool() const noexcept {
	if (m_sketch) {
		if (m_sketchExtrudePending)
			return modeling::ToolKind::PUSH_PULL;
		switch (m_sketchTool) {
		case SketchToolKind::Line: return modeling::ToolKind::LINE;
		case SketchToolKind::Rectangle: return modeling::ToolKind::RECTANGLE;
		case SketchToolKind::Circle: return modeling::ToolKind::CIRCLE;
		case SketchToolKind::Select: return modeling::ToolKind::SELECT;
		}
	}
	return m_tool->Kind();
}

void Editor::SetTool(modeling::ToolKind kind) {
	if (m_sketch) {
		switch (kind) {
		case modeling::ToolKind::LINE: SetSketchTool(SketchToolKind::Line); return;
		case modeling::ToolKind::RECTANGLE: SetSketchTool(SketchToolKind::Rectangle); return;
		case modeling::ToolKind::CIRCLE: SetSketchTool(SketchToolKind::Circle); return;
		case modeling::ToolKind::SELECT: SetSketchTool(SketchToolKind::Select); return;
		case modeling::ToolKind::PUSH_PULL: {
			// Pousser/Tirer sur une esquisse = extruder son profil principal : on attend la hauteur.
			m_sketch->Cancel();
			m_measure.clear();
			m_sketchExtrudePending = false;
			m_sketchExtrudeProfile = 0;
			if (m_sketch->Profiles().profiles.empty()) {
				SetStatus(Phrase("sandbox.msg.no.closed.profile.close.a.region.line.rectangle"), true);
				return;
			}
			m_sketchExtrudePending = true;
			const modeling::features::FeatureMode mode =
				m_sketchCutTarget != 0 ? m_sketchFeatureMode : modeling::features::FeatureMode::NewBody;
			SetStatus(Phrase("sandbox.msg.hover.a.profile.type.then.enter.esc.to.cancel",
									 SketchExtrudeLabel(mode), SketchExtrudeNoun(mode)));
			return;
		}
		default: EndSketch(); break; // un autre outil de modelage quitte l'esquisse
		}
	}
	m_tool = modeling::MakeTool(kind);
	m_amendable = false;
	m_lastGroupMove = NONE;
	m_measure.clear();
	m_moveAnchor = m_moveOffset = NONE;
	SetStatus(String());
}

bool Editor::ToolBusy() const {
	if (m_sketch)
		return m_sketch->InProgress();
	return m_tool->IsActive() || m_moveAnchor.IsSome();
}

modeling::ToolContext Editor::Ctx() {
	modeling::ToolContext ctx{ActiveModel(), m_selection, material};
	ctx.angleStepDeg = inference.angleStepDeg;
	return ctx;
}

modeling::ToolEvent Editor::LocalEvent(const Pointer &p) {
	const math::FMatrix4 transform = ActiveTransform();
	const math::FMatrix4 inv = transform.Inverse();
	modeling::InferenceQuery q;
	q.ray = ToLocal(p.ray, inv);
	q.cursor = p.cursor;
	q.project = [&p, transform](const modeling::Vec3 &local) { return p.project(transform.TransformPoint(local)); };
	q.anchor = m_tool->Anchor();
	modeling::InferenceSettings settings = inference;
	settings.groundY = inv.TransformPoint({0.f, 0.f, 0.f}).y; // sol du monde dans le repère du groupe
	const modeling::Inference at = modeling::Infer(ActiveModel(), q, settings);
	return {at, q.ray, p.shift, p.ctrl};
}

void Editor::Hover(const Pointer &p) {
	if (m_sketch) {
		m_hover = {};
		if (!m_sketchExtrudePending) {
			m_sketch->Hover(p.ray, p.shift, p.ctrl);
			return;
		}
		// Extrusion en attente : le profil fermé sous le curseur devient la cible.
		if (const Option<size_t> profile = m_sketch->ProfileAtRay(p.ray)) {
			m_sketchExtrudeProfile = profile.Unwrap();
			const size_t count = m_sketch->Profiles().profiles.size();
			const modeling::features::FeatureMode mode =
				m_sketchCutTarget != 0 ? m_sketchFeatureMode : modeling::features::FeatureMode::NewBody;
			SetStatus(Phrase("sandbox.msg.profile.of.selected.type.then.enter.esc.cancels",
									 SketchExtrudeLabel(mode), m_sketchExtrudeProfile + 1, count,
									 SketchExtrudeNoun(mode)));
		}
		return;
	}
	modeling::ToolContext ctx = Ctx();
	const modeling::ToolEvent e = LocalEvent(p);
	m_hover = e.at;
	if (m_moveAnchor && e.at.IsValid())
		m_moveOffset = Some(e.at.point - *m_moveAnchor); // racine : repère du monde
	m_tool->Hover(ctx, e);
}

void Editor::SetStatus(String text, bool error) {
	m_status = std::move(text);
	m_statusError = error;
}

void Editor::Commit(const Document &before, String label) {
	m_history.Push(before, std::move(label));
	m_modified = true;
	m_amendable = false; // toute autre modification ferme la correction
	m_lastGroupMove = NONE;
	(void)m_doc.RefreshModifiers();
	m_doc.Touch();
}

void Editor::Edit(String label, bool merge) {
	if (merge && m_history.CanUndo() && m_history.UndoLabel() == label) {
		m_modified = true;
		m_doc.Touch();
		return; // même geste : un seul pas d'annulation
	}
	Commit(m_doc, std::move(label));
}

void Editor::MoveGroups(const math::FVector3 &delta) {
	for (EntityId id : m_entities)
		if (Entity *ent = m_doc.Find(id)) {
			// Un descendant d'un autre groupe sélectionné suit déjà son ancêtre.
			if (std::ranges::any_of(m_entities, [&](EntityId other) { return other != id && m_doc.IsAncestor(other, id); }))
				continue;
			m_doc.SetTransform(id, math::FMatrix4::Translation(delta) * ent->transform);
		}
}

void Editor::Report(const modeling::ToolResult &r, const Document &before) {
	if (r.error)
		SetStatus(*r.error, true);
	else if (!r.message.IsEmpty())
		SetStatus(r.message);
	if (r.changed) {
		ActiveModel().Touch();
		Commit(before, String(m_tool->Name()));
		m_selection.Prune(ActiveModel());
		m_amendable = m_tool->CanAmend();
		m_amendLabel = r.message;
	}
}

bool Editor::HandleRootClick(const Pointer &p) {
	using modeling::ToolKind;
	const ToolKind kind = m_tool->Kind();
	// Déplacement d'un groupe sélectionné : premier clic = point de départ, second = arrivée.
	if (kind == ToolKind::MOVE && (!m_entities.empty() || m_moveAnchor)) {
		const modeling::ToolEvent e = LocalEvent(p);
		if (!e.at.IsValid())
			return true;
		if (!m_moveAnchor) {
			m_moveAnchor = Some(e.at.point);
			m_moveOffset = Some(math::FVector3{});
			SetStatus(Phrase("sandbox.msg.click.the.destination.or.type.a.distance"));
			return true;
		}
		const Document before = m_doc;
		const math::FVector3 delta = e.at.point - *m_moveAnchor;
		MoveGroups(delta);
		m_moveAnchor = m_moveOffset = NONE;
		Commit(before, Phrase("sandbox.msg.move.the.group"));
		SetStatus(Phrase("sandbox.msg.group.moved.by", modeling::FormatLength(delta.Length())));
		if (delta.LengthSq() > 1e-12f) { // une distance tapée ensuite corrige ce déplacement
			m_lastGroupMove = Some(delta.Normalized());
			m_amendable = true;
			m_amendLabel = Phrase("sandbox.msg.distance", modeling::FormatLength(delta.Length()));
		}
		return true;
	}
	float entityT = 1e30f;
	const EntityId hit = PickEntity(p.ray, &entityT);
	if (hit == 0)
		return false;
	// Une face libre plus proche que le groupe garde la main.
	if (const auto rootHit = modeling::Raycast(m_doc.Root(), p.ray); rootHit && rootHit->distance < entityT)
		return false;
	switch (kind) {
	case ToolKind::SELECT:
		m_selection.Clear();
		SelectEntity(hit, p.shift || p.ctrl);
		return true;
	case ToolKind::PAINT: {
		const Document before = m_doc;
		Entity *ent = m_doc.Find(hit);
		PaintAll(ent->Source(), material);
		Commit(before, Phrase("sandbox.msg.paint.the.group"));
		SetStatus(Phrase("sandbox.msg.painted", ent->name));
		return true;
	}
	case ToolKind::ERASER: {
		const Document before = m_doc;
		const String name = m_doc.Find(hit)->name;
		m_doc.RemoveEntity(hit);
		std::erase(m_entities, hit);
		Commit(before, Phrase("sandbox.msg.delete.the.group"));
		SetStatus(Phrase("sandbox.msg.deleted", name));
		return true;
	}
	default: return false; // les outils de dessin s'appuient sur la géométrie (inférences)
	}
}

void Editor::Click(const Pointer &p) {
	if (m_sketch) {
		m_amendable = false;
		m_lastGroupMove = NONE;
		if (m_sketchExtrudePending) {
			SetStatus(Phrase("sandbox.msg.extrusion.type.a.height.then.enter.esc.to"));
			return;
		}
		const Document before = m_doc;
		if (m_sketch->Click(p.ray, p.shift, p.ctrl)) {
			StoreSketchInDocument();
			Commit(before, "sandbox.msg.edit.the.sketch");
		}
		SyncSketchStatus();
		return;
	}
	const InstanceSync sync{*this};
	m_amendable = false; // un nouveau geste commence : la correction se ferme
	m_lastGroupMove = NONE;
	if (m_context == kRootId && HandleRootClick(p))
		return;
	if (m_tool->Kind() == modeling::ToolKind::SELECT && !(p.shift || p.ctrl))
		m_entities.clear();
	modeling::ToolContext ctx = Ctx();
	const modeling::ToolEvent e = LocalEvent(p);
	m_hover = e.at;
	const bool modifying = IsModifyingTool(m_tool->Kind());
	const Document before = modifying ? m_doc : Document();
	m_tool->Hover(ctx, e);
	Report(m_tool->Click(ctx, e), before);
}

void Editor::Escape() {
	if (m_sketch) {
		if (m_sketchExtrudePending) {
			m_sketchExtrudePending = false;
			m_sketchExtrudeProfile = 0;
			m_measure.clear();
			SetStatus(Phrase("sandbox.msg.extrusion.cancelled"));
			return;
		}
		if (!m_measure.IsEmpty()) {
			m_measure.clear();
			return;
		}
		if (m_sketch->InProgress()) {
			m_sketch->Cancel();
			SyncSketchStatus();
			return;
		}
		if (m_sketchTool != SketchToolKind::Select) {
			SetSketchTool(SketchToolKind::Select);
			return;
		}
		EndSketch();
		return;
	}
	if (!m_measure.IsEmpty()) {
		m_measure.clear();
		return;
	}
	if (m_moveAnchor) {
		m_moveAnchor = m_moveOffset = NONE;
		return;
	}
	if (m_tool->IsActive()) {
		m_tool->Reset();
		return;
	}
	if (m_tool->Kind() != modeling::ToolKind::SELECT) {
		SetTool(modeling::ToolKind::SELECT);
		return;
	}
	if (!m_selection.IsEmpty() || !m_entities.empty()) {
		ClearSelection();
		return;
	}
	CloseGroup();
}

modeling::ToolPreview Editor::Preview() const {
	if (m_sketch) {
		SketchPreview sketch = m_sketch->Preview();
		modeling::sketch::ProfileSet pendingProfiles;
		if (m_sketchExtrudePending) {
			pendingProfiles = m_sketch->Profiles();
			const size_t count = pendingProfiles.profiles.size();
			const modeling::features::FeatureMode mode =
				m_sketchCutTarget != 0 ? m_sketchFeatureMode : modeling::features::FeatureMode::NewBody;
			sketch.hint = count > 0
							  ? Phrase("sandbox.msg.of.profile.of.type.then.enter.esc.cancels",
											   SketchExtrudeLabel(mode), std::min(m_sketchExtrudeProfile + 1, count), count,
											   SketchExtrudeNoun(mode))
							  : Phrase("sandbox.msg.no.closed.profile", SketchExtrudeLabel(mode));
			sketch.measure.clear();
		}
		modeling::ToolPreview p;
		const math::FMatrix4 inverse = ActiveTransform().Inverse();
		const auto local = [&inverse](const modeling::sketch::Vec3d &v) {
			return inverse.TransformPoint(modeling::Vec3{static_cast<float>(v.x), static_cast<float>(v.y),
														  static_cast<float>(v.z)});
		};
		if (m_sketchExtrudePending && m_sketchExtrudeProfile < pendingProfiles.profiles.size())
			for (const modeling::sketch::Vec2d &point : pendingProfiles.profiles[m_sketchExtrudeProfile].outer.points)
				p.polygon.push_back(local(m_sketch->Plane().ToWorld(point)));
		for (const auto &[a, b] : sketch.lines)
			p.lines.emplace_back(local(a), local(b));
		for (const auto &[a, b] : sketch.guides)
			p.guides.emplace_back(local(a), local(b));
		// Sommets de l'esquisse : petites croix (traits dans les trois axes, 4 mm).
		constexpr float arm = 0.004f;
		for (const modeling::sketch::Vec3d &v : sketch.vertices) {
			const modeling::Vec3 c = local(v);
			p.lines.emplace_back(c - modeling::Vec3{arm, 0.f, 0.f}, c + modeling::Vec3{arm, 0.f, 0.f});
			p.lines.emplace_back(c - modeling::Vec3{0.f, arm, 0.f}, c + modeling::Vec3{0.f, arm, 0.f});
			p.lines.emplace_back(c - modeling::Vec3{0.f, 0.f, arm}, c + modeling::Vec3{0.f, 0.f, arm});
		}
		p.hint = sketch.hint;
		p.measure = sketch.measure;
		return p;
	}
	modeling::ToolContext ctx{const_cast<Editor *>(this)->ActiveModel(), const_cast<modeling::Selection &>(m_selection), material};
	modeling::ToolPreview p = m_tool->Preview(ctx);
	if (CanAmend()) { // opération posée : sa cote reste modifiable
		p.measure = m_amendLabel;
		p.hint = Phrase("sandbox.msg.type.another.dimension.then.enter.to.correct");
	}
	if (m_moveAnchor) {
		p.hint = Phrase("sandbox.msg.click.the.destination.of.the.group.esc.to");
		p.measure = Phrase("sandbox.msg.distance", modeling::FormatLength(m_moveOffset ? m_moveOffset->Length() : 0.f));
		if (m_moveOffset)
			p.guides.push_back({*m_moveAnchor, *m_moveAnchor + *m_moveOffset});
	} else if (m_context == kRootId && m_tool->Kind() == modeling::ToolKind::MOVE && !m_entities.empty())
		p.hint = Phrase("sandbox.msg.click.a.starting.point.to.move.the.selected");
	return p;
}

Option<math::FVector3> Editor::EntityMoveOffset() const noexcept { return m_moveAnchor ? m_moveOffset : Option<math::FVector3>(NONE); }

bool Editor::TypeText(std::string_view text) {
	// Saisie de cotes : commence par un chiffre (ou un signe) pendant un outil ; ensuite tout y va.
	if (m_measure.IsEmpty()) {
		const bool starts = !text.empty() && (std::isdigit(static_cast<unsigned char>(text[0])) || text[0] == '-' || text[0] == ',' || text[0] == '.' || text[0] == ';');
		const bool select = m_sketch ? (!m_sketchExtrudePending && m_sketchTool == SketchToolKind::Select)
									 : m_tool->Kind() == modeling::ToolKind::SELECT;
		if (!starts || select)
			return false;
	}
	m_measure.Append(text);
	return true;
}

void Editor::Backspace() {
	if (m_measure.IsEmpty())
		return;
	// Retire le dernier caractère UTF-8 entier (« ° »).
	size_t n = m_measure.size() - 1;
	while (n > 0 && (static_cast<unsigned char>(m_measure[n]) & 0xC0) == 0x80)
		--n;
	m_measure.resize(n);
}

bool Editor::CanAmend() const {
	if (m_sketch)
		return false;
	return m_amendable && !m_tool->IsActive() && !m_moveAnchor && (m_lastGroupMove || m_tool->CanAmend());
}

void Editor::SubmitMeasure() {
	if (m_sketch) {
		if (m_measure.IsEmpty())
			return;
		if (m_sketchExtrudePending) {
			// Hauteur d'extrusion : même syntaxe que les cotes (unités, expressions, paramètres).
			const Result<modeling::Quantity, String> height = m_sketch->EvaluateLength(m_measure);
			if (height.IsError()) {
				SetStatus(height.Error(), true); // la saisie reste dans la boîte pour correction
				return;
			}
			if (std::fabs(height.Value().si) <= 1e-9) {
				SetStatus(Phrase("sandbox.msg.extrusion.zero.height"), true);
				return;
			}
			const String expression = m_measure;
			if (m_sketchCutTarget != 0 && m_sketchFeatureMode != modeling::features::FeatureMode::NewBody) {
				const Result<modeling::features::FeatureId, String> added = AddExtrudeFeature(
					m_sketchCutTarget, m_sketchExtrudeProfile, height.Value().si, expression, m_sketchFeatureMode);
				if (added.IsError()) {
					SetStatus(added.Error(), true);
					return;
				}
			} else {
				const Result<EntityId, String> extruded =
					ExtrudeSketchProfile(m_sketchExtrudeProfile, height.Value().si, {}, expression);
				if (extruded.IsError()) {
					SetStatus(extruded.Error(), true); // la saisie reste dans la boîte pour correction
					return;
				}
			}
			m_measure.clear();
			return;
		}
		const Document before = m_doc;
		const String text = m_measure;
		m_measure.clear();
		if (m_sketch->ApplyTyped(text)) {
			StoreSketchInDocument();
			Commit(before, "sandbox.msg.edit.the.sketch");
		}
		SyncSketchStatus();
		return;
	}
	const InstanceSync sync{*this};
	if (m_measure.IsEmpty())
		return;
	std::vector<float> values = modeling::ParseMeasurement(m_measure);
	m_measure.clear();
	// Champs vides (« 2; ») : seul le rectangle en garde la place, les autres outils ne lisent que des cotes.
	if (m_tool->Kind() != modeling::ToolKind::RECTANGLE || m_lastGroupMove || m_moveAnchor)
		std::erase_if(values, [](float v) { return std::isnan(v); });
	if (values.empty()) {
		SetStatus(Phrase("sandbox.msg.invalid.input.e.g.2.5.3.2.2.45.120cm"), true);
		return;
	}
	if (m_moveAnchor && m_moveOffset && m_moveOffset->Length() > 1e-6f) { // distance du déplacement de groupe
		const Document before = m_doc;
		const math::FVector3 dir = m_moveOffset->Normalized();
		MoveGroups(dir * values[0]);
		m_moveAnchor = m_moveOffset = NONE;
		Commit(before, Phrase("sandbox.msg.move.the.group"));
		m_lastGroupMove = Some(dir);
		m_amendable = true;
		m_amendLabel = Phrase("sandbox.msg.distance", modeling::FormatLength(values[0]));
		return;
	}
	if (CanAmend()) {
		// Correction : retour à l'état d'avant l'opération, refaite avec la nouvelle cote.
		const String label = m_history.UndoLabel();
		const Option<math::FVector3> groupMove = m_lastGroupMove;
		m_history.Revert(m_doc);
		m_selection.Prune(ActiveModel());
		const Document before = m_doc;
		if (groupMove) {
			MoveGroups(*groupMove * values[0]);
			Commit(before, label);
			m_lastGroupMove = groupMove;
			m_amendable = true;
			m_amendLabel = Phrase("sandbox.msg.distance", modeling::FormatLength(values[0]));
			SetStatus(Phrase("sandbox.msg.move.corrected", modeling::FormatLength(values[0])));
			return;
		}
		modeling::ToolContext ctx = Ctx();
		const modeling::ToolResult r = m_tool->Amend(ctx, values);
		Report(r, before);
		if (r.changed)
			SetStatus(Phrase("sandbox.msg.corrected", r.message));
		else if (!r.error) // rien refait : l'état d'origine revient
			m_history.Push(before, label);
		return;
	}
	modeling::ToolContext ctx = Ctx();
	const Document before = m_doc;
	Report(m_tool->Type(ctx, values), before);
}

Option<Editor::Placement> Editor::EntityPlacement(EntityId id) const {
	const Entity *e = m_doc.Find(id);
	if (!e)
		return NONE;
	const math::FMatrix4 &m = e->transform;
	const math::FVector3 scale{math::FVector3{m.m[0][0], m.m[0][1], m.m[0][2]}.Length(), math::FVector3{m.m[1][0], m.m[1][1], m.m[1][2]}.Length(),
							   math::FVector3{m.m[2][0], m.m[2][1], m.m[2][2]}.Length()};
	const math::FAABB local = e->model.Bounds();
	const math::FVector3 extent = local.min.x <= local.max.x ? local.max - local.min : math::FVector3{};
	float yaw = std::atan2(-m.m[0][2], m.m[0][0]) * math::RAD2DEG;
	if (std::abs(yaw) < 0.005f)
		yaw = 0.f; // jamais « -0° »
	return Some(Placement{{m.m[3][0], m.m[3][1], m.m[3][2]}, yaw, extent * scale});
}

bool Editor::SetEntityPlacement(EntityId id, const Placement &p, String label, bool merge) {
	Entity *e = m_doc.Find(id);
	if (!e || e->locked)
		return false;
	const math::FAABB local = e->model.Bounds();
	const math::FVector3 extent = local.min.x <= local.max.x ? local.max - local.min : math::FVector3{};
	const Placement current = EntityPlacement(id).Unwrap();
	math::FVector3 scale;
	for (int i = 0; i < 3; ++i) { // axe plat (face posée au sol) : échelle inchangée
		const float old = extent[i] > 1e-6f ? current.size[i] / extent[i] : 1.f;
		scale[i] = extent[i] > 1e-6f && p.size[i] > 1e-6f ? p.size[i] / extent[i] : old;
	}
	Edit(std::move(label), merge);
	e = m_doc.Find(id);
	m_doc.SetTransform(id, math::FMatrix4::Translation(p.position) * math::FMatrix4::Rotation({0.f, 1.f, 0.f}, p.yawDegrees * math::DEG2RAD) *
							   math::FMatrix4::Scale(scale)); // les enfants suivent
	return true;
}

Option<math::FAABB> Editor::SelectionBounds() {
	const std::vector<modeling::VertexId> vertices = m_selection.Vertices(ActiveModel());
	if (vertices.empty())
		return NONE;
	math::FAABB box{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
	for (modeling::VertexId v : vertices) {
		box.min = math::Min(box.min, ActiveModel().Position(v));
		box.max = math::Max(box.max, ActiveModel().Position(v));
	}
	return Some(box);
}

bool Editor::ResizeSelection(const math::FVector3 &size, String label, bool merge) {
	const InstanceSync sync{*this};
	const Option<math::FAABB> box = SelectionBounds();
	if (!box)
		return false;
	const math::FVector3 extent = box->max - box->min;
	math::FVector3 factors{1.f, 1.f, 1.f};
	bool any = false;
	for (int i = 0; i < 3; ++i)
		if (extent[i] > 1e-6f && size[i] > 1e-6f && std::abs(size[i] - extent[i]) > 1e-7f) {
			factors[i] = size[i] / extent[i];
			any = true;
		}
	if (!any)
		return false;
	Edit(std::move(label), merge);
	modeling::Scale(ActiveModel(), m_selection.Vertices(ActiveModel()), box->min, factors);
	ActiveModel().Touch();
	m_selection.Prune(ActiveModel());
	return true;
}

void Editor::SelectEntity(EntityId id, bool add) {
	if (!add)
		m_entities.clear();
	if (const auto it = std::ranges::find(m_entities, id); it != m_entities.end())
		m_entities.erase(it);
	else if (m_doc.Find(id))
		m_entities.push_back(id);
}

void Editor::ClearSelection() {
	m_selection.Clear();
	m_entities.clear();
}

void Editor::SelectAll() {
	const modeling::Model &m = ActiveModel();
	m_selection.Clear();
	for (size_t f = 0; f < m.Faces().size(); ++f)
		if (m.IsAlive(modeling::FaceId(f)))
			m_selection.faces.push_back(modeling::FaceId(f));
	for (size_t e = 0; e < m.Edges().size(); ++e)
		if (m.IsEdgeAlive(modeling::EdgeId(e)) && m.FacesOfEdge(modeling::EdgeId(e)).empty())
			m_selection.edges.push_back(modeling::EdgeId(e));
	m_entities.clear();
	if (m_context == kRootId)
		for (const Entity &e : m_doc.Entities())
			if (m_doc.IsVisible(e))
				m_entities.push_back(e.id);
}

void Editor::MoveSelected(const math::FVector3 &delta) { MoveGroups(delta); }

void Editor::RotateSelected(const math::FVector3 &center, const math::FVector3 &axis, float angle) {
	const math::FMatrix4 rot = math::FMatrix4::Translation(center) * math::FMatrix4::Rotation(axis, angle) *
							   math::FMatrix4::Translation(center * -1.f);
	for (EntityId id : m_entities)
		if (Entity *ent = m_doc.Find(id)) {
			if (std::ranges::any_of(m_entities, [&](EntityId other) { return other != id && m_doc.IsAncestor(other, id); }))
				continue;
			m_doc.SetTransform(id, rot * ent->transform);
		}
}

void Editor::ScaleSelected(const math::FVector3 &center, const math::FVector3 &scale) {
	if (scale.x <= 1e-4f || scale.y <= 1e-4f || scale.z <= 1e-4f)
		return;
	const math::FMatrix4 s = math::FMatrix4::Translation(center) * math::FMatrix4::Scale(scale) *
							 math::FMatrix4::Translation(center * -1.f);
	for (EntityId id : m_entities)
		if (Entity *ent = m_doc.Find(id)) {
			if (std::ranges::any_of(m_entities, [&](EntityId other) { return other != id && m_doc.IsAncestor(other, id); }))
				continue;
			m_doc.SetTransform(id, s * ent->transform);
		}
}

void Editor::AlignSelection(Align3D align) {
	// Groupes de niveau supérieur seulement (les descendants suivent leur ancêtre).
	std::vector<EntityId> tops;
	for (EntityId id : m_entities)
		if (!std::ranges::any_of(m_entities, [&](EntityId o) { return o != id && m_doc.IsAncestor(o, id); }))
			tops.push_back(id);
	if (tops.size() < 2)
		return;
	const int axis = int(align) / 3;	 // 0 X, 1 Y, 2 Z
	const int mode = int(align) % 3;	 // 0 bord bas, 1 centre, 2 bord haut
	const auto coord = [&](const math::FAABB &box, int m) {
		return m == 0 ? box.min[axis] : (m == 2 ? box.max[axis] : box.Center()[axis]);
	};
	float lo = 1e30f, hi = -1e30f;
	for (EntityId id : tops) {
		const math::FAABB box = m_doc.WorldBounds(*m_doc.Find(id));
		lo = std::min(lo, box.min[axis]);
		hi = std::max(hi, box.max[axis]);
	}
	const float target = mode == 0 ? lo : (mode == 2 ? hi : (lo + hi) * 0.5f);
	const Document before = m_doc;
	for (EntityId id : tops) {
		Entity *ent = m_doc.Find(id);
		const math::FAABB box = m_doc.WorldBounds(*ent);
		const float delta = target - coord(box, mode);
		if (std::abs(delta) < 1e-6f)
			continue;
		math::FVector3 d{};
		d[axis] = delta;
		m_doc.SetTransform(id, math::FMatrix4::Translation(d) * ent->transform);
	}
	Commit(before, Phrase("sandbox.msg.align.the.groups"));
}

void Editor::DistributeSelection(int axis) {
	std::vector<EntityId> tops;
	for (EntityId id : m_entities)
		if (!std::ranges::any_of(m_entities, [&](EntityId o) { return o != id && m_doc.IsAncestor(o, id); }))
			tops.push_back(id);
	if (tops.size() < 3)
		return; // la répartition n'a d'effet qu'à partir de 3 groupes
	std::ranges::sort(tops, [&](EntityId a, EntityId b) {
		return m_doc.WorldBounds(*m_doc.Find(a)).Center()[axis] < m_doc.WorldBounds(*m_doc.Find(b)).Center()[axis];
	});
	const float first = m_doc.WorldBounds(*m_doc.Find(tops.front())).Center()[axis];
	const float last = m_doc.WorldBounds(*m_doc.Find(tops.back())).Center()[axis];
	const Document before = m_doc;
	const size_t n = tops.size();
	for (size_t i = 1; i + 1 < n; ++i) { // les extrémités restent en place
		Entity *ent = m_doc.Find(tops[i]);
		const float current = m_doc.WorldBounds(*ent).Center()[axis];
		const float target = first + (last - first) * float(i) / float(n - 1);
		const float delta = target - current;
		if (std::abs(delta) < 1e-6f)
			continue;
		math::FVector3 d{};
		d[axis] = delta;
		m_doc.SetTransform(tops[i], math::FMatrix4::Translation(d) * ent->transform);
	}
	Commit(before, Phrase("sandbox.msg.distribute.the.groups"));
}

bool Editor::DeleteSelection() {
	const InstanceSync sync{*this};
	if (m_selection.IsEmpty() && m_entities.empty())
		return false;
	const Document before = m_doc;
	if (!m_selection.IsEmpty()) {
		modeling::Erase(ActiveModel(), m_selection.edges, m_selection.faces);
		ActiveModel().Touch();
	}
	for (EntityId id : m_entities)
		m_doc.RemoveEntity(id);
	ClearSelection();
	Commit(before, Phrase("sandbox.delete"));
	SetStatus(Phrase("sandbox.msg.selection.deleted"));
	return true;
}

bool Editor::GroupSelection() {
	if (m_selection.IsEmpty() && !m_entities.empty()) { // groupes choisis : un groupe parent
		const Document before = m_doc;
		const EntityId id = m_doc.GroupEntities(m_entities);
		if (id == 0)
			return false;
		m_entities = {id};
		Commit(before, Phrase("sandbox.group"));
		SetStatus(Phrase("sandbox.msg.created.child.ren", m_doc.Find(id)->name, m_doc.Children(id).size()));
		return true;
	}
	if (m_context != kRootId || m_selection.IsEmpty()) {
		SetStatus(Phrase("sandbox.msg.group.select.faces.or.edges.of.the.free"), true);
		return false;
	}
	const Document before = m_doc;
	const EntityId id = m_doc.MakeGroup(m_selection);
	if (id == 0)
		return false;
	m_doc.Root().Touch();
	m_selection.Clear();
	m_entities = {id};
	Commit(before, Phrase("sandbox.group"));
	SetStatus(Phrase("sandbox.msg.created", m_doc.Find(id)->name));
	return true;
}

bool Editor::ExplodeSelection() {
	if (m_entities.empty())
		return false;
	const Document before = m_doc;
	for (EntityId id : m_entities)
		m_doc.Explode(id);
	m_doc.Root().Touch();
	m_entities.clear();
	Commit(before, Phrase("sandbox.explode"));
	SetStatus(Phrase("sandbox.msg.group.exploded.into.free.geometry"));
	return true;
}

bool Editor::DuplicateSelection() {
	if (m_entities.empty())
		return false;
	const Document before = m_doc;
	std::vector<EntityId> copies;
	for (EntityId id : m_entities) {
		const math::FAABB box = m_doc.WorldBounds(*m_doc.Find(id));
		copies.push_back(m_doc.Duplicate(id, {box.max.x - box.min.x + 0.5f, 0.f, 0.f}));
	}
	m_entities = copies;
	Commit(before, Phrase("sandbox.duplicate"));
	return true;
}

bool Editor::ArraySelection(int count, int axis) {
	if (m_entities.empty() || count < 1)
		return false;
	const int ax = std::clamp(axis, 0, 2);
	const Document before = m_doc;
	std::vector<EntityId> copies;
	for (EntityId id : m_entities) {
		const math::FAABB box = m_doc.WorldBounds(*m_doc.Find(id));
		math::FVector3 offset{};
		offset[ax] = box.max[ax] - box.min[ax] + 0.5f;
		for (int i = 1; i <= count; ++i)
			copies.push_back(m_doc.Duplicate(id, offset * float(i)));
	}
	m_entities = copies;
	Commit(before, Phrase("sandbox.msg.duplicate.in.a.row", count + 1));
	return true;
}

bool Editor::RadialArraySelection(int count, int axis) {
	if (m_entities.empty() || !m_selection.IsEmpty() || count < 2)
		return false;
	const int ax = std::clamp(axis, 0, 2);
	std::vector<EntityId> tops;
	for (EntityId id : m_entities)
		if (!std::ranges::any_of(m_entities, [&](EntityId o) { return o != id && m_doc.IsAncestor(o, id); }))
			tops.push_back(id);
	if (tops.empty())
		return false;
	const Document before = m_doc;
	// Centre du motif : centre de la boîte englobante de tous les groupes choisis (monde).
	math::FAABB box = m_doc.WorldBounds(*m_doc.Find(tops.front()));
	for (EntityId id : tops) {
		const math::FAABB b = m_doc.WorldBounds(*m_doc.Find(id));
		box.min = math::Min(box.min, b.min);
		box.max = math::Max(box.max, b.max);
	}
	const math::FVector3 center = box.Center();
	math::FVector3 axisVec{};
	axisVec[ax] = 1.f;
	std::vector<EntityId> copies;
	for (EntityId id : tops) {
		for (int i = 1; i < count; ++i) {
			const EntityId copy = m_doc.Duplicate(id, {});
			if (!copy)
				continue;
			const math::FMatrix4 r = math::FMatrix4::Translation(center) * math::FMatrix4::Rotation(axisVec, 2.f * math::PI * float(i) / float(count)) *
									 math::FMatrix4::Translation(center * -1.f);
			m_doc.SetTransform(copy, r * m_doc.Find(copy)->transform);
			copies.push_back(copy);
		}
	}
	if (copies.empty())
		return false;
	m_entities = copies;
	Commit(before, Phrase("sandbox.msg.duplicate.in.a.circle", count));
	return true;
}

bool Editor::MirrorSelection(int axis, bool keepOriginal) {
	axis = std::clamp(axis, 0, 2);
	if (m_entities.empty() && m_selection.IsEmpty())
		return false;
	const Document before = m_doc;
	if (!m_entities.empty()) {
		std::vector<EntityId> tops;
		for (EntityId id : m_entities)
			if (m_doc.Find(id) && !std::ranges::any_of(m_entities, [&](EntityId o) { return o != id && m_doc.IsAncestor(o, id); }))
				tops.push_back(id);
		if (tops.empty())
			return false;
		math::FAABB box = m_doc.WorldBounds(*m_doc.Find(tops.front()));
		for (EntityId id : tops) {
			const math::FAABB b = m_doc.WorldBounds(*m_doc.Find(id));
			box.min = math::Min(box.min, b.min);
			box.max = math::Max(box.max, b.max);
		}
		const float c = box.Center()[axis];
		math::FVector3 factors{1.f, 1.f, 1.f};
		factors[axis] = -1.f;
		const math::FMatrix4 mirror = math::FMatrix4::Translation({c * (axis == 0 ? 1.f : 0.f), c * (axis == 1 ? 1.f : 0.f), c * (axis == 2 ? 1.f : 0.f)}) *
									 math::FMatrix4::Scale(factors) *
									 math::FMatrix4::Translation({-c * (axis == 0 ? 1.f : 0.f), -c * (axis == 1 ? 1.f : 0.f), -c * (axis == 2 ? 1.f : 0.f)});
		std::vector<EntityId> targets;
		std::vector<EntityId> copies;
		for (EntityId id : tops) {
			Entity *e = m_doc.Find(id);
			if (!e)
				continue;
			if (keepOriginal) {
				const EntityId copy = m_doc.Duplicate(id, {});
				if (!copy)
					continue;
				copies.push_back(copy);
				targets.push_back(copy);
			} else {
				if (e->component)
					m_doc.MakeUnique(id);
				targets.push_back(id);
			}
		}
		for (EntityId id : targets) {
			Entity *e = m_doc.Find(id);
			if (!e)
				continue;
			const math::FMatrix4 local = e->transform.Inverse() * mirror * e->transform;
			modeling::Model &source = e->Source();
			source.Transform(local);
			for (size_t f = 0; f < source.Faces().size(); ++f)
				if (source.IsAlive(modeling::FaceId(f)))
					source.FlipFace(modeling::FaceId(f));
			source.Touch();
		}
		m_doc.Touch();
		if (keepOriginal)
			m_entities.insert(m_entities.end(), copies.begin(), copies.end());
		Commit(before, keepOriginal ? Phrase("sandbox.msg.mirror.copy") : Phrase("sandbox.mirror"));
		return true;
	}
	// Géométrie du modèle actif (faces / arêtes sélectionnées).
	modeling::Model &model = ActiveModel();
	const Option<math::FAABB> box = SelectionBounds();
	if (!box)
		return false;
	math::FVector3 factors{1.f, 1.f, 1.f};
	factors[axis] = -1.f;
	const math::FVector3 center = box->Center();
	const math::FMatrix4 mirror = math::FMatrix4::Translation(center) * math::FMatrix4::Scale(factors) * math::FMatrix4::Translation(center * -1.f);
	if (keepOriginal) {
		modeling::Model copy = modeling::ExtractFaces(model, m_selection.faces);
		copy.Transform(mirror);
		for (size_t f = 0; f < copy.Faces().size(); ++f)
			if (copy.IsAlive(modeling::FaceId(f)))
				copy.FlipFace(modeling::FaceId(f));
		const std::vector<modeling::FaceId> added = model.Append(copy);
		m_selection.faces = added;
		m_selection.edges.clear();
	} else {
		const std::vector<modeling::VertexId> verts = m_selection.Vertices(model);
		model.TransformVertices(verts, mirror);
		for (modeling::FaceId f : m_selection.faces)
			if (model.IsAlive(f))
				model.FlipFace(f);
		model.WeldVertices();
		m_selection.Prune(model);
	}
	model.Touch();
	Commit(before, keepOriginal ? Phrase("sandbox.msg.mirror.copy") : Phrase("sandbox.mirror"));
	return true;
}

bool Editor::BooleanSelection(modeling::BooleanOp op) {
	if (m_entities.size() != 2)
		return false;
	const EntityId aid = m_entities[0], bid = m_entities[1];
	const Entity *a = m_doc.Find(aid);
	const Entity *b = m_doc.Find(bid);
	if (!a || !b)
		return false;
	const Document before = m_doc;
	modeling::Model tool = b->model;
	tool.Transform(a->transform.Inverse() * b->transform);
	auto result = modeling::Boolean(a->model, tool, op);
	if (result.IsError()) {
		SetStatus(result.Error(), true);
		return false;
	}
	Entity *target = m_doc.Find(aid);
	if (!target)
		return false;
	(void)m_doc.ApplyModifiers(aid); // le résultat porte sur la géométrie visible des deux groupes
	(void)m_doc.DetachBody(aid);
	target->model = std::move(result.Value());
	const size_t faces = target->model.FaceCount();
	m_doc.RemoveEntity(bid);
	m_doc.SyncMaterials();
	m_entities = {aid};
	const char *label = op == modeling::BooleanOp::Union ? "sandbox.msg.boolean.union"
						: op == modeling::BooleanOp::Subtract ? "sandbox.msg.boolean.subtraction" : "sandbox.msg.boolean.intersection";
	Commit(before, String(label));
	SetStatus(Phrase("sandbox.msg.faces", label, faces), false);
	return true;
}

bool Editor::LoftSelection() {
	if (m_selection.faces.size() != 2) {
		SetStatus("sandbox.msg.loft.select.exactly.two.faces", true);
		return false;
	}
	const Document before = m_doc;
	auto r = modeling::Loft(ActiveModel(), m_selection.faces[0], m_selection.faces[1]);
	if (r.IsError()) {
		SetStatus(r.Error(), true);
		return false;
	}
	ActiveModel().Touch();
	Commit(before, "sandbox.loft");
	SetStatus(Phrase("sandbox.msg.loft.side.face.s", r.Value().size()), false);
	return true;
}

bool Editor::BakeOcclusion(int samples, float radius) {
	const Document before = m_doc;
	size_t shaded = 0;
	if (modeling::Model *m = m_doc.ModelOf(m_context))
		shaded += modeling::BakeAmbientOcclusion(*m, radius, 0.8f, samples);
	for (EntityId id : m_entities)
		if (id != m_context)
			if (modeling::Model *m = m_doc.ModelOf(id))
				shaded += modeling::BakeAmbientOcclusion(*m, radius, 0.8f, samples);
	if (shaded == 0) {
		SetStatus("sandbox.msg.occlusion.no.face.was.darkened");
		return false;
	}
	Commit(before, "sandbox.bake.occlusion");
	SetStatus(Phrase("sandbox.msg.occlusion.baked.on.face.s", shaded), false);
	return true;
}

void Editor::FitUvSelection() {
	if (m_selection.faces.empty())
		return;
	const Document before = m_doc;
	modeling::Model &model = ActiveModel();
	for (modeling::FaceId f : m_selection.faces) {
		if (!model.IsAlive(f))
			continue;
		modeling::Face &face = model.Faces()[f];
		const modeling::PlaneInfo plane = model.FacePlane(f);
		std::vector<modeling::Vec3> pts = model.OuterPoints(f);
		if (pts.empty())
			continue;
		math::FVector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
		for (const modeling::Vec3 &p : pts) {
			const math::FVector2 q = plane.Project(p);
			lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)};
			hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)};
		}
		const float dx = std::max(1e-4f, hi.x - lo.x), dy = std::max(1e-4f, hi.y - lo.y);
		face.uvScale = {1.f / dx, 1.f / dy};
		face.uvOffset = {-lo.x / dx, -lo.y / dy};
		face.uvRotation = 0.f;
	}
	model.Touch();
	Commit(before, "sandbox.msg.uv.fit.to.the.face");
	SetStatus("sandbox.msg.uvs.fitted.to.0.1");
}

void Editor::ResetUvSelection() {
	if (m_selection.faces.empty())
		return;
	const Document before = m_doc;
	modeling::Model &model = ActiveModel();
	for (modeling::FaceId f : m_selection.faces)
		if (model.IsAlive(f)) {
			model.Faces()[f].uvScale = {1.f, 1.f};
			model.Faces()[f].uvOffset = {0.f, 0.f};
			model.Faces()[f].uvRotation = 0.f;
		}
	model.Touch();
	Commit(before, "sandbox.msg.uv.reset");
	SetStatus("sandbox.msg.uvs.reset");
}

bool Editor::MakeComponent() {
	if (m_entities.size() != 1 || !m_doc.Find(m_entities.front()) || m_doc.Find(m_entities.front())->component)
		return false;
	Checkpoint("sandbox.msg.create.a.component");
	m_doc.MakeComponent(m_entities.front());
	SetStatus(Phrase("sandbox.msg.component.created.its.copies.ctrl.d.move.ctrl"));
	return true;
}

bool Editor::MakeUnique() {
	if (m_entities.size() != 1 || !m_doc.Find(m_entities.front()) || !m_doc.Find(m_entities.front())->component)
		return false;
	Checkpoint("sandbox.make.unique");
	return m_doc.MakeUnique(m_entities.front());
}

Result<EntityId, String> Editor::ImportModel(const String &path, const math::FVector3 &at, float scale) {
	std::vector<modeling::Material> palette = m_doc.Materials();
	Result<modeling::Model, String> model = Err(String());
	if (std::string_view(path).ends_with(".model")) { // modèle éditable du sandbox : palette rapprochée par nom
		auto loaded = modeling::LoadModel(path);
		if (loaded.IsError())
			return Err(loaded.Error());
		modeling::Model merged;
		merged.Materials() = palette;
		(void)merged.Append(loaded.Value());
		palette = merged.Materials();
		model = Ok(std::move(merged));
	} else {
		model = modeling::ImportGltf(path, palette);
	}
	if (model.IsError())
		return Err(model.Error());
	const math::FAABB box = model.Value().Bounds();
	CloseAllGroups();
	Checkpoint("sandbox.import");
	for (size_t i = m_doc.Materials().size(); i < palette.size(); ++i)
		(void)m_doc.AddMaterial(palette[i].name, palette[i].color); // mêmes index que `palette`
	// Posé au sol : base du modèle à la hauteur de `at`, centré dessus, à l'échelle demandée.
	const math::FVector3 base{(box.min.x + box.max.x) * 0.5f, box.min.y, (box.min.z + box.max.z) * 0.5f};
	const math::FMatrix4 place = math::FMatrix4::Translation(at) * math::FMatrix4::Scale(math::FVector3(std::max(scale, 1e-4f))) *
								 math::FMatrix4::Translation(-base);
	const std::string stem = std::filesystem::path(path.c_str()).stem().string();
	const EntityId id = m_doc.AddEntity(m_doc.UniqueName(stem.empty() ? std::string_view(DefaultName("sandbox.model", "Modèle")) : std::string_view(stem)), std::move(model.Value()),
										place)
							.id;
	ClearSelection();
	SelectEntity(id);
	SetStatus(Phrase("sandbox.msg.imported", stem));
	return Ok(id);
}

bool Editor::SyncInstances() {
	if (m_context == kRootId)
		return false;
	const Entity *e = m_doc.Find(m_context);
	if (!e || !e->component || e->Source().Revision() == m_syncedRevision)
		return false;
	m_syncedRevision = e->Source().Revision();
	return m_doc.SyncInstances(m_context);
}

void Editor::PaintSelection(uint32_t materialIndex) {
	const InstanceSync sync{*this};
	material = materialIndex;
	if (m_selection.faces.empty() && m_entities.empty())
		return;
	const Document before = m_doc;
	for (modeling::FaceId f : m_selection.faces)
		modeling::Paint(ActiveModel(), f, materialIndex);
	ActiveModel().Touch();
	for (EntityId id : m_entities)
		if (Entity *e = m_doc.Find(id)) {
			PaintAll(e->Source(), materialIndex);
		}
	Commit(before, Phrase("sandbox.msg.paint"));
}

bool Editor::Undo() {
	m_amendable = false;
	m_lastGroupMove = NONE;
	if (!m_history.CanUndo())
		return false;
	const String label = m_history.UndoLabel();
	m_tool->Reset();
	m_history.Undo(m_doc);
	m_selection.Prune(ActiveModel());
	std::erase_if(m_entities, [this](EntityId id) { return !m_doc.Find(id); });
	if (m_sketch)
		LoadSketchFromDocument(true); // l'esquisse active revient à l'état annulé (ou disparaît)
	m_modified = true;
	SetStatus(Phrase("sandbox.msg.undone", label));
	return true;
}

bool Editor::Redo() {
	m_amendable = false;
	m_lastGroupMove = NONE;
	if (!m_history.CanRedo())
		return false;
	const String label = m_history.RedoLabel();
	m_tool->Reset();
	m_history.Redo(m_doc);
	m_selection.Prune(ActiveModel());
	std::erase_if(m_entities, [this](EntityId id) { return !m_doc.Find(id); });
	if (m_sketch)
		LoadSketchFromDocument(true);
	m_modified = true;
	SetStatus(Phrase("sandbox.msg.redone", label));
	return true;
}

void Editor::Checkpoint(String label) { Commit(m_doc, std::move(label)); }

const char *BlockoutName(BlockoutKind kind) noexcept {
	switch (kind) {
	case BlockoutKind::Box: return "sandbox.box";
	case BlockoutKind::Sphere: return "sandbox.sphere";
	case BlockoutKind::Cylinder: return "sandbox.cylinder";
	case BlockoutKind::Pyramid: return "sandbox.pyramid";
	case BlockoutKind::Capsule: return "sandbox.capsule";
	case BlockoutKind::Stairs: return "sandbox.stairs";
	case BlockoutKind::Arch: return "sandbox.name.arch";
	case BlockoutKind::Ramp: return "sandbox.ramp";
	case BlockoutKind::Human: return "sandbox.name.human.figure";
	}
	return "sandbox.name.primitive";
}

bool Editor::InsertBlockout(BlockoutKind kind) {
	// Matériau neutre gris « Blocage » (réutilisé s'il existe, créé sinon).
	uint32_t grey = 0;
	bool found = false;
	for (size_t i = 0; i < m_doc.Materials().size(); ++i)
		if (m_doc.Materials()[i].name == DefaultName("sandbox.name.blockout", "Blocage")) {
			grey = uint32_t(i);
			found = true;
			break;
		}
	if (!found)
		grey = m_doc.AddMaterial(DefaultName("sandbox.name.blockout", "Blocage"), modeling::Color{0.72f, 0.72f, 0.72f, 1.f});

	// Génère la primitive (repère local : Y vers le haut, centrée sur l'axe Y).
	// La taille de base est une case de grille (accroche active) ou 1 m.
	const float g = inference.gridStep > 0.01f ? inference.gridStep : 1.f;
	modeling::Model prim;
	switch (kind) {
	case BlockoutKind::Box:
	case BlockoutKind::Sphere:
	case BlockoutKind::Cylinder: {
		sdl3::MeshData mesh = kind == BlockoutKind::Box ? sdl3::MeshData::Box(g, g, g)
							   : kind == BlockoutKind::Sphere ? sdl3::MeshData::Sphere(g * 0.5f)
															 : sdl3::MeshData::Cylinder(g * 0.5f, g * 0.5f, g);
		std::vector<math::FVector3> pos;
		pos.reserve(mesh.vertices.size());
		for (const sdl3::MeshVertex &v : mesh.vertices)
			pos.push_back(v.position);
		modeling::ImportOptions opt;
		opt.material = grey;
		prim = modeling::FromTriangles(pos, mesh.indices, opt);
		break;
	}
	case BlockoutKind::Pyramid: (void)modeling::AddPyramid(prim, g, g, true, {.material = grey}); break;
	case BlockoutKind::Capsule: (void)modeling::AddCapsule(prim, g * 0.5f, g, 24, 6, {.material = grey}); break;
	case BlockoutKind::Stairs: (void)modeling::AddStairs(prim, {g, g, g}, 8, {.material = grey}); break;
	case BlockoutKind::Arch: (void)modeling::AddArch(prim, g, g * 0.25f, g, 16, math::PI, {.material = grey}); break;
	case BlockoutKind::Ramp: (void)modeling::AddRamp(prim, {g, g, g}, {.material = grey}); break;
	case BlockoutKind::Human: {
		// Silhouette humaine simplifiée (~1,8 m) : référence d'échelle pour le level design.
		auto addBox = [&](const math::FVector3 &size, const math::FVector3 &center) {
			const sdl3::MeshData m = sdl3::MeshData::Box(size.x, size.y, size.z);
			std::vector<math::FVector3> pos;
			pos.reserve(m.vertices.size());
			for (const sdl3::MeshVertex &v : m.vertices)
				pos.push_back(v.position);
			modeling::ImportOptions opt;
			opt.material = grey;
			prim.Append(modeling::FromTriangles(pos, m.indices, opt), math::FMatrix4::Translation(center));
		};
		addBox({0.26f, 0.26f, 0.26f}, {0.f, 1.67f, 0.f}); // tête
		addBox({0.5f, 0.68f, 0.26f}, {0.f, 1.2f, 0.f});   // torse
		addBox({0.18f, 0.86f, 0.18f}, {-0.14f, 0.43f, 0.f}); // jambe gauche
		addBox({0.18f, 0.86f, 0.18f}, {0.14f, 0.43f, 0.f});  // jambe droite
		break;
	}
	}

	Checkpoint("sandbox.msg.insert.a.primitive");
	modeling::Model &active = ActiveModel();
	const std::vector<modeling::FaceId> faces = active.Append(prim, math::FMatrix4::Identity());
	m_selection.Clear();
	for (modeling::FaceId f : faces)
		m_selection.faces.push_back(f);
	m_doc.Touch();
	m_modified = true;
	SetStatus(Phrase("sandbox.msg.inserted.faces", BlockoutName(kind), faces.size()), false);
	return !faces.empty();
}

bool Editor::ProxySelection() {
	if (m_entities.size() != 1)
		return false;
	const Entity *e = m_doc.Find(m_entities.front());
	if (!e)
		return false;
	// Matériau neutre gris « Blocage » (réutilisé s'il existe).
	uint32_t grey = 0;
	for (size_t i = 0; i < m_doc.Materials().size(); ++i)
		if (m_doc.Materials()[i].name == DefaultName("sandbox.name.blockout", "Blocage")) {
			grey = uint32_t(i);
			break;
		}
	const math::FAABB b = m_doc.WorldBounds(*e);
	const math::FVector3 size = b.max - b.min;
	const sdl3::MeshData mesh = sdl3::MeshData::Box(size.x, size.y, size.z);
	std::vector<math::FVector3> pos;
	pos.reserve(mesh.vertices.size());
	for (const sdl3::MeshVertex &v : mesh.vertices)
		pos.push_back(v.position);
	modeling::ImportOptions opt;
	opt.material = grey;
	modeling::Model box = modeling::FromTriangles(pos, mesh.indices, opt);

	Checkpoint("sandbox.proxy.bounding.box");
	Entity &group = m_doc.AddEntity(DefaultName("sandbox.name.proxy.of", "Proxy de {}", e->name.c_str()), std::move(box), math::FMatrix4::Translation(b.Center()));
	m_selection.Clear();
	m_entities.clear();
	m_entities.push_back(group.id);
	m_doc.Touch();
	m_modified = true;
	SetStatus(Phrase("sandbox.msg.proxy.created", modeling::FormatLength(size.x).c_str(), modeling::FormatLength(size.y).c_str(),
							 modeling::FormatLength(size.z).c_str()),
			  false);
	return true;
}

bool Editor::SimplifySelection() {
	const Document before = m_doc;
	size_t removed = 0;
	// Modèle actif (racine ou groupe ouvert).
	if (modeling::Model *m = m_doc.ModelOf(m_context))
		removed += m->Simplify();
	// Groupes sélectionnés (sans re-simplifier le contexte déjà traité).
	for (EntityId id : m_entities)
		if (id != m_context)
			if (modeling::Model *m = m_doc.ModelOf(id))
				removed += m->Simplify();
	if (removed == 0) {
		SetStatus("sandbox.msg.no.coplanar.face.to.merge");
		return false;
	}
	Commit(before, "sandbox.simplify.coplanar.faces");
	SetStatus(Phrase("sandbox.msg.face.s.merged", removed), false);
	return true;
}

bool Editor::BakeLighting() {
	const EnvironmentSettings &env = m_doc.Environment();
	// Soleil : même direction que la vue (heure → position du soleil).
	const float hour = (env.sunHour - 12.f) / 12.f * math::PI;
	const math::FVector3 sun{std::sin(hour), 0.9f - 0.35f * std::fabs(std::sin(hour)), 0.45f};
	const Document before = m_doc;
	size_t lit = 0;
	if (modeling::Model *m = m_doc.ModelOf(m_context))
		lit += m->BakeLighting(sun, env.sunIntensity, env.ambient);
	for (EntityId id : m_entities)
		if (id != m_context)
			if (modeling::Model *m = m_doc.ModelOf(id))
				lit += m->BakeLighting(sun, env.sunIntensity, env.ambient);
	if (lit == 0) {
		SetStatus("sandbox.msg.no.face.receives.light");
		return false;
	}
	Commit(before, "sandbox.msg.bake.the.lighting");
	SetStatus(Phrase("sandbox.msg.lighting.baked.on.face.s", lit), false);
	return true;
}

void Editor::ClearBake() {
	const Document before = m_doc;
	if (modeling::Model *m = m_doc.ModelOf(m_context))
		m->ClearBake();
	for (EntityId id : m_entities)
		if (id != m_context)
			if (modeling::Model *m = m_doc.ModelOf(id))
				m->ClearBake();
	Commit(before, "sandbox.msg.remove.the.baked.lighting");
	SetStatus("sandbox.msg.baked.lighting.removed");
}

void Editor::ClearHistory() { m_history.Clear(); }

} // namespace sandbox
