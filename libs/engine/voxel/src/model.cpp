#include "voxel/model.hpp"

#include <algorithm>
#include <tuple>
#include <cmath>
#include <cstring>
#include <format>
#include <numbers>

#include <i18n/i18n.hpp>

namespace voxel {

namespace {

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;

math::FVector3 Vec3(const dataio::NodePtr &j, math::FVector3 def = {}) {
	if (!j->IsArray() || j->Size() < 3)
		return def;
	return {(*j)[0]->AsFloat(), (*j)[1]->AsFloat(), (*j)[2]->AsFloat()};
}

dataio::NodePtr Round(float v) { return dataio::Node::MakeFloat(std::round(double(v) * 10000.0) / 10000.0); }

dataio::NodePtr ToArray(const math::FVector3 &v) {
	dataio::NodePtr a = dataio::Node::MakeArray();
	a->Push(Round(v.x));
	a->Push(Round(v.y));
	a->Push(Round(v.z));
	return a;
}

/// Clés d'un objet JSON hors `known` → JSON compact (vide s'il n'y en a pas).
std::string ExtraKeys(const dataio::NodePtr &obj, std::initializer_list<std::string_view> known) {
	if (!obj->IsObject())
		return {};
	dataio::NodePtr extra = dataio::Node::MakeObject();
	bool any = false;
	for (const auto &[k, v] : obj->AsObject())
		if (std::ranges::find(known, std::string_view(k)) == known.end()) {
			extra->Set(k, v);
			any = true;
		}
	return any ? dataio::WriteJson(extra, -1) : std::string();
}

/// Fusionne les clés de `extra` (JSON compact) dans `obj`.
void MergeExtra(dataio::NodePtr &obj, std::string_view extra) {
	if (extra.empty())
		return;
	if (auto parsed = dataio::ParseJson(extra); parsed && parsed.Value()->IsObject())
		for (const auto &[k, v] : parsed.Value()->AsObject())
			obj->Set(k, v);
}

void RemoveKey(dataio::NodePtr &obj, std::string_view key) {
	if (!obj || !obj->IsObject())
		return;
	obj->Remove(std::string(key));
}

ModelPart &SinglePart(Model &m, std::string name) {
	m.parts.push_back({});
	m.parts.back().name = std::move(name);
	return m.parts.back();
}

} // namespace

const char *ModelFormatLabel(ModelFormat format) noexcept {
	switch (format) {
	case ModelFormat::Cube: return "cube";
	case ModelFormat::Cross: return "croix";
	case ModelFormat::Nodebox: return "nodebox";
	case ModelFormat::Boxes: return "json";
	case ModelFormat::Rig: return "rig";
	case ModelFormat::Obj: return "obj";
	case ModelFormat::B3d: return "b3d";
	}
	return "?";
}

// ── Model ────────────────────────────────────────────────────────────────────

AnimationTrack *Animation::Track(std::string_view part, bool create) {
	for (AnimationTrack &t : tracks)
		if (t.part == part)
			return &t;
	if (!create)
		return nullptr;
	tracks.push_back({std::string(part), {}, {}});
	return &tracks.back();
}

const AnimationTrack *Animation::Track(std::string_view part) const {
	for (const AnimationTrack &t : tracks)
		if (t.part == part)
			return &t;
	return nullptr;
}

int Model::FindPart(std::string_view name) const noexcept {
	for (size_t i = 0; i < parts.size(); ++i)
		if (parts[i].name == name)
			return int(i);
	return -1;
}

ModelBounds Model::Bounds() const noexcept {
	std::vector<ModelQuad> quads;
	BuildQuads(*this, {}, quads);
	if (quads.empty())
		return {};
	ModelBounds b{quads[0].p[0], quads[0].p[0]};
	for (const ModelQuad &q : quads)
		for (const math::FVector3 &p : q.p) {
			b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
			b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
		}
	return b;
}

size_t Model::BoxCount() const noexcept {
	size_t n = 0;
	for (const ModelPart &p : parts)
		n += p.boxes.size();
	return n;
}

size_t Model::TriangleCount() const noexcept {
	size_t n = 0;
	for (const ModelPart &p : parts)
		n += p.indices.size() / 3;
	return n;
}

bool Model::HasMeshes() const noexcept {
	return std::ranges::any_of(parts, [](const ModelPart &p) { return !p.indices.empty(); });
}

// ── Lecture ──────────────────────────────────────────────────────────────────

std::vector<ModelBox> ParseBoxList(const dataio::NodePtr &list) {
	std::vector<ModelBox> out;
	for (const dataio::NodePtr &entry : list->AsArray()) {
		const dataio::NodePtr &b = entry->IsObject() ? (*entry)["box"] : entry; // {"box": […], "cut": "up north"}
		if (!b->IsArray() || b->Size() < 6)
			continue;
		const math::FVector3 a{(*b)[0]->AsFloat(), (*b)[1]->AsFloat(), (*b)[2]->AsFloat()};
		const math::FVector3 c{(*b)[3]->AsFloat(), (*b)[4]->AsFloat(), (*b)[5]->AsFloat()};
		ModelBox box;
		box.from = {std::min(a.x, c.x), std::min(a.y, c.y), std::min(a.z, c.z)};
		box.size = math::FVector3{std::max(a.x, c.x), std::max(a.y, c.y), std::max(a.z, c.z)} - box.from;
		if (b->Size() >= 8) // décalage de la texture (1/16 d'image)
			box.uv = {(*b)[6]->AsFloat(), (*b)[7]->AsFloat()};
		if (entry->IsObject()) {
			const dataio::NodePtr &cut = (*entry)["cut"];
			size_t n = 0;
			const auto add = [&](std::string_view name) {
				if (const std::optional<BoxCut> edge = CutFromName(name); edge && n < box.cuts.size())
					box.cuts[n++] = *edge;
			};
			if (cut->IsArray())
				for (const dataio::NodePtr &one : cut->AsArray())
					add(one->AsString());
			else
				add(cut->AsString());
		}
		out.push_back(box);
	}
	return out;
}

Result<Model, std::string> ParseNodebox(const dataio::NodePtr &nodebox) {
	dataio::NodePtr list = nodebox;
	if (nodebox->IsObject()) {
		list = nodebox->Get("fixed");
		if (!list)
			return Err(i18n::Msg("voxel.model.error.no_fixed_list"));
	}
	if (!list->IsArray())
		return Err(i18n::Msg("voxel.model.error.box_list_expected"));
	Model m;
	m.format = ModelFormat::Nodebox;
	SinglePart(m, "nodebox").boxes = ParseBoxList(list);
	if (m.parts[0].boxes.empty())
		return Err(i18n::Msg("voxel.model.error.empty_nodebox"));
	return Ok(std::move(m));
}

Model MakeCubeModel() {
	Model m;
	m.format = ModelFormat::Cube;
	ModelBox b;
	b.from = {-0.5f, -0.5f, -0.5f};
	SinglePart(m, "cube").boxes.push_back(b);
	return m;
}

Model MakeCrossModel() {
	Model m;
	m.format = ModelFormat::Cross;
	ModelPart &p = SinglePart(m, "cross");
	const float h = 0.5f;
	const math::FVector3 corners[2][4] = {
		{{-h, h, -h}, {h, h, h}, {h, -h, h}, {-h, -h, -h}},
		{{-h, h, h}, {h, h, -h}, {h, -h, -h}, {-h, -h, h}},
	};
	const math::FVector2 uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
	for (const auto &plane : corners) {
		const uint32_t base = uint32_t(p.vertices.size());
		for (int i = 0; i < 4; ++i)
			p.vertices.push_back({plane[i], uv[i]});
		for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u})
			p.indices.push_back(base + i);
	}
	return m;
}

/// Noms des faces dans le JSON des rigs (ordre `BoxFace`), comme dans Blockbench.
static constexpr const char *kFaceNames[6] = {"east", "west", "up", "down", "south", "north"};

