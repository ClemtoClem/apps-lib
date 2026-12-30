#include "sandbox/document/document.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

#include <dataio/documents/json.hpp>

#include "sandbox/document/scene_tree.hpp"
#include "sandbox/modeling/bevel.hpp"
#include "sandbox/modeling/io.hpp"
#include "sandbox/modeling/operations.hpp"
#include "sandbox/modeling/sketch/extrude.hpp"
#include "sandbox/modeling/sketch/profile.hpp"
#include "sandbox/modeling/sketch/revolve.hpp"

namespace sandbox {

namespace {

/// Révisions uniques pour tout le programme : un document restauré (annulation) n'a jamais la
/// même révision qu'un état déjà affiché.
uint64_t NextRevision() {
	static std::atomic<uint64_t> counter{1};
	return ++counter;
}

constexpr std::string_view kFormat = "sandbox.scene"; ///< fichiers `.scene` (« sandbox.document » encore lu)
constexpr int kVersion = 2; ///< v2 : unités d'affichage et esquisses paramétriques (v1 encore lue)

dataio::NodePtr Vec3Json(const math::FVector3 &v) {
	dataio::NodePtr a = dataio::Node::MakeArray();
	a->Push(dataio::Node::MakeFloat(v.x));
	a->Push(dataio::Node::MakeFloat(v.y));
	a->Push(dataio::Node::MakeFloat(v.z));
	return a;
}

math::FVector3 JsonVec3(const dataio::NodePtr &j, math::FVector3 fallback = {}) {
	return j->IsArray() && j->Size() == 3 ? math::FVector3{(*j)[0]->AsFloat(), (*j)[1]->AsFloat(), (*j)[2]->AsFloat()} : fallback;
}

dataio::NodePtr MatrixJson(const math::FMatrix4 &m) {
	dataio::NodePtr a = dataio::Node::MakeArray();
	for (int i = 0; i < 16; ++i)
		a->Push(dataio::Node::MakeFloat(m.Data()[i]));
	return a;
}

math::FMatrix4 JsonMatrix(const dataio::NodePtr &j) {
	math::FMatrix4 m = math::FMatrix4::Identity();
	if (j->IsArray() && j->Size() == 16)
		for (int i = 0; i < 16; ++i)
			(&m.m[0][0])[i] = (*j)[size_t(i)]->AsFloat();
	return m;
}

/// Modèle d'un document, sans sa palette : celle du document, commune à tous ses modèles, est
/// écrite une seule fois (la recopier dans chaque groupe multipliait la taille des scènes).
/// Directement en nœuds JSON (pas d'aller-retour par le texte).
dataio::NodePtr ModelJson(const modeling::Model &model) {
	dataio::NodePtr node = modeling::ToJson(model);
	if (node)
		node->Remove("materials");
	return node;
}

/// Modèle d'un document ; `palette` : celle du document (fichiers récents, sans palette par
/// modèle) — un fichier ancien qui porte la sienne reste lu tel quel.
Result<modeling::Model, String> JsonModel(const dataio::NodePtr &j, const std::vector<modeling::Material> &palette) {
	if (j->IsNone())
		return Ok(modeling::Model{});
	return modeling::FromJson(j, &palette);
}

constexpr std::string_view kBodyNames[] = {"solid", "dynamic", "ghost"};
constexpr std::string_view kTriggerNames[] = {"start", "touch", "use", "script"};
constexpr std::string_view kLightNames[] = {"point", "spot"};

dataio::NodePtr ColorJson(const modeling::Color &c) {
	dataio::NodePtr a = dataio::Node::MakeArray();
	a->Push(dataio::Node::MakeFloat(c.r));
	a->Push(dataio::Node::MakeFloat(c.g));
	a->Push(dataio::Node::MakeFloat(c.b));
	return a;
}

modeling::Color JsonColor(const dataio::NodePtr &j, const modeling::Color &fallback) {
	return j->IsArray() && j->Size() >= 3 ? modeling::Color{(*j)[0]->AsFloat(), (*j)[1]->AsFloat(), (*j)[2]->AsFloat(), 1.f} : fallback;
}

template <typename E, size_t N> E EnumFrom(std::string_view name, const std::string_view (&names)[N], E fallback) {
	for (size_t i = 0; i < N; ++i)
		if (names[i] == name)
			return E(i);
	return fallback;
}

dataio::NodePtr ParamsJson(const ScriptParams &params) {
	dataio::NodePtr o = dataio::Node::MakeObject();
	for (const ScriptParam &p : params)
		std::visit(
			[&](const auto &v) {
				using V = std::decay_t<decltype(v)>;
				if constexpr (std::is_same_v<V, String>)
					o->Set(std::string(p.name), dataio::Node::MakeString(std::string(v)));
				else if constexpr (std::is_same_v<V, bool>)
					o->Set(std::string(p.name), dataio::Node::MakeBool(v));
				else
					o->Set(std::string(p.name), dataio::Node::MakeFloat(v));
			},
			p.value);
	return o;
}

ScriptParams JsonParams(const dataio::NodePtr &j) {
	ScriptParams out;
	if (!j->IsObject())
		return out;
	for (const auto &[name, v] : j->AsObject()) {
		if (v->IsBool())
			out.push_back({String(name), bool(v->AsBool())});
		else if (v->IsNumber())
			out.push_back({String(name), v->AsNumber()});
		else if (v->IsString())
			out.push_back({String(name), String(v->AsString())});
	}
	return out;
}

dataio::NodePtr BehaviorJson(const Behavior &b) {
	dataio::NodePtr o = dataio::Node::MakeObject();
	o->Set("body", dataio::Node::MakeString(kBodyNames[size_t(b.body)]));
	o->Set("mass", dataio::Node::MakeFloat(b.mass));
	o->Set("bounce", dataio::Node::MakeFloat(b.bounce));
	o->Set("friction", dataio::Node::MakeFloat(b.friction));
	if (!b.sound.IsEmpty()) {
		o->Set("sound", dataio::Node::MakeString(std::string(b.sound)));
		o->Set("volume", dataio::Node::MakeFloat(b.volume));
		o->Set("loop", dataio::Node::MakeBool(b.loop));
		o->Set("spatial", dataio::Node::MakeBool(b.spatial));
		o->Set("soundTrigger", dataio::Node::MakeString(kTriggerNames[size_t(b.soundTrigger)]));
	}
	if (b.light) {
		dataio::NodePtr c = dataio::Node::MakeArray();
		c->Push(dataio::Node::MakeFloat(b.lightColor.r));
		c->Push(dataio::Node::MakeFloat(b.lightColor.g));
		c->Push(dataio::Node::MakeFloat(b.lightColor.b));
		o->Set("light", dataio::Node::MakeBool(true));
		o->Set("lightColor", std::move(c));
		o->Set("lightIntensity", dataio::Node::MakeFloat(b.lightIntensity));
		o->Set("lightRange", dataio::Node::MakeFloat(b.lightRange));
		if (b.lightKind == LightKind::Spot) {
			o->Set("lightKind", dataio::Node::MakeString(std::string(kLightNames[size_t(b.lightKind)])));
			o->Set("spotAngle", dataio::Node::MakeFloat(b.spotAngle));
			o->Set("penumbra", dataio::Node::MakeFloat(b.penumbra));
		}
	}
	if (!b.triggerEvent.IsEmpty())
		o->Set("triggerEvent", dataio::Node::MakeString(std::string(b.triggerEvent)));
	if (b.triggerOnce)
		o->Set("triggerOnce", dataio::Node::MakeBool(true));
	if (b.destructible) {
		o->Set("destructible", dataio::Node::MakeBool(true));
		o->Set("breakSpeed", dataio::Node::MakeFloat(b.breakSpeed));
	}
	if (b.particles) {
		o->Set("particles", dataio::Node::MakeBool(true));
		o->Set("particleRate", dataio::Node::MakeFloat(b.particleRate));
		o->Set("particleSpeed", dataio::Node::MakeFloat(b.particleSpeed));
		o->Set("particleSpread", dataio::Node::MakeFloat(b.particleSpread));
		o->Set("particleLife", dataio::Node::MakeFloat(b.particleLife));
		o->Set("particleSize", dataio::Node::MakeFloat(b.particleSize));
		dataio::NodePtr pc = dataio::Node::MakeArray();
		pc->Push(dataio::Node::MakeFloat(b.particleColor.r));
		pc->Push(dataio::Node::MakeFloat(b.particleColor.g));
		pc->Push(dataio::Node::MakeFloat(b.particleColor.b));
		o->Set("particleColor", std::move(pc));
	}
	if (!b.params.empty())
		o->Set("params", ParamsJson(b.params));
	if (!b.scriptFile.IsEmpty())
		o->Set("scriptFile", dataio::Node::MakeString(std::string(b.scriptFile))); // contenu dans son fichier
	else if (!b.script.IsEmpty())
		o->Set("script", dataio::Node::MakeString(std::string(b.script)));
	return o;
}

Behavior JsonBehavior(const dataio::NodePtr &j) {
	Behavior b;
	if (!j->IsObject())
		return b;
	b.body = EnumFrom((*j)["body"]->AsString(), kBodyNames, BodyKind::Solid);
	b.mass = (*j)["mass"]->AsFloat(b.mass);
	b.bounce = (*j)["bounce"]->AsFloat(b.bounce);
	b.friction = (*j)["friction"]->AsFloat(b.friction);
	b.sound = String((*j)["sound"]->AsString());
	b.volume = (*j)["volume"]->AsFloat(b.volume);
	b.loop = (*j)["loop"]->AsBool(b.loop);
	b.spatial = (*j)["spatial"]->AsBool(b.spatial);
	b.soundTrigger = EnumFrom((*j)["soundTrigger"]->AsString(), kTriggerNames, SoundTrigger::Start);
	b.light = (*j)["light"]->AsBool(false);
	if (const dataio::NodePtr c = (*j)["lightColor"]; c->IsArray() && c->Size() == 3)
		b.lightColor = {(*c)[0]->AsFloat(), (*c)[1]->AsFloat(), (*c)[2]->AsFloat(), 1.f};
	b.lightIntensity = (*j)["lightIntensity"]->AsFloat(b.lightIntensity);
	b.lightRange = (*j)["lightRange"]->AsFloat(b.lightRange);
	b.lightKind = EnumFrom((*j)["lightKind"]->AsString(), kLightNames, LightKind::Point);
	b.spotAngle = (*j)["spotAngle"]->AsFloat(b.spotAngle);
	b.penumbra = (*j)["penumbra"]->AsFloat(b.penumbra);
	b.script = String((*j)["script"]->AsString());
	b.scriptFile = String((*j)["scriptFile"]->AsString());
	b.triggerEvent = String((*j)["triggerEvent"]->AsString());
	b.triggerOnce = (*j)["triggerOnce"]->AsBool(false);
	b.destructible = (*j)["destructible"]->AsBool(false);
	b.breakSpeed = (*j)["breakSpeed"]->AsFloat(8.f);
	b.particles = (*j)["particles"]->AsBool(false);
	b.particleRate = (*j)["particleRate"]->AsFloat(12.f);
	b.particleSpeed = (*j)["particleSpeed"]->AsFloat(1.6f);
	b.particleSpread = (*j)["particleSpread"]->AsFloat(0.45f);
	b.particleLife = (*j)["particleLife"]->AsFloat(1.2f);
	b.particleSize = (*j)["particleSize"]->AsFloat(0.08f);
	if (const dataio::NodePtr c = (*j)["particleColor"]; c->IsArray() && c->Size() == 3)
		b.particleColor = {(*c)[0]->AsFloat(), (*c)[1]->AsFloat(), (*c)[2]->AsFloat(), 1.f};
	b.params = JsonParams((*j)["params"]);
	return b;
}

math::FAABB Empty() { return {{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}}; }

void Grow(math::FAABB &box, const math::FVector3 &p) {
	box.min = math::Min(box.min, p);
	box.max = math::Max(box.max, p);
}

} // namespace

Document::Document() : m_revision(NextRevision()) {
	m_tags.push_back({DefaultName("sandbox.name.untagged", "Sans balise"), true});
	// Palette de départ : couleurs franches et matières courantes.
	static constexpr struct {
		const char *key, *name; ///< clé du nom, et nom sans traductions chargées
		modeling::Color color;
	} kPalette[] = {
		{"sandbox.name.off.white", "Blanc cassé", {0.93f, 0.92f, 0.88f, 1.f}}, {"sandbox.name.brick", "Brique", {0.66f, 0.30f, 0.22f, 1.f}},	{"sandbox.name.light.wood", "Bois clair", {0.78f, 0.62f, 0.42f, 1.f}},
		{"sandbox.name.slate", "Ardoise", {0.30f, 0.33f, 0.38f, 1.f}},	 {"sandbox.name.concrete", "Béton", {0.62f, 0.62f, 0.60f, 1.f}},		{"sandbox.name.grass", "Herbe", {0.36f, 0.56f, 0.28f, 1.f}},
		{"sandbox.name.water", "Eau", {0.25f, 0.52f, 0.78f, 1.f}},		 {"sandbox.name.glass", "Verre", {0.70f, 0.86f, 0.95f, 0.45f}},	{"sandbox.name.copper", "Cuivre", {0.78f, 0.47f, 0.30f, 1.f}},
		{"sandbox.name.yellow", "Jaune", {0.95f, 0.80f, 0.25f, 1.f}},		 {"sandbox.name.red", "Rouge", {0.85f, 0.22f, 0.22f, 1.f}},		{"sandbox.name.blue", "Bleu", {0.22f, 0.42f, 0.85f, 1.f}},
	};
	for (const auto &p : kPalette)
		m_materials.push_back({DefaultName(p.key, p.name), p.color, 1.f});
	SyncMaterials();
}

void Document::Touch() noexcept { m_revision = NextRevision(); }

Entity *Document::Find(EntityId id) noexcept {
	if (id == kRootId) // la géométrie libre n'est pas un groupe (parent des groupes de premier niveau)
		return nullptr;
	// Cache : vérifié (rang valide et même id) avant usage — jamais de résultat faux.
	if (const auto it = m_findIndex.find(id); it != m_findIndex.end() && it->second < m_entities.size() && m_entities[it->second].id == id)
		return &m_entities[it->second];
	const auto found = std::ranges::find(m_entities, id, &Entity::id);
	if (found == m_entities.end())
		return nullptr; // absent : pas de reconstruction (un vrai échec reste O(n), sans plus)
	// Présent mais hors du cache : le vecteur a changé (ajout, suppression, tri) → reconstruction.
	m_findIndex.clear();
	m_findIndex.reserve(m_entities.size());
	for (uint32_t i = 0; i < uint32_t(m_entities.size()); ++i)
		m_findIndex.emplace(m_entities[i].id, i);
	return &*found;
}

const Entity *Document::Find(EntityId id) const noexcept { return const_cast<Document *>(this)->Find(id); }

modeling::Model *Document::ModelOf(EntityId id) noexcept {
	if (id == kRootId)
		return &m_root;
	Entity *e = Find(id);
	return e ? &e->Source() : nullptr;
}

math::FMatrix4 Document::TransformOf(EntityId id) const noexcept {
	const Entity *e = id == kRootId ? nullptr : Find(id);
	return e ? e->transform : math::FMatrix4::Identity();
}

Entity &Document::AddEntity(String name, modeling::Model model, const math::FMatrix4 &transform) {
	Entity e;
	e.id = m_nextId++;
	e.name = name.IsEmpty() ? UniqueName(DefaultName("sandbox.group.2", "Groupe")) : std::move(name);
	e.model = std::move(model);
	e.model.Materials() = m_materials;
	e.transform = transform;
	m_entities.push_back(std::move(e));
	Touch();
	return m_entities.back();
}

bool Document::RemoveEntity(EntityId id) {
	if (!Find(id))
		return false;
	std::vector<EntityId> gone = Descendants(id); // le groupe part avec ses descendants
	gone.push_back(id);
	std::vector<BodyId> bodyCandidates;
	for (const EntityId goneId : gone)
		if (const Entity *e = Find(goneId); e && e->bodyId != 0)
			bodyCandidates.push_back(e->bodyId);
	std::erase_if(m_entities, [&](const Entity &e) { return std::ranges::find(gone, e.id) != gone.end(); });
	for (const BodyId bodyId : bodyCandidates)
		if (std::ranges::none_of(m_entities, [&](const Entity &e) { return e.bodyId == bodyId; }))
			(void)RemoveBody(bodyId);
	Touch();
	return true;
}

std::vector<EntityId> Document::Children(EntityId parent) const {
	std::vector<EntityId> out;
	for (const Entity &e : m_entities)
		if (e.parent == parent)
			out.push_back(e.id);
	return out;
}

std::vector<EntityId> Document::Descendants(EntityId id) const {
	std::vector<EntityId> out;
	for (const EntityId child : Children(id)) {
		out.push_back(child);
		const std::vector<EntityId> below = Descendants(child);
		out.insert(out.end(), below.begin(), below.end());
	}
	return out;
}

bool Document::IsAncestor(EntityId ancestor, EntityId id) const noexcept {
	if (ancestor == 0)
		return id != 0;
	int guard = 0;
	for (const Entity *e = Find(id); e && e->parent != 0 && guard < 1024; e = Find(e->parent), ++guard)
		if (e->parent == ancestor)
			return true;
	return false;
}

EntityId Document::TopUnder(EntityId id, EntityId context) const noexcept {
	int guard = 0;
	for (const Entity *e = Find(id); e && guard < 1024; e = Find(e->parent), ++guard)
		if (e->parent == context)
			return e->id;
	return 0;
}

bool Document::Reparent(EntityId id, EntityId parent) {
	Entity *e = Find(id);
	if (!e || id == parent || (parent != 0 && (!Find(parent) || IsAncestor(id, parent))))
		return false; // un groupe ne peut pas devenir enfant de lui-même ou de son descendant
	e->parent = parent;
	Touch();
	return true;
}

void Document::SetTransform(EntityId id, const math::FMatrix4 &world) {
	Entity *e = Find(id);
	if (!e)
		return;
	const math::FMatrix4 delta = world * e->transform.Inverse();
	e->transform = world;
	for (const EntityId d : Descendants(id))
		if (Entity *child = Find(d))
			child->transform = delta * child->transform;
	Touch();
}

EntityId Document::GroupEntities(std::span<const EntityId> ids, String name) {
	std::vector<EntityId> members;
	math::FAABB box = Empty();
	for (const EntityId id : ids)
		if (const Entity *e = Find(id); e && std::ranges::none_of(ids, [&](EntityId other) { return other != id && IsAncestor(other, id); })) {
			members.push_back(id); // un descendant d'un groupe choisi suit déjà son ancêtre
			const math::FAABB b = WorldBounds(*e);
			if (b.min.x <= b.max.x) {
				Grow(box, b.min);
				Grow(box, b.max);
			}
		}
	if (members.empty())
		return 0;
	// Parent commun conservé ; sinon le nouveau groupe est à la racine.
	EntityId parent = Find(members.front())->parent;
	for (const EntityId id : members)
		if (Find(id)->parent != parent)
			parent = 0;
	const math::FVector3 origin = box.min.x <= box.max.x ? math::FVector3{(box.min.x + box.max.x) * 0.5f, box.min.y, (box.min.z + box.max.z) * 0.5f}
														 : math::FVector3{};
	Entity &group = AddEntity(name.IsEmpty() ? UniqueName(DefaultName("sandbox.group.2", "Groupe")) : std::move(name), modeling::Model{}, math::FMatrix4::Translation(origin));
	group.parent = parent;
	const EntityId gid = group.id;
	for (const EntityId id : members)
		(void)Reparent(id, gid);
	return gid;
}

bool Document::IsLocked(const Entity &e) const noexcept {
	int guard = 0;
	for (const Entity *x = &e; x && guard < 1024; x = Find(x->parent), ++guard)
		if (x->locked)
			return true;
	return false;
}

EntityId Document::MakeGroup(const modeling::Selection &selection, String name) {
	if (selection.IsEmpty())
		return 0;
	SyncMaterials();
	modeling::Model group = modeling::ExtractFaces(m_root, selection.faces);
	for (modeling::EdgeId e : selection.edges) // arêtes libres sélectionnées (non bordées par une face prise)
		if (m_root.IsEdgeAlive(e))
			(void)group.AddEdge(m_root.Position(m_root.Edges()[e].a), m_root.Position(m_root.Edges()[e].b));
	if (group.IsEmpty())
		return 0;
	// Origine du groupe : coin bas de sa boîte, pour qu'il tourne et s'échelonne autour de lui.
	const math::FAABB box = group.Bounds();
	const math::FVector3 origin{box.min.x, box.min.y, box.min.z};
	group.Transform(math::FMatrix4::Translation(-origin));
	// Les arêtes de bord des faces emportées partent avec elles, sauf si une face restante s'y appuie.
	std::vector<modeling::EdgeId> borders;
	for (modeling::FaceId f : selection.faces)
		if (m_root.IsAlive(f))
			for (modeling::EdgeId e : m_root.EdgesOfFace(f))
				borders.push_back(e);
	modeling::Erase(m_root, selection.edges, selection.faces);
	for (modeling::EdgeId e : borders)
		if (m_root.IsEdgeAlive(e) && m_root.FacesOfEdge(e).empty())
			m_root.RemoveEdge(e);
	m_root.RemoveOrphanVertices();
	return AddEntity(std::move(name), std::move(group), math::FMatrix4::Translation(origin)).id;
}

bool Document::Explode(EntityId id) {
	Entity *e = Find(id);
	if (!e)
		return false;
	SyncMaterials();
	// Géométrie : dans le modèle du parent (repère local), sinon dans la géométrie libre ;
	// les enfants passent au parent.
	const EntityId parent = e->parent;
	if (Entity *p = Find(parent))
		(void)p->Source().Append(e->model, p->transform.Inverse() * e->transform);
	else
		(void)m_root.Append(e->model, e->transform);
	for (const EntityId child : Children(id))
		Find(child)->parent = parent;
	const bool removed = RemoveEntity(id);
	(void)RefreshModifiers();
	return removed;
}

EntityId Document::Duplicate(EntityId id, const math::FVector3 &offset) {
	const Entity *e = Find(id);
	if (!e)
		return 0;
	Entity copy = *e; // `e` peut être invalidé par l'ajout
	const std::vector<EntityId> children = Children(id);
	Entity &added = AddEntity(UniqueName(std::string_view(copy.name)), std::move(copy.model), math::FMatrix4::Translation(offset) * copy.transform);
	added.tag = copy.tag;
	added.behavior = copy.behavior;
	added.component = copy.component; // copie d'une instance : nouvelle instance du composant
	added.parent = copy.parent;
	added.type = copy.type;
	added.lodDistance = copy.lodDistance;
	added.modifiers = std::move(copy.modifiers);
	added.base = std::move(copy.base);
	added.evaluatedRevision = copy.evaluatedRevision;
	added.modifierErrors = std::move(copy.modifierErrors);
	const EntityId newId = added.id;
	for (const EntityId child : children) // sous-arbre copié, mêmes noms
		if (const EntityId c = Duplicate(child, offset)) {
			Find(c)->parent = newId;
			Find(c)->name = Find(child)->name;
		}
	return newId;
}

ComponentId Document::MakeComponent(EntityId id) {
	Entity *e = Find(id);
	if (!e)
		return 0;
	if (e->component)
		return e->component;
	ComponentId next = 1;
	for (const ComponentDef &c : m_components)
		next = std::max(next, c.id + 1);
	m_components.push_back({next, e->name});
	e->component = next;
	Touch();
	return next;
}

bool Document::MakeUnique(EntityId id) {
	Entity *e = Find(id);
	if (!e || !e->component)
		return false;
	const ComponentId was = e->component;
	e->component = 0;
	if (InstanceCount(was) == 0) // plus d'instance : définition retirée
		std::erase_if(m_components, [was](const ComponentDef &c) { return c.id == was; });
	Touch();
	return true;
}

const ComponentDef *Document::FindComponent(ComponentId id) const noexcept {
	const auto it = std::ranges::find(m_components, id, &ComponentDef::id);
	return it == m_components.end() ? nullptr : &*it;
}

size_t Document::InstanceCount(ComponentId id) const noexcept {
	return id == 0 ? 0 : size_t(std::ranges::count(m_entities, id, &Entity::component));
}

bool Document::SyncInstances(EntityId source) {
	const Entity *src = Find(source);
	if (!src || !src->component)
		return false;
	bool changed = false;
	for (Entity &e : m_entities)
		if (e.component == src->component && e.id != source) {
			e.Source() = src->Source();
			if (!e.modifiers.empty())
				Evaluate(e);
			changed = true;
		}
	if (changed)
		Touch(); // nouvelle révision : les maillages des instances sont reconstruits
	return changed;
}

math::FAABB Document::WorldBounds(const Entity &e) const {
	math::FAABB box = Empty();
	const math::FAABB local = e.model.Bounds();
	if (local.min.x > local.max.x)
		return box;
	for (int i = 0; i < 8; ++i)
		Grow(box, e.transform.TransformPoint({i & 1 ? local.max.x : local.min.x, i & 2 ? local.max.y : local.min.y, i & 4 ? local.max.z : local.min.z}));
	return box;
}

math::FAABB Document::Bounds() const {
	math::FAABB box = Empty();
	if (const math::FAABB r = m_root.Bounds(); r.min.x <= r.max.x) {
		Grow(box, r.min);
		Grow(box, r.max);
	}
	for (const Entity &e : m_entities)
		if (IsVisible(e))
			if (const math::FAABB b = WorldBounds(e); b.min.x <= b.max.x) {
				Grow(box, b.min);
				Grow(box, b.max);
			}
	return box;
}

String Document::UniqueName(std::string_view base) const {
	// « Groupe 2 » → base « Groupe ».
	std::string stem(base);
	if (const size_t space = stem.rfind(' '); space != std::string::npos && stem.find_first_not_of("0123456789", space + 1) == std::string::npos)
		stem.resize(space);
	for (int n = 1;; ++n) {
		String candidate = n == 1 ? String(stem) : String::Format("{} {}", stem, n);
		if (std::ranges::none_of(m_entities, [&](const Entity &e) { return e.name == candidate; }))
			return candidate;
	}
}

uint32_t Document::AddMaterial(String name, modeling::Color color) {
	m_materials.push_back({std::move(name), color, 1.f});
	SyncMaterials();
	Touch();
	return uint32_t(m_materials.size() - 1);
}

void Document::SetMaterial(uint32_t index, const modeling::Material &material) {
	if (index >= m_materials.size())
		return;
	m_materials[index] = material;
	SyncMaterials();
	Touch();
}

void Document::SetMaterialColor(uint32_t index, modeling::Color color) {
	if (index >= m_materials.size())
		return;
	m_materials[index].color = color;
	SyncMaterials();
	Touch();
}

void Document::SyncMaterials() {
	m_root.Materials() = m_materials;
	for (Entity &e : m_entities) {
		e.model.Materials() = m_materials;
		if (!e.modifiers.empty())
			e.base.Materials() = m_materials;
	}
}

void Document::Evaluate(Entity &e) {
	modeling::modifiers::Evaluation result = modeling::modifiers::Evaluate(e.base, e.modifiers);
	e.model = std::move(result.model);
	e.model.Materials() = m_materials;
	e.modifierErrors = std::move(result.errors);
	e.evaluatedRevision = e.base.Revision();
}

bool Document::SetModifiers(EntityId id, modeling::modifiers::Stack stack) {
	Entity *e = Find(id);
	if (!e)
		return false;
	if (e->modifiers.empty())
		e->base = e->model;
	e->modifiers = std::move(stack);
	if (e->modifiers.empty()) { // pile vidée : la géométrie de base réapparaît, intacte
		e->model = std::move(e->base);
		e->base = {};
		e->modifierErrors.clear();
	} else {
		Evaluate(*e);
	}
	Touch();
	return true;
}

bool Document::ApplyModifiers(EntityId id) {
	Entity *e = Find(id);
	if (!e || e->modifiers.empty())
		return false;
	(void)DetachBody(id);
	e->modifiers.clear();
	e->modifierErrors.clear();
	e->base = {};
	Touch();
	return true;
}

bool Document::RefreshModifiers() {
	bool changed = false;
	for (Entity &e : m_entities)
		if (!e.modifiers.empty() && e.base.Revision() != e.evaluatedRevision) {
			Evaluate(e);
			changed = true;
		}
	if (changed)
		Touch();
	return changed;
}

bool Document::DetachBody(EntityId id) {
	Entity *e = Find(id);
	if (!e || e->bodyId == 0)
		return false;
	const BodyId body = e->bodyId;
	e->bodyId = 0;
	for (modeling::Face &f : e->Source().Faces())
		f.tag = 0; // géométrie libre : les noms de la timeline n'ont plus de sens
	if (std::ranges::none_of(m_entities, [&](const Entity &o) { return o.bodyId == body; }))
		(void)RemoveBody(body);
	Touch();
	return true;
}

bool Document::IsVisible(const Entity &e) const noexcept {
	int guard = 0;
	for (const Entity *x = &e; x && guard < 1024; x = Find(x->parent), ++guard) // un parent masqué masque ses descendants
		if (!x->visible || (x->tag < m_tags.size() && !m_tags[x->tag].visible))
			return false;
	return true;
}

SketchEntry *Document::FindSketch(SketchId id) noexcept {
	for (SketchEntry &entry : m_sketches)
		if (entry.id == id)
			return &entry;
	return nullptr;
}

const SketchEntry *Document::FindSketch(SketchId id) const noexcept {
	for (const SketchEntry &entry : m_sketches)
		if (entry.id == id)
			return &entry;
	return nullptr;
}

SketchEntry &Document::AddSketch(String name, modeling::sketch::PlaneFrame plane) {
	if (name.IsEmpty())
		name = DefaultName("sandbox.name.sketch", "Esquisse {}", m_sketches.size() + 1);
	SketchEntry entry;
	entry.id = m_nextSketchId++;
	entry.name = std::move(name);
	entry.plane = plane;
	entry.parameters = modeling::parametric::ParameterTable(m_units);
	m_sketches.push_back(std::move(entry));
	Touch();
	return m_sketches.back();
}

bool Document::RemoveSketch(SketchId id) {
	const auto it = std::ranges::find(m_sketches, id, &SketchEntry::id);
	if (it == m_sketches.end())
		return false;
	m_sketches.erase(it);
	Touch();
	return true;
}

modeling::features::Body *Document::FindBody(BodyId id) noexcept {
	for (modeling::features::Body &body : m_bodies)
		if (body.id == id)
			return &body;
	return nullptr;
}

const modeling::features::Body *Document::FindBody(BodyId id) const noexcept {
	for (const modeling::features::Body &body : m_bodies)
		if (body.id == id)
			return &body;
	return nullptr;
}

modeling::features::Body &Document::AddBody(String name) {
	if (name.IsEmpty())
		name = DefaultName("sandbox.name.body", "Corps {}", m_bodies.size() + 1);
	modeling::features::Body body;
	body.id = m_nextBodyId++;
	body.name = std::move(name);
	m_bodies.push_back(std::move(body));
	Touch();
	return m_bodies.back();
}

bool Document::RemoveBody(BodyId id) {
	const auto it = std::ranges::find(m_bodies, id, &modeling::features::Body::id);
	if (it == m_bodies.end())
		return false;
	for (Entity &entity : m_entities)
		if (entity.bodyId == id)
			entity.bodyId = 0;
	m_bodies.erase(it);
	Touch();
	return true;
}

namespace {

/// Matériaux des faces nommées de `model`, triés par nom, ajoutés à `paint` (les faces absentes du
/// modèle, feature désactivée par exemple, gardent leur couleur).
void CapturePaint(const modeling::Model &model, std::vector<std::pair<uint64_t, uint32_t>> &paint) {
	std::vector<std::pair<uint64_t, uint32_t>> seen;
	for (const modeling::Face &f : model.Faces())
		if (f.alive && f.tag != 0)
			seen.emplace_back(f.tag, f.material);
	std::ranges::sort(seen);
	std::erase_if(paint, [&](const auto &p) {
		const auto it = std::ranges::lower_bound(seen, p.first, {}, &std::pair<uint64_t, uint32_t>::first);
		return it != seen.end() && it->first == p.first;
	});
	for (const auto &p : seen)
		if (p.second != modeling::INVALID_ID && (paint.empty() || paint.back().first != p.first))
			paint.push_back(p);
	std::ranges::sort(paint);
}

} // namespace

Option<String> Document::SolveSketch(SketchId id) {
	SketchEntry *entry = FindSketch(id);
	if (!entry)
		return Some(Phrase("sandbox.msg.sketch.not.found", id));
	if (Option<String> error = modeling::sketch::SyncDrivingValues(entry->sketch, entry->parameters))
		return error;
	const modeling::sketch::SketchSolver solver;
	const modeling::sketch::SolveReport report = solver.Solve(entry->sketch);
	if (!report.ok)
		return Some(report.message.IsEmpty() ? Phrase("sandbox.msg.incompatible.constraints") : report.message);
	return NONE;
}

Option<String> Document::RebuildBody(BodyId id, size_t fromFeature) {
	modeling::features::Body *body = FindBody(id);
	if (!body)
		return Some(Phrase("sandbox.msg.body.not.found", id));
	body->error.clear();
	Option<String> failure = NONE;
	// Peinture posée depuis la dernière reconstruction, retenue par nom de face.
	for (const Entity &entity : m_entities)
		if (entity.bodyId == id)
			CapturePaint(entity.Source(), body->paint);
	const size_t featureCount = body->timeline.size();
	if (body->cache.size() > featureCount)
		body->cache.resize(featureCount);
	// On ne peut repartir que d'un préfixe déjà en cache ; les features précédant `fromFeature`
	// (si elles sont valides) ne sont pas réévaluées.
	const size_t start = std::min(fromFeature, body->cache.size());
	body->cache.resize(start);

	for (size_t i = start; i < featureCount; ++i) {
		const modeling::features::Feature &feature = body->timeline[i];
		if (feature.suppressed) {
			body->cache.push_back(body->cache.empty() ? modeling::Model{} : body->cache.back());
			continue;
		}
		const auto combine = [&](modeling::Model tool, modeling::features::FeatureMode mode) -> Option<String> {
			const bool emptyBase = body->cache.empty() || body->cache.back().FaceCount() == 0;
			switch (mode) {
			case modeling::features::FeatureMode::NewBody:
				body->cache.push_back(std::move(tool));
				return NONE;
			case modeling::features::FeatureMode::Add: {
				if (emptyBase) {
					body->cache.push_back(std::move(tool));
					return NONE;
				}
				Result<modeling::Model, String> combined =
					modeling::Boolean(body->cache.back(), tool, modeling::BooleanOp::Union);
				if (combined.IsError())
					return Some(String("union : ") + combined.Error());
				body->cache.push_back(std::move(combined).Value());
				modeling::features::SoftenCurvedFaces(body->cache.back());
				return NONE;
			}
			case modeling::features::FeatureMode::Cut: {
				if (emptyBase)
					return Some(Phrase("sandbox.msg.cut.no.base.body"));
				Result<modeling::Model, String> combined =
					modeling::Boolean(body->cache.back(), tool, modeling::BooleanOp::Subtract);
				if (combined.IsError())
					return Some(Phrase("sandbox.msg.cut", combined.Error()));
				body->cache.push_back(std::move(combined).Value());
				modeling::features::SoftenCurvedFaces(body->cache.back());
				return NONE;
			}
			case modeling::features::FeatureMode::Intersect: {
				if (emptyBase)
					return Some(Phrase("sandbox.msg.intersection.no.base.body"));
				Result<modeling::Model, String> combined =
					modeling::Boolean(body->cache.back(), tool, modeling::BooleanOp::Intersect);
				if (combined.IsError())
					return Some(String("intersection : ") + combined.Error());
				body->cache.push_back(std::move(combined).Value());
				modeling::features::SoftenCurvedFaces(body->cache.back());
				return NONE;
			}
			}
			return Some(Phrase("sandbox.msg.unknown.feature.mode"));
		};
		const uint32_t creator = feature.id;
		failure = std::visit(
			Overloaded{
				[&](const modeling::features::ExtrudeFeature &extrude) -> Option<String> {
					if (Option<String> error = SolveSketch(extrude.sketch))
						return error;
					const SketchEntry *entry = FindSketch(extrude.sketch);
					if (!entry)
						return Some(Phrase("sandbox.msg.sketch.not.found.2"));
					const Option<modeling::Quantity> depth = entry->parameters.Get(extrude.depth);
					if (!depth)
						return Some(Phrase("sandbox.msg.depth.parameter.not.found"));
					if (depth->kind != modeling::MeasureKind::Length)
						return Some(Phrase("sandbox.msg.depth.a.length.is.expected"));
					if (std::fabs(depth->si) <= 1e-9)
						return Some(Phrase("sandbox.msg.depth.zero.height"));
					const modeling::sketch::ProfileSet profiles = modeling::sketch::FindProfiles(entry->sketch);
					if (extrude.profile >= profiles.profiles.size())
						return Some(Phrase("sandbox.msg.profile.not.found.closed.profile.s",
												   extrude.profile + 1, profiles.profiles.size()));
					// Une découpe part de la face d'esquisse vers l'intérieur du corps.
					const bool cutting = extrude.mode == modeling::features::FeatureMode::Cut;
					Result<modeling::Model, String> built = modeling::sketch::ExtrudeProfile(
						profiles.profiles[extrude.profile], entry->plane,
						cutting ? -std::fabs(depth->si) : depth->si, {.feature = creator});
					if (built.IsError())
						return Some(built.Error());
					return combine(std::move(built).Value(), extrude.mode);
				},
				[&](const modeling::features::RevolveFeature &revolve) -> Option<String> {
					if (Option<String> error = SolveSketch(revolve.sketch))
						return error;
					const SketchEntry *entry = FindSketch(revolve.sketch);
					if (!entry)
						return Some(Phrase("sandbox.msg.sketch.not.found.2"));
					const modeling::sketch::ProfileSet profiles = modeling::sketch::FindProfiles(entry->sketch);
					if (revolve.profile >= profiles.profiles.size())
						return Some(Phrase("sandbox.msg.profile.not.found.closed.profile.s",
												   revolve.profile + 1, profiles.profiles.size()));
					modeling::sketch::RevolveProfileOptions options;
					options.segments = revolve.segments;
					options.feature = creator;
					if (revolve.angle != modeling::parametric::kNoParameter) {
						const Option<modeling::Quantity> angle = entry->parameters.Get(revolve.angle);
						if (!angle)
							return Some(Phrase("sandbox.msg.angle.parameter.not.found"));
						if (angle->kind != modeling::MeasureKind::Angle)
							return Some(Phrase("sandbox.msg.angle.an.angle.is.expected"));
						if (angle->si <= 1e-9)
							return Some(Phrase("sandbox.msg.angle.zero.or.negative.angle"));
						options.angle = angle->si;
					}
					Result<modeling::Model, String> built =
						modeling::sketch::RevolveProfile(profiles.profiles[revolve.profile], entry->plane, options);
					if (built.IsError())
						return Some(built.Error());
					return combine(std::move(built).Value(), revolve.mode);
				},
				[&](const modeling::features::EdgeFeature &blend) -> Option<String> {
					const std::string_view what = blend.round ? "sandbox.msg.fillet" : "sandbox.msg.chamfer";
					if (body->cache.empty() || body->cache.back().FaceCount() == 0)
						return Some(Phrase("sandbox.msg.no.base.body", what));
					const SketchEntry *entry = FindSketch(blend.sketch);
					if (!entry)
						return Some(Phrase("sandbox.msg.the.sketch.holding.its.parameters.was.not.found", what));
					const Option<modeling::Quantity> size = entry->parameters.Get(blend.size);
					if (!size || size->kind != modeling::MeasureKind::Length || size->si <= 1e-9)
						return Some(Phrase("sandbox.msg.a.positive.length.is.expected", what));
					Result<std::vector<modeling::EdgeId>, String> edges =
						modeling::features::ResolveEdges(body->cache.back(), blend.edges);
					if (edges.IsError())
						return Some(Phrase("sandbox.msg.detail", what, edges.Error()));
					modeling::Model model = body->cache.back();
					const Result<modeling::BevelResult, String> made = modeling::BevelEdges(
						model, edges.Value(),
						{.size = float(size->si), .round = blend.round, .segments = blend.segments, .feature = creator});
					if (made.IsError())
						return Some(Phrase("sandbox.msg.detail", what, made.Error()));
					body->cache.push_back(std::move(model));
					return NONE;
				},
			},
			feature.data);
		if (failure)
			break;
	}

	body->validPrefix = body->cache.size();
	body->model = body->cache.empty() ? modeling::Model{} : body->cache.back();
	for (modeling::Face &f : body->model.Faces())
		if (const auto it = std::ranges::lower_bound(body->paint, f.tag, {}, &std::pair<uint64_t, uint32_t>::first);
			it != body->paint.end() && it->first == f.tag && it->second < m_materials.size())
			f.material = it->second;
	if (failure)
		body->error = failure.Unwrap();
	for (Entity &entity : m_entities)
		if (entity.bodyId == id) {
			entity.Source() = body->model;
			entity.Source().Materials() = m_materials;
			entity.Source().Touch();
			if (!entity.modifiers.empty())
				Evaluate(entity);
		}
	Touch();
	return failure;
}

Option<String> Document::RebuildBodiesUsingSketch(SketchId sketch) {
	Option<String> first = NONE;
	for (const modeling::features::Body &body : m_bodies) {
		Option<size_t> firstUsing = NONE;
		for (size_t i = 0; i < body.timeline.size() && !firstUsing; ++i) {
			std::visit(
				[&](const auto &data) {
					using T = std::decay_t<decltype(data)>;
					if constexpr (requires(const T &t) { t.sketch; })
						if (data.sketch == sketch)
							firstUsing = Some(i);
				},
				body.timeline[i].data);
		}
		if (!firstUsing)
			continue;
		if (Option<String> error = RebuildBody(body.id, firstUsing.Unwrap()); error && !first)
			first = std::move(error);
	}
	return first;
}

namespace {

constexpr std::string_view kMeasureKindKeys[] = {"scalar", "length", "angle", "area", "volume"};
constexpr std::string_view kLengthUnitKeys[] = {"um", "mm", "cm", "m", "in", "ft"};
constexpr std::string_view kAngleUnitKeys[] = {"deg", "rad"};
constexpr std::string_view kCurveKindKeys[] = {"line", "circle", "arc"};
constexpr std::string_view kFeatureModeKeys[] = {"new", "add", "cut", "intersect"};
constexpr std::string_view kSketchConstraintKeys[] = {
	"coincident", "horizontal", "vertical", "parallel", "perpendicular", "tangent", "equal",
	"pointOnCurve", "midpoint", "symmetric", "fix", "distance", "radius", "diameter", "angle"};

dataio::NodePtr DVec3Json(const modeling::sketch::Vec3d &v) {
	dataio::NodePtr a = dataio::Node::MakeArray();
	a->Push(dataio::Node::MakeFloat(v.x));
	a->Push(dataio::Node::MakeFloat(v.y));
	a->Push(dataio::Node::MakeFloat(v.z));
	return a;
}

modeling::sketch::Vec3d JsonDVec3(const dataio::NodePtr &j, modeling::sketch::Vec3d fallback = {}) {
	return j->IsArray() && j->Size() == 3
			   ? modeling::sketch::Vec3d{(*j)[0]->AsNumber(fallback.x), (*j)[1]->AsNumber(fallback.y), (*j)[2]->AsNumber(fallback.z)}
			   : fallback;
}

dataio::NodePtr UnitsJson(const modeling::UnitSettings &units) {
	dataio::NodePtr o = dataio::Node::MakeObject();
	o->Set("length", dataio::Node::MakeString(std::string(kLengthUnitKeys[size_t(units.length)])));
	o->Set("angle", dataio::Node::MakeString(std::string(kAngleUnitKeys[size_t(units.angle)])));
	o->Set("decimals", dataio::Node::MakeInt(units.decimals));
	return o;
}

modeling::UnitSettings JsonUnits(const dataio::Node &j) {
	modeling::UnitSettings units;
	if (!j.IsObject())
		return units;
	units.length = EnumFrom(String(j["length"]->AsString()), kLengthUnitKeys, units.length);
	units.angle = EnumFrom(String(j["angle"]->AsString()), kAngleUnitKeys, units.angle);
	units.decimals = int(std::clamp<int64_t>(j["decimals"]->AsInt(units.decimals), 0, 9));
	return units;
}

dataio::NodePtr SketchJson(const SketchEntry &entry) {
	dataio::NodePtr o = dataio::Node::MakeObject();
	o->Set("id", dataio::Node::MakeInt(int64_t(entry.id)));
	o->Set("name", dataio::Node::MakeString(std::string(entry.name)));
	dataio::NodePtr plane = dataio::Node::MakeObject();
	plane->Set("origin", DVec3Json(entry.plane.origin));
	plane->Set("u", DVec3Json(entry.plane.u));
	plane->Set("v", DVec3Json(entry.plane.v));
	plane->Set("normal", DVec3Json(entry.plane.normal));
	o->Set("plane", std::move(plane));

	dataio::NodePtr points = dataio::Node::MakeArray();
	for (const modeling::sketch::SketchPoint &p : entry.sketch.points) {
		dataio::NodePtr n = dataio::Node::MakeObject();
		n->Set("x", dataio::Node::MakeFloat(p.p.x));
		n->Set("y", dataio::Node::MakeFloat(p.p.y));
		n->Set("fixed", dataio::Node::MakeBool(p.fixed));
		points->Push(std::move(n));
	}
	o->Set("points", std::move(points));

	dataio::NodePtr curves = dataio::Node::MakeArray();
	for (const modeling::sketch::Curve &c : entry.sketch.curves) {
		dataio::NodePtr n = dataio::Node::MakeObject();
		n->Set("kind", dataio::Node::MakeString(std::string(kCurveKindKeys[size_t(c.kind)])));
		n->Set("a", dataio::Node::MakeInt(int64_t(c.a)));
		n->Set("b", dataio::Node::MakeInt(int64_t(c.b)));
		if (c.c != modeling::sketch::kInvalidId)
			n->Set("c", dataio::Node::MakeInt(int64_t(c.c)));
		n->Set("construction", dataio::Node::MakeBool(c.construction));
		curves->Push(std::move(n));
	}
	o->Set("curves", std::move(curves));

	dataio::NodePtr constraints = dataio::Node::MakeArray();
	for (const modeling::sketch::Constraint &c : entry.sketch.constraints) {
		dataio::NodePtr n = dataio::Node::MakeObject();
		n->Set("kind", dataio::Node::MakeString(std::string(kSketchConstraintKeys[size_t(c.kind)])));
		dataio::NodePtr pts = dataio::Node::MakeArray();
		for (const modeling::sketch::PointId id : c.points)
			pts->Push(dataio::Node::MakeInt(int64_t(id)));
		n->Set("points", std::move(pts));
		dataio::NodePtr crvs = dataio::Node::MakeArray();
		for (const modeling::sketch::CurveId id : c.curves)
			crvs->Push(dataio::Node::MakeInt(int64_t(id)));
		n->Set("curves", std::move(crvs));
		n->Set("value", dataio::Node::MakeFloat(c.value));
		if (!c.driving)
			n->Set("driving", dataio::Node::MakeBool(false));
		if (c.tangentInternal)
			n->Set("tangentInternal", dataio::Node::MakeBool(true));
		if (c.parameter != modeling::parametric::kNoParameter)
			n->Set("parameter", dataio::Node::MakeInt(int64_t(c.parameter)));
		constraints->Push(std::move(n));
	}
	o->Set("constraints", std::move(constraints));

	dataio::NodePtr parameters = dataio::Node::MakeArray();
	for (const modeling::parametric::Parameter &p : entry.parameters.All()) {
		dataio::NodePtr n = dataio::Node::MakeObject();
		n->Set("name", dataio::Node::MakeString(std::string(p.name)));
		n->Set("expression", dataio::Node::MakeString(std::string(p.expression)));
		n->Set("kind", dataio::Node::MakeString(std::string(kMeasureKindKeys[size_t(p.kind)])));
		parameters->Push(std::move(n));
	}
	o->Set("parameters", std::move(parameters));
	return o;
}

Result<SketchEntry, String> JsonSketch(const dataio::Node &j, const modeling::UnitSettings &units) {
	SketchEntry entry;
	entry.id = SketchId(std::max<int64_t>(1, j["id"]->AsInt(1)));
	entry.name = String(j["name"]->AsString());
	entry.parameters = modeling::parametric::ParameterTable(units);
	const dataio::NodePtr plane = j["plane"];
	if (plane->IsObject()) {
		entry.plane.origin = JsonDVec3((*plane)["origin"], entry.plane.origin);
		entry.plane.u = JsonDVec3((*plane)["u"], entry.plane.u);
		entry.plane.v = JsonDVec3((*plane)["v"], entry.plane.v);
		entry.plane.normal = JsonDVec3((*plane)["normal"], entry.plane.normal);
	}
	for (const dataio::NodePtr &n : j["points"]->AsArray()) {
		const modeling::sketch::PointId id = static_cast<modeling::sketch::PointId>(entry.sketch.points.size());
		entry.sketch.points.push_back({id, {(*n)["x"]->AsNumber(), (*n)["y"]->AsNumber()}, (*n)["fixed"]->AsBool(false)});
	}
	for (const dataio::NodePtr &n : j["curves"]->AsArray()) {
		const modeling::sketch::CurveId id = static_cast<modeling::sketch::CurveId>(entry.sketch.curves.size());
		modeling::sketch::Curve curve;
		curve.id = id;
		curve.kind = EnumFrom(String((*n)["kind"]->AsString()), kCurveKindKeys, modeling::sketch::CurveKind::Line);
		curve.a = static_cast<modeling::sketch::PointId>((*n)["a"]->AsInt(-1));
		curve.b = static_cast<modeling::sketch::PointId>((*n)["b"]->AsInt(-1));
		curve.c = (*n)["c"]->IsNumber() ? static_cast<modeling::sketch::PointId>((*n)["c"]->AsInt(-1))
										: modeling::sketch::kInvalidId;
		curve.construction = (*n)["construction"]->AsBool(false);
		if (curve.a >= entry.sketch.points.size() || curve.b >= entry.sketch.points.size() ||
			(curve.kind == modeling::sketch::CurveKind::Arc && curve.c >= entry.sketch.points.size()))
			return Err(Phrase("sandbox.msg.sketch.curve.refers.to.a.missing.vertex", entry.name, id));
		entry.sketch.curves.push_back(curve);
	}
	for (const dataio::NodePtr &n : j["parameters"]->AsArray()) {
		const String name = String((*n)["name"]->AsString());
		const String expression = String((*n)["expression"]->AsString());
		const modeling::MeasureKind kind = EnumFrom(String((*n)["kind"]->AsString()), kMeasureKindKeys, modeling::MeasureKind::Scalar);
		const Result<modeling::parametric::ParameterId, String> added = entry.parameters.Add(name, expression, kind);
		if (added.IsError())
			return Err(Phrase("sandbox.msg.sketch", entry.name, added.Error()));
	}
	for (const dataio::NodePtr &n : j["constraints"]->AsArray()) {
		modeling::sketch::Constraint constraint;
		constraint.kind = EnumFrom(String((*n)["kind"]->AsString()), kSketchConstraintKeys, modeling::sketch::ConstraintKind::Coincident);
		for (const dataio::NodePtr &p : (*n)["points"]->AsArray()) {
			const auto id = static_cast<modeling::sketch::PointId>(p->AsInt(-1));
			if (id >= entry.sketch.points.size())
				return Err(Phrase("sandbox.msg.sketch.a.constraint.refers.to.a.missing.vertex", entry.name));
			constraint.points.push_back(id);
		}
		for (const dataio::NodePtr &c : (*n)["curves"]->AsArray()) {
			const auto id = static_cast<modeling::sketch::CurveId>(c->AsInt(-1));
			if (id >= entry.sketch.curves.size())
				return Err(Phrase("sandbox.msg.sketch.a.constraint.refers.to.a.missing.curve", entry.name));
			constraint.curves.push_back(id);
		}
		constraint.value = (*n)["value"]->AsNumber(0.0);
		constraint.driving = (*n)["driving"]->AsBool(true);
		constraint.tangentInternal = (*n)["tangentInternal"]->AsBool(false);
		constraint.parameter = (*n)["parameter"]->IsNumber()
								   ? static_cast<modeling::parametric::ParameterId>((*n)["parameter"]->AsInt(-1))
								   : modeling::parametric::kNoParameter;
		static_cast<void>(entry.sketch.AddConstraint(std::move(constraint)));
	}
	return Ok(std::move(entry));
}

/// `linked` : modèle du groupe qui affiche le corps, d'où vient la peinture la plus récente.
dataio::NodePtr BodyJson(const modeling::features::Body &body, const modeling::Model *linked) {
	std::vector<std::pair<uint64_t, uint32_t>> paint = body.paint;
	if (linked)
		CapturePaint(*linked, paint);
	dataio::NodePtr o = dataio::Node::MakeObject();
	o->Set("id", dataio::Node::MakeInt(int64_t(body.id)));
	o->Set("name", dataio::Node::MakeString(std::string(body.name)));
	dataio::NodePtr features = dataio::Node::MakeArray();
	for (const modeling::features::Feature &feature : body.timeline) {
		dataio::NodePtr n = dataio::Node::MakeObject();
		n->Set("id", dataio::Node::MakeInt(int64_t(feature.id)));
		n->Set("name", dataio::Node::MakeString(std::string(feature.name)));
		if (feature.suppressed)
			n->Set("suppressed", dataio::Node::MakeBool(true));
		std::visit(
			[&](const auto &data) {
				using T = std::decay_t<decltype(data)>;
				if constexpr (std::is_same_v<T, modeling::features::ExtrudeFeature>) {
					n->Set("kind", dataio::Node::MakeString("extrude"));
					n->Set("sketch", dataio::Node::MakeInt(int64_t(data.sketch)));
					n->Set("profile", dataio::Node::MakeInt(int64_t(data.profile)));
					n->Set("depth", dataio::Node::MakeInt(int64_t(data.depth)));
					n->Set("mode", dataio::Node::MakeString(std::string(kFeatureModeKeys[size_t(data.mode)])));
				} else if constexpr (std::is_same_v<T, modeling::features::RevolveFeature>) {
					n->Set("kind", dataio::Node::MakeString("revolve"));
					n->Set("sketch", dataio::Node::MakeInt(int64_t(data.sketch)));
					n->Set("profile", dataio::Node::MakeInt(int64_t(data.profile)));
					n->Set("segments", dataio::Node::MakeInt(int64_t(data.segments)));
					if (data.angle != modeling::parametric::kNoParameter)
						n->Set("angle", dataio::Node::MakeInt(int64_t(data.angle)));
					n->Set("mode", dataio::Node::MakeString(std::string(kFeatureModeKeys[size_t(data.mode)])));
				} else if constexpr (std::is_same_v<T, modeling::features::EdgeFeature>) {
					n->Set("kind", dataio::Node::MakeString(data.round ? "fillet" : "chamfer"));
					n->Set("sketch", dataio::Node::MakeInt(int64_t(data.sketch)));
					n->Set("size", dataio::Node::MakeInt(int64_t(data.size)));
					if (data.round)
						n->Set("segments", dataio::Node::MakeInt(int64_t(data.segments)));
					dataio::NodePtr edges = dataio::Node::MakeArray();
					for (const modeling::features::EdgeName &edge : data.edges)
						edges->Push(dataio::Node::MakeString(std::string(modeling::features::FormatEdgeName(edge))));
					n->Set("edges", std::move(edges));
				}
			},
			feature.data);
		features->Push(std::move(n));
	}
	o->Set("features", std::move(features));
	if (!paint.empty()) {
		dataio::NodePtr p = dataio::Node::MakeObject();
		for (const auto &[tag, material] : paint)
			p->Set(std::string(modeling::features::FormatFaceName(tag)), dataio::Node::MakeInt(int64_t(material)));
		o->Set("paint", std::move(p));
	}
	return o;
}

Result<modeling::features::Body, String> JsonBody(const dataio::Node &j) {
	modeling::features::Body body;
	body.id = BodyId(std::max<int64_t>(1, j["id"]->AsInt(1)));
	body.name = String(j["name"]->AsString());
	for (const dataio::NodePtr &n : j["features"]->AsArray()) {
		modeling::features::Feature feature;
		feature.id = modeling::features::FeatureId(std::max<int64_t>(1, (*n)["id"]->AsInt(int64_t(body.nextFeature))));
		body.nextFeature = std::max(body.nextFeature, feature.id + 1);
		feature.name = String((*n)["name"]->AsString());
		feature.suppressed = (*n)["suppressed"]->AsBool(false);
		const std::string_view kind = (*n)["kind"]->AsString();
		const modeling::features::FeatureMode mode =
			EnumFrom(String((*n)["mode"]->AsString("new")), kFeatureModeKeys, modeling::features::FeatureMode::NewBody);
		if (kind == "extrude") {
			modeling::features::ExtrudeFeature extrude;
			extrude.sketch = static_cast<uint64_t>(std::max<int64_t>(0, (*n)["sketch"]->AsInt(0)));
			extrude.profile = static_cast<size_t>(std::max<int64_t>(0, (*n)["profile"]->AsInt(0)));
			extrude.depth = modeling::parametric::ParameterId(std::max<int64_t>(0, (*n)["depth"]->AsInt(0)));
			extrude.mode = mode;
			feature.data = extrude;
		} else if (kind == "revolve") {
			modeling::features::RevolveFeature revolve;
			revolve.sketch = static_cast<uint64_t>(std::max<int64_t>(0, (*n)["sketch"]->AsInt(0)));
			revolve.profile = static_cast<size_t>(std::max<int64_t>(0, (*n)["profile"]->AsInt(0)));
			revolve.segments = int(std::clamp<int64_t>((*n)["segments"]->AsInt(48), 3, 512));
			revolve.angle = (*n)["angle"]->IsNumber()
								? modeling::parametric::ParameterId(std::max<int64_t>(0, (*n)["angle"]->AsInt(0)))
								: modeling::parametric::kNoParameter;
			revolve.mode = mode;
			feature.data = revolve;
		} else if (kind == "fillet" || kind == "chamfer") {
			modeling::features::EdgeFeature blend;
			blend.round = kind == "fillet";
			blend.sketch = static_cast<uint64_t>(std::max<int64_t>(0, (*n)["sketch"]->AsInt(0)));
			blend.size = modeling::parametric::ParameterId(std::max<int64_t>(0, (*n)["size"]->AsInt(0)));
			blend.segments = int(std::clamp<int64_t>((*n)["segments"]->AsInt(8), 1, 32));
			for (const dataio::NodePtr &edge : (*n)["edges"]->AsArray()) {
				const Option<modeling::features::EdgeName> name = modeling::features::ParseEdgeName(edge->AsString());
				if (!name)
					return Err(Phrase("sandbox.msg.body.unreadable.edge.reference", body.name, std::string(edge->AsString())));
				blend.edges.push_back(*name);
			}
			feature.data = std::move(blend);
		} else {
			return Err(Phrase("sandbox.msg.body.unknown.feature", body.name, std::string(kind)));
		}
		body.timeline.push_back(std::move(feature));
	}
	for (const auto &[name, material] : j["paint"]->AsObject())
		if (const Option<uint64_t> tag = modeling::features::ParseFaceName(name); tag && material->AsInt(-1) >= 0)
			body.paint.emplace_back(*tag, uint32_t(material->AsInt()));
	std::ranges::sort(body.paint);
	return Ok(std::move(body));
}

dataio::NodePtr ModifiersJson(const modeling::modifiers::Stack &stack) {
	using namespace modeling::modifiers;
	dataio::NodePtr out = dataio::Node::MakeArray();
	for (const Modifier &m : stack) {
		out->Push(modeling::ModifierToJson(m));
	}
	return out;
}

/// Pile lue ; un type inconnu (fichier plus récent) est ignoré, valeurs hors bornes ramenées.
modeling::modifiers::Stack JsonModifiers(const dataio::NodePtr &j) {
	using namespace modeling::modifiers;
	Stack out;
	ModifierId next = 1;
	for (const dataio::NodePtr &n : j->AsArray()) {
		Option<ModifierData> data = MakeModifier((*n)["kind"]->AsString());
		if (!data)
			continue;
		Modifier m;
		m.id = ModifierId(std::max<int64_t>(int64_t(next), (*n)["id"]->AsInt()));
		next = m.id + 1;
		m.enabled = (*n)["enabled"]->AsBool(true);
		modeling::ReadModifier(n, *data);
		m.data = *data;
		out.push_back(std::move(m));
	}
	return out;
}

} // namespace

String Document::ToJson() const {
	dataio::NodePtr doc = dataio::Node::MakeObject();
	doc->Set("format", dataio::Node::MakeString(kFormat));
	doc->Set("version", dataio::Node::MakeInt(kVersion));
	doc->Set("units", UnitsJson(m_units));
	if (!m_sketches.empty()) {
		dataio::NodePtr sketches = dataio::Node::MakeArray();
		for (const SketchEntry &entry : m_sketches)
			sketches->Push(SketchJson(entry));
		doc->Set("sketches", std::move(sketches));
	}
	if (!m_bodies.empty()) {
		dataio::NodePtr bodies = dataio::Node::MakeArray();
		for (const modeling::features::Body &body : m_bodies)
			bodies->Push(BodyJson(body, [&]() -> const modeling::Model * {
				const auto it = std::ranges::find(m_entities, body.id, &Entity::bodyId);
				return it == m_entities.end() ? nullptr : &it->Source();
			}()));
		doc->Set("bodies", std::move(bodies));
	}
	dataio::NodePtr materials = dataio::Node::MakeArray();
	for (const modeling::Material &m : m_materials)
		materials->Push(modeling::MaterialToJson(m));
	doc->Set("materials", std::move(materials));
	dataio::NodePtr tags = dataio::Node::MakeArray();
	for (const Tag &t : m_tags) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(std::string(t.name)));
		o->Set("visible", dataio::Node::MakeBool(t.visible));
		tags->Push(std::move(o));
	}
	doc->Set("tags", std::move(tags));
	dataio::NodePtr views = dataio::Node::MakeArray();
	for (const SceneView &v : m_views) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(std::string(v.name)));
		o->Set("eye", Vec3Json(v.eye));
		o->Set("target", Vec3Json(v.target));
		o->Set("fov", dataio::Node::MakeFloat(v.fovDegrees));
		o->Set("orthographic", dataio::Node::MakeBool(v.orthographic));
		o->Set("orthoHeight", dataio::Node::MakeFloat(v.orthoHeight));
		views->Push(std::move(o));
	}
	doc->Set("views", std::move(views));
	doc->Set("root", ModelJson(m_root));
	dataio::NodePtr entities = dataio::Node::MakeArray();
	for (const Entity &e : m_entities) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("id", dataio::Node::MakeInt(int64_t(e.id)));
		o->Set("name", dataio::Node::MakeString(std::string(e.name)));
		if (e.parent)
			o->Set("parent", dataio::Node::MakeInt(int64_t(e.parent)));
		if (std::string_view(e.type) != "Node3D")
			o->Set("type", dataio::Node::MakeString(std::string(e.type)));
		o->Set("transform", MatrixJson(e.transform));
		o->Set("tag", dataio::Node::MakeInt(int64_t(e.tag)));
		o->Set("visible", dataio::Node::MakeBool(e.visible));
		o->Set("locked", dataio::Node::MakeBool(e.locked));
		if (e.component)
			o->Set("component", dataio::Node::MakeInt(int64_t(e.component))); // géométrie dans « components »
		else if (e.bodyId == 0)
			o->Set("model", ModelJson(e.Source())); // un corps paramétrique n'écrit pas son cache dérivé
		if (e.bodyId != 0)
			o->Set("bodyId", dataio::Node::MakeInt(int64_t(e.bodyId)));
		if (e.behavior != Behavior{})
			o->Set("behavior", BehaviorJson(e.behavior));
		if (e.lodDistance > 0.f)
			o->Set("lodDistance", dataio::Node::MakeFloat(e.lodDistance));
		if (!e.modifiers.empty())
			o->Set("modifiers", ModifiersJson(e.modifiers));
		entities->Push(std::move(o));
	}
	doc->Set("entities", std::move(entities));
	dataio::NodePtr components = dataio::Node::MakeArray();
	for (const ComponentDef &c : m_components) {
		const auto it = std::ranges::find(m_entities, c.id, &Entity::component);
		if (it == m_entities.end())
			continue; // définition sans instance
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("id", dataio::Node::MakeInt(int64_t(c.id)));
		o->Set("name", dataio::Node::MakeString(std::string(c.name)));
		o->Set("model", ModelJson(it->Source()));
		components->Push(std::move(o));
	}
	if (components->Size() > 0)
		doc->Set("components", std::move(components));
	dataio::NodePtr game = dataio::Node::MakeObject();
	game->Set("gravity", dataio::Node::MakeFloat(m_game.gravity));
	game->Set("walkSpeed", dataio::Node::MakeFloat(m_game.walkSpeed));
	game->Set("runSpeed", dataio::Node::MakeFloat(m_game.runSpeed));
	game->Set("jumpSpeed", dataio::Node::MakeFloat(m_game.jumpSpeed));
	game->Set("eyeHeight", dataio::Node::MakeFloat(m_game.eyeHeight));
	game->Set("stepHeight", dataio::Node::MakeFloat(m_game.stepHeight));
	if (!m_game.params.empty())
		game->Set("params", ParamsJson(m_game.params));
	if (!m_game.scriptFile.IsEmpty())
		game->Set("scriptFile", dataio::Node::MakeString(std::string(m_game.scriptFile)));
	else if (!m_game.script.IsEmpty())
		game->Set("script", dataio::Node::MakeString(std::string(m_game.script)));
	doc->Set("game", std::move(game));
	if (m_environment != EnvironmentSettings{}) {
		const EnvironmentSettings &e = m_environment;
		dataio::NodePtr env = dataio::Node::MakeObject();
		env->Set("zenith", ColorJson(e.zenith));
		env->Set("horizon", ColorJson(e.horizon));
		env->Set("ground", ColorJson(e.ground));
		env->Set("sunColor", ColorJson(e.sunColor));
		env->Set("sunHour", dataio::Node::MakeFloat(e.sunHour));
		env->Set("sunIntensity", dataio::Node::MakeFloat(e.sunIntensity));
		env->Set("ambient", dataio::Node::MakeFloat(e.ambient));
		env->Set("fog", ColorJson(e.fog));
		env->Set("fogDensity", dataio::Node::MakeFloat(e.fogDensity));
		env->Set("exposure", dataio::Node::MakeFloat(e.exposure));
		if (!e.ambientSound.IsEmpty())
			env->Set("ambientSound", dataio::Node::MakeString(std::string(e.ambientSound)));
		env->Set("ambientVolume", dataio::Node::MakeFloat(e.ambientVolume));
		env->Set("reverbMix", dataio::Node::MakeFloat(e.reverbMix));
		env->Set("reverbRoom", dataio::Node::MakeFloat(e.reverbRoom));
		env->Set("reverbDamping", dataio::Node::MakeFloat(e.reverbDamping));
		doc->Set("environment", std::move(env));
	}
	if (m_render != RenderSettings{}) {
		const RenderSettings &r = m_render;
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("width", dataio::Node::MakeInt(r.width));
		o->Set("height", dataio::Node::MakeInt(r.height));
		o->Set("engine", dataio::Node::MakeString(std::string(RenderEngineName(r.engine))));
		o->Set("supersampling", dataio::Node::MakeInt(r.supersampling));
		o->Set("samples", dataio::Node::MakeInt(r.samples));
		o->Set("bounces", dataio::Node::MakeInt(r.bounces));
		o->Set("shadows", dataio::Node::MakeBool(r.shadows));
		o->Set("edges", dataio::Node::MakeBool(r.edges));
		o->Set("transparent", dataio::Node::MakeBool(r.transparent));
		o->Set("aperture", dataio::Node::MakeFloat(r.aperture));
		doc->Set("render", std::move(o));
	}
	if (!m_overlay.items.empty() || !m_overlay.tilemap.Empty()) {
		static constexpr std::string_view kShapes[] = {"rect", "circle", "line", "text", "image"};
		dataio::NodePtr overlay = dataio::Node::MakeObject();
		dataio::NodePtr ref = dataio::Node::MakeArray();
		ref->Push(dataio::Node::MakeFloat(m_overlay.reference.x));
		ref->Push(dataio::Node::MakeFloat(m_overlay.reference.y));
		overlay->Set("reference", std::move(ref));
		dataio::NodePtr items = dataio::Node::MakeArray();
		for (const Item2D &i : m_overlay.items) {
			dataio::NodePtr o = dataio::Node::MakeObject();
			const auto pair = [](const math::FVector2 &v) {
				dataio::NodePtr a = dataio::Node::MakeArray();
				a->Push(dataio::Node::MakeFloat(v.x));
				a->Push(dataio::Node::MakeFloat(v.y));
				return a;
			};
			o->Set("id", dataio::Node::MakeInt(int64_t(i.id)));
			o->Set("name", dataio::Node::MakeString(std::string(i.name)));
			o->Set("shape", dataio::Node::MakeString(std::string(kShapes[size_t(i.shape)])));
			o->Set("position", pair(i.position));
			o->Set("size", pair(i.size));
			o->Set("fill", dataio::Node::MakeString(std::string(FormatColor(i.fill))));
			o->Set("stroke", dataio::Node::MakeString(std::string(FormatColor(i.stroke))));
			o->Set("strokeWidth", dataio::Node::MakeFloat(i.strokeWidth));
			o->Set("cornerRadius", dataio::Node::MakeFloat(i.cornerRadius));
			if (!i.text.IsEmpty())
				o->Set("text", dataio::Node::MakeString(std::string(i.text)));
			o->Set("fontSize", dataio::Node::MakeFloat(i.fontSize));
			if (!i.image.IsEmpty())
				o->Set("image", dataio::Node::MakeString(std::string(i.image)));
			o->Set("z", dataio::Node::MakeInt(int64_t(i.z)));
			o->Set("visible", dataio::Node::MakeBool(i.visible));
			items->Push(std::move(o));
		}
		overlay->Set("items", std::move(items));
		// Calque de tuiles.
		if (!m_overlay.tilemap.Empty()) {
			dataio::NodePtr tm = dataio::Node::MakeObject();
			dataio::NodePtr origin = dataio::Node::MakeArray();
			origin->Push(dataio::Node::MakeFloat(m_overlay.tilemap.origin.x));
			origin->Push(dataio::Node::MakeFloat(m_overlay.tilemap.origin.y));
			tm->Set("origin", std::move(origin));
			tm->Set("tileSize", dataio::Node::MakeFloat(m_overlay.tilemap.tileSize));
			tm->Set("width", dataio::Node::MakeInt(m_overlay.tilemap.width));
			tm->Set("height", dataio::Node::MakeInt(m_overlay.tilemap.height));
			dataio::NodePtr terrain = dataio::Node::MakeArray();
			for (int8_t t : m_overlay.tilemap.terrain)
				terrain->Push(dataio::Node::MakeInt(int64_t(t)));
			tm->Set("terrain", std::move(terrain));
			dataio::NodePtr palette = dataio::Node::MakeArray();
			for (const modeling::Color &c : m_overlay.tilemap.palette)
				palette->Push(dataio::Node::MakeString(std::string(FormatColor(c))));
			tm->Set("palette", std::move(palette));
			overlay->Set("tilemap", std::move(tm));
		}
		doc->Set("overlay", std::move(overlay));
	}
	return String(dataio::WriteJson(doc, 1));
}

