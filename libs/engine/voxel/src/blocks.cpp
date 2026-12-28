#include "voxel/blocks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <core/log.hpp>
#include <i18n/i18n.hpp>
#include <fstream>
#include <iterator>

#include "voxel/model.hpp"
#include "voxel/orientation.hpp"

namespace voxel {

bool BlockDef::HasTag(std::string_view t) const noexcept { return std::ranges::find(tags, t) != tags.end(); }

BlockRegistry::BlockRegistry() {
	BlockDef air;
	air.name = "vanilla:air";
	air.displayName = "Air";
	air.material = Material::Air;
	air.solid = false;
	Register(std::move(air));
}

std::string BlockRegistry::Qualify(std::string_view name, std::string_view pluginId) {
	if (name.find(':') != std::string_view::npos)
		return std::string(name);
	return std::string(pluginId) + ":" + std::string(name);
}

BlockId BlockRegistry::Register(BlockDef def) {
	BlockId id;
	if (const BlockId *existing = m_byName.Find(def.name)) {
		id = *existing;
		m_defs[id] = std::move(def);
	} else {
		if (m_defs.size() >= 0xFFFF) {
			core::log::Error("blocs : limite de 65535 types atteinte");
			return kAir;
		}
		id = static_cast<BlockId>(m_defs.size());
		m_byName.InsertOrAssign(def.name, id);
		m_defs.push_back(std::move(def));
		m_opaque.push_back(0);
		m_solid.push_back(0);
		m_material.push_back(Material::Air);
	}
	const BlockDef &d = m_defs[id];
	m_opaque[id] = d.IsOpaque();
	m_solid[id] = d.solid;
	m_material[id] = d.material;
	return id;
}

namespace {

std::vector<SolidBox> SolidList(const dataio::NodePtr &list) {
	std::vector<SolidBox> out;
	for (const ModelBox &b : ParseBoxList(list))
		out.push_back({b.from, b.To(), b.cuts});
	return out;
}

std::vector<BlockBox> BoxList(const dataio::NodePtr &list) {
	std::vector<BlockBox> out;
	for (const ModelBox &b : ParseBoxList(list)) {
		const math::FVector3 to = b.To();
		out.push_back({b.from.x, b.from.y, b.from.z, to.x, to.y, to.z, b.uv.x / 16.f, b.uv.y / 16.f});
	}
	return out;
}

/// Triangles d'un modèle (unités bloc), tournés vers l'extérieur.
std::vector<BlockTriangle> Triangles(const Model &model) {
	std::vector<ModelVertex> vertices;
	std::vector<BlockTriangle> out;
	for (int material = 0; material < model.Materials(); ++material) {
		BuildModelMesh(model, {}, vertices, material);
		for (size_t i = 0; i + 2 < vertices.size(); i += 3) {
			BlockTriangle t;
			t.slot = uint8_t(std::min(material, 5));
			for (size_t k = 0; k < 3; ++k) {
				const ModelVertex &v = vertices[i + k];
				t.position[k * 3] = v.x;
				t.position[k * 3 + 1] = v.y;
				t.position[k * 3 + 2] = v.z;
				t.uv[k * 2] = v.u;
				t.uv[k * 2 + 1] = v.v;
			}
			out.push_back(t);
		}
	}
	return out;
}

/// Triangles d'un maillage .obj / .b3d (unités bloc).
std::vector<BlockTriangle> LoadMesh(const std::filesystem::path &file, bool b3d) {
	std::ifstream f(file, std::ios::binary);
	if (!f)
		return {};
	const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	Result<Model, std::string> model = b3d ? ParseB3d(std::span(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size())) : ParseObj(bytes);
	if (!model) {
		core::log::Warn("maillage {} : {}", file.string(), i18n::Localize(model.Error()));
		return {};
	}
	return Triangles(model.Value());
}

} // namespace

bool BlockRegistry::Connects(const ConnectRule &rule, BlockId other) const noexcept {
	if (other == kAir || other >= m_defs.size())
		return false;
	const BlockDef &d = m_defs[other];
	for (const std::string &t : rule.to) {
		if (t == "#solid") {
			if (m_opaque[other])
				return true;
		} else if (t.starts_with('#')) {
			if (d.HasTag(std::string_view(t).substr(1)))
				return true;
		} else if (t == d.name) {
			return true;
		}
	}
	return false;
}

size_t BlockRegistry::LoadDefinitions(const dataio::NodePtr &list, std::string_view pluginId, const std::filesystem::path &baseDir) {
	size_t n = 0;
	for (const dataio::NodePtr &j : list->AsArray()) {
		const std::string_view rawId = (*j)["id"]->AsString();
		if (rawId.empty())
			continue;
		if ((*j)["type"]->AsString() == "texture") {
			core::log::Warn("plugin {} : « {} » est une texture, à déclarer dans textures/", pluginId, rawId);
			continue;
		}
		BlockDef def;
		def.name = Qualify(rawId, pluginId);
		def.plugin = std::string(pluginId);
		def.displayName = std::string((*j)["displayName"]->AsString(rawId));
		const dataio::NodePtr &g = (*j)["graphics"];
		const std::string_view mat = (*g)["material"]->AsString("OPAQUE");
		if (mat == "CUTOUT")
			def.material = Material::Cutout;
		else if (mat == "TRANSLUCENT")
			def.material = Material::Translucent;
		else if (mat == "TRANSPARENT")
			def.material = (*j)["tags"]->IsArray() && std::ranges::any_of((*j)["tags"]->AsArray(), [](const dataio::NodePtr &t) { return t->AsString() == "fluid"; })
							   ? Material::Liquid
							   : Material::Translucent;
		const std::string single((*g)["texture"]->AsString());
		def.textures.fill(single.empty() ? def.name : single);
		if (const dataio::NodePtr tex = g->Get("textures"); tex && tex->IsArray()) { // maillage : une image par matière
			for (size_t i = 0; i < def.textures.size() && tex->Size() > 0; ++i)
				def.textures[i] = std::string((*tex)[std::min(i, tex->Size() - 1)]->AsString());
		} else if (tex) {
			auto pick = [&](std::string_view key, std::string_view fallback) {
				const std::string_view v = (*tex)[key]->AsString();
				return std::string(v.empty() ? fallback : v);
			};
			const std::string side = pick("side", def.textures[0]);
			def.textures[static_cast<int>(Face::PosY)] = pick("top", side);
			def.textures[static_cast<int>(Face::NegY)] = pick("bottom", side);
			def.textures[static_cast<int>(Face::PosX)] = pick("east", side);
			def.textures[static_cast<int>(Face::NegX)] = pick("west", side);
			def.textures[static_cast<int>(Face::PosZ)] = pick("south", side);
			def.textures[static_cast<int>(Face::NegZ)] = pick("north", side);
		}
		for (auto &t : def.textures)
			t = Qualify(t, pluginId);
		def.light = static_cast<uint8_t>(std::clamp<int64_t>((*g)["light"]->AsInt(0), 0, 15));
		def.biomeTint = std::string((*g)["biomeTint"]->AsString());
		def.reflectivity = std::clamp((*g)["reflectivity"]->AsFloat(0.f), 0.f, 1.f);
		def.roughness = std::clamp((*g)["roughness"]->AsFloat(BlockDef::kDefaultRoughness), 0.f, 1.f);
		def.grain = std::clamp((*g)["grain"]->AsFloat(0.f), 0.f, 1.f);
		def.relief = std::clamp((*g)["relief"]->AsFloat(1.f), 0.f, 4.f);
		for (const dataio::NodePtr &t : (*j)["tags"]->AsArray())
			def.tags.emplace_back(t->AsString());
		if ((*g)["connected"]->AsBool(false))
			def.connectedFrame = uint8_t(std::clamp<int64_t>((*g)["frameWidth"]->AsInt(1), 1, 7));
		def.thickness = uint8_t(std::clamp<int64_t>((*g)["thickness"]->AsInt(16), 1, 16));
		{
			using Look = BlockDef::SeasonLook;
			static constexpr std::pair<std::string_view, Look> kLooks[] = {{"none", Look::None}, {"grass", Look::Grass}, {"deciduous", Look::Deciduous}, {"evergreen", Look::Evergreen}, {"blossom", Look::Blossom}, {"fallen", Look::Fallen}, {"snow", Look::Snow}};
			const std::string_view look = (*g)["season"]->AsString();
			const auto it = std::ranges::find(kLooks, look, &std::pair<std::string_view, Look>::first);
			def.season = it != std::end(kLooks) ? it->second // sinon d'après la teinte de biome et les étiquettes
						 : def.HasTag("leaves") || def.biomeTint == "foliage" ? Look::Deciduous
						 : def.biomeTint == "grass" || (def.HasTag("plant") && !def.HasTag("aquatic")) ? Look::Grass
																			   : Look::None;
		}
		const dataio::NodePtr &gp = (*j)["gameplay"];
		def.hardness = (*gp)["hardness"]->AsFloat(1.0f);
		def.bestTool = std::string((*gp)["tool"]->AsString());
		if (const std::string_view snd = (*j)["sounds"]->AsString(); !snd.empty())
			def.soundGroup = Qualify(snd, pluginId);
		def.solid = (*gp)["solid"]->AsBool(def.material != Material::Liquid && def.material != Material::Cutout);
		def.cross = def.material == Material::Cutout && (def.HasTag("plant") || def.HasTag("flower") || def.HasTag("crop") || def.HasTag("sapling"));
		if ((*j)["shape"]->AsString() == "cross" && def.material == Material::Cutout)
			def.cross = true;
		if (def.material == Material::Cutout && !def.cross)
			def.solid = (*gp)["solid"]->AsBool(true); // feuilles : pleines mais à trous
		// Liquides : écoulement, viscosité, réactions.
		if (const dataio::NodePtr liq = j->Get("liquid"); liq && liq->IsObject()) {
			def.liquidRange = static_cast<uint8_t>(std::clamp<int64_t>((*liq)["range"]->AsInt(0), 0, 15));
			def.liquidTick = (*liq)["tick"]->AsFloat(1.f);
			def.renewable = (*liq)["renewable"]->AsBool(false);
			def.flowingTexture = std::string((*liq)["flowingTexture"]->AsString());
			for (const dataio::NodePtr &m : (*liq)["mix"]->AsArray()) {
				BlockDef::LiquidMix mix;
				mix.with = std::string((*m)["with"]->AsString());
				mix.source = std::string((*m)["source"]->AsString());
				mix.flowing = std::string((*m)["flowing"]->AsString());
				if (!mix.with.empty())
					def.liquidMix.push_back(std::move(mix));
			}
		}
		// Blocs soumis à la gravité (sable, gravier).
		if (const dataio::NodePtr sim = j->Get("simulation"); sim && (*(*sim)["falling"])["enabled"]->AsBool(false))
			def.falling = true;
		// Surface : adhérence / glissance (glace) et multiplicateur de vitesse (ClassiCube-like).
		if (const dataio::NodePtr phys = j->Get("physics"); phys && phys->IsObject()) {
			const dataio::NodePtr surf = phys->Get("surface");
			if (surf && surf->IsObject()) {
				def.surfaceSlipperiness = std::clamp((*surf)["slipperiness"]->AsFloat(0.f), 0.f, 1.f);
				def.surfaceSpeed = std::clamp((*surf)["speed"]->AsFloat(1.f), 0.1f, 4.f);
			}
		}
		// Explosions : résistance aux explosions et blocs explosifs (TNT).
		def.blastResistance = (*gp)["blastResistance"]->AsFloat(std::max(0.f, def.hardness));
		if (const dataio::NodePtr ex = gp->Get("explosion"); ex && ex->IsObject()) {
			def.explosionRadius = (*ex)["radius"]->AsFloat(0.f);
			def.explosionDelay = (*ex)["delay"]->AsFloat(0.f);
		}
		// Forme : nodebox, maillage, collision, connectivité.
		std::vector<SolidBox> solids;
		if (const dataio::NodePtr nb = j->Get("nodebox")) {
			const dataio::NodePtr &fixed = nb->IsObject() ? (*nb)["fixed"] : nb;
			def.boxes = BoxList(fixed);
			solids = SolidList(fixed);
		}
		const std::string_view type = (*j)["type"]->AsString();
		if ((type == "obj" || type == "b3d") && !(*j)["path"]->AsString().empty() && !baseDir.empty())
			def.mesh = LoadMesh(baseDir / std::string((*j)["path"]->AsString()), type == "b3d");
		if (def.HasShape())
			def.cross = false;
		for (const BlockBox &b : def.boxes)
			for (size_t a = 0; a < 3; ++a)
				def.overhang = def.overhang || b[a] < -0.5001f || b[a + 3] > 0.5001f;
		const dataio::NodePtr &col = (*(*j)["physics"])["collision"];
		if (col->IsObject()) {
			const std::string_view shape = (*col)["shape"]->AsString((*col)["type"]->AsString());
			if (shape == "FROM_NODEBOX")
				def.collision = solids;
			else if (const dataio::NodePtr fixed = col->Get("fixed"))
				def.collision = SolidList(fixed);
		} else if (!def.boxes.empty()) {
			def.collision = solids; // nodebox : la collision suit la forme
		}
		const auto cut = [](const SolidBox &b) { return HasCut(b.cuts); };
		def.slanted = std::ranges::any_of(def.collision, cut);
		if (std::ranges::any_of(solids, cut)) // forme à pans coupés : dessinée comme un maillage
			if (Result<Model, std::string> shape = ParseNodebox((*j)["nodebox"])) {
				def.mesh = Triangles(shape.Value());
				def.boxes.clear();
			}
		if (const dataio::NodePtr con = j->Get("connects"); con && con->IsObject()) {
			for (const dataio::NodePtr &t : (*con)["to"]->AsArray()) {
				const std::string_view v = t->AsString();
				def.connect.to.push_back(v.starts_with('#') ? std::string(v) : Qualify(v, pluginId));
			}
			static constexpr std::pair<const char *, Face> kFaces[] = {{"east", Face::PosX}, {"west", Face::NegX}, {"up", Face::PosY},
																	   {"down", Face::NegY}, {"south", Face::PosZ}, {"north", Face::NegZ}};
			for (const auto &[key, face] : kFaces)
				if (const dataio::NodePtr boxes = con->Get(key))
					def.connect.faces[size_t(face)] = BoxList(boxes);
		}
		// Interaction (clic droit) : bascule, action (s'asseoir, dormir), fonction de plugin.
		if (const dataio::NodePtr in = j->Get("interact"); in && in->IsObject()) {
			auto qualified = [&](std::string_view v) { return v.empty() ? std::string() : Qualify(v, pluginId); };
			def.interact.toggle = qualified((*in)["toggle"]->AsString());
			def.interact.action = std::string((*in)["action"]->AsString());
			def.interact.call = std::string((*in)["call"]->AsString());
			const std::string_view sound = (*in)["sound"]->AsString();
			def.interact.sound = sound.empty() ? std::string() : Qualify(sound, pluginId);
			def.interact.turn = int((*in)["turn"]->AsInt(0)) & 3;
			def.interact.swingTime = std::clamp((*in)["swingTime"]->AsFloat(0.25f), 0.02f, 5.f);
			def.interact.swing = ParseSwings((*in)["swing"]);
		}
		if (const dataio::NodePtr parts = j->Get("parts"); parts && parts->IsArray())
			for (const dataio::NodePtr &pj : parts->AsArray()) {
				BlockPart part;
				const auto &o = (*pj)["offset"]->AsArray();
				for (size_t a = 0; a < 3 && a < o.size(); ++a)
					part.offset[a] = int(o[a]->AsInt());
				part.block = Qualify((*pj)["block"]->AsString(), pluginId);
				if (!(*pj)["block"]->AsString().empty())
					def.parts.push_back(std::move(part));
			}
		if (const dataio::NodePtr po = j->Get("partOf"); po && po->IsArray() && po->AsArray().size() >= 3) {
			def.isPart = true;
			for (size_t a = 0; a < 3; ++a)
				def.partOf[a] = int(po->AsArray()[a]->AsInt());
		}
		if (const std::string_view icon = (*j)["icon"]->AsString(); !icon.empty())
			def.icon = Qualify(icon, pluginId);
		def.item = (*j)["item"]->AsBool(true);
		// Orientation (placement) : « orientation: { auto, default, allowed, forbidden } ».
		if (const dataio::NodePtr &orient = (*j)["orientation"]; orient->IsObject()) {
			def.orientAuto = (*orient)["auto"]->AsBool(true);
			if (const std::string_view d = (*orient)["default"]->AsString(); !d.empty())
				if (auto o = OrientFromName(d))
					def.orientDefault = *o;
			auto fill = [&](const char *key, std::vector<uint8_t> &dst) {
				for (const dataio::NodePtr &v : (*orient)[key]->AsArray())
					if (auto o = OrientFromName(v->AsString()))
						dst.push_back(*o);
					else if (const auto comma = std::string_view(v->AsString()).find(','); comma != std::string_view::npos) {
						const std::string_view s = v->AsString();
						const auto num = [](std::string_view x) { return std::strtof(std::string(x).c_str(), nullptr); };
						const auto a = s.find(','), b = s.rfind(',');
						dst.push_back(OrientFromAngles({num(s.substr(0, a)), num(s.substr(a + 1, b - a - 1)), num(s.substr(b + 1))}));
					}
			};
			fill("allowed", def.orientAllowed);
			fill("forbidden", def.orientForbidden);
		}
		Register(std::move(def));
		++n;
	}
	return n;
}

BlockBox RotateBox(const BlockBox &b, uint8_t orient) noexcept {
	if (orient == 0)
		return b;
	const math::FVector3 p = RotateOrient({b[0], b[1], b[2]}, orient), q = RotateOrient({b[3], b[4], b[5]}, orient);
	return {std::min(p.x, q.x), std::min(p.y, q.y), std::min(p.z, q.z), std::max(p.x, q.x), std::max(p.y, q.y), std::max(p.z, q.z), b[6], b[7]};
}

std::vector<BlockSwing> ParseSwings(const dataio::NodePtr &list) {
	std::vector<BlockSwing> out;
	if (!list)
		return out;
	for (const dataio::NodePtr &sj : list->AsArray()) {
		BlockSwing swing;
		const auto &p = (*sj)["pivot"]->AsArray();
		for (size_t a = 0; a < 3 && a < p.size(); ++a)
			swing.pivot[int(a)] = p[a]->AsFloat();
		const std::string_view axis = (*sj)["axis"]->AsString("y");
		swing.axis = axis == "x" ? 0 : axis == "z" ? 2 : 1;
		swing.angle = (*sj)["angle"]->AsFloat(90.f);
		if (const dataio::NodePtr boxNode = sj->Get("box"))
			swing.box = BoxList(boxNode);
		out.push_back(std::move(swing));
	}
	return out;
}

dataio::NodePtr SwingsToJson(const std::vector<BlockSwing> &swings) {
	auto number = [](float v) { return dataio::Node::MakeFloat(std::round(double(v) * 100000.0) / 100000.0); };
	dataio::NodePtr list = dataio::Node::MakeArray();
	for (const BlockSwing &swing : swings) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		dataio::NodePtr pivot = dataio::Node::MakeArray();
		for (int a = 0; a < 3; ++a)
			pivot->Push(number(swing.pivot[a]));
		o->Set("pivot", std::move(pivot));
		o->Set("axis", dataio::Node::MakeString(swing.axis == 0 ? "x" : swing.axis == 2 ? "z" : "y"));
		o->Set("angle", number(swing.angle));
		if (!swing.box.empty()) {
			dataio::NodePtr boxes = dataio::Node::MakeArray();
			for (const BlockBox &b : swing.box) {
				dataio::NodePtr one = dataio::Node::MakeArray();
				for (size_t k = 0; k < 6; ++k)
					one->Push(number(b[k]));
				boxes->Push(std::move(one));
			}
			o->Set("box", std::move(boxes));
		}
		list->Push(std::move(o));
	}
	return list;
}