Result<Model, std::string> ParseRig(const dataio::NodePtr &def) {
	dataio::NodePtr parts = def->Get("parts");
	if (!parts || !parts->IsArray())
		return Err(i18n::Msg("voxel.model.error.no_parts"));
	Model m;
	m.id = std::string((*def)["id"]->AsString());
	m.format = ModelFormat::Rig;
	m.unitsPerBlock = 16.f;
	m.boxUv = true;
	if (const dataio::NodePtr &ts = (*def)["textureSize"]; ts->IsArray() && ts->Size() >= 2) {
		m.textureWidth = int(std::max<int64_t>(1, (*ts)[0]->AsInt(64)));
		m.textureHeight = int(std::max<int64_t>(1, (*ts)[1]->AsInt(32)));
	} else {
		m.textureWidth = 64;
		m.textureHeight = 32;
	}
	for (const dataio::NodePtr &pj : parts->AsArray()) {
		ModelPart p;
		p.name = std::string((*pj)["name"]->AsString());
		if (p.name.empty())
			p.name = std::format("part{}", m.parts.size());
		p.pivot = Vec3((*pj)["pivot"]);
		p.rotation = Vec3((*pj)["rotation"]);
		for (const dataio::NodePtr &bj : (*pj)["boxes"]->AsArray()) {
			ModelBox b;
			b.from = Vec3((*bj)["from"]);
			b.size = Vec3((*bj)["size"], {1, 1, 1});
			if (const dataio::NodePtr &uv = (*bj)["uv"]; uv->IsArray() && uv->Size() >= 2)
				b.uv = {(*uv)[0]->AsFloat(), (*uv)[1]->AsFloat()};
			b.inflate = (*bj)["inflate"]->AsFloat(0.f);
			b.mirror = (*bj)["mirror"]->AsBool(false);
			if (const dataio::NodePtr faces = bj->Get("faces"); faces && faces->IsObject())
				for (size_t f = 0; f < 6; ++f) {
					const dataio::NodePtr fj = faces->Get(kFaceNames[f]);
					const dataio::NodePtr uv = fj ? fj->Get("uv") : nullptr;
					if (!uv || !uv->IsArray() || uv->Size() < 4)
						continue;
					const auto &v = uv->AsArray();
					b.faces[f] = FaceUv{{v[0]->AsFloat(), v[1]->AsFloat(), v[2]->AsFloat(), v[3]->AsFloat()}, uint8_t(((*fj)["rotation"]->AsInt(0) / 90) & 3)};
				}
			b.extra = ExtraKeys(bj, {"from", "size", "uv", "inflate", "mirror", "faces"});
			p.boxes.push_back(std::move(b));
		}
		p.extra = ExtraKeys(pj, {"name", "pivot", "rotation", "boxes"});
		auto motion = [&](const char *key, bool offset) {
			PartMotion mo;
			if (const dataio::NodePtr &j = (*pj)[key]; j->IsArray() && j->Size() >= 3) {
				const std::string_view axis = (*j)[0]->AsString("x");
				mo = {axis == "y" ? 1 : axis == "z" ? 2 : 0, (*j)[1]->AsFloat(), (*j)[2]->AsFloat(), j->Size() >= 4 ? std::max(0.01f, (*j)[3]->AsFloat(2.5f)) : 2.5f, offset};
			}
			return mo;
		};
		p.walk = motion("walk", false);
		p.idle = motion("idle", false);
		p.walkPos = motion("walk_pos", true);
		p.idlePos = motion("idle_pos", true);
		p.look = (*pj)["look"]->AsBool(false);
		m.parts.push_back(std::move(p));
	}
	if (const dataio::NodePtr anims = def->Get("animations"))
		m.animations = ParseAnimations(anims);
	if (const dataio::NodePtr me = def->Get("mechanic"); me && me->IsObject()) {
		ModelMechanic mm;
		mm.type = std::string((*me)["type"]->AsString());
		mm.animation = std::string((*me)["animation"]->AsString());
		mm.toggle = (*me)["toggle"]->AsBool(true);
		if (!mm.type.empty())
			m.mechanic = std::move(mm);
	}
	return Ok(std::move(m));
}

Result<Model, std::string> ParseBoxesModel(const dataio::NodePtr &def) {
	const dataio::NodePtr &data = (*def)["data"];
	dataio::NodePtr boxes = data->IsObject() ? data->Get("boxes") : def->Get("boxes");
	if (!boxes || !boxes->IsArray())
		return Err(i18n::Msg("voxel.model.error.no_boxes"));
	Model m;
	m.id = std::string((*def)["id"]->AsString());
	m.format = ModelFormat::Boxes;
	SinglePart(m, "boxes").boxes = ParseBoxList(boxes);
	if (const dataio::NodePtr anims = def->Get("animations"))
		m.animations = ParseAnimations(anims);
	return Ok(std::move(m));
}

Result<Model, std::string> ParseObj(std::string_view text) {
	Model m;
	m.format = ModelFormat::Obj;
	std::vector<math::FVector3> positions;
	std::vector<math::FVector2> uvs;
	ModelPart *part = nullptr;
	// Rang de l'image : ordre d'apparition des matières (`usemtl`), chacune une fois par groupe `g`.
	std::vector<std::pair<std::string, std::string>> materials;
	std::pair<std::string, std::string> used;
	std::string pending = "mesh"; // nom de la partie que la prochaine face ouvrira
	const auto materialOf = [&] {
		const auto it = std::ranges::find(materials, used);
		if (it != materials.end())
			return int(it - materials.begin());
		materials.push_back(used);
		return int(materials.size()) - 1;
	};
	auto current = [&]() -> ModelPart & {
		if (!part) {
			m.parts.push_back({});
			m.parts.back().name = pending;
			m.parts.back().material = materialOf();
			part = &m.parts.back();
		}
		return *part;
	};
	auto number = [](std::string_view &s) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
			s.remove_prefix(1);
		const char *b = s.data(), *e = s.data() + s.size();
		char *end = nullptr;
		std::string tmp(b, size_t(std::min<ptrdiff_t>(e - b, 64)));
		const float v = std::strtof(tmp.c_str(), &end);
		const size_t length = size_t(end - tmp.c_str());
		s.remove_prefix(std::min(length, s.size()));
		return v;
	};
	size_t lineNo = 0;
	while (!text.empty()) {
		const size_t nl = text.find('\n');
		std::string_view line = text.substr(0, nl);
		text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
		++lineNo;
		if (!line.empty() && line.back() == '\r')
			line.remove_suffix(1);
		while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
			line.remove_prefix(1);
		if (line.starts_with("v ")) {
			line.remove_prefix(2);
			const float x = number(line), y = number(line), z = number(line);
			positions.push_back({x, y, z});
		} else if (line.starts_with("vt ")) {
			line.remove_prefix(3);
			const float u = number(line), v = number(line);
			uvs.push_back({u, 1.f - v});
		} else if (line.starts_with("o ") || line.starts_with("g ")) {
			std::string name(line.substr(2));
			while (!name.empty() && name.back() == ' ')
				name.pop_back();
			if (line.front() == 'g')
				used.second = name;
			pending = name.empty() ? std::format("part{}", m.parts.size() + 1) : name;
			part = nullptr;
		} else if (line.starts_with("usemtl ")) {
			used.first = std::string(line.substr(7));
			part = nullptr; // même groupe, autre image
		} else if (line.starts_with("f ")) {
			line.remove_prefix(2);
			std::vector<MeshVertex> poly;
			while (!line.empty()) {
				while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
					line.remove_prefix(1);
				if (line.empty())
					break;
				const size_t sp = line.find_first_of(" \t");
				std::string_view tok = line.substr(0, sp);
				line.remove_prefix(sp == std::string_view::npos ? line.size() : sp);
				const size_t s1 = tok.find('/');
				const long vi = std::strtol(std::string(tok.substr(0, s1)).c_str(), nullptr, 10);
				long ti = 0;
				if (s1 != std::string_view::npos) {
					const std::string_view rest = tok.substr(s1 + 1);
					const size_t s2 = rest.find('/');
					if (s2 != 0)
						ti = std::strtol(std::string(rest.substr(0, s2)).c_str(), nullptr, 10);
				}
				const long pIndex = vi < 0 ? long(positions.size()) + vi : vi - 1;
				const long tIndex = ti < 0 ? long(uvs.size()) + ti : ti - 1;
				if (pIndex < 0 || size_t(pIndex) >= positions.size())
					return Err(i18n::Msg("voxel.model.error.unknown_vertex", lineNo, vi));
				MeshVertex v{positions[size_t(pIndex)], {}};
				if (ti != 0 && tIndex >= 0 && size_t(tIndex) < uvs.size())
					v.uv = uvs[size_t(tIndex)];
				poly.push_back(v);
			}
			if (poly.size() < 3)
				continue;
			ModelPart &p = current();
			const uint32_t base = uint32_t(p.vertices.size());
			p.vertices.insert(p.vertices.end(), poly.begin(), poly.end());
			for (uint32_t i = 1; i + 1 < uint32_t(poly.size()); ++i) { // éventail
				p.indices.push_back(base);
				p.indices.push_back(base + i);
				p.indices.push_back(base + i + 1);
			}
		}
	}
	std::erase_if(m.parts, [](const ModelPart &p) { return p.indices.empty(); });
	if (m.parts.empty())
		return Err(i18n::Msg("voxel.model.error.no_face"));
	return Ok(std::move(m));
}

// ── Blitz3D (.b3d) ───────────────────────────────────────────────────────────

namespace {

struct B3dReader {
	std::span<const uint8_t> bytes;
	size_t pos = 0;
	bool ok = true;