Result<Document, String> Document::FromJson(std::string_view json) {
	auto parsed = dataio::ParseJson(json);
	if (!parsed)
		return Err(Phrase("sandbox.msg.document.invalid.json", parsed.Error().Format()));
	const dataio::NodePtr &j = parsed.Value();
	// Ancien nom, ou projet d'un seul fichier (scène complète dans le `.project`) : encore lus.
	if (const std::string_view format = (*j)["format"]->AsString();
		format != kFormat && format != "sandbox.document" && !(format == "sandbox.project" && (*j)["root"]->IsObject()))
		return Err(Phrase("sandbox.msg.scene.format.expected", kFormat));
	Document doc;
	doc.m_units = JsonUnits(*(*j)["units"]);
	if (const dataio::NodePtr &materials = (*j)["materials"]; materials->IsArray() && materials->Size() > 0) {
		doc.m_materials.clear();
		for (const dataio::NodePtr &m : materials->AsArray())
			doc.m_materials.push_back(modeling::MaterialFromJson(m));
	}
	if (const dataio::NodePtr &tags = (*j)["tags"]; tags->IsArray() && tags->Size() > 0) {
		doc.m_tags.clear();
		for (const dataio::NodePtr &t : tags->AsArray())
			doc.m_tags.push_back({String((*t)["name"]->AsString()), (*t)["visible"]->AsBool(true)});
	}
	for (const dataio::NodePtr &v : (*j)["views"]->AsArray())
		doc.m_views.push_back({String((*v)["name"]->AsString()), JsonVec3((*v)["eye"], {8.f, 6.f, 10.f}), JsonVec3((*v)["target"]), (*v)["fov"]->AsFloat(35.f),
							   (*v)["orthographic"]->AsBool(), (*v)["orthoHeight"]->AsFloat(10.f)});
	auto root = JsonModel((*j)["root"], doc.m_materials);
	if (!root)
		return Err(Phrase("sandbox.msg.document.free.geometry", root.Error()));
	doc.m_root = std::move(root.Value());
	std::unordered_map<ComponentId, modeling::Model> definitions;
	for (const dataio::NodePtr &c : (*j)["components"]->AsArray()) {
		auto model = JsonModel((*c)["model"], doc.m_materials);
		if (!model)
			return Err(Phrase("sandbox.msg.document.component", (*c)["name"]->AsString(), model.Error()));
		const ComponentId id = ComponentId(std::max<int64_t>(1, (*c)["id"]->AsInt()));
		doc.m_components.push_back({id, String((*c)["name"]->AsString())});
		definitions.emplace(id, std::move(model.Value()));
	}
	std::vector<std::pair<int64_t, EntityId>> savedIds;	   // identifiant écrit → identifiant chargé
	std::vector<std::pair<EntityId, int64_t>> savedParents; // groupe chargé → parent écrit
	for (const dataio::NodePtr &e : (*j)["entities"]->AsArray()) {
		const ComponentId component = ComponentId(std::max<int64_t>(0, (*e)["component"]->AsInt()));
		const auto definition = definitions.find(component);
		auto model = definition != definitions.end() ? Result<modeling::Model, String>(Ok(definition->second)) : JsonModel((*e)["model"], doc.m_materials);
		if (!model)
			return Err(Phrase("sandbox.msg.document.group", (*e)["name"]->AsString(), model.Error()));
		Entity &added = doc.AddEntity(String((*e)["name"]->AsString()), std::move(model.Value()), JsonMatrix((*e)["transform"]));
		added.tag = uint32_t(std::max<int64_t>(0, (*e)["tag"]->AsInt()));
		added.visible = (*e)["visible"]->AsBool(true);
		added.locked = (*e)["locked"]->AsBool();
		added.behavior = JsonBehavior((*e)["behavior"]);
		added.component = definition != definitions.end() ? component : 0;
		added.bodyId = BodyId(std::max<int64_t>(0, (*e)["bodyId"]->AsInt(0)));
		if (const std::string_view type = (*e)["type"]->AsString(); !type.empty())
			added.type = String(type);
		added.lodDistance = (*e)["lodDistance"]->AsFloat(0.f);
		if (modeling::modifiers::Stack stack = JsonModifiers((*e)["modifiers"]); !stack.empty())
			(void)doc.SetModifiers(added.id, std::move(stack));
		savedIds.emplace_back((*e)["id"]->AsInt(), added.id);
		savedParents.emplace_back(added.id, (*e)["parent"]->AsInt());
	}
	for (const auto &[id, savedParent] : savedParents) // parents, une fois tous les groupes créés
		if (savedParent > 0)
			if (const auto it = std::ranges::find(savedIds, savedParent, &std::pair<int64_t, EntityId>::first); it != savedIds.end())
				(void)doc.Reparent(id, it->second);
	if (const dataio::NodePtr &g = (*j)["game"]; g->IsObject()) {
		GameSettings &s = doc.m_game;
		s.gravity = (*g)["gravity"]->AsFloat(s.gravity);
		s.walkSpeed = (*g)["walkSpeed"]->AsFloat(s.walkSpeed);
		s.runSpeed = (*g)["runSpeed"]->AsFloat(s.runSpeed);
		s.jumpSpeed = (*g)["jumpSpeed"]->AsFloat(s.jumpSpeed);
		s.eyeHeight = (*g)["eyeHeight"]->AsFloat(s.eyeHeight);
		s.stepHeight = (*g)["stepHeight"]->AsFloat(s.stepHeight);
		s.script = String((*g)["script"]->AsString());
		s.scriptFile = String((*g)["scriptFile"]->AsString());
		s.params = JsonParams((*g)["params"]);
	}
	if (const dataio::NodePtr &g = (*j)["environment"]; g->IsObject()) {
		EnvironmentSettings &e = doc.m_environment;
		e.zenith = JsonColor((*g)["zenith"], e.zenith);
		e.horizon = JsonColor((*g)["horizon"], e.horizon);
		e.ground = JsonColor((*g)["ground"], e.ground);
		e.sunColor = JsonColor((*g)["sunColor"], e.sunColor);
		e.sunHour = (*g)["sunHour"]->AsFloat(e.sunHour);
		e.sunIntensity = (*g)["sunIntensity"]->AsFloat(e.sunIntensity);
		e.ambient = (*g)["ambient"]->AsFloat(e.ambient);
		e.fog = JsonColor((*g)["fog"], e.fog);
		e.fogDensity = (*g)["fogDensity"]->AsFloat(e.fogDensity);
		e.exposure = (*g)["exposure"]->AsFloat(e.exposure);
		e.ambientSound = String((*g)["ambientSound"]->AsString());
		e.ambientVolume = (*g)["ambientVolume"]->AsFloat(e.ambientVolume);
		e.reverbMix = (*g)["reverbMix"]->AsFloat(e.reverbMix);
		e.reverbRoom = (*g)["reverbRoom"]->AsFloat(e.reverbRoom);
		e.reverbDamping = (*g)["reverbDamping"]->AsFloat(e.reverbDamping);
	}
	if (const dataio::NodePtr &o = (*j)["render"]; o->IsObject()) {
		RenderSettings &r = doc.m_render;
		r.width = int((*o)["width"]->AsInt(r.width));
		r.height = int((*o)["height"]->AsInt(r.height));
		r.engine = (*o)["engine"]->AsString() == RenderEngineName(RenderEngine::PathTrace) ? RenderEngine::PathTrace : RenderEngine::Raster;
		r.supersampling = int((*o)["supersampling"]->AsInt(r.supersampling));
		r.samples = int((*o)["samples"]->AsInt(r.samples));
		r.bounces = int((*o)["bounces"]->AsInt(r.bounces));
		r.shadows = (*o)["shadows"]->AsBool(r.shadows);
		r.edges = (*o)["edges"]->AsBool(r.edges);
		r.transparent = (*o)["transparent"]->AsBool(r.transparent);
		r.aperture = (*o)["aperture"]->AsFloat(r.aperture);
		r = r.Clamped();
	}
	if (const dataio::NodePtr &o = (*j)["overlay"]; o->IsObject()) {
		static constexpr std::string_view kShapes[] = {"rect", "circle", "line", "text", "image"};
		Layer2D &layer = doc.m_overlay;
		if (const dataio::NodePtr &r = (*o)["reference"]; r->IsArray() && r->Size() == 2)
			layer.reference = {std::max(1.f, (*r)[0]->AsFloat(1280.f)), std::max(1.f, (*r)[1]->AsFloat(720.f))};
		for (const dataio::NodePtr &e : (*o)["items"]->AsArray()) {
			Item2D i;
			i.id = uint32_t(std::max<int64_t>(1, (*e)["id"]->AsInt()));
			i.name = String((*e)["name"]->AsString());
			i.shape = EnumFrom((*e)["shape"]->AsString(), kShapes, Shape2D::Rect);
			const auto pair = [](const dataio::NodePtr &a, math::FVector2 fallback) {
				return a->IsArray() && a->Size() == 2 ? math::FVector2{(*a)[0]->AsFloat(), (*a)[1]->AsFloat()} : fallback;
			};
			i.position = pair((*e)["position"], i.position);
			i.size = pair((*e)["size"], i.size);
			i.fill = ParseColor((*e)["fill"]->AsString()).value_or(i.fill);
			i.stroke = ParseColor((*e)["stroke"]->AsString()).value_or(i.stroke);
			i.strokeWidth = (*e)["strokeWidth"]->AsFloat(i.strokeWidth);
			i.cornerRadius = (*e)["cornerRadius"]->AsFloat(i.cornerRadius);
			i.text = String((*e)["text"]->AsString());
			i.fontSize = (*e)["fontSize"]->AsFloat(i.fontSize);
			i.image = String((*e)["image"]->AsString());
			i.z = int((*e)["z"]->AsInt());
			i.visible = (*e)["visible"]->AsBool(true);
			layer.items.push_back(std::move(i));
		}
		// Calque de tuiles.
		if (const dataio::NodePtr &tm = (*o)["tilemap"]; tm->IsObject()) {
			TilemapLayer &t = layer.tilemap;
			const auto pair = [](const dataio::NodePtr &a, math::FVector2 fallback) {
				return a->IsArray() && a->Size() == 2 ? math::FVector2{(*a)[0]->AsFloat(), (*a)[1]->AsFloat()} : fallback;
			};
			t.origin = pair((*tm)["origin"], t.origin);
			t.tileSize = (*tm)["tileSize"]->AsFloat(32.f);
			t.width = int((*tm)["width"]->AsInt());
			t.height = int((*tm)["height"]->AsInt());
			t.terrain.clear();
			for (const dataio::NodePtr &v : (*tm)["terrain"]->AsArray())
				t.terrain.push_back(int8_t(v->AsInt()));
			t.palette.clear();
			for (const dataio::NodePtr &v : (*tm)["palette"]->AsArray())
				t.palette.push_back(ParseColor(v->AsString()).value_or(modeling::Color{}));
		}
	}
	for (const dataio::NodePtr &sn : (*j)["sketches"]->AsArray()) {
		Result<SketchEntry, String> sketch = JsonSketch(*sn, doc.m_units);
		if (sketch.IsError())
			return Err(String("document : ") + sketch.Error());
		doc.ReserveSketchIds(sketch.Value().id + 1);
		doc.m_sketches.push_back(std::move(sketch.Value()));
	}
	for (const dataio::NodePtr &bn : (*j)["bodies"]->AsArray()) {
		Result<modeling::features::Body, String> body = JsonBody(*bn);
		if (body.IsError())
			return Err(String("document : ") + body.Error());
		const BodyId id = body.Value().id;
		const String name = body.Value().name;
		doc.ReserveBodyIds(id + 1);
		doc.m_bodies.push_back(std::move(body).Value());
		if (Option<String> error = doc.RebuildBody(id))
			doc.m_loadWarnings.push_back(Phrase("sandbox.msg.body", name, error.Unwrap()));
	}
	doc.SyncMaterials();
	return Ok(std::move(doc));
}


