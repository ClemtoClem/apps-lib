// scene_api.cpp — Scène du sandbox pilotée par requêtes JSON. Textes en anglais : lus par des programmes.
#include "sandbox/editor/scene_api.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <optional>

#include <sdl3/core/structs.hpp>
#include <sdl3/render/mesh3d.hpp>

#include "sandbox/modeling/io.hpp"
#include "sandbox/modeling/primitives.hpp"

namespace sandbox {

using remote::Args;
using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Param;
using remote::Reply;
using remote::Value;

Json PointJson(const math::FVector3 &p) {
	const auto round = [](float v) { return std::round(v * 1e4f) / 1e4f + 0.f; }; // au dixième de millimètre, jamais « -0 »
	return remote::Array({round(p.x), round(p.y), round(p.z)});
}

namespace {

constexpr float kFar = 1e5f; ///< au-delà, la précision des nombres ne permet plus de modéliser
const char *const kLabel = "sandbox.msg.change.made.by.a.request";

Error Invalid(std::string message) { return {ErrorCode::InvalidParams, std::move(message)}; }
Error Missing(std::string_view what, int64_t id) { return {ErrorCode::NotFound, std::format("no {} {}; see scene.get", what, id)}; }
EntityId ToId(const Args &a, std::string_view name) { return a.Int(name) >= 0 ? EntityId(a.Int(name)) : ~EntityId(0); }

std::string ColorText(const modeling::Color &c) {
	const auto byte = [](float v) { return int(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
	return std::format("#{:02x}{:02x}{:02x}", byte(c.r), byte(c.g), byte(c.b));
}

Result<modeling::Color, Error> ReadColor(const std::string &text) {
	uint32_t hex = 0;
	if (text.size() == 7 && text.front() == '#' && std::from_chars(text.data() + 1, text.data() + 7, hex, 16).ptr == text.data() + 7)
		return Ok(modeling::Color{float(hex >> 16 & 255u) / 255.f, float(hex >> 8 & 255u) / 255.f, float(hex & 255u) / 255.f, 1.f});
	if (const auto named = sdl3::Color::FromName(text))
		return Ok(modeling::Color{float(named->r) / 255.f, float(named->g) / 255.f, float(named->b) / 255.f, float(named->a) / 255.f});
	return Err(Invalid(std::format("'{}' is not a color: use \"#rrggbb\" or a CSS name", text)));
}

/// Rang d'un matériau donné par son nom ou son rang.
Result<uint32_t, Error> FindMaterial(const Document &doc, const Json &value) {
	const auto &all = doc.Materials();
	if (value->IsInt() && value->AsInt() >= 0 && value->AsInt() < int64_t(all.size()))
		return Ok(uint32_t(value->AsInt()));
	for (size_t i = 0; i < all.size(); ++i)
		if (value->IsString() && all[i].name == value->AsString())
			return Ok(uint32_t(i));
	std::vector<std::string> names;
	for (const modeling::Material &m : all)
		names.emplace_back(m.name.c_str());
	return Err(Error{ErrorCode::NotFound, std::format("no material {}; create it with material.set", remote::Compact(value)), Object({{"materials", remote::Strings(names)}})});
}

std::string_view BodyId(BodyKind kind) { return kind == BodyKind::Dynamic ? "dynamic" : kind == BodyKind::Ghost ? "ghost" : "solid"; }

Json BoundsJson(const math::FAABB &box) {
	if (box.min.x > box.max.x)
		return remote::Value(nullptr).Node();
	return Object({{"min", PointJson(box.min)}, {"max", PointJson(box.max)}});
}

std::vector<std::string> PresetIds() { // « sandbox.preset.oak » → « oak »
	std::vector<std::string> out;
	for (const auto &[key, material] : MaterialPresets())
		out.emplace_back(key.substr(key.rfind('.') + 1));
	return out;
}
std::vector<std::string> PatternIds() {
	std::vector<std::string> out = {"none"};
	for (const generator::PatternKind k : generator::kPatternKinds)
		out.emplace_back(generator::PatternName(k));
	return out;
}

/// Timeline d'un corps paramétrique : une entrée par feature, avec l'expression qui la pilote.
Json FeaturesJson(const Document &doc, const Entity &e) {
	using namespace modeling::features;
	const Body *body = doc.FindBody(e.bodyId);
	if (!body)
		return remote::Value(nullptr).Node();
	size_t rank = 0;
	return remote::List(body->timeline, [&](const Feature &f) {
		const auto *extrude = std::get_if<ExtrudeFeature>(&f.data);
		const auto *revolve = std::get_if<RevolveFeature>(&f.data);
		const auto *edge = std::get_if<EdgeFeature>(&f.data);
		const auto parameter = extrude ? extrude->depth : revolve ? revolve->angle : edge->size;
		Json out = Object({{"feature", f.id}, {"kind", extrude ? "extrude" : revolve ? "revolve" : edge->round ? "fillet" : "chamfer"}, {"name", f.name}, {"suppressed", f.suppressed}});
		if (const SketchEntry *sketch = doc.FindSketch(extrude ? extrude->sketch : revolve ? revolve->sketch : edge->sketch))
			for (const auto &p : sketch->parameters.All())
				if (p.id == parameter)
					remote::Put(out, "value", p.expression);
		if (revolve || edge)
			remote::Put(out, "segments", revolve ? revolve->segments : edge->segments);
		if (rank++ == body->validPrefix && !body->error.IsEmpty())
			remote::Put(out, "error", body->error);
		return out;
	});
}

Json ModifierListJson(const Entity &e) {
	return remote::List(e.modifiers, [&](const modeling::modifiers::Modifier &m) {
		Json out = modeling::ModifierToJson(m);
		for (const auto &[id, reason] : e.modifierErrors)
			if (id == m.id)
				remote::Put(out, "error", reason);
		return out;
	});
}

Json EntityJson(const Editor &editor, const Entity &e, bool details) {
	const Document &doc = editor.Doc();
	const Editor::Placement at = *editor.EntityPlacement(e.id);
	Json out = Object({{"id", e.id}, {"name", e.name}, {"position", PointJson(at.position)}, {"yaw", std::round(at.yawDegrees * 100.f) / 100.f}, {"size", PointJson(at.size)}, {"bounds", BoundsJson(doc.WorldBounds(e))}, {"face_count", e.model.FaceCount()}});
	if (e.parent != 0)
		remote::Put(out, "parent", e.parent);
	if (e.tag != 0 && e.tag < doc.Tags().size())
		remote::Put(out, "tag", doc.Tags()[e.tag].name);
	if (!e.visible)
		remote::Put(out, "visible", false);
	if (e.locked)
		remote::Put(out, "locked", true);
	if (e.component != 0)
		remote::Put(out, "component", e.component);
	if (e.bodyId != 0)
		remote::Put(out, "parametric", true);
	if (e.behavior.body != BodyKind::Solid)
		remote::Put(out, "body", BodyId(e.behavior.body));
	if (e.behavior.light)
		remote::Put(out, "light", true);
	if (!e.behavior.script.IsEmpty())
		remote::Put(out, "has_script", true);
	if (!details)
		return out;
	const Behavior &b = e.behavior;
	remote::Put(out, "behavior", Object({{"body", BodyId(b.body)}, {"mass", b.mass}, {"bounce", b.bounce}, {"friction", b.friction}, {"light", b.light}, {"light_kind", b.lightKind == LightKind::Spot ? "spot" : "point"}, {"light_color", ColorText(b.lightColor)}, {"light_intensity", b.lightIntensity}, {"light_range", b.lightRange}, {"spot_angle", b.spotAngle}, {"destructible", b.destructible}, {"trigger_event", b.triggerEvent}, {"script_file", b.scriptFile}}));
	const modeling::Model::Diagnosis d = e.model.Diagnose();
	remote::Put(out, "open_edges", d.openEdges);
	if (e.bodyId != 0)
		remote::Put(out, "features", FeaturesJson(doc, e));
	if (!e.modifiers.empty())
		remote::Put(out, "modifiers", ModifierListJson(e));
	return out;
}

Json FaceJson(const Document &doc, const modeling::Model &model, const math::FMatrix4 &transform, modeling::FaceId f) {
	const math::FVector3 center = model.FaceCentroid(f), normal = model.FacePlane(f).normal;
	const math::FVector3 tip = transform.TransformPoint(center + normal), base = transform.TransformPoint(center);
	const uint32_t material = model.Faces()[f].material;
	Json out = Object({{"id", f}, {"center", PointJson(base)}, {"normal", PointJson((tip - base).Normalized())}, {"area", std::round(model.FaceArea(f) * 1e4f) / 1e4f}});
	if (material < doc.Materials().size())
		remote::Put(out, "material", doc.Materials()[material].name);
	return out;
}

/// Primitive posée sur y = 0, centrée sur l'axe Y, puis mise aux dimensions `size`.
Result<modeling::Model, Error> MakeShape(const std::string &shape, const math::FVector3 &size, int segments, int steps, uint32_t material) {
	modeling::Model model;
	const modeling::PrimitiveOptions options{.transform = math::FMatrix4::Identity(), .material = material};
	const auto mesh = [&](const sdl3::MeshData &data) {
		std::vector<math::FVector3> points;
		for (const sdl3::MeshVertex &v : data.vertices)
			points.push_back(v.position);
		modeling::ImportOptions import;
		import.material = material;
		model = modeling::FromTriangles(points, data.indices, import);
	};
	const auto check = [](const auto &result) -> std::optional<Error> { return result ? std::nullopt : std::optional(Error{ErrorCode::Failed, i18n::Localize(result.Error())}); };
	std::optional<Error> problem;
	if (shape == "box")
		mesh(sdl3::MeshData::Box(1.f, 1.f, 1.f));
	else if (shape == "sphere")
		mesh(sdl3::MeshData::Sphere(0.5f, segments, std::max(4, segments / 2)));
	else if (shape == "cylinder")
		mesh(sdl3::MeshData::Cylinder(0.5f, 0.5f, 1.f, segments));
	else if (shape == "cone")
		mesh(sdl3::MeshData::Cylinder(0.f, 0.5f, 1.f, segments));
	else if (shape == "pyramid")
		problem = check(modeling::AddPyramid(model, 1.f, 1.f, true, options));
	else if (shape == "half_sphere")
		problem = check(modeling::AddHalfSphere(model, 0.5f, segments, std::max(3, segments / 4), true, options));
	else if (shape == "capsule") { // les bouts restent ronds : la hauteur s'ajoute au cylindre
		const float radius = std::min(size.x, size.z) * 0.5f;
		if (size.y <= radius * 2.f)
			return Err(Invalid("a capsule must be higher than wide"));
		problem = check(modeling::AddCapsule(model, radius, size.y - radius * 2.f, segments, std::max(3, segments / 4), options));
	} else if (shape == "stairs")
		problem = check(modeling::AddStairs(model, size, steps, options));
	else if (shape == "ramp")
		problem = check(modeling::AddRamp(model, size, options));
	else // arch
		problem = check(modeling::AddArch(model, size.x, std::min(size.x, size.y) * 0.25f, size.z, segments, math::PI, options));
	if (problem)
		return Err(*problem);
	const math::FAABB box = model.Bounds();
	const math::FVector3 extent = box.max - box.min;
	if (extent.x <= 0.f || extent.y <= 0.f || extent.z <= 0.f)
		return Err(Error{ErrorCode::Failed, "this shape could not be built"});
	model.Transform(math::FMatrix4::Scale({size.x / extent.x, size.y / extent.y, size.z / extent.z}) * math::FMatrix4::Translation({-(box.min.x + box.max.x) * 0.5f, -box.min.y, -(box.min.z + box.max.z) * 0.5f}));
	model.Touch();
	return Ok(std::move(model));
}

/// Où poser un nouveau groupe, son nom et son parent.
std::vector<Param> PlaceParams() {
	return {remote::ArrayOf("position", remote::Type::Number, "[x, y, z] of the origin of the group, in meters: the center of its base for a shape. Default: [0, 0, 0]"),
			remote::Number("yaw", "Rotation around the vertical axis, in degrees").Between(-3600, 3600).Default(0),
			remote::Text("name", "Name"),
			remote::Anything("material", "Material of all its faces: a name or a rank (scene.get)"),
			remote::Int("parent", "Id of the parent group").AtLeast(0)};
}

struct Place {
	math::FVector3 position{};
	uint32_t material = 0;
};
Result<Place, Error> ReadPlace(const Document &doc, const Args &a) {
	Place out;
	if (a.Has("position")) {
		auto p = ReadPoint(a.Node("position"), "position");
		if (!p)
			return Err(p.Error());
		out.position = *p;
	}
	if (a.Has("material")) {
		auto m = FindMaterial(doc, a.Node("material"));
		if (!m)
			return Err(m.Error());
		out.material = *m;
	}
	if (a.Int("parent") != 0 && !doc.Find(ToId(a, "parent")))
		return Err(Missing("entity", a.Int("parent")));
	return Ok(out);
}

/// Pose un modèle en nouveau groupe, sélectionné ; un pas d'annulation.
Json AddGroup(Editor &editor, modeling::Model model, const Place &place, const Args &a, std::string_view base) {
	editor.CloseAllGroups();
	editor.Checkpoint(kLabel);
	Document &doc = editor.Doc();
	const std::string name = a.Str("name", std::string(doc.UniqueName(base)));
	const EntityId id = doc.AddEntity(String(name), std::move(model), math::FMatrix4::Translation(place.position) * math::FMatrix4::Rotation({0.f, 1.f, 0.f}, a.Float("yaw") * math::DEG2RAD)).id;
	if (a.Int("parent") != 0)
		(void)doc.Reparent(id, ToId(a, "parent"));
	doc.Touch();
	editor.ClearSelection();
	editor.SelectEntity(id);
	return EntityJson(editor, *doc.Find(id), false);
}

std::vector<Param> Join(std::vector<Param> a, std::vector<Param> b) {
	a.insert(a.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
	return a;
}

/// Sélectionne exactement ces groupes ; erreur (et sélection intacte) si l'un manque ou est verrouillé.
std::optional<Error> Select(Editor &editor, const std::vector<Json> &ids, bool unlocked) {
	for (const Json &id : ids) {
		const Entity *e = id->AsInt() > 0 ? editor.Doc().Find(EntityId(id->AsInt())) : nullptr;
		if (!e)
			return Missing("entity", id->AsInt());
		if (unlocked && editor.Doc().IsLocked(*e))
			return Error{ErrorCode::Refused, std::format("entity {} is locked", id->AsInt())};
	}
	editor.CloseAllGroups();
	editor.ClearSelection();
	for (const Json &id : ids)
		if (!std::ranges::contains(editor.SelectedEntities(), EntityId(id->AsInt())))
			editor.SelectEntity(EntityId(id->AsInt()), true);
	return std::nullopt;
}

} // namespace

Result<math::FVector3, Error> ReadPoint(const Json &value, std::string_view what) {
	if (!value->IsArray() || value->Size() != 3)
		return Err(Invalid(std::format("'{}' is written [x, y, z]", what)));
	math::FVector3 out;
	for (size_t i = 0; i < 3; ++i) {
		const Json n = value->At(i);
		if (!n->IsNumber() || !(std::abs(n->AsNumber()) <= double(kFar)))
			return Err(Invalid(std::format("'{}' holds three numbers of at most {}", what, kFar)));
		out[int(i)] = n->AsFloat();
	}
	return Ok(out);
}

void RegisterSceneApi(remote::Api &api, Editor &editor) {
	Editor *const ed = &editor;
	const auto entity = [] { return remote::Int("entity", "Id of the group").Required(); };
	const auto entities = [] { return remote::ArrayOf("entities", remote::Type::Int, "Ids of the groups").Required(); };
	const auto axis = [] { return remote::Text("axis", "Axis").OneOf({"x", "y", "z"}).Required(); };
	const auto rankOf = [](const Args &a) { return a.Str("axis") == "x" ? 0 : a.Str("axis") == "y" ? 1 : 2; };
	const auto selected = [ed] { return remote::List(ed->SelectedEntities(), [ed](EntityId id) { return EntityJson(*ed, *ed->Doc().Find(id), false); }); };

	// ── Lecture ─────────────────────────────────────────────────────────
	api.Read("scene.get", "The whole scene: groups (entities) with their place and size, loose geometry, materials, tags, camera views, selection.", {}, [ed](const Args &) -> Reply {
		const Document &doc = ed->Doc();
		const EnvironmentSettings &env = doc.Environment();
		return Object({{"entities", remote::List(doc.Entities(), [&](const Entity &e) { return EntityJson(*ed, e, false); })},
					   {"loose_face_count", doc.Root().FaceCount()},
					   {"bounds", BoundsJson(doc.Bounds())},
					   {"materials", remote::List(doc.Materials(), [](const modeling::Material &m) { return Object({{"name", m.name}, {"color", ColorText(m.color)}, {"kind", modeling::MaterialKindName(m.kind)}}); })},
					   {"tags", remote::List(doc.Tags(), [](const Tag &t) { return Object({{"name", t.name}, {"visible", t.visible}}); })},
					   {"views", remote::List(doc.Views(), [](const SceneView &v) { return Value(v.name); })},
					   {"environment", Object({{"sun_hour", env.sunHour}, {"sun_intensity", env.sunIntensity}, {"ambient", env.ambient}, {"fog_density", env.fogDensity}, {"exposure", env.exposure}})},
					   {"selection", remote::List(ed->SelectedEntities(), [](EntityId id) { return Value(id); })},
					   {"open_group", ed->Context()},
					   {"has_scene_script", !doc.Game().script.IsEmpty()}});
	});
	api.Read("entity.get", "One group: place, behavior in the game, and number of edges that join only one face (0 for a closed solid; a boolean operation cuts edges and leaves some).", {entity()}, [ed](const Args &a) -> Reply {
		const Entity *e = ed->Doc().Find(ToId(a, "entity"));
		return e ? Reply(EntityJson(*ed, *e, true)) : Reply(Missing("entity", a.Int("entity")));
	});
	api.Read("face.list", "Faces of a group, largest first, with their center and normal in the world: to choose those to push, pull or paint.", {remote::Int("entity", "Id of the group; 0 is the loose geometry").AtLeast(0).Required(), remote::Int("limit", "Most faces returned").Between(1, 2000).Default(60)}, [ed](const Args &a) -> Reply {
		Document &doc = ed->Doc();
		const modeling::Model *model = doc.ModelOf(ToId(a, "entity"));
		if (!model)
			return Missing("entity", a.Int("entity"));
		std::vector<std::pair<float, modeling::FaceId>> faces;
		for (size_t f = 0; f < model->Faces().size(); ++f)
			if (model->IsAlive(modeling::FaceId(f)))
				faces.emplace_back(-model->FaceArea(modeling::FaceId(f)), modeling::FaceId(f));
		std::ranges::stable_sort(faces);
		const size_t total = faces.size();
		faces.resize(std::min(total, size_t(a.Int("limit"))));
		const math::FMatrix4 transform = doc.TransformOf(ToId(a, "entity"));
		return Object({{"total", total}, {"faces", remote::List(faces, [&](const auto &f) { return FaceJson(doc, *model, transform, f.second); })}});
	});

	// ── Création ────────────────────────────────────────────────────────
	api.Change("entity.add_shape", "Adds a ready-made shape as a new group standing on its position.",
			   Join({remote::Text("shape", "Shape").OneOf({"box", "sphere", "half_sphere", "cylinder", "cone", "pyramid", "capsule", "stairs", "ramp", "arch"}).Required(), remote::ArrayOf("size", remote::Type::Number, "[width x, height y, depth z] in meters. Default: [1, 1, 1]"),
					 remote::Int("segments", "Round shapes: number of sides").Between(3, 128).Default(24), remote::Int("steps", "Stairs: number of steps").Between(1, 200).Default(8)},
					PlaceParams()),
			   [ed](const Args &a) -> Reply {
				   math::FVector3 size{1.f, 1.f, 1.f};
				   if (a.Has("size")) {
					   const auto s = ReadPoint(a.Node("size"), "size");
					   if (!s)
						   return s.Error();
					   size = *s;
				   } else if (a.Str("shape") == "capsule") {
					   size.y = 2.f;
				   }
				   if (size.x < 1e-3f || size.y < 1e-3f || size.z < 1e-3f)
					   return Invalid("each dimension must be at least 0.001 m");
				   const auto place = ReadPlace(ed->Doc(), a);
				   if (!place)
					   return place.Error();
				   auto model = MakeShape(a.Str("shape"), size, int(a.Int("segments")), int(a.Int("steps")), place->material);
				   if (!model)
					   return model.Error();
				   return AddGroup(*ed, std::move(*model), *place, a, a.Str("shape"));
			   });
	api.Change("entity.add_prism", "Adds a solid made of a flat outline pulled upward: walls with an L shape, floors, plates with holes…",
			   Join({remote::ArrayOf("outline", remote::Type::Array, "Corners [x, z] of the outline, in meters, seen from above, relative to the position").Required(), remote::Number("height", "Height in meters").Between(0.001, double(kFar)).Required(),
					 remote::ArrayOf("holes", remote::Type::Array, "Outlines [[x, z], …] of holes that go through it")},
					PlaceParams()),
			   [ed](const Args &a) -> Reply {
				   const auto place = ReadPlace(ed->Doc(), a);
				   if (!place)
					   return place.Error();
				   const auto outline = [](const std::vector<Json> &corners) -> Result<std::vector<math::FVector3>, Error> {
					   std::vector<math::FVector3> out;
					   for (const Json &c : corners) {
						   if (!c->IsArray() || c->Size() != 2 || !c->At(size_t(0))->IsNumber() || !c->At(size_t(1))->IsNumber() || !(std::abs(c->At(size_t(0))->AsNumber()) <= double(kFar)) || !(std::abs(c->At(size_t(1))->AsNumber()) <= double(kFar)))
							   return Err(Invalid("a corner is written [x, z]"));
						   out.push_back({c->At(size_t(0))->AsFloat(), 0.f, c->At(size_t(1))->AsFloat()});
					   }
					   if (out.size() < 3)
						   return Err(Invalid("an outline needs at least three corners"));
					   if (modeling::NewellNormal(out).y < 0.f) // face vers le haut, quel que soit le sens donné
						   std::ranges::reverse(out);
					   return Ok(std::move(out));
				   };
				   const auto outer = outline(a.Items("outline"));
				   if (!outer)
					   return outer.Error();
				   std::vector<std::vector<math::FVector3>> holes;
				   for (const Json &h : a.Items("holes")) {
					   auto hole = outline(h->AsArray());
					   if (!hole)
						   return hole.Error();
					   std::ranges::reverse(*hole);
					   holes.push_back(std::move(*hole));
				   }
				   modeling::Model model;
				   const auto face = model.AddFace(*outer, holes, {.material = place->material});
				   if (!face)
					   return Invalid("this outline is not a simple polygon");
				   if (const auto top = modeling::PushPull(model, *face, a.Float("height")); !top)
					   return Error{ErrorCode::Failed, i18n::Localize(top.Error())};
				   return AddGroup(*ed, std::move(model), *place, a, "prism");
			   });
	api.Change("entity.add_mesh", "Adds a group made of the given faces, for shapes that the other methods cannot build.",
			   Join({remote::ArrayOf("vertices", remote::Type::Array, "Points [x, y, z] in meters, relative to the position").Required(), remote::ArrayOf("faces", remote::Type::Array, "Flat faces: lists of ranks of vertices, counterclockwise seen from outside").Required()}, PlaceParams()), [ed](const Args &a) -> Reply {
				   const auto place = ReadPlace(ed->Doc(), a);
				   if (!place)
					   return place.Error();
				   std::vector<math::FVector3> points;
				   for (const Json &v : a.Items("vertices")) {
					   const auto p = ReadPoint(v, "vertices");
					   if (!p)
						   return p.Error();
					   points.push_back(*p);
				   }
				   modeling::Model model;
				   for (const Json &f : a.Items("faces")) {
					   std::vector<math::FVector3> outer;
					   for (const Json &i : f->AsArray()) {
						   if (!i->IsInt() || i->AsInt() < 0 || i->AsInt() >= int64_t(points.size()))
							   return Invalid(std::format("a face is a list of ranks of vertices from 0 to {}: {}", int64_t(points.size()) - 1, remote::Compact(f)));
						   outer.push_back(points[size_t(i->AsInt())]);
					   }
					   if (outer.size() < 3 || !model.AddFace(outer, {}, {.material = place->material, .autoTriangulate = true}))
						   return Invalid(std::format("this face has no area: {}", remote::Compact(f)));
				   }
				   if (model.FaceCount() == 0)
					   return Invalid("give at least one face");
				   return AddGroup(*ed, std::move(model), *place, a, "mesh");
			   });
	api.Change("entity.import", "Adds a model file (.gltf, .glb, .model) or a reusable object (.object) as a new group.", {remote::Text("path", "Absolute path").Required(), remote::ArrayOf("position", remote::Type::Number, "[x, y, z] of its base"), remote::Number("scale", "Meters per unit of the file").Between(1e-4, 1e4).Default(1)}, [ed](const Args &a) -> Reply {
		const std::filesystem::path path = a.Str("path");
		std::error_code ec;
		if (!path.is_absolute() || !std::filesystem::is_regular_file(path, ec))
			return Error{ErrorCode::NotFound, std::format("'path' must be the absolute path of an existing file: {}", path.string())};
		math::FVector3 at{};
		if (a.Has("position")) {
			const auto p = ReadPoint(a.Node("position"), "position");
			if (!p)
				return p.Error();
			at = *p;
		}
		Result<EntityId, String> id = Err(String());
		if (path.extension() == ".object") {
			Document copy = ed->Doc(); // un fichier illisible ne laisse pas de pas d'annulation
			if (id = copy.InsertObject(path, at); id) {
				ed->Checkpoint(kLabel);
				ed->Doc() = std::move(copy);
				ed->Doc().Touch();
			}
		} else {
			id = ed->ImportModel(String(path.string()), at, a.Float("scale"));
		}
		if (!id)
			return Error{ErrorCode::Failed, i18n::Localize(id.Error())};
		return EntityJson(*ed, *ed->Doc().Find(*id), false);
	});

	// ── Modification ────────────────────────────────────────────────────
	api.Change("entity.set", "Changes a group; what is not given is kept. Its children follow its moves.",
			   {entity(), remote::Text("name", "Name"), remote::ArrayOf("position", remote::Type::Number, "[x, y, z] of its origin, in meters"), remote::Number("yaw", "Rotation around the vertical axis, in degrees").Between(-3600, 3600), remote::ArrayOf("size", remote::Type::Number, "[x, y, z] in meters, along its own axes"),
				remote::Anything("material", "Material of all its faces: a name or a rank"), remote::Int("parent", "New parent; 0 for none").AtLeast(0), remote::Text("tag", "Tag, created if needed; empty for none"), remote::Flag("visible", "Show it"), remote::Flag("locked", "Protect it from changes")},
			   [ed](const Args &a) -> Reply {
				   Document &doc = ed->Doc();
				   const EntityId id = ToId(a, "entity");
				   const Entity *e = doc.Find(id);
				   if (!e)
					   return Missing("entity", a.Int("entity"));
				   if (doc.IsLocked(*e) && a.Bool("locked", true))
					   return Error{ErrorCode::Refused, "this group is locked: pass \"locked\": false first"};
				   Editor::Placement at = *ed->EntityPlacement(id);
				   for (const auto &[name, target] : {std::pair{"position", &at.position}, {"size", &at.size}})
					   if (a.Has(name)) {
						   const auto p = ReadPoint(a.Node(name), name);
						   if (!p)
							   return p.Error();
						   *target = *p;
					   }
				   if (a.Has("size") && (at.size.x < 0.f || at.size.y < 0.f || at.size.z < 0.f))
					   return Invalid("a size is positive");
				   at.yawDegrees = a.Float("yaw", at.yawDegrees);
				   std::optional<uint32_t> material;
				   if (a.Has("material")) {
					   const auto m = FindMaterial(doc, a.Node("material"));
					   if (!m)
						   return m.Error();
					   material = *m;
				   }
				   const EntityId parent = ToId(a, "parent");
				   if (a.Has("parent") && parent != 0 && (!doc.Find(parent) || parent == id || doc.IsAncestor(id, parent)))
					   return Invalid(std::format("group {} cannot be its parent", a.Int("parent")));

				   ed->CloseAllGroups();
				   ed->Checkpoint(kLabel);
				   Entity *target = doc.Find(id);
				   target->locked = a.Bool("locked", target->locked);
				   if (a.Has("position") || a.Has("yaw") || a.Has("size")) {
					   const bool locked = std::exchange(target->locked, false);
					   (void)ed->SetEntityPlacement(id, at, kLabel, true); // même pas d'annulation
					   target = doc.Find(id);
					   target->locked = locked;
				   }
				   if (a.Has("parent"))
					   (void)doc.Reparent(id, parent);
				   target = doc.Find(id);
				   if (a.Has("name"))
					   target->name = a.Str("name");
				   target->visible = a.Bool("visible", target->visible);
				   if (a.Has("tag")) {
					   const std::string tag = a.Str("tag");
					   const auto it = std::ranges::find_if(doc.Tags(), [&](const Tag &t) { return t.name == tag; });
					   target->tag = tag.empty() ? 0 : uint32_t(it - doc.Tags().begin());
					   if (!tag.empty() && it == doc.Tags().end())
						   doc.Tags().push_back({String(tag), true});
				   }
				   if (material) {
					   modeling::Model &model = target->Source();
					   for (size_t f = 0; f < model.Faces().size(); ++f)
						   if (model.IsAlive(modeling::FaceId(f)))
							   modeling::Paint(model, modeling::FaceId(f), *material);
					   model.Touch();
					   (void)doc.RefreshModifiers();
					   (void)doc.SyncInstances(id);
				   }
				   doc.Touch();
				   return EntityJson(*ed, *doc.Find(id), false);
			   });
	api.Change("entity.set_behavior", "Changes what a group does in the game: physics, light, trigger. What is not given is kept.",
			   {entity(), remote::Text("body", "'solid' stops the player, 'dynamic' falls and can be pushed, 'ghost' can be crossed and triggers scripts").OneOf({"solid", "dynamic", "ghost"}), remote::Number("mass", "Kilograms").Between(0.001, 1e6), remote::Number("bounce", "0 to 1").Between(0, 1), remote::Number("friction", "0 to 1").Between(0, 1),
				remote::Flag("light", "Lamp at the center of the group"), remote::Text("light_kind", "Kind of lamp").OneOf({"point", "spot"}), remote::Text("light_color", "\"#rrggbb\" or a CSS color name"), remote::Number("light_intensity", "Intensity").Between(0, 1000), remote::Number("light_range", "Range in meters").Between(0.01, 1000),
				remote::Number("spot_angle", "Half angle of the cone, in degrees").Between(1, 89), remote::Flag("destructible", "Breaks under a strong hit"), remote::Text("trigger_event", "Event sent to scripts when something enters a ghost body")},
			   [ed](const Args &a) -> Reply {
				   const Entity *e = ed->Doc().Find(ToId(a, "entity"));
				   if (!e)
					   return Missing("entity", a.Int("entity"));
				   Behavior b = e->behavior;
				   if (a.Has("body"))
					   b.body = a.Str("body") == "dynamic" ? BodyKind::Dynamic : a.Str("body") == "ghost" ? BodyKind::Ghost : BodyKind::Solid;
				   b.mass = a.Float("mass", b.mass);
				   b.bounce = a.Float("bounce", b.bounce);
				   b.friction = a.Float("friction", b.friction);
				   b.light = a.Bool("light", b.light);
				   if (a.Has("light_kind"))
					   b.lightKind = a.Str("light_kind") == "spot" ? LightKind::Spot : LightKind::Point;
				   if (a.Has("light_color")) {
					   const auto c = ReadColor(a.Str("light_color"));
					   if (!c)
						   return c.Error();
					   b.lightColor = *c;
				   }
				   b.lightIntensity = a.Float("light_intensity", b.lightIntensity);
				   b.lightRange = a.Float("light_range", b.lightRange);
				   b.spotAngle = a.Float("spot_angle", b.spotAngle);
				   b.destructible = a.Bool("destructible", b.destructible);
				   if (a.Has("trigger_event"))
					   b.triggerEvent = a.Str("trigger_event");
				   ed->Checkpoint(kLabel);
				   ed->Doc().Find(ToId(a, "entity"))->behavior = std::move(b);
				   ed->Doc().Touch();
				   return EntityJson(*ed, *ed->Doc().Find(ToId(a, "entity")), true);
			   });
	api.Change("entity.remove", "Removes groups with their children.", {entities()}, [ed](const Args &a) -> Reply {
		if (const auto problem = Select(*ed, a.Items("entities"), true))
			return *problem;
		(void)ed->DeleteSelection();
		return Object({{"removed", a.Items("entities").size()}});
	});
	api.Change("entity.duplicate", "Copies a group one or several times, each copy shifted from the previous one: rows of columns, steps, shelves…", {entity(), remote::ArrayOf("offset", remote::Type::Number, "[x, y, z] between two copies, in meters").Required(), remote::Int("count", "Number of copies").Between(1, 500).Default(1)}, [ed](const Args &a) -> Reply {
		if (!ed->Doc().Find(ToId(a, "entity")))
			return Missing("entity", a.Int("entity"));
		const auto offset = ReadPoint(a.Node("offset"), "offset");
		if (!offset)
			return offset.Error();
		ed->CloseAllGroups();
		ed->Checkpoint(kLabel);
		std::vector<EntityId> made;
		for (int64_t i = 1; i <= a.Int("count"); ++i)
			made.push_back(ed->Doc().Duplicate(ToId(a, "entity"), *offset * float(i)));
		ed->Doc().Touch();
		return Object({{"entities", remote::List(made, [ed](EntityId id) { return EntityJson(*ed, *ed->Doc().Find(id), false); })}});
	});
	api.Change("entity.group", "Puts groups under a new parent group, to move them together.", {entities(), remote::Text("name", "Name of the parent")}, [ed](const Args &a) -> Reply {
		if (const auto problem = Select(*ed, a.Items("entities"), true))
			return *problem;
		if (!ed->GroupSelection())
			return Error{ErrorCode::Failed, "these groups cannot be put together"};
		Entity *parent = ed->Doc().Find(ed->SelectedEntities().front());
		if (a.Has("name"))
			parent->name = a.Str("name");
		return EntityJson(*ed, *parent, false);
	});
	api.Change("entity.boolean", "Combines two closed solids: the result replaces the first one, the second one disappears. 'subtract' cuts the second out of the first: doors, windows, holes.",
			   {remote::Text("operation", "Operation").OneOf({"union", "subtract", "intersect"}).Required(), remote::Int("first", "Group that is kept").Required(), remote::Int("second", "Group used as a tool").Required()}, [ed](const Args &a) -> Reply {
				   if (a.Int("first") == a.Int("second"))
					   return Invalid("two different groups are needed");
				   if (const auto problem = Select(*ed, {a.Node("first"), a.Node("second")}, true))
					   return *problem;
				   for (const EntityId id : ed->SelectedEntities())
					   if (ed->Doc().Find(id)->bodyId != 0)
						   return Error{ErrorCode::Refused, std::format("group {} is a parametric body: its shape comes from its sketch; change it with feature.set, or call entity.convert_to_mesh", id)};
				   const std::string op = a.Str("operation");
				   if (!ed->BooleanSelection(op == "union" ? modeling::BooleanOp::Union : op == "subtract" ? modeling::BooleanOp::Subtract : modeling::BooleanOp::Intersect))
					   return Error{ErrorCode::Failed, std::string(ed->Status())};
				   return EntityJson(*ed, *ed->Doc().Find(ToId(a, "first")), true);
			   });
	api.Change("entity.mirror", "Mirrors groups through the middle of their box.", {entities(), axis(), remote::Flag("copy", "Keep the originals and mirror copies").Default(false)}, [ed, rankOf, selected](const Args &a) -> Reply {
		if (const auto problem = Select(*ed, a.Items("entities"), true))
			return *problem;
		if (!ed->MirrorSelection(rankOf(a), a.Bool("copy")))
			return Error{ErrorCode::Failed, "nothing to mirror"};
		return Object({{"entities", selected()}});
	});
	api.Change("entity.select", "Selects groups, as if clicked; an empty list selects nothing.", {entities()}, [ed, selected](const Args &a) -> Reply {
		if (const auto problem = Select(*ed, a.Items("entities"), false))
			return *problem;
		return Object({{"entities", selected()}});
	});

	// ── Congés, features paramétriques, modificateurs ───────────────────
	const auto shape = [ed](const Args &a) -> std::optional<Error> { // groupe dont la forme peut changer
		const Entity *e = ed->Doc().Find(ToId(a, "entity"));
		if (!e)
			return Missing("entity", a.Int("entity"));
		if (ed->Doc().IsLocked(*e))
			return Error{ErrorCode::Refused, "this group is locked"};
		return std::nullopt;
	};
	const auto detailed = [ed](const Args &a) { return EntityJson(*ed, *ed->Doc().Find(ToId(a, "entity")), true); };
	const auto outcome = [ed, detailed](const Args &a, bool done) -> Reply {
		return done ? Reply(detailed(a)) : Reply(Error{ErrorCode::Failed, std::string(ed->Status())});
	};
	api.Change("entity.bevel", "Rounds (fillet) or cuts (chamfer) the sharp edges of a group: all of them, or only those around some faces. On a parametric body it becomes a feature whose size can be changed later (feature.set).",
			   {entity(), remote::Text("kind", "Shape of the new faces").OneOf({"fillet", "chamfer"}).Default("fillet"), remote::Anything("size", "Radius of the fillet or setback of the chamfer: meters, or a text with a unit like \"5 mm\"").Required(),
				remote::Int("segments", "Flat faces per quarter turn of a fillet").Between(1, 32).Default(8), remote::ArrayOf("faces", remote::Type::Int, "Only the edges around these faces (ids given by face.list)")},
			   [ed, shape, outcome](const Args &a) -> Reply {
				   if (const auto problem = shape(a))
					   return *problem;
				   const Json size = a.Node("size");
				   if (!size->IsString() && !(size->IsNumber() && size->AsNumber() > 0.0))
					   return Invalid("'size' is a positive number of meters, or a text with a unit");
				   const EntityId id = ToId(a, "entity");
				   const std::vector<Json> faces = a.Items("faces");
				   for (const Json &f : faces)
					   if (f->AsInt() < 0 || size_t(f->AsInt()) >= ed->Doc().ModelOf(id)->Faces().size() || !ed->Doc().ModelOf(id)->IsAlive(modeling::FaceId(f->AsInt())))
						   return Error{ErrorCode::NotFound, std::format("no face {}; see face.list", f->AsInt())};
				   ed->CloseAllGroups();
				   ed->ClearSelection();
				   ed->SelectEntity(id);
				   if (!faces.empty()) {
					   if (!ed->OpenGroup(id))
						   return Error{ErrorCode::Failed, std::string(ed->Status())};
					   for (const Json &f : faces)
						   ed->Selection().faces.push_back(modeling::FaceId(f->AsInt()));
				   }
				   const auto done = ed->BevelSelection(a.Str("kind") == "fillet", size->IsString() ? String(size->AsString()) : String::Format("{} m", size->AsNumber()), int(a.Int("segments")));
				   ed->CloseAllGroups();
				   ed->SelectEntity(id);
				   if (!done)
					   return Error{ErrorCode::Failed, i18n::Localize(done.Error())};
				   return outcome(a, true);
			   });
	api.Change("feature.set", "Changes a step of a parametric body (listed by entity.get in 'features'); the body is rebuilt.",
			   {entity(), remote::Int("feature", "Id of the feature").Required(), remote::Text("value", "Driving value with its unit: depth, angle, radius or setback (\"1.2 m\", \"90°\", \"width / 2\")"), remote::Int("segments", "Fineness of a rounded shape").Between(1, 256), remote::Flag("suppressed", "Skip this feature"),
				remote::Flag("remove", "Delete this feature").Default(false)},
			   [ed, shape, outcome](const Args &a) -> Reply {
				   if (const auto problem = shape(a))
					   return *problem;
				   const EntityId id = ToId(a, "entity");
				   const auto *body = ed->Doc().FindBody(ed->Doc().Find(id)->bodyId);
				   if (!body)
					   return Error{ErrorCode::Refused, "this group is not a parametric body"};
				   const auto feature = modeling::features::FeatureId(a.Int("feature"));
				   if (std::ranges::find(body->timeline, feature, &modeling::features::Feature::id) == body->timeline.end())
					   return Missing("feature", a.Int("feature"));
				   if (a.Bool("remove"))
					   return outcome(a, ed->RemoveFeature(id, feature));
				   bool done = true;
				   if (a.Has("value"))
					   done = ed->SetFeatureValue(id, feature, String(a.Str("value")));
				   if (done && a.Has("segments"))
					   done = ed->SetFeatureSegments(id, feature, int(a.Int("segments")));
				   if (done && a.Has("suppressed"))
					   done = ed->SetFeatureSuppressed(id, feature, a.Bool("suppressed"));
				   return outcome(a, done);
			   });
	const auto settings = [] {
		return remote::Fields("settings", "mirror: axis (0 x, 1 y, 2 z), offset, weld. array: circular, count, weld, and for a line: relative (step counted in sizes of the shape), step [x, y, z]; for a circle: axis, center [x, y, z], angle. subdivide: levels (1 to 4), crease (degrees). bevel: size (m), round, segments, angle (degrees)");
	};
	api.Change("modifier.add", "Adds a non-destructive modifier to a group: the shape is recomputed from the original, which stays editable.", {entity(), remote::Text("kind", "Kind").OneOf({"mirror", "array", "subdivide", "bevel"}).Required(), settings()},
			   [ed, shape, detailed](const Args &a) -> Reply {
				   if (const auto problem = shape(a))
					   return *problem;
				   const EntityId id = ToId(a, "entity");
				   const auto added = ed->AddModifier(id, a.Str("kind"));
				   if (added == 0)
					   return Error{ErrorCode::Failed, std::string(ed->Status())};
				   if (a.Has("settings")) {
					   auto m = *std::ranges::find(ed->Doc().Find(id)->modifiers, added, &modeling::modifiers::Modifier::id);
					   modeling::ReadModifier(a.Node("settings"), m.data);
					   (void)ed->SetModifier(id, m, true);
				   }
				   Json out = detailed(a);
				   remote::Put(out, "modifier", added);
				   return out;
			   });
	api.Change("modifier.set", "Changes, moves, removes or applies a modifier (listed by entity.get in 'modifiers').",
			   {entity(), remote::Int("modifier", "Id of the modifier").Required(), settings(), remote::Flag("enabled", "Use it"), remote::Int("move", "-1: earlier in the stack, 1: later").Between(-1, 1), remote::Flag("remove", "Delete it; the original shape comes back").Default(false),
				remote::Flag("apply_all", "Make the result of the whole stack the shape of the group").Default(false)},
			   [ed, shape, outcome](const Args &a) -> Reply {
				   if (const auto problem = shape(a))
					   return *problem;
				   const EntityId id = ToId(a, "entity");
				   const auto modifier = modeling::modifiers::ModifierId(a.Int("modifier"));
				   const auto &stack = ed->Doc().Find(id)->modifiers;
				   const auto it = std::ranges::find(stack, modifier, &modeling::modifiers::Modifier::id);
				   if (it == stack.end())
					   return Missing("modifier", a.Int("modifier"));
				   if (a.Bool("apply_all"))
					   return outcome(a, ed->ApplyModifiers(id));
				   if (a.Bool("remove"))
					   return outcome(a, ed->RemoveModifier(id, modifier));
				   auto m = *it;
				   m.enabled = a.Bool("enabled", m.enabled);
				   if (a.Has("settings"))
					   modeling::ReadModifier(a.Node("settings"), m.data);
				   if (m != *it && !ed->SetModifier(id, m))
					   return outcome(a, false);
				   if (a.Int("move") != 0)
					   (void)ed->MoveModifier(id, modifier, int(a.Int("move"))); // déjà au bout de la pile : sans effet
				   return outcome(a, true);
			   });
	api.Change("entity.convert_to_mesh", "Turns a parametric body into free geometry (its features are lost), so that its faces can be edited one by one.", {entity()}, [ed, shape, outcome](const Args &a) -> Reply {
		if (const auto problem = shape(a))
			return *problem;
		if (ed->Doc().Find(ToId(a, "entity"))->bodyId == 0)
			return Error{ErrorCode::Refused, "this group is not a parametric body"};
		return outcome(a, ed->ConvertToMesh(ToId(a, "entity")));
	});

	// ── Faces ───────────────────────────────────────────────────────────
	const auto shell = [ed](const Args &a) -> std::optional<Error> {
		const EntityId id = ToId(a, "entity");
		const Entity *e = ed->Doc().Find(id);
		if (id != kRootId && !e)
			return Missing("entity", a.Int("entity"));
		if (e && ed->Doc().IsLocked(*e))
			return Error{ErrorCode::Refused, "this group is locked"};
		if (e && e->bodyId != 0)
			return Error{ErrorCode::Refused, "this group is a parametric body: its shape comes from its sketch"};
		return std::nullopt;
	};
	const auto owner = [] { return remote::Int("entity", "Id of the group; 0 is the loose geometry").AtLeast(0).Required(); };
	api.Change("face.push_pull", "Moves a flat face along its normal, creating the sides: positive to pull out, negative to push in. The ids of the faces can change: call face.list again.", {owner(), remote::Int("face", "Id given by face.list").AtLeast(0).Required(), remote::Number("distance", "Meters, along the own axes of the group").Between(-double(kFar), double(kFar)).Required()}, [ed, shell](const Args &a) -> Reply {
		if (const auto problem = shell(a))
			return *problem;
		const EntityId id = ToId(a, "entity");
		const auto face = modeling::FaceId(a.Int("face"));
		modeling::Model model = *ed->Doc().ModelOf(id);
		if (size_t(a.Int("face")) >= model.Faces().size() || !model.IsAlive(face))
			return Error{ErrorCode::NotFound, std::format("no face {}; see face.list", a.Int("face"))};
		const auto moved = modeling::PushPull(model, face, a.Float("distance"));
		if (!moved)
			return Error{ErrorCode::Failed, i18n::Localize(moved.Error())};
		ed->CloseAllGroups();
		ed->ClearSelection();
		ed->Checkpoint(kLabel);
		*ed->Doc().ModelOf(id) = std::move(model);
		ed->Doc().ModelOf(id)->Touch();
		(void)ed->Doc().RefreshModifiers();
		(void)ed->Doc().SyncInstances(id);
		ed->Doc().Touch();
		const modeling::Model &now = *ed->Doc().ModelOf(id);
		return Object({{"face", now.IsAlive(*moved) ? FaceJson(ed->Doc(), now, ed->Doc().TransformOf(id), *moved) : Value(nullptr).Node()}, {"face_count", now.FaceCount()}});
	});
	api.Change("face.paint", "Gives a material to some faces.", {owner(), remote::ArrayOf("faces", remote::Type::Int, "Ids given by face.list").Required(), remote::Anything("material", "Name or rank of the material").Required()}, [ed, shell](const Args &a) -> Reply {
		if (const auto problem = shell(a))
			return *problem;
		const auto material = FindMaterial(ed->Doc(), a.Node("material"));
		if (!material)
			return material.Error();
		const EntityId id = ToId(a, "entity");
		for (const Json &f : a.Items("faces"))
			if (f->AsInt() < 0 || f->AsInt() >= int64_t(ed->Doc().ModelOf(id)->Faces().size()) || !ed->Doc().ModelOf(id)->IsAlive(modeling::FaceId(f->AsInt())))
				return Error{ErrorCode::NotFound, std::format("no face {}; see face.list", f->AsInt())};
		ed->Checkpoint(kLabel);
		modeling::Model &model = *ed->Doc().ModelOf(id);
		for (const Json &f : a.Items("faces"))
			modeling::Paint(model, modeling::FaceId(f->AsInt()), *material);
		model.Touch();
		(void)ed->Doc().RefreshModifiers();
		(void)ed->Doc().SyncInstances(id);
		ed->Doc().Touch();
		return Object({{"painted", a.Items("faces").size()}});
	});

	// ── Matériaux, scripts, ambiance ────────────────────────────────────
	api.Change("material.set", "Creates a material, or changes the one that has this name.",
			   {remote::Text("name", "Name").Required(), remote::Text("color", "\"#rrggbb\" or a CSS color name"), remote::Text("kind", "Rendering").OneOf({"plastic", "metal", "glass", "emissive", "unlit", "checker", "pbr"}), remote::Number("roughness", "0 is smooth and shiny, 1 is matte").Between(0, 1), remote::Number("metallic", "PBR: 0 to 1").Between(0, 1),
				remote::Number("strength", "Emissive: light intensity").Between(0, 1000), remote::Text("preset", "Start from a ready-made material (then the other values apply)").OneOf(PresetIds()),
				remote::Text("pattern", "Procedural texture drawn with 'color' and 'accent'; \"none\" removes it").OneOf(PatternIds()), remote::Text("accent", "Second color of the pattern: mortar, grain, veins"), remote::Number("scale", "Meters covered by one repetition of the pattern or of the image").Between(0.001, 1000),
				remote::Number("bump", "Simulated relief of the pattern or of the image, in meters (0.01 for bricks); 0 for none").Between(-1, 1), remote::Text("image", "Image file repeated over the faces, relative to the document or absolute; empty for none"),
				remote::Number("opacity", "1 is opaque").Between(0, 1)},
			   [ed](const Args &a) -> Reply {
				   const std::string name = a.Str("name");
				   const auto &all = ed->Doc().Materials();
				   const auto it = std::ranges::find_if(all, [&](const modeling::Material &m) { return m.name == name; });
				   modeling::Material m = it == all.end() ? modeling::Material{.name = String(name), .color = {0.8f, 0.8f, 0.8f, 1.f}} : *it;
				   if (name.empty())
					   return Invalid("a material needs a name");
				   if (a.Has("preset")) {
					   const auto ids = PresetIds();
					   m = MaterialPresets()[size_t(std::ranges::find(ids, a.Str("preset")) - ids.begin())].second;
					   m.name = String(name);
				   }
				   for (const auto &[key, target] : {std::pair{"color", &m.color}, std::pair{"accent", &m.accent}})
					   if (a.Has(key)) {
						   const auto c = ReadColor(a.Str(key));
						   if (!c)
							   return c.Error();
						   const float alpha = target->a;
						   *target = *c;
						   if (c->a >= 1.f) // une couleur sans opacité ne rend pas un verre opaque
							   target->a = alpha;
					   }
				   if (a.Has("opacity"))
					   m.color.a = a.Float("opacity");
				   if (a.Has("pattern"))
					   m.pattern = generator::PatternFromName(a.Str("pattern"));
				   if (a.Has("image"))
					   m.image = String(a.Str("image"));
				   m.textureScale = a.Float("scale", m.textureScale);
				   m.bump = a.Float("bump", m.bump);
				   if (a.Has("kind"))
					   m.kind = modeling::MaterialKindFromName(a.Str("kind"));
				   m.roughness = a.Float("roughness", m.roughness);
				   m.metallic = a.Float("metallic", m.metallic);
				   m.strength = a.Float("strength", m.strength);
				   const bool fresh = it == all.end();
				   auto index = uint32_t(it - all.begin());
				   ed->Checkpoint(kLabel);
				   if (fresh)
					   index = ed->Doc().AddMaterial(m.name, m.color);
				   ed->Doc().SetMaterial(index, m);
				   Json out = Object({{"index", index}, {"name", name}, {"color", ColorText(m.color)}, {"kind", modeling::MaterialKindName(m.kind)}, {"scale", m.textureScale}, {"bump", m.bump}});
				   if (m.pattern) {
					   remote::Put(out, "pattern", generator::PatternName(*m.pattern));
					   remote::Put(out, "accent", ColorText(m.accent));
				   }
				   if (!m.image.IsEmpty())
					   remote::Put(out, "image", m.image);
				   return out;
			   });
	api.Read("script.get", "Source of the script of a group, or of the scene.", {remote::Int("entity", "Id of the group; 0 is the scene").AtLeast(0).Default(0)}, [ed](const Args &a) -> Reply {
		const Entity *e = ed->Doc().Find(ToId(a, "entity"));
		if (!e && a.Int("entity") != 0)
			return Missing("entity", a.Int("entity"));
		return Object({{"source", e ? e->behavior.script : ed->Doc().Game().script}, {"file", e ? e->behavior.scriptFile : ed->Doc().Game().scriptFile}});
	});
	api.Change("script.set", "Replaces the script of a group, or of the scene. Its errors appear in console.read when the game starts.", {remote::Int("entity", "Id of the group; 0 is the scene").AtLeast(0).Default(0), remote::Text("source", "Source code; empty for no script").Required()}, [ed](const Args &a) -> Reply {
		if (!ed->Doc().Find(ToId(a, "entity")) && a.Int("entity") != 0)
			return Missing("entity", a.Int("entity"));
		ed->Checkpoint(kLabel);
		Entity *e = ed->Doc().Find(ToId(a, "entity"));
		(e ? e->behavior.script : ed->Doc().Game().script) = a.Str("source");
		ed->Doc().Touch();
		return Object({{"entity", a.Int("entity")}, {"length", a.Str("source").size()}});
	});
	api.Change("environment.set", "Changes the sky and the light. What is not given is kept.",
			   {remote::Text("preset", "Ready-made mood").OneOf({"day", "sunset", "night", "mist"}), remote::Number("sun_hour", "Position of the sun, from 6 (east) to 18 (west)").Between(0, 24), remote::Number("sun_intensity", "Intensity of the sun").Between(0, 20), remote::Number("ambient", "Part of the sky in the light").Between(0, 5),
				remote::Number("fog_density", "0 for none").Between(0, 1), remote::Number("exposure", "Brightness of the picture").Between(0.05, 10)},
			   [ed](const Args &a) -> Reply {
				   ed->Checkpoint(kLabel);
				   EnvironmentSettings &env = ed->Doc().Environment();
				   static constexpr std::array<std::string_view, 4> kPresets = {"day", "sunset", "night", "mist"}; // ordre de `EnvironmentPresets`
				   if (a.Has("preset"))
					   env = EnvironmentPresets()[size_t(std::ranges::find(kPresets, a.Str("preset")) - kPresets.begin())].second;
				   env.sunHour = a.Float("sun_hour", env.sunHour);
				   env.sunIntensity = a.Float("sun_intensity", env.sunIntensity);
				   env.ambient = a.Float("ambient", env.ambient);
				   env.fogDensity = a.Float("fog_density", env.fogDensity);
				   env.exposure = a.Float("exposure", env.exposure);
				   ed->Doc().Touch();
				   return Object({{"sun_hour", env.sunHour}, {"sun_intensity", env.sunIntensity}, {"ambient", env.ambient}, {"fog_density", env.fogDensity}, {"exposure", env.exposure}});
			   });

	api.Change("render.set", "Changes the settings of the final picture, saved with the scene; render.image uses them. Returns them all.",
			   {remote::Int("width", "Pixels").Between(16, 8192), remote::Int("height", "Pixels").Between(16, 8192), remote::Text("engine", "raster: immediate, like the 3D view. pathtrace: slower, with indirect light, soft shadows and reflections").OneOf({"raster", "pathtrace"}),
				remote::Int("samples", "pathtrace: samples per pixel (64 for a draft, 500 and more for a clean picture)").Between(1, 65536), remote::Int("bounces", "pathtrace: bounces of light").Between(0, 32), remote::Int("supersampling", "raster: smoothing").Between(1, 4),
				remote::Flag("shadows", "raster: shadows of the sun"), remote::Flag("edges", "raster: draw the edges"), remote::Flag("transparent", "pathtrace: transparent background instead of the sky"), remote::Number("aperture", "pathtrace: radius of the lens in meters (depth of field), 0 for none").Between(0, 10)},
			   [ed](const Args &a) -> Reply {
				   RenderSettings r = ed->Doc().Render();
				   r.width = int(a.Int("width", r.width));
				   r.height = int(a.Int("height", r.height));
				   if (a.Has("engine"))
					   r.engine = a.Str("engine") == "pathtrace" ? RenderEngine::PathTrace : RenderEngine::Raster;
				   r.samples = int(a.Int("samples", r.samples));
				   r.bounces = int(a.Int("bounces", r.bounces));
				   r.supersampling = int(a.Int("supersampling", r.supersampling));
				   r.shadows = a.Bool("shadows", r.shadows);
				   r.edges = a.Bool("edges", r.edges);
				   r.transparent = a.Bool("transparent", r.transparent);
				   r.aperture = a.Float("aperture", r.aperture);
				   if (r != ed->Doc().Render()) {
					   ed->Checkpoint(kLabel);
					   ed->Doc().Render() = r;
					   ed->Doc().Touch();
				   }
				   return Object({{"width", r.width}, {"height", r.height}, {"engine", RenderEngineName(r.engine)}, {"samples", r.samples}, {"bounces", r.bounces}, {"supersampling", r.supersampling}, {"shadows", r.shadows}, {"edges", r.edges}, {"transparent", r.transparent}, {"aperture", r.aperture}});
			   });

	// ── Objets réutilisables ────────────────────────────────────────────
	api.Change("document.save_object", "Saves a group as a reusable object file (.object) with its geometry, materials and behavior, so that entity.import can insert it elsewhere (Resources panel, other scenes). Does not modify the scene.",
			   {entity(), remote::Text("path", "Absolute path of the .object file; the extension is added if missing").Required(),
				remote::Text("description", "Description stored in the object"), remote::Flag("overwrite", "Replace an existing file").Default(false)},
			   [ed](const Args &a) -> Reply {
				   const EntityId id = ToId(a, "entity");
				   if (!ed->Doc().Find(id))
					   return Missing("entity", a.Int("entity"));
				   std::filesystem::path path = a.Str("path");
				   if (!path.is_absolute())
					   return Error{ErrorCode::InvalidParams, std::format("'path' must be absolute: {}", path.string())};
				   if (path.extension().empty())
					   path += ".object";
				   if (path.extension() != ".object")
					   return Error{ErrorCode::InvalidParams, "an object file ends with .object"};
				   std::error_code ec;
				   if (std::filesystem::exists(path, ec) && !a.Bool("overwrite", false))
					   return Error{ErrorCode::Refused, std::format("file already exists (pass \"overwrite\": true): {}", path.string())};
				   if (path.has_parent_path()) {
					   std::filesystem::create_directories(path.parent_path(), ec);
					   if (ec)
						   return Error{ErrorCode::Failed, std::format("cannot create folder {}: {}", path.parent_path().string(), ec.message())};
				   }
				   const String description(a.Str("description"));
				   if (const Option<String> error = ed->Doc().SaveObject(id, path, description))
					   return Error{ErrorCode::Failed, i18n::Localize(*error)};
				   return Object({{"path", path.string()}, {"bytes", static_cast<int64_t>(std::filesystem::file_size(path, ec))},
								  {"entity", int64_t(id)}, {"name", std::string(ed->Doc().Find(id)->name)}});
			   });

	// ── Historique ──────────────────────────────────────────────────────
	for (const bool undo : {true, false})
		api.Change(undo ? "document.undo" : "document.redo", undo ? "Undoes the last changes, whoever made them." : "Redoes undone changes.", {remote::Int("count", "Number of steps").Between(1, 64).Default(1)}, [ed, undo](const Args &a) -> Reply {
			int64_t done = 0;
			while (done < a.Int("count") && (undo ? ed->Undo() : ed->Redo()))
				++done;
			return Object({{undo ? "undone" : "redone", done}, {"can_undo", ed->Undos().CanUndo()}, {"can_redo", ed->Undos().CanRedo()}});
		});
}

} // namespace sandbox