	template <typename T> T Read() {
		T v{};
		if (pos + sizeof(T) > bytes.size()) {
			ok = false;
			pos = bytes.size();
			return v;
		}
		std::memcpy(&v, bytes.data() + pos, sizeof(T));
		pos += sizeof(T);
		return v;
	}
	std::string CString() {
		std::string s;
		while (pos < bytes.size() && bytes[pos] != 0)
			s.push_back(char(bytes[pos++]));
		++pos;
		return s;
	}
	bool Tag(char out[5], uint32_t &len) {
		if (pos + 8 > bytes.size())
			return false;
		std::memcpy(out, bytes.data() + pos, 4);
		out[4] = 0;
		pos += 4;
		len = Read<uint32_t>();
		return ok;
	}
};

/// Échange la gauche et la droite d'un maillage (repère gaucher ↔ droitier), squelette compris.
void Mirror(Model &m) {
	const auto turn = [](math::FVector4 q) { return math::FVector4{q.x, -q.y, -q.z, q.w}; };
	for (ModelPart &p : m.parts) {
		for (MeshVertex &v : p.vertices)
			v.position.x = -v.position.x;
		for (size_t i = 0; i + 2 < p.indices.size(); i += 3)
			std::swap(p.indices[i + 1], p.indices[i + 2]);
	}
	if (!m.skeleton)
		return;
	auto flipped = std::make_shared<Skeleton>(*m.skeleton);
	for (Bone &b : flipped->bones) {
		b.rest.position.x = -b.rest.position.x;
		b.rest.rotation = turn(b.rest.rotation);
		for (Bone::Key &k : b.positions)
			k.value.x = -k.value.x;
		for (Bone::Key &k : b.rotations)
			k.value = turn(k.value);
		for (int c = 0; c < 4; ++c)
			for (int l = 0; l < 3; ++l)
				if ((c == 0) != (l == 0))
					b.fromRest.m[c][l] = -b.fromRest.m[c][l];
	}
	m.skeleton = std::move(flipped);
}

/// Fichier B3D lu à plat : nœuds (os), maillages et poids.
struct B3dScene {
	struct Mesh {
		int node = -1;
		std::vector<MeshVertex> vertices;
		std::vector<std::vector<uint32_t>> triangles; // une liste par bloc TRIS : une matière chacune
	};
	struct Weight {
		int mesh, node;
		uint32_t vertex;
		float weight;
	};
	std::vector<Bone> nodes;
	std::vector<Mesh> meshes;
	std::vector<Weight> weights;
	float fps = 0.f;
	int frames = 0;
};

/// Imbrication maximale des nœuds B3D (fichier non fiable : récursion et chaîne de parents).
constexpr int kMaxB3dDepth = 64;
constexpr size_t kMaxB3dNodes = 4096;

/// Quaternion du fichier (w, x, y, z), dans le sens de rotation de Blitz3D, vers x, y, z, w.
math::FVector4 ReadB3dRotation(B3dReader &r) {
	const float w = r.Read<float>(), x = r.Read<float>(), y = r.Read<float>(), z = r.Read<float>();
	const float length = std::sqrt(x * x + y * y + z * z + w * w);
	return length > 1e-6f ? math::FVector4{-x / length, -y / length, -z / length, w / length} : math::FVector4{0, 0, 0, 1};
}

math::FVector3 ReadB3dVector(B3dReader &r) {
	const float x = r.Read<float>(), y = r.Read<float>(), z = r.Read<float>();
	return {x, y, z};
}

void ReadB3dMesh(B3dReader &r, size_t end, B3dScene::Mesh &mesh) {
	(void)r.Read<int32_t>(); // brosse
	while (r.ok && r.pos + 8 <= end) {
		char tag[5];
		uint32_t len = 0;
		if (!r.Tag(tag, len))
			break;
		const size_t chunkEnd = std::min(r.pos + len, end);
		if (std::strcmp(tag, "VRTS") == 0) {
			const int32_t flags = r.Read<int32_t>();
			const int32_t sets = r.Read<int32_t>();
			const int32_t setSize = r.Read<int32_t>();
			// Format : au plus 8 jeux de coordonnées de 1 à 4 composantes. Hors bornes,
			// le produit `sets * setSize` déborderait (UB) : fichier rejeté.
			if (sets < 0 || sets > 8 || setSize < 0 || setSize > 4) {
				r.ok = false;
				break;
			}
			const size_t stride = size_t(12 + ((flags & 1) ? 12 : 0) + ((flags & 2) ? 16 : 0)) + size_t(sets * setSize) * 4;
			while (r.ok && r.pos + stride <= chunkEnd) {
				MeshVertex v{};
				v.position = ReadB3dVector(r);
				r.pos += size_t(((flags & 1) ? 12 : 0) + ((flags & 2) ? 16 : 0));
				if (sets > 0 && setSize >= 2) {
					v.uv = {r.Read<float>(), r.Read<float>()};
					r.pos += size_t(sets * setSize - 2) * 4;
				} else {
					r.pos += size_t(sets * setSize) * 4;
				}
				mesh.vertices.push_back(v);
			}
		} else if (std::strcmp(tag, "TRIS") == 0) {
			(void)r.Read<int32_t>(); // brosse
			std::vector<uint32_t> &list = mesh.triangles.emplace_back();
			while (r.ok && r.pos + 12 <= chunkEnd) {
				const int32_t a = r.Read<int32_t>(), b = r.Read<int32_t>(), c = r.Read<int32_t>();
				if (a >= 0 && b >= 0 && c >= 0 && size_t(std::max({a, b, c})) < mesh.vertices.size())
					list.insert(list.end(), {uint32_t(a), uint32_t(b), uint32_t(c)});
			}
		}
		r.pos = chunkEnd;
	}
}

void ReadB3dKeys(B3dReader &r, size_t end, Bone &bone) {
	const int32_t flags = r.Read<int32_t>();
	if (!(flags & 7))
		return;
	while (r.ok && r.pos + 4 <= end) {
		const float frame = float(r.Read<int32_t>()) - 1.f; // le fichier compte à partir de 1
		if (flags & 1)
			bone.positions.push_back({frame, {ReadB3dVector(r), 0.f}});
		if (flags & 2)
			bone.scales.push_back({frame, {ReadB3dVector(r), 0.f}});
		if (flags & 4)
			bone.rotations.push_back({frame, ReadB3dRotation(r)});
	}
}

void ReadB3dNode(B3dReader &r, size_t end, int parent, int mesh, B3dScene &scene, int depth) {
	if (depth > kMaxB3dDepth || scene.nodes.size() >= kMaxB3dNodes) {
		r.ok = false;
		return;
	}
	const int index = int(scene.nodes.size());
	Bone &node = scene.nodes.emplace_back();
	node.name = r.CString();
	node.parent = parent;
	node.rest.position = ReadB3dVector(r);
	node.rest.scale = ReadB3dVector(r);
	node.rest.rotation = ReadB3dRotation(r);
	while (r.ok && r.pos + 8 <= end) {
		char tag[5];
		uint32_t len = 0;
		if (!r.Tag(tag, len))
			break;
		const size_t chunkEnd = std::min(r.pos + len, end);
		if (std::strcmp(tag, "MESH") == 0) {
			mesh = int(scene.meshes.size());
			scene.meshes.emplace_back().node = index;
			ReadB3dMesh(r, chunkEnd, scene.meshes.back());
		} else if (std::strcmp(tag, "BONE") == 0) {
			while (r.ok && r.pos + 8 <= chunkEnd) {
				const uint32_t vertex = r.Read<uint32_t>();
				const float weight = r.Read<float>();
				if (mesh >= 0 && weight > 0.f && std::isfinite(weight))
					scene.weights.push_back({mesh, index, vertex, weight});
			}
		} else if (std::strcmp(tag, "KEYS") == 0) {
			ReadB3dKeys(r, chunkEnd, scene.nodes[size_t(index)]);
		} else if (std::strcmp(tag, "ANIM") == 0) {
			(void)r.Read<int32_t>();
			scene.frames = r.Read<int32_t>();
			scene.fps = r.Read<float>();
		} else if (std::strcmp(tag, "NODE") == 0) {
			ReadB3dNode(r, chunkEnd, index, mesh, scene, depth + 1);
		}
		r.pos = chunkEnd;
	}
}

math::FVector4 SampleBone(std::span<const Bone::Key> keys, float frame, bool rotation) noexcept {
	const auto next = std::ranges::upper_bound(keys, frame, {}, &Bone::Key::frame);
	if (next == keys.begin())
		return keys.front().value;
	const Bone::Key &a = *(next - 1);
	if (next == keys.end())
		return a.value;
	const float k = (frame - a.frame) / std::max(next->frame - a.frame, 1e-6f);
	const float side = rotation && a.value.Dot(next->value) < 0.f ? -1.f : 1.f; // par le plus court chemin
	math::FVector4 v = a.value * (1.f - k);
	const math::FVector4 w = next->value * (k * side);
	v = {v.x + w.x, v.y + w.y, v.z + w.z, v.w + w.w};
	if (rotation)
		v = v * (1.f / std::max(std::sqrt(v.Dot(v)), 1e-6f));
	return v;
}

/// Inverse d'une matrice affine (dernière ligne 0 0 0 1).
math::FMatrix4 InverseAffine(const math::FMatrix4 &a) noexcept {
	const math::FVector3 x{a.m[0][0], a.m[0][1], a.m[0][2]}, y{a.m[1][0], a.m[1][1], a.m[1][2]}, z{a.m[2][0], a.m[2][1], a.m[2][2]}, t{a.m[3][0], a.m[3][1], a.m[3][2]};
	const float volume = x.Dot(y.Cross(z)), k = std::fabs(volume) > 1e-12f ? 1.f / volume : 0.f;
	const math::FVector3 r0 = y.Cross(z) * k, r1 = z.Cross(x) * k, r2 = x.Cross(y) * k; // lignes de l'inverse
	math::FMatrix4 out = math::FMatrix4::Identity();
	for (int c = 0; c < 3; ++c) {
		out.m[c][0] = r0[c];
		out.m[c][1] = r1[c];
		out.m[c][2] = r2[c];
	}
	out.m[3][0] = -r0.Dot(t);
	out.m[3][1] = -r1.Dot(t);
	out.m[3][2] = -r2.Dot(t);
	return out;
}

} // namespace