namespace {

Option<String> WriteText(const std::filesystem::path &path, std::string_view text, const dataio::FileOptions &options = {}) {
	if (auto error = dataio::WriteFile(path, text, options))
		return Some(String(*error));
	return Option<String>(NONE);
}

Option<String> ReadText(const std::filesystem::path &path) {
	if (auto text = dataio::ReadFile(path))
		return Some(String(std::move(*text)));
	return Option<String>(NONE);
}

/// Scripts à fichier du document : (fichier, contenu).
template <typename Doc, typename Fn> void ForEachScriptFile(Doc &doc, Fn &&fn) {
	if (!doc.Game().scriptFile.IsEmpty())
		fn(doc.Game().scriptFile, doc.Game().script);
	for (auto &e : doc.Entities())
		if (!e.behavior.scriptFile.IsEmpty())
			fn(e.behavior.scriptFile, e.behavior.script);
}

} // namespace

Option<String> Document::SaveObject(EntityId id, const std::filesystem::path &file, String description) const {
	const Entity *e = Find(id);
	if (!e)
		return Some(Phrase("sandbox.msg.object.group.not.found"));
	dataio::NodePtr o = dataio::Node::MakeObject();
	o->Set("format", dataio::Node::MakeString(std::string("sandbox.object")));
	o->Set("version", dataio::Node::MakeInt(int64_t(1)));
	o->Set("name", dataio::Node::MakeString(std::string(e->name)));
	o->Set("description", dataio::Node::MakeString(std::string(description)));
	dataio::NodePtr palette = dataio::Node::MakeArray(); // palette du modèle : rapprochée par nom à l'insertion
	for (const modeling::Material &m : m_materials)
		palette->Push(modeling::MaterialToJson(m));
	o->Set("materials", std::move(palette));
	o->Set("model", ModelJson(e->model));
	Behavior behavior = e->behavior;
	behavior.scriptFile = String(); // script inclus : l'objet se suffit à lui-même
	if (behavior != Behavior{})
		o->Set("behavior", BehaviorJson(behavior));
	return WriteText(file, std::string(dataio::WriteJson(o, 1)));
}