float SwingGap(const std::vector<BlockBox> &shape, const std::vector<BlockSwing> &swings, const std::vector<BlockBox> &target, int turn) {
	math::FVector3 lo(1e9f), hi(-1e9f), wantLo(1e9f), wantHi(-1e9f);
	for (const BlockSwing &swing : swings)
		for (const BlockBox &b : swing.box.empty() ? shape : swing.box)
			for (int c = 0; c < 8; ++c) {
				const math::FVector3 p = swing.Turn({b[c & 1 ? 3 : 0], b[c & 2 ? 4 : 1], b[c & 4 ? 5 : 2]}, 1.f);
				for (int a = 0; a < 3; ++a) {
					lo[a] = std::min(lo[a], p[a]);
					hi[a] = std::max(hi[a], p[a]);
				}
			}
	for (const BlockBox &local : target) {
		const BlockBox b = RotateBox(local, uint8_t(turn & 3));
		for (int a = 0; a < 3; ++a) {
			wantLo[a] = std::min(wantLo[a], b[size_t(a)]);
			wantHi[a] = std::max(wantHi[a], b[size_t(a) + 3]);
		}
	}
	return std::max((lo - wantLo).Length(), (hi - wantHi).Length());
}

math::FVector3 BlockSwing::Turn(const math::FVector3 &p, float k) const noexcept {
	const float a = angle * k * math::DEG2RAD, c = std::cos(a), s = std::sin(a);
	math::FVector3 q = p - pivot;
	switch (axis) {
	case 0: q = {q.x, q.y * c - q.z * s, q.y * s + q.z * c}; break;
	case 1: q = {q.x * c - q.z * s, q.y, q.x * s + q.z * c}; break;
	default: q = {q.x * c - q.y * s, q.x * s + q.y * c, q.z}; break;
	}
	return q + pivot;
}

BlockId BlockRegistry::Find(std::string_view name) const noexcept {
	const BlockId *id = m_byName.Find(name);
	if (!id && name.find(':') == std::string_view::npos) {
		const std::string q = "vanilla:" + std::string(name);
		id = m_byName.Find(std::string_view(q));
	}
	return id ? *id : kAir;
}

BlockId BlockRegistry::FindOrCreate(std::string_view name) {
	if (name.empty() || name == "vanilla:air" || name == "air")
		return kAir;
	if (const BlockId id = Find(name); id != kAir)
		return id;
	BlockDef def;
	def.name = name.find(':') == std::string_view::npos ? "vanilla:" + std::string(name) : std::string(name);
	def.displayName = def.name;
	def.textures.fill(def.name);
	def.plugin = def.name.substr(0, def.name.find(':'));
	return Register(std::move(def));
}

} // namespace voxel