math::FMatrix4 Bone::Pose::Matrix() const noexcept {
	const math::FVector3 u{rotation.x, rotation.y, rotation.z};
	const auto turn = [&](const math::FVector3 &v) {
		const math::FVector3 t = u.Cross(v) * 2.f;
		return v + t * rotation.w + u.Cross(t);
	};
	const math::FVector3 axes[3] = {turn({scale.x, 0, 0}), turn({0, scale.y, 0}), turn({0, 0, scale.z})};
	math::FMatrix4 m = math::FMatrix4::Translation(position);
	for (int c = 0; c < 3; ++c)
		for (int l = 0; l < 3; ++l)
			m.m[c][l] = axes[c][l];
	return m;
}

Bone::Pose Bone::At(float frame) const noexcept {
	Pose p = rest;
	if (!positions.empty())
		p.position = SampleBone(positions, frame, false).Xyz();
	if (!scales.empty())
		p.scale = SampleBone(scales, frame, false).Xyz();
	if (!rotations.empty())
		p.rotation = SampleBone(rotations, frame, true);
	return p;
}

void Skeleton::Pose(float frame, std::vector<math::FMatrix4> &out) const {
	out.resize(bones.size());
	for (size_t i = 0; i < bones.size(); ++i) { // les parents viennent d'abord
		const math::FMatrix4 local = bones[i].At(frame).Matrix();
		out[i] = bones[i].parent >= 0 ? out[size_t(bones[i].parent)] * local : local;
	}
	for (size_t i = 0; i < bones.size(); ++i)
		out[i] = out[i] * bones[i].fromRest;
}

int Skeleton::Find(std::string_view name) const noexcept {
	const auto it = std::ranges::find(bones, name, &Bone::name);
	return it == bones.end() ? -1 : int(it - bones.begin());
}

Result<Model, std::string> ParseB3d(std::span<const uint8_t> bytes) {
	B3dReader r{bytes};
	char tag[5];
	uint32_t len = 0;
	if (!r.Tag(tag, len) || std::strcmp(tag, "BB3D") != 0)
		return Err(i18n::Msg("voxel.model.error.b3d_header"));
	const size_t end = std::min(bytes.size(), r.pos + len);
	(void)r.Read<int32_t>(); // version
	B3dScene scene;
	while (r.ok && r.pos + 8 <= end) {
		if (!r.Tag(tag, len))
			break;
		const size_t chunkEnd = std::min(end, r.pos + len);
		if (std::strcmp(tag, "NODE") == 0)
			ReadB3dNode(r, chunkEnd, -1, -1, scene, 0);
		r.pos = chunkEnd;
	}

	auto skeleton = std::make_shared<Skeleton>();
	bool animated = false;
	std::vector<math::FMatrix4> rest(scene.nodes.size());
	for (size_t i = 0; i < scene.nodes.size(); ++i) {
		Bone &b = scene.nodes[i];
		rest[i] = b.rest.Matrix();
		if (b.parent >= 0)
			rest[i] = rest[size_t(b.parent)] * rest[i];
		b.fromRest = InverseAffine(rest[i]);
		for (auto *keys : {&b.positions, &b.scales, &b.rotations}) {
			std::ranges::stable_sort(*keys, {}, &Bone::Key::frame);
			animated = animated || !keys->empty();
			if (!keys->empty())
				skeleton->frames = std::max(skeleton->frames, keys->back().frame);
		}
	}

	Model m;
	m.format = ModelFormat::B3d;
	int material = 0;
	for (size_t mi = 0; mi < scene.meshes.size(); ++mi) {
		B3dScene::Mesh &mesh = scene.meshes[mi];
		const std::string &name = scene.nodes[size_t(mesh.node)].name;
		for (MeshVertex &v : mesh.vertices)
			v.position = rest[size_t(mesh.node)].TransformPoint(v.position);
		std::vector<VertexSkin> skin;
		if (animated) {
			skin.resize(mesh.vertices.size());
			for (const B3dScene::Weight &w : scene.weights) {
				if (w.mesh != int(mi) || w.vertex >= skin.size())
					continue;
				VertexSkin &s = skin[w.vertex];
				const size_t least = size_t(std::ranges::min_element(s.weights) - s.weights.begin());
				if (w.weight > s.weights[least]) {
					s.weights[least] = w.weight;
					s.bones[least] = uint16_t(w.node);
				}
			}
			for (VertexSkin &s : skin) {
				const float sum = s.weights[0] + s.weights[1] + s.weights[2] + s.weights[3];
				if (sum <= 0.f)
					s = {{uint16_t(mesh.node)}, {1.f}}; // sans os : suit le nœud de son maillage
				else
					for (float &w : s.weights)
						w /= sum;
			}
		}
		for (const std::vector<uint32_t> &triangles : mesh.triangles) {
			ModelPart p;
			p.name = name.empty() ? std::format("mesh{}", m.parts.size()) : name;
			p.material = material++;
			std::vector<uint32_t> placed(mesh.vertices.size(), UINT32_MAX);
			for (const uint32_t i : triangles) {
				if (placed[i] == UINT32_MAX) {
					placed[i] = uint32_t(p.vertices.size());
					p.vertices.push_back(mesh.vertices[i]);
					if (animated)
						p.skin.push_back(skin[i]);
				}
				p.indices.push_back(placed[i]);
			}
			if (!p.indices.empty())
				m.parts.push_back(std::move(p));
		}
	}
	if (m.parts.empty())
		return Err(i18n::Msg("voxel.model.error.b3d_no_mesh"));
	if (animated) {
		skeleton->fps = scene.fps > 0.f ? scene.fps : 30.f;
		skeleton->bones = std::move(scene.nodes);
		m.skeleton = std::move(skeleton);
	}
	Mirror(m); // le repère du format est gaucher
	return Ok(std::move(m));
}

std::vector<ModelBox> ParseCollision(const dataio::NodePtr &blockDef, const Model &shape) {
	const dataio::NodePtr &col = (*(*blockDef)["physics"])["collision"];
	if (!col->IsObject())
		return {};
	const std::string_view kind = (*col)["shape"]->AsString((*col)["type"]->AsString());
	if (kind == "FROM_NODEBOX") {
		std::vector<ModelBox> out;
		for (const ModelPart &p : shape.parts)
			out.insert(out.end(), p.boxes.begin(), p.boxes.end());
		return out;
	}
	if (const dataio::NodePtr fixed = col->Get("fixed"))
		return ParseBoxList(fixed);
	return {};
}

std::vector<Animation> ParseAnimations(const dataio::NodePtr &list) {
	std::vector<Animation> out;
	auto keys = [](const dataio::NodePtr &arr) {
		std::vector<Keyframe> k;
		for (const dataio::NodePtr &e : arr->AsArray())
			if (e->IsArray() && e->Size() >= 4)
				k.push_back({(*e)[0]->AsFloat(), {(*e)[1]->AsFloat(), (*e)[2]->AsFloat(), (*e)[3]->AsFloat()}});
		std::ranges::sort(k, {}, &Keyframe::time);
		return k;
	};
	for (const dataio::NodePtr &a : list->AsArray()) {
		Animation anim;
		anim.name = std::string((*a)["name"]->AsString("animation"));
		anim.length = std::max(0.05f, (*a)["length"]->AsFloat(1.f));
		anim.loop = (*a)["loop"]->AsBool(true);
		for (const dataio::NodePtr &t : (*a)["tracks"]->AsArray())
			anim.tracks.push_back({std::string((*t)["part"]->AsString()), keys((*t)["rotation"]), keys((*t)["position"])});
		if (const dataio::NodePtr r = a->Get("root"); r && r->IsObject())
			anim.root = {"", keys((*r)["rotation"]), keys((*r)["position"])};
		out.push_back(std::move(anim));
	}
	return out;
}

// ── Écriture ─────────────────────────────────────────────────────────────────

dataio::NodePtr BoxListToJson(std::span<const ModelBox> boxes) {
	dataio::NodePtr list = dataio::Node::MakeArray();
	for (const ModelBox &b : boxes) {
		dataio::NodePtr e = dataio::Node::MakeArray();
		const math::FVector3 to = b.To();
		for (float v : {b.from.x, b.from.y, b.from.z, to.x, to.y, to.z})
			e->Push(Round(v));
		if (b.uv.x != 0.f || b.uv.y != 0.f) {
			e->Push(Round(b.uv.x));
			e->Push(Round(b.uv.y));
		}
		if (!HasCut(b.cuts)) {
			list->Push(std::move(e));
			continue;
		}
		dataio::NodePtr names = dataio::Node::MakeArray();
		for (const BoxCut &c : b.cuts)
			if (c != BoxCut{})
				names->Push(dataio::Node::MakeString(CutName(c)));
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("box", std::move(e));
		o->Set("cut", names->Size() == 1 ? (*names)[0] : names);
		list->Push(std::move(o));
	}
	return list;
}