Result<EntityId, String> Document::InsertObject(const std::filesystem::path &file, const math::FVector3 &at) {
	const Option<String> text = ReadText(file);
	if (!text)
		return Err(Phrase("sandbox.msg.cannot.read", file.string()));
	auto parsed = dataio::ParseJson(*text);
	if (!parsed)
		return Err(Phrase("sandbox.msg.object.invalid.json", parsed.Error().Format()));
	const dataio::NodePtr &j = parsed.Value();
	if ((*j)["format"]->AsString() != "sandbox.object")
		return Err(Phrase("sandbox.msg.object.format.sandbox.object.expected"));
	if (IsSceneTree(j)) { // ancien format : arbre importé puis greffé (identifiants, parents et matériaux rapprochés)
		auto sub = ImportSceneTree(j, file);
		if (sub.IsError())
			return Err(sub.Error());
		for (const modeling::Material &m : sub.Value().Materials())
			if (std::ranges::find(m_materials, m.name, &modeling::Material::name) == m_materials.end())
				m_materials.push_back(m);
		std::vector<std::pair<EntityId, EntityId>> ids; // importé → ajouté
		EntityId root = 0;
		for (const Entity &src : sub.Value().Entities()) {
			modeling::Model placed;
			placed.Materials() = m_materials;
			(void)placed.Append(src.model);
			Entity &added = AddEntity(src.parent ? src.name : UniqueName(std::string_view(src.name)), std::move(placed),
									  math::FMatrix4::Translation(at) * src.transform);
			added.type = src.type;
			added.behavior = src.behavior;
			ids.emplace_back(src.id, added.id);
			if (!root)
				root = added.id;
		}
		for (const Entity &src : sub.Value().Entities())
			if (src.parent)
				for (const auto &[from, to] : ids)
					if (from == src.parent)
						Find(std::ranges::find(ids, src.id, &std::pair<EntityId, EntityId>::first)->second)->parent = to;
		SyncMaterials();
		Touch();
		return root ? Result<EntityId, String>(Ok(root)) : Result<EntityId, String>(Err(Phrase("sandbox.msg.empty.object")));
	}
	// Palette de l'objet d'abord : son modèle y renvoie par indice.
	std::vector<modeling::Material> palette;
	for (const dataio::NodePtr &m : (*j)["materials"]->AsArray())
		palette.push_back(modeling::MaterialFromJson(m));
	auto model = JsonModel((*j)["model"], palette);
	if (!model)
		return Err(Phrase("sandbox.msg.object", model.Error()));
	model.Value().Materials() = palette;
	// Matériaux absents de la scène : ajoutés ; index des faces rapprochés par nom (Append).
	for (const modeling::Material &m : palette)
		if (std::ranges::find(m_materials, m.name, &modeling::Material::name) == m_materials.end())
			m_materials.push_back(m);
	modeling::Model placed;
	placed.Materials() = m_materials;
	(void)placed.Append(model.Value());
	const math::FAABB box = placed.Bounds();
	const math::FVector3 base = box.min.x <= box.max.x ? math::FVector3{(box.min.x + box.max.x) * 0.5f, box.min.y, (box.min.z + box.max.z) * 0.5f}
													   : math::FVector3{};
	const std::string name = std::string((*j)["name"]->AsString()).empty() ? file.stem().string() : std::string((*j)["name"]->AsString());
	Entity &e = AddEntity(UniqueName(name), std::move(placed), math::FMatrix4::Translation(at - base));
	e.behavior = JsonBehavior((*j)["behavior"]);
	SyncMaterials();
	Touch();
	return Ok(e.id);
}