dataio::NodePtr BoxListToJson(const Model &model) {
	std::vector<ModelBox> all;
	for (const ModelPart &p : model.parts)
		for (ModelBox b : p.boxes) {
			b.from = b.from * (1.f / model.unitsPerBlock);
			b.size = b.size * (1.f / model.unitsPerBlock);
			all.push_back(b);
		}
	return BoxListToJson(all);
}

dataio::NodePtr AnimationsToJson(std::span<const Animation> animations) {
	dataio::NodePtr list = dataio::Node::MakeArray();
	auto keys = [](const std::vector<Keyframe> &k) {
		dataio::NodePtr arr = dataio::Node::MakeArray();
		for (const Keyframe &f : k) {
			dataio::NodePtr e = dataio::Node::MakeArray();
			e->Push(Round(f.time));
			e->Push(Round(f.value.x));
			e->Push(Round(f.value.y));
			e->Push(Round(f.value.z));
			arr->Push(std::move(e));
		}
		return arr;
	};
	for (const Animation &a : animations) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		o->Set("name", dataio::Node::MakeString(a.name));
		o->Set("length", Round(a.length));
		o->Set("loop", dataio::Node::MakeBool(a.loop));
		dataio::NodePtr tracks = dataio::Node::MakeArray();
		for (const AnimationTrack &t : a.tracks) {
			if (t.rotation.empty() && t.position.empty())
				continue;
			dataio::NodePtr tj = dataio::Node::MakeObject();
			tj->Set("part", dataio::Node::MakeString(t.part));
			if (!t.rotation.empty())
				tj->Set("rotation", keys(t.rotation));
			if (!t.position.empty())
				tj->Set("position", keys(t.position));
			tracks->Push(std::move(tj));
		}
		o->Set("tracks", std::move(tracks));
		if (!a.root.rotation.empty() || !a.root.position.empty()) {
			dataio::NodePtr r = dataio::Node::MakeObject();
			if (!a.root.rotation.empty())
				r->Set("rotation", keys(a.root.rotation));
			if (!a.root.position.empty())
				r->Set("position", keys(a.root.position));
			o->Set("root", std::move(r));
		}
		list->Push(std::move(o));
	}
	return list;
}

dataio::NodePtr RigToJson(const Model &model, const dataio::NodePtr &original) {
	dataio::NodePtr def = (original && original->IsObject()) ? original : dataio::Node::MakeObject();
	if (!def->Get("type"))
		def->Set("type", dataio::Node::MakeString("model"));
	if (!def->Get("id"))
		def->Set("id", dataio::Node::MakeString(model.id));
	def->Set("format", dataio::Node::MakeString("rig"));
	dataio::NodePtr ts = dataio::Node::MakeArray();
	ts->Push(dataio::Node::MakeInt(int64_t(model.textureWidth)));
	ts->Push(dataio::Node::MakeInt(int64_t(model.textureHeight)));
	def->Set("textureSize", std::move(ts));
	dataio::NodePtr parts = dataio::Node::MakeArray();
	for (const ModelPart &p : model.parts) {
		dataio::NodePtr pj = dataio::Node::MakeObject();
		pj->Set("name", dataio::Node::MakeString(p.name));
		pj->Set("pivot", ToArray(p.pivot));
		if (p.rotation.x != 0 || p.rotation.y != 0 || p.rotation.z != 0)
			pj->Set("rotation", ToArray(p.rotation));
		dataio::NodePtr boxes = dataio::Node::MakeArray();
		for (const ModelBox &b : p.boxes) {
			dataio::NodePtr bj = dataio::Node::MakeObject();
			bj->Set("from", ToArray(b.from));
			bj->Set("size", ToArray(b.size));
			dataio::NodePtr uv = dataio::Node::MakeArray();
			uv->Push(Round(b.uv.x));
			uv->Push(Round(b.uv.y));
			bj->Set("uv", std::move(uv));
			if (b.inflate != 0)
				bj->Set("inflate", Round(b.inflate));
			if (b.mirror)
				bj->Set("mirror", dataio::Node::MakeBool(true));
			if (std::ranges::any_of(b.faces, [](const auto &f) { return f.has_value(); })) {
				dataio::NodePtr faces = dataio::Node::MakeObject();
				for (size_t f = 0; f < 6; ++f) {
					if (!b.faces[f])
						continue;
					dataio::NodePtr fj = dataio::Node::MakeObject(), rect = dataio::Node::MakeArray();
					const UvRect &r = b.faces[f]->rect;
					for (const float v : {r.u0, r.v0, r.u1, r.v1})
						rect->Push(Round(v));
					fj->Set("uv", std::move(rect));
					if (b.faces[f]->turns)
						fj->Set("rotation", dataio::Node::MakeInt(int64_t(b.faces[f]->turns) * 90));
					faces->Set(kFaceNames[f], std::move(fj));
				}
				bj->Set("faces", std::move(faces));
			}
			MergeExtra(bj, b.extra);
			boxes->Push(std::move(bj));
		}
		pj->Set("boxes", std::move(boxes));
		MergeExtra(pj, p.extra);
		parts->Push(std::move(pj));
	}
	def->Set("parts", std::move(parts));
	if (model.animations.empty())
		RemoveKey(def, "animations");
	else
		def->Set("animations", AnimationsToJson(model.animations));
	if (model.mechanic && !model.mechanic->type.empty()) {
		dataio::NodePtr me = dataio::Node::MakeObject();
		me->Set("type", dataio::Node::MakeString(model.mechanic->type));
		me->Set("animation", dataio::Node::MakeString(model.mechanic->animation));
		me->Set("toggle", dataio::Node::MakeBool(model.mechanic->toggle));
		def->Set("mechanic", std::move(me));
	} else {
		RemoveKey(def, "mechanic");
	}
	return def;
}

std::string ObjToText(const Model &model) {
	std::vector<ModelQuad> quads;
	BuildQuads(model, {}, quads);
	std::string out = std::format("# Exporté par Voxelia Studio : {}\n", model.id.empty() ? "modèle" : model.id);
	size_t vbase = 1;
	int lastPart = -2;
	for (const ModelQuad &q : quads) {
		if (q.part != lastPart) {
			lastPart = q.part;
			out += std::format("o {}\n", q.part >= 0 && size_t(q.part) < model.parts.size() ? model.parts[size_t(q.part)].name : "mesh");
		}
		const int n = q.box >= 0 ? 4 : 3;
		for (int i = 0; i < n; ++i)
			out += std::format("v {:.5f} {:.5f} {:.5f}\n", q.p[i].x, q.p[i].y, q.p[i].z);
		for (int i = 0; i < n; ++i)
			out += std::format("vt {:.5f} {:.5f}\n", q.uv[i].x, 1.f - q.uv[i].y);
		out += "f";
		for (int i = 0; i < n; ++i)
			out += std::format(" {}/{}", vbase + size_t(i), vbase + size_t(i));
		out += "\n";
		vbase += size_t(n);
	}
	return out;
}

Model ToRig(const Model &model) {
	Model r = model;
	r.format = ModelFormat::Rig;
	r.boxUv = true;
	r.unitsPerBlock = 16.f;
	const float s = 16.f / model.unitsPerBlock;
	// Blocs centrés (y de -0,5 à 0,5) → rig posé sur ses pieds (y de 0 à 16).
	const bool centered = model.format != ModelFormat::Rig;
	const math::FVector3 shift = centered ? math::FVector3{0, 0.5f * model.unitsPerBlock, 0} : math::FVector3{};
	for (ModelPart &p : r.parts) {
		p.pivot = (p.pivot + shift) * s;
		for (ModelBox &b : p.boxes) {
			b.from = (b.from + shift) * s;
			b.size = b.size * s;
		}
		for (MeshVertex &v : p.vertices)
			v.position = (v.position + shift) * s;
	}
	for (ModelBox &b : r.collision) {
		b.from = (b.from + shift) * s;
		b.size = b.size * s;
	}
	if (model.format != ModelFormat::Rig) {
		r.textureWidth = std::max(r.textureWidth, 64);
		r.textureHeight = std::max(r.textureHeight, 32);
	}
	return r;
}

// ── Animation ────────────────────────────────────────────────────────────────

math::FVector3 SampleKeys(std::span<const Keyframe> keys, float time) noexcept {
	if (keys.empty())
		return {};
	if (time <= keys.front().time)
		return keys.front().value;
	if (time >= keys.back().time)
		return keys.back().value;
	for (size_t i = 1; i < keys.size(); ++i)
		if (time <= keys[i].time) {
			const Keyframe &a = keys[i - 1], &b = keys[i];
			const float t = b.time > a.time ? (time - a.time) / (b.time - a.time) : 1.f;
			return a.value + (b.value - a.value) * t;
		}
	return keys.back().value;
}

void SetKey(std::vector<Keyframe> &keys, float time, const math::FVector3 &value) {
	for (Keyframe &k : keys)
		if (std::fabs(k.time - time) < 1e-3f) {
			k.value = value;
			return;
		}
	keys.push_back({time, value});
	std::ranges::sort(keys, {}, &Keyframe::time);
}

bool RemoveKey(std::vector<Keyframe> &keys, float time) noexcept {
	const auto n = std::erase_if(keys, [&](const Keyframe &k) { return std::fabs(k.time - time) < 1e-3f; });
	return n > 0;
}

std::vector<PartOffset> SamplePose(const Model &model, const Animation *animation, float time, float motionTime) {
	std::vector<PartOffset> pose(model.parts.size());
	if (animation) {
		float t = time;
		if (animation->loop && animation->length > 0)
			t = std::fmod(std::max(0.f, t), animation->length);
		for (size_t i = 0; i < model.parts.size(); ++i)
			if (const AnimationTrack *tr = animation->Track(model.parts[i].name)) {
				pose[i].rotation = SampleKeys(tr->rotation, t);
				pose[i].position = SampleKeys(tr->position, t);
			}
		if (animation->from >= 0.f)
			for (PartOffset &p : pose)
				p.frame = animation->from + (animation->to - animation->from) * std::clamp(t / std::max(animation->length, 1e-3f), 0.f, 1.f);
	}
	if (motionTime >= 0) // mouvements procéduraux des rigs : walk / idle
		ApplyMotion(model, {motionTime * 6.f, 1.f, motionTime, 0.f, 0.f}, pose);
	return pose;
}

const char *MotionStateId(MotionState s) noexcept {
	static constexpr const char *kIds[] = {"idle", "walk", "sprint", "jump", "fall", "swim", "sleep", "eat", "fly", "death"};
	return kIds[size_t(std::clamp(int(s), 0, int(MotionState::Count) - 1))];
}

const Animation *ClipFor(const Model &model, MotionState state) noexcept {
	const auto named = [&](MotionState wanted) -> const Animation * {
		const auto it = std::ranges::find(model.animations, std::string_view(MotionStateId(wanted)), &Animation::name);
		return it == model.animations.end() ? nullptr : &*it;
	};
	if (const Animation *own = named(state))
		return own;
	using enum MotionState;
	if (!model.skeleton)
		return state == Sprint ? named(Walk) : nullptr;
	const bool moving = state == Sprint || state == Swim || state == Fly || state == Jump;
	for (const MotionState other : moving ? std::initializer_list{Fly, Swim, Sprint, Walk, Idle} : std::initializer_list{Idle, Walk})
		if (const Animation *a = (other == Fly || other == Swim) && state != Fly && state != Swim ? nullptr : named(other))
			return a;
	return model.animations.empty() ? nullptr : &model.animations.front();
}

std::vector<Animation> ParseClips(const dataio::NodePtr &list, const Skeleton &skeleton) {
	std::vector<Animation> out;
	for (const dataio::NodePtr &c : list->AsArray()) {
		Animation a;
		a.name = std::string((*c)["name"]->AsString("animation"));
		a.from = std::max(0.f, (*c)["from"]->AsFloat(0.f));
		a.to = std::max(a.from, (*c)["to"]->AsFloat(skeleton.frames));
		a.length = std::max(0.05f, (a.to - a.from) / std::max(0.1f, (*c)["fps"]->AsFloat(skeleton.fps)));
		a.loop = (*c)["loop"]->AsBool(true);
		out.push_back(std::move(a));
	}
	return out;
}