std::span<const std::pair<std::string_view, modeling::Material>> MaterialPresets() {
	using generator::PatternKind;
	using modeling::Material;
	using modeling::MaterialKind;
	static const std::array<std::pair<std::string_view, Material>, 18> kPresets = {{
		{"sandbox.preset.oak", {.color = {0.76f, 0.57f, 0.36f, 1.f}, .textureScale = 1.2f, .roughness = 0.55f, .pattern = PatternKind::Wood, .accent = {0.52f, 0.34f, 0.19f, 1.f}, .bump = 0.002f}},
		{"sandbox.preset.parquet", {.color = {0.70f, 0.48f, 0.29f, 1.f}, .textureScale = 1.2f, .roughness = 0.35f, .pattern = PatternKind::Planks, .accent = {0.50f, 0.31f, 0.17f, 1.f}, .bump = 0.004f}},
		{"sandbox.preset.brick", {.color = {0.64f, 0.27f, 0.20f, 1.f}, .textureScale = 0.9f, .roughness = 0.9f, .pattern = PatternKind::Brick, .accent = {0.78f, 0.75f, 0.70f, 1.f}, .bump = 0.012f}},
		{"sandbox.preset.stone", {.color = {0.60f, 0.57f, 0.52f, 1.f}, .textureScale = 1.5f, .roughness = 0.9f, .pattern = PatternKind::Stone, .accent = {0.42f, 0.39f, 0.35f, 1.f}, .bump = 0.02f}},
		{"sandbox.preset.tiles", {.color = {0.90f, 0.91f, 0.90f, 1.f}, .textureScale = 0.8f, .roughness = 0.15f, .pattern = PatternKind::Tiles, .accent = {0.55f, 0.55f, 0.54f, 1.f}, .bump = 0.003f}},
		{"sandbox.preset.concrete", {.color = {0.62f, 0.62f, 0.60f, 1.f}, .textureScale = 2.f, .roughness = 0.9f, .pattern = PatternKind::Concrete, .accent = {0.72f, 0.71f, 0.68f, 1.f}, .bump = 0.004f}},
		{"sandbox.preset.marble", {.color = {0.93f, 0.92f, 0.90f, 1.f}, .textureScale = 1.5f, .roughness = 0.12f, .pattern = PatternKind::Marble, .accent = {0.45f, 0.46f, 0.50f, 1.f}}},
		{"sandbox.preset.checker", {.color = {0.10f, 0.10f, 0.11f, 1.f}, .textureScale = 1.f, .roughness = 0.2f, .pattern = PatternKind::Checker, .accent = {0.92f, 0.91f, 0.88f, 1.f}}},
		{"sandbox.preset.fabric", {.color = {0.27f, 0.36f, 0.52f, 1.f}, .textureScale = 0.25f, .roughness = 1.f, .pattern = PatternKind::Fabric, .accent = {0.35f, 0.45f, 0.62f, 1.f}, .bump = 0.003f}},
		{"sandbox.preset.grass", {.color = {0.25f, 0.42f, 0.14f, 1.f}, .textureScale = 1.5f, .roughness = 1.f, .pattern = PatternKind::Grass, .accent = {0.36f, 0.52f, 0.20f, 1.f}, .bump = 0.01f}},
		{"sandbox.preset.plaster", {.color = {0.93f, 0.91f, 0.86f, 1.f}, .roughness = 0.95f}},
		{"sandbox.preset.plastic", {.color = {0.80f, 0.16f, 0.14f, 1.f}, .roughness = 0.3f}},
		{"sandbox.preset.steel", {.color = {0.72f, 0.74f, 0.77f, 1.f}, .textureScale = 0.5f, .kind = MaterialKind::Metal, .roughness = 0.32f, .pattern = PatternKind::Brushed}},
		{"sandbox.preset.gold", {.color = {1.f, 0.84f, 0.50f, 1.f}, .kind = MaterialKind::Metal, .roughness = 0.2f}},
		{"sandbox.preset.copper", {.color = {0.95f, 0.70f, 0.60f, 1.f}, .kind = MaterialKind::Metal, .roughness = 0.3f}},
		{"sandbox.preset.mirror", {.color = {0.95f, 0.96f, 0.97f, 1.f}, .kind = MaterialKind::Metal, .roughness = 0.02f}},
		{"sandbox.preset.glass", {.color = {0.80f, 0.92f, 0.93f, 0.25f}, .kind = MaterialKind::Glass, .roughness = 0.05f}},
		{"sandbox.preset.light", {.color = {1.f, 0.90f, 0.72f, 1.f}, .kind = MaterialKind::Emissive, .strength = 6.f}},
	}};
	return kPresets;
}