std::optional<ModelBounds> PartBounds(const Model &model, std::string_view part) noexcept {
	if (part.empty())
		return std::nullopt;
	ModelBounds b{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
	const auto add = [&](const math::FVector3 &p) {
		b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
		b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
	};
	for (const ModelPart &p : model.parts) {
		if (p.name != part)
			continue;
		for (const ModelBox &box : p.boxes) {
			add(box.from);
			add(box.To());
		}
		for (const MeshVertex &v : p.vertices)
			add(v.position);
	}
	return b.min.x > b.max.x ? std::nullopt : std::optional(b);
}

ModelPiece ParsePiece(const dataio::NodePtr &json) {
	ModelPiece piece;
	const auto vector = [](const dataio::NodePtr &n, math::FVector3 &out) {
		if (n->IsArray() && n->Size() >= 3)
			out = {(*n)[size_t(0)]->AsFloat(), (*n)[size_t(1)]->AsFloat(), (*n)[size_t(2)]->AsFloat()};
	};
	piece.name = std::string((*json)["name"]->AsString());
	vector((*json)["position"], piece.position);
	vector((*json)["rotation"], piece.rotation);
	piece.scale = (*json)["scale"]->AsFloat(1.f);
	for (const dataio::NodePtr &m : (*json)["materials"]->AsArray())
		piece.materials.push_back(int(std::clamp(m->AsFloat(), -1.f, 255.f)));
	for (const dataio::NodePtr &b : (*json)["bones"]->AsArray())
		piece.bones.emplace_back((*b)["bone"]->AsString(), (*b)["part"]->AsString());
	return piece;
}

void AddPiece(Model &into, const Model &mesh, const ModelPiece &piece) {
	const int first = into.parts.empty() ? 0 : into.Materials();
	const auto place = [&](const math::FVector3 &p) { return RotateEuler(p * piece.scale, piece.rotation) + piece.position; };
	std::vector<math::FVector3> joints; // place des os au repos
	std::vector<int> taken;				// os → rang dans `piece.bones`
	if (mesh.skeleton) {
		std::vector<math::FMatrix4> rest;
		for (const Bone &b : mesh.skeleton->bones) {
			const math::FMatrix4 local = b.rest.Matrix();
			rest.push_back(b.parent >= 0 ? rest[size_t(b.parent)] * local : local);
			joints.push_back(rest.back().TransformPoint({}));
			const auto it = std::ranges::find(piece.bones, b.name, &std::pair<std::string, std::string>::first);
			taken.push_back(it == piece.bones.end() ? -1 : int(it - piece.bones.begin()));
		}
	}
	for (const ModelPart &source : mesh.parts) {
		const int slot = source.material;
		const int material = piece.materials.empty() ? first + slot : piece.materials[std::min(size_t(slot), piece.materials.size() - 1)];
		if (material < 0)
			continue;
		const auto main = [&](uint32_t vertex) { // os qui porte le plus ce sommet, s'il est cité
			if (vertex >= source.skin.size())
				return -1;
			const VertexSkin &s = source.skin[vertex];
			const int bone = s.bones[size_t(std::ranges::max_element(s.weights) - s.weights.begin())];
			return size_t(bone) < taken.size() ? taken[size_t(bone)] : -1;
		};
		for (int group = -1; group < int(piece.bones.size()); ++group) {
			if (group >= 0 && piece.bones[size_t(group)].second.empty())
				continue;
			ModelPart part;
			part.name = group >= 0 ? piece.bones[size_t(group)].second : piece.name.empty() ? source.name : piece.name;
			part.material = material;
			part.pivot = place(source.pivot);
			if (group >= 0)
				part.pivot = place(joints[size_t(mesh.skeleton->Find(piece.bones[size_t(group)].first))]);
			std::vector<uint32_t> placed(source.vertices.size(), UINT32_MAX);
			for (size_t i = 0; i + 2 < source.indices.size(); i += 3) {
				if (main(source.indices[i]) != group)
					continue;
				for (size_t k = i; k < i + 3; ++k) {
					const uint32_t v = source.indices[k];
					if (placed[v] == UINT32_MAX) {
						placed[v] = uint32_t(part.vertices.size());
						part.vertices.push_back({place(source.vertices[v].position), source.vertices[v].uv});
					}
					part.indices.push_back(placed[v]);
				}
			}
			if (!part.indices.empty())
				into.parts.push_back(std::move(part));
			if (source.skin.empty())
				break;
		}
	}
}

int Model::Materials() const noexcept {
	int count = 1;
	for (const ModelPart &p : parts)
		count = std::max(count, p.material + 1);
	return count;
}

void ApplyLook(const Model &model, float lookPitch, float lookYaw, std::vector<PartOffset> &pose) {
	pose.resize(model.parts.size());
	for (size_t i = 0; i < model.parts.size(); ++i)
		if (model.parts[i].look) {
			pose[i].rotation.x -= lookPitch;
			pose[i].rotation.y += lookYaw;
		}
}

PartOffset SampleRoot(const Animation &animation, float time) noexcept {
	PartOffset out;
	float t = time;
	if (animation.loop && animation.length > 0)
		t = std::fmod(std::max(0.f, t), animation.length);
	out.rotation = SampleKeys(animation.root.rotation, t);
	out.position = SampleKeys(animation.root.position, t);
	return out;
}

void ApplyMotion(const Model &model, const MotionInput &in, std::vector<PartOffset> &pose) {
	pose.resize(model.parts.size());
	auto add = [](math::FVector3 &v, int axis, float a) { (axis == 1 ? v.y : axis == 2 ? v.z : v.x) += a; };
	for (size_t i = 0; i < model.parts.size(); ++i) {
		const ModelPart &p = model.parts[i];
		for (const auto &[mo, phase, amount] : {std::tuple{&p.walk, in.walkPhase, in.walkAmount}, {&p.walkPos, in.walkPhase, in.walkAmount},
											   {&p.idle, in.time * p.idle.rate, 1.f}, {&p.idlePos, in.time * p.idlePos.rate, 1.f}})
			if (mo->axis >= 0)
				add(mo->offset ? pose[i].position : pose[i].rotation, mo->axis, mo->amplitude * std::sin(phase + mo->phase * kDeg) * amount);
		if (p.look) {
			pose[i].rotation.x -= in.lookPitch;
			pose[i].rotation.y += in.lookYaw;
		}
	}
}

Animation BakeMotion(const Model &model, bool walk) {
	// Une période : la marche fait un tour (2π) ; le repos (2,5 rad/s) aussi.
	Animation a;
	a.name = walk ? "walk" : "idle";
	a.length = walk ? 0.8f : 2.5f;
	constexpr int kKeys = 8;
	for (int k = 0; k <= kKeys; ++k) {
		const float f = float(k) / float(kKeys), angle = f * 2.f * std::numbers::pi_v<float>;
		std::vector<PartOffset> pose;
		ApplyMotion(model, walk ? MotionInput{angle, 1.f, 0.f, 0.f, 0.f} : MotionInput{0.f, 0.f, angle / 2.5f, 0.f, 0.f}, pose);
		for (size_t i = 0; i < model.parts.size(); ++i) {
			const ModelPart &p = model.parts[i];
			if ((walk ? p.walk.axis : p.idle.axis) >= 0)
				SetKey(a.Track(p.name, true)->rotation, f * a.length, pose[i].rotation);
			if ((walk ? p.walkPos.axis : p.idlePos.axis) >= 0)
				SetKey(a.Track(p.name, true)->position, f * a.length, pose[i].position);
		}
	}
	return a;
}

void FitToTexture(Model &model, int width, int height) {
	if (!model.boxUv || width <= 0 || height <= 0 || model.textureWidth <= 0)
		return;
	const int declared = model.textureHeight;
	const float scale = float(width) / float(model.textureWidth);
	const int actual = std::max(1, int(std::lround(float(height) / scale))); // hauteur en unités du rig
	const bool tall = declared * 2 == model.textureWidth && actual >= declared * 2;
	model.textureHeight = actual;
	for (ModelPart &part : model.parts)
		for (ModelBox &b : part.boxes) {
			if (b.extra.empty())
				continue;
			auto parsed = dataio::ParseJson(b.extra);
			if (!parsed)
				continue;
			const dataio::NodePtr &j = parsed.Value();
			if ((*j)["only64"]->AsBool(false) && !tall)
				b.visible = false;
			if (const dataio::NodePtr &uv = (*j)["uv64"]; tall && uv->IsArray() && uv->Size() >= 2) {
				b.uv = {(*uv)[0]->AsFloat(), (*uv)[1]->AsFloat()};
				b.mirror = false;
			}
		}
}

Model MeshCreature(Model mesh) {
	const ModelBounds b = mesh.Bounds(); // déjà en blocs
	const float height = std::max(b.Size().y, 1e-5f);
	const math::FVector3 base = math::FVector3{b.Center().x, b.min.y, b.Center().z} * mesh.unitsPerBlock;
	mesh.format = ModelFormat::Rig;
	mesh.unitHeight = true;
	mesh.unitsPerBlock *= height;
	if (!mesh.skeleton) { // rigide : une seule partie par matière, qui se dandine
		Model out;
		out.id = mesh.id;
		out.format = mesh.format;
		out.unitHeight = true;
		for (const ModelPart &p : mesh.parts) {
			auto body = std::ranges::find(out.parts, p.material, &ModelPart::material);
			if (body == out.parts.end()) {
				std::string name = out.parts.empty() ? "body" : std::format("body{}", out.parts.size());
				out.parts.emplace_back().name = std::move(name);
				body = out.parts.end() - 1;
				body->material = p.material;
				body->walk = {2, 0.f, 5.f};
			}
			const auto first = uint32_t(body->vertices.size());
			for (const MeshVertex &v : p.vertices)
				body->vertices.push_back({(v.position - base) * (1.f / mesh.unitsPerBlock), v.uv});
			for (uint32_t i : p.indices)
				body->indices.push_back(first + i);
		}
		return out;
	}
	// Animé : l'origine se déplace par un os racine, les sommets restent où leurs os les attendent.
	auto moved = std::make_shared<Skeleton>(*mesh.skeleton);
	for (Bone &bone : moved->bones) {
		if (bone.parent < 0) {
			bone.rest.position = bone.rest.position - base;
			for (Bone::Key &k : bone.positions)
				k.value = {k.value.Xyz() - base, 0.f};
		}
		bone.fromRest = bone.fromRest * math::FMatrix4::Translation(base);
	}
	mesh.skeleton = std::move(moved);
	for (ModelPart &p : mesh.parts)
		for (MeshVertex &v : p.vertices)
			v.position = v.position - base;
	return mesh;
}

// ── Géométrie ────────────────────────────────────────────────────────────────

std::array<UvRect, 6> BoxUvLayout(const ModelBox &box) noexcept {
	const float w = box.size.x, h = box.size.y, d = box.size.z;
	const float u = box.uv.x, v = box.uv.y;
	std::array<UvRect, 6> r{};
	r[size_t(BoxFace::NegX)] = {u, v + d, u + d, v + d + h};
	r[size_t(BoxFace::PosZ)] = {u + d, v + d, u + d + w, v + d + h};
	r[size_t(BoxFace::PosX)] = {u + d + w, v + d, u + 2 * d + w, v + d + h};
	r[size_t(BoxFace::NegZ)] = {u + 2 * d + w, v + d, u + 2 * d + 2 * w, v + d + h};
	r[size_t(BoxFace::PosY)] = {u + d, v, u + d + w, v + d};
	r[size_t(BoxFace::NegY)] = {u + d + w, v, u + d + 2 * w, v + d};
	if (box.mirror) {
		std::swap(r[size_t(BoxFace::NegX)], r[size_t(BoxFace::PosX)]);
		for (UvRect &f : r)
			std::swap(f.u0, f.u1);
	}
	for (size_t f = 0; f < 6; ++f)
		if (box.faces[f])
			r[f] = box.faces[f]->rect;
	return r;
}

void AutoBoxUv(Model &model, int margin) {
	if (!model.boxUv)
		return;
	struct Foot {
		int uw, uh;
		ModelBox *box;
	};
	std::vector<Foot> feet;
	for (ModelPart &p : model.parts)
		for (ModelBox &b : p.boxes) {
			const int w = std::max(1, int(std::ceil(b.size.x)));
			const int h = std::max(1, int(std::ceil(b.size.y)));
			const int d = std::max(1, int(std::ceil(b.size.z)));
			feet.push_back({2 * (w + d), d + h, &b});
		}
	if (feet.empty())
		return;
	const int gap = std::max(1, margin);
	// Largeur minimale : au moins la plus large des boîtes (et la largeur actuelle).
	int texW = std::max(16, model.textureWidth);
	for (const Foot &f : feet)
		texW = std::max(texW, f.uw + 2 * gap);
	// Emballage par étagères : boîtes rangées de gauche à droite, ligne par ligne.
	int cu = 0, cv = 0, rowH = 0;
	for (Foot &f : feet) {
		if (cu > 0 && cu + f.uw > texW) {
			cu = 0;
			cv += rowH + gap;
			rowH = 0;
		}
		f.box->uv = {float(cu + gap), float(cv + gap)};
		f.box->faces = {};
		cu += f.uw + gap;
		rowH = std::max(rowH, f.uh);
	}
	model.textureWidth = texW;
	model.textureHeight = std::max(16, cv + rowH + gap);
}

math::FVector3 RotateEuler(const math::FVector3 &v, const math::FVector3 &deg) noexcept {
	math::FVector3 p = v;
	if (deg.x != 0) {
		const float c = std::cos(deg.x * kDeg), s = std::sin(deg.x * kDeg);
		p = {p.x, p.y * c - p.z * s, p.y * s + p.z * c};
	}
	if (deg.y != 0) {
		const float c = std::cos(deg.y * kDeg), s = std::sin(deg.y * kDeg);
		p = {p.x * c + p.z * s, p.y, -p.x * s + p.z * c};
	}
	if (deg.z != 0) {
		const float c = std::cos(deg.z * kDeg), s = std::sin(deg.z * kDeg);
		p = {p.x * c - p.y * s, p.x * s + p.y * c, p.z};
	}
	return p;
}

void BuildModelMesh(const Model &model, std::span<const PartOffset> pose, std::vector<ModelVertex> &out, int material) {
	out.clear();
	std::vector<ModelQuad> quads;
	BuildQuads(model, pose, quads);
	out.reserve(quads.size() * 6);
	for (const ModelQuad &q : quads) {
		if (material >= 0 && model.parts[size_t(q.part)].material != material)
			continue;
		// `BuildQuads` donne des coins dont l'enroulement peut être opposé au normal
		// déclaré (boîtes) : on le redresse pour l'élimination des faces arrière.
		const math::FVector3 wound = (q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]);
		const bool flip = wound.Dot(q.normal) < 0.f;
		auto emit = [&](int a) {
			out.push_back({q.p[a].x, q.p[a].y, q.p[a].z, q.normal.x, q.normal.y, q.normal.z, q.uv[a].x, q.uv[a].y});
		};
		auto tri = [&](int a, int b, int c) {
			emit(a);
			emit(b);
			emit(c);
		};
		if (q.p[3] == q.p[2]) { // triangle de maillage (p[3] == p[2])
			if (flip)
				tri(0, 2, 1);
			else
				tri(0, 1, 2);
		} else if (flip) {
			tri(0, 2, 1);
			tri(0, 3, 2);
		} else {
			tri(0, 1, 2);
			tri(0, 2, 3);
		}
	}
}