std::span<const std::pair<std::string_view, EnvironmentSettings>> EnvironmentPresets() {
	static const std::array<std::pair<std::string_view, EnvironmentSettings>, 4> kPresets = [] {
		EnvironmentSettings day; // valeurs par défaut : ciel clair d'après-midi
		EnvironmentSettings sunset = day;
		sunset.zenith = {0.26f, 0.33f, 0.55f, 1.f};
		sunset.horizon = {0.98f, 0.62f, 0.38f, 1.f};
		sunset.ground = {0.38f, 0.30f, 0.26f, 1.f};
		sunset.sunColor = {1.f, 0.62f, 0.36f, 1.f};
		sunset.sunHour = 17.5f;
		sunset.sunIntensity = 1.6f;
		sunset.ambient = 0.7f;
		EnvironmentSettings night = day;
		night.zenith = {0.02f, 0.03f, 0.08f, 1.f};
		night.horizon = {0.07f, 0.09f, 0.16f, 1.f};
		night.ground = {0.04f, 0.04f, 0.05f, 1.f};
		night.sunColor = {0.62f, 0.70f, 1.f, 1.f}; // lune
		night.sunHour = 20.f;
		night.sunIntensity = 0.25f;
		night.ambient = 0.25f;
		night.exposure = 1.3f;
		EnvironmentSettings mist = day;
		mist.zenith = {0.70f, 0.73f, 0.76f, 1.f};
		mist.horizon = {0.82f, 0.84f, 0.85f, 1.f};
		mist.sunIntensity = 1.1f;
		mist.fog = {0.80f, 0.82f, 0.84f, 1.f};
		mist.fogDensity = 0.06f;
		return std::array<std::pair<std::string_view, EnvironmentSettings>, 4>{
			{{"sandbox.name.day", day}, {"sandbox.name.sunset", sunset}, {"sandbox.name.night", night}, {"sandbox.name.mist", mist}}};
	}();
	return kPresets;
}

Option<String> Document::Save(const String &path, const dataio::FileOptions &options) const {
	if (auto error = WriteText(path.c_str(), ToJson(), options))
		return error;
	const std::filesystem::path folder = std::filesystem::path(path.c_str()).parent_path();
	Option<String> failure = NONE;
	ForEachScriptFile(*this, [&](const String &file, const String &source) {
		if (auto error = WriteText(folder / file.c_str(), source); error && !failure)
			failure = std::move(error);
	});
	return failure;
}

Result<Document, String> Document::Load(const String &path) {
	const Option<String> text = ReadText(path.c_str());
	if (!text)
		return Err(Phrase("sandbox.msg.cannot.read", path));
	// Ancien sandbox : arbre de nœuds (« scene.tree ») importé en groupes imbriqués.
	auto parsed = dataio::ParseJson(*text);
	Result<Document, String> doc = parsed && IsSceneTree(parsed.Value()) ? ImportSceneTree(parsed.Value(), path.c_str()) : FromJson(*text);
	if (doc.IsError())
		return doc;
	const std::filesystem::path folder = std::filesystem::path(path.c_str()).parent_path();
	ForEachScriptFile(doc.Value(), [&](const String &file, String &source) {
		if (auto content = ReadText(folder / file.c_str()))
			source = std::move(*content);
		else
			source = String::Format("# Fichier introuvable : {} (créé à l'enregistrement)\n", file);
	});
	return doc;
}