namespace {
/// Boîte triangulaire : les coins des arêtes enlevées rejoignent la face opposée (vers le bas si possible).
void CutCorners(const BoxCuts &cuts, const math::FVector3 &lo, const math::FVector3 &hi, math::FVector3 (&corners)[6][4]) {
	for (auto &face : corners)
		for (math::FVector3 &p : face) {
			const math::FVector3 from = p;
			for (const BoxCut &c : cuts) {
				if (c == BoxCut{})
					continue;
				int fold = -1;
				bool on = true;
				for (const int a : {1, 0, 2})
					if (c[size_t(a)]) {
						fold = fold < 0 ? a : fold;
						on = on && from[a] == (c[size_t(a)] > 0 ? hi : lo)[a];
					}
				if (on)
					p[fold] = c[size_t(fold)] > 0 ? lo[fold] : hi[fold];
			}
		}
}

/// Face d'une boîte triangulaire : rien si elle est écrasée, deux triangles si elle est gauche (coin de toit).
void PushCutQuad(const ModelQuad &q, std::vector<ModelQuad> &out) {
	const auto triangle = [&](int a, int b, int c) {
		const math::FVector3 n = (q.p[b] - q.p[a]).Cross(q.p[c] - q.p[a]);
		if (n.LengthSq() < 1e-12f)
			return;
		ModelQuad t = q;
		for (const auto &[to, from] : {std::pair{0, a}, {1, b}, {2, c}, {3, c}}) {
			t.p[to] = q.p[from];
			t.uv[to] = q.uv[from];
		}
		t.normal = n.Normalized() * (n.Dot(q.normal) < 0.f ? -1.f : 1.f);
		out.push_back(t);
	};
	// La diagonale part du sommet : la forme est un creux nulle part.
	int top = 0;
	const auto isolated = [&](int k) {
		const math::FVector3 n = (q.p[(k + 1) & 3] - q.p[k]).Cross(q.p[(k + 3) & 3] - q.p[k]);
		return std::fabs(n.Dot(q.p[(k + 2) & 3] - q.p[k]));
	};
	if (isolated(0) > 1e-6f) {
		const auto out1 = [&](int k) { return (q.p[k] + q.p[(k + 2) & 3] - q.p[(k + 1) & 3] - q.p[(k + 3) & 3]).Dot(q.normal); };
		top = out1(0) > 0.f ? 0 : 1;
	}
	triangle(top, (top + 1) & 3, (top + 2) & 3);
	triangle(top, (top + 2) & 3, (top + 3) & 3);
}
} // namespace

void BuildQuads(const Model &model, std::span<const PartOffset> pose, std::vector<ModelQuad> &out) {
	out.clear();
	const float inv = 1.f / model.unitsPerBlock;
	std::vector<math::FMatrix4> bones; // squelette posé, commun aux parties d'une même image
	std::vector<math::FVector3> placed;
	float posedAt = -1.f;
	static constexpr math::FVector3 kNormals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
	for (size_t pi = 0; pi < model.parts.size(); ++pi) {
		const ModelPart &part = model.parts[pi];
		if (!part.visible)
			continue;
		const PartOffset off = pi < pose.size() ? pose[pi] : PartOffset{};
		const math::FVector3 rot = part.rotation + off.rotation;
		auto xf = [&](const math::FVector3 &p) { return (RotateEuler(p - part.pivot, rot) + part.pivot + off.position) * inv; };
		for (size_t bi = 0; bi < part.boxes.size(); ++bi) {
			const ModelBox &b = part.boxes[bi];
			if (!b.visible)
				continue;
			const math::FVector3 g{b.inflate, b.inflate, b.inflate};
			const math::FVector3 lo = b.from - g, hi = b.To() + g;
			const float x0 = lo.x, x1 = hi.x, y0 = lo.y, y1 = hi.y, z0 = lo.z, z1 = hi.z;
			math::FVector3 corners[6][4] = {
				{{x1, y1, z1}, {x1, y1, z0}, {x1, y0, z0}, {x1, y0, z1}}, // +X
				{{x0, y1, z0}, {x0, y1, z1}, {x0, y0, z1}, {x0, y0, z0}}, // -X
				{{x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}}, // +Y
				{{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}}, // -Y
				{{x0, y1, z1}, {x1, y1, z1}, {x1, y0, z1}, {x0, y0, z1}}, // +Z
				{{x1, y1, z0}, {x0, y1, z0}, {x0, y0, z0}, {x1, y0, z0}}, // -Z
			};
			const bool cut = HasCut(b.cuts);
			if (cut)
				CutCorners(b.cuts, lo, hi, corners);
			const std::array<UvRect, 6> layout = model.boxUv ? BoxUvLayout(b) : std::array<UvRect, 6>{};
			for (uint8_t f = 0; f < 6; ++f) {
				ModelQuad q;
				q.part = int(pi);
				q.box = int(bi);
				q.face = f;
				for (int k = 0; k < 4; ++k)
					q.p[k] = xf(corners[f][k]);
				if (model.boxUv) {
					const UvRect &r = layout[f];
					const float tw = float(model.textureWidth), th = float(model.textureHeight);
					const math::FVector2 uv[4] = {{r.u0 / tw, r.v0 / th}, {r.u1 / tw, r.v0 / th}, {r.u1 / tw, r.v1 / th}, {r.u0 / tw, r.v1 / th}};
					const int turns = b.faces[f] ? b.faces[f]->turns : 0;
					for (int k = 0; k < 4; ++k)
						q.uv[k] = uv[(k + 4 - turns) & 3];
				} else { // projection par face dans la tuile du bloc (unités bloc centrées)
					for (int k = 0; k < 4; ++k) {
						const math::FVector3 c = corners[f][k] * inv;
						switch (BoxFace(f)) {
						case BoxFace::PosZ: q.uv[k] = {c.x + 0.5f, 0.5f - c.y}; break;
						case BoxFace::NegZ: q.uv[k] = {0.5f - c.x, 0.5f - c.y}; break;
						case BoxFace::PosX: q.uv[k] = {0.5f - c.z, 0.5f - c.y}; break;
						case BoxFace::NegX: q.uv[k] = {c.z + 0.5f, 0.5f - c.y}; break;
						case BoxFace::PosY: q.uv[k] = {c.x + 0.5f, c.z + 0.5f}; break;
						case BoxFace::NegY: q.uv[k] = {c.x + 0.5f, 0.5f - c.z}; break;
						}
					}
					for (math::FVector2 &uv : q.uv) // décalage choisi dans le Studio
						uv = {uv.x + b.uv.x / 16.f, uv.y + b.uv.y / 16.f};
					// Boîtes hors du bloc : ramenées dans la tuile.
					const float du = std::floor(std::min({q.uv[0].x, q.uv[1].x, q.uv[2].x, q.uv[3].x}) + 1e-4f);
					const float dv = std::floor(std::min({q.uv[0].y, q.uv[1].y, q.uv[2].y, q.uv[3].y}) + 1e-4f);
					for (math::FVector2 &uv : q.uv)
						uv = {uv.x - du, uv.y - dv};
				}
				q.normal = RotateEuler(kNormals[f], rot);
				if (cut)
					PushCutQuad(q, out);
				else
					out.push_back(q);
			}
		}
		const bool skinned = model.skeleton && off.frame >= 0.f && part.skin.size() == part.vertices.size();
		if (skinned) {
			if (off.frame != posedAt) {
				model.skeleton->Pose(off.frame, bones);
				posedAt = off.frame;
			}
			placed.resize(part.vertices.size());
			for (size_t i = 0; i < placed.size(); ++i) {
				placed[i] = {};
				for (size_t k = 0; k < 4; ++k)
					if (const float w = part.skin[i].weights[k]; w > 0.f)
						placed[i] += bones[part.skin[i].bones[k]].TransformPoint(part.vertices[i].position) * w;
			}
		}
		for (size_t t = 0; t + 2 < part.indices.size(); t += 3) {
			ModelQuad q;
			q.part = int(pi);
			for (int k = 0; k < 3; ++k) {
				const uint32_t index = part.indices[t + size_t(k)];
				const MeshVertex &v = part.vertices[index];
				q.p[k] = xf(skinned ? placed[index] : v.position);
				q.uv[k] = v.uv;
			}
			q.p[3] = q.p[2];
			q.uv[3] = q.uv[2];
			q.normal = (q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]).Normalized();
			out.push_back(q);
		}
	}
}

} // namespace voxel