void History::Push(const Document &before, String label) {
	m_undo.push_back({before, std::move(label)});
	if (m_undo.size() > m_capacity)
		m_undo.pop_front();
	m_redo.clear();
}

bool History::Undo(Document &doc) {
	if (m_undo.empty())
		return false;
	m_redo.push_back({std::move(doc), m_undo.back().label});
	doc = std::move(m_undo.back().state);
	m_undo.pop_back();
	doc.Touch();
	return true;
}

bool History::Redo(Document &doc) {
	if (m_redo.empty())
		return false;
	m_undo.push_back({std::move(doc), m_redo.back().label});
	doc = std::move(m_redo.back().state);
	m_redo.pop_back();
	doc.Touch();
	return true;
}

bool History::Revert(Document &doc) {
	if (m_undo.empty())
		return false;
	doc = std::move(m_undo.back().state);
	m_undo.pop_back();
	doc.Touch();
	return true;
}

void History::Clear() noexcept {
	m_undo.clear();
	m_redo.clear();
}

std::vector<String> History::UndoLabels() const {
	std::vector<String> out;
	out.reserve(m_undo.size());
	for (auto it = m_undo.rbegin(); it != m_undo.rend(); ++it)
		out.push_back(it->label);
	return out;
}

std::vector<String> History::RedoLabels() const {
	std::vector<String> out;
	out.reserve(m_redo.size());
	for (auto it = m_redo.rbegin(); it != m_redo.rend(); ++it)
		out.push_back(it->label);
	return out;
}

} // namespace sandbox
