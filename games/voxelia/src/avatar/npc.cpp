#include "voxelia/avatar/npc.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include <core/hash.hpp>
#include <core/log.hpp>
#include <math/noise.hpp>

#include "data_io.hpp"
#include "voxelia/avatar/bundle.hpp"
#include "voxelia/avatar/clip.hpp"
#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/mesh.hpp"

namespace voxelia::avatar {

using namespace data;
using voxel::AvatarPart;

namespace {

/// Couleur « [r, g, b] » (celle du sélecteur du studio), à ne pas prendre pour une liste de choix.
bool IsColor(const NodePtr &n) {
	return n && n->IsArray() && (n->Size() == 3 || n->Size() == 4) && std::ranges::all_of(n->items, [](const NodePtr &v) { return v && v->IsNumber(); });
}
std::optional<sdl3::Color> ColorOf(const NodePtr &n) {
	if (n && n->IsString())
		return ParseHexColor(n->AsString());
	if (!IsColor(n))
		return std::nullopt;
	const auto at = [&](size_t i) { return uint8_t(std::lround(std::clamp(n->At(i)->AsFloat(), 0.f, 255.f))); };
	return sdl3::Color{at(0), at(1), at(2), n->Size() == 4 ? at(3) : uint8_t(255)};
}

/// Tirages d'un individu : un par champ, pour qu'en modifier un ne change pas les autres.
class Draw {
public:
	Draw(std::string_view kind, int variant) : m_seed(core::HashString(kind) ^ uint64_t(variant) * uint64_t(0x9E3779B97F4A7C15ull)) {}
	[[nodiscard]] float Unit(std::string_view field) const { return math::Rng(m_seed ^ core::HashString(field)).NextFloat(); }
	[[nodiscard]] size_t Below(std::string_view field, size_t count) const { return count ? std::min(size_t(Unit(field) * float(count)), count - 1) : 0; }
	/// Valeur d'un champ : telle quelle, ou l'une de sa liste.
	[[nodiscard]] NodePtr One(const NodePtr &value, std::string_view field) const {
		if (!value || value->IsNone())
			return nullptr;
		if (!value->IsArray() || IsColor(value))
			return value;
		return value->Size() ? value->At(Below(field, value->Size())) : nullptr;
	}
	[[nodiscard]] std::string Word(const NodePtr &object, const char *field) const {
		const NodePtr n = One(object->Get(field), field);
		return n && n->IsString() ? std::string(n->AsString()) : std::string();
	}
	/// Nombre, ou intervalle `[min, max]`.
	[[nodiscard]] std::optional<float> Number(const NodePtr &value, std::string_view field) const {
		if (!value)
			return std::nullopt;
		if (value->IsNumber())
			return value->AsFloat();
		if (value->IsArray() && value->Size() == 2)
			return std::lerp(value->At(0)->AsFloat(), value->At(1)->AsFloat(), Unit(field));
		return std::nullopt;
	}

private:
	uint64_t m_seed;
};

/// Pièce demandée : identifiant seul, ou objet `{piece, color, role, chance…}`.
struct Wanted {
	std::string id;
	NodePtr more; // objet, ou nul
};
std::optional<Wanted> Choose(const Draw &draw, const NodePtr &entry, std::string_view field) {
	const NodePtr n = draw.One(entry, field);
	if (!n)
		return std::nullopt;
	if (n->IsString())
		return n->AsString().empty() ? std::nullopt : std::optional(Wanted{std::string(n->AsString()), nullptr});
	if (!n->IsObject() || draw.Unit(std::string(field) + "?") >= Num(n, "chance", 1.f))
		return std::nullopt;
	Wanted w{draw.Word(n, "piece"), n};
	return w.id.empty() ? std::nullopt : std::optional(std::move(w));
}

void Tint(MeshPiece &p, const Draw &draw, const NodePtr &more, std::string_view field) {
	if (!more)
		return;
	const NodePtr color = draw.One(more->Get("color"), std::string(field) + "#");
	const std::string role = Text(more, "role");
	if (const auto c = ColorOf(color))
		p.materials[0].role.clear(), p.materials[0].color = *c;
	else if (ParsePaletteRole(role))
		p.materials[0].role = role;
	p.offset = VecOf(more, "position", p.offset);
	p.rotation = VecOf(more, "rotation", p.rotation);
	if (const float k = Num(more, "scale", 1.f); k != 1.f)
		for (float &s : p.scale)
			s *= std::clamp(k, 0.1f, 8.f);
}

void Wear(Appearance &a, const Draw &draw, const Wanted &w, std::string_view field) {
	const bool painted = w.more && w.more->Get("color");
	if (!painted && FindPart(w.id)) {
		if (!FindLayer(a, w.id))
			TogglePart(a, w.id);
		if (AvatarLayer *l = w.more ? FindLayer(a, w.id) : nullptr; l && ParsePaletteRole(Text(w.more, "role")))
			l->mainRole = Text(w.more, "role");
		return;
	}
	if (FindSocket(w.id)) {
		if (std::ranges::find(a.sockets, w.id, &SocketAttachment::id) == a.sockets.end())
			ToggleSocket(a, w.id);
		return;
	}
	if (auto piece = MakePiece(a, w.id)) {
		piece->id = FreePieceId(a, piece->id);
		Tint(*piece, draw, w.more, field);
		a.pieces.push_back(std::move(*piece));
	}
}

/// Valeur d'énumération d'un champ, si elle est connue.
template <typename T> void Set(T &value, const Draw &draw, const NodePtr &node, const char *field, const char *(*id)(T) noexcept) {
	if (const std::string s = draw.Word(node, field); !s.empty())
		value = Pick(s, id, value);
}

void Colors(Appearance &a, const Draw &draw, const NodePtr &palette) {
	for (size_t i = 0; i < kPaletteRoles; ++i) {
		const char *role = PaletteRoleId(PaletteRole(i));
		const NodePtr n = draw.One(palette->Get(role), std::string("palette.") + role);
		if (!n)
			continue;
		PaletteEntry &e = a.palette[i];
		if (const auto c = ColorOf(n->IsObject() ? n->Get("color") : n))
			e.color = *c;
		if (n->IsObject()) {
			e.material = Pick(Text(n, "material"), MaterialId, e.material);
			e.pattern = Pick(Text(n, "pattern"), PatternId, e.pattern);
			e.roughness = Num(n, "roughness", e.roughness);
			e.emission = Num(n, "emission", e.emission);
		}
		if (PaletteRole(i) == PaletteRole::Hair)
			a.face.hairColor = e.color;
		else if (PaletteRole(i) == PaletteRole::Eyes)
			a.face.irisColor = e.color;
	}
}

std::optional<Appearance> ReadLook(const NodePtr &n, const NpcFiles &files) {
	if (n->IsObject())
		return FromNode(n);
	if (!n->IsString() || !files)
		return std::nullopt;
	const std::filesystem::path path = files(n->AsString());
	std::error_code ec;
	if (path.empty())
		return std::nullopt;
	if (std::filesystem::is_directory(path, ec))
		return ReadFolder(path).look;
	if (path.extension() == ".json") {
		const std::vector<uint8_t> bytes = ReadBytes(path, 8u << 20);
		return FromJsonText({reinterpret_cast<const char *>(bytes.data()), bytes.size()});
	}
	return ReadBundle(path).look;
}

/// Une liste quelque part dans la fiche, ou une pièce qui n'est pas toujours là : les individus diffèrent.
bool Varies(const NodePtr &node) {
	if (!node)
		return false;
	if (node->IsObject())
		return node->Get("chance") != nullptr || std::ranges::any_of(node->AsObject(), [](const auto &kv) {
				   if (kv.first == "wear")
					   return kv.second->IsArray() && std::ranges::any_of(kv.second->AsArray(), Varies);
				   if (kv.first == "look" || kv.first == "animations" || kv.first == "position" || kv.first == "rotation" || kv.first == "turn")
					   return false;
				   return Varies(kv.second);
			   });
	return node->IsArray() && node->Size() > 1;
}

} // namespace

LookId SplitLook(std::string_view id) noexcept {
	const size_t at = id.rfind('#');
	if (at == std::string_view::npos || at + 1 == id.size())
		return {id, std::nullopt};
	int n = 0;
	const char *end = id.data() + id.size();
	const auto [stop, error] = std::from_chars(id.data() + at + 1, end, n);
	if (error != std::errc{} || stop != end || n < 0 || n >= kMaxNpcVariants)
		return {id, std::nullopt};
	return {id.substr(0, at), n};
}
std::string JoinLook(std::string_view skin, int variant) { return std::format("{}#{}", skin, variant); }

int NpcVariants(const NodePtr &node) {
	if (!node || !node->IsObject() || !Varies(node))
		return 1;
	return std::clamp(int(Num(node, "variants", 6.f)), 1, kMaxNpcVariants);
}

bool NpcWearsSkin(const NodePtr &node) { return node && node->IsObject() && Flag(node, "skin", false); }

NpcLook MakeNpcLook(const NodePtr &node, std::string_view kind, int variant, std::string_view skin, const NpcFiles &files) {
	NpcLook out;
	if (!node || !node->IsObject())
		return out;
	const Draw draw(kind, variant);
	Appearance a;
	bool made = false;
	if (const NodePtr look = draw.One(node->Get("look"), "look"))
		if (auto read = ReadLook(look, files))
			a = std::move(*read), made = true;
	if (!made) {
		a = NpcWearsSkin(node) && !skin.empty() ? SkinAppearance(skin) : DefaultAppearance();
		if (!a.wearSkin) {
			a.layers.clear();
			ApplySpecies(a, ParseSpecies(draw.Word(node, "species")).value_or(Species::Human), ParseGender(draw.Word(node, "gender")).value_or(Gender::Neutral));
			if (const auto build = ParseTemplate(draw.Word(node, "build")); build && a.species == Species::Human) {
				const Gender gender = a.rig.gender;
				const Face face = a.face;
				ApplyTemplate(a, *build);
				a.rig.gender = gender;
				a.face.hair = face.hair;
				if (*build == RigTemplate::Skeleton || *build == RigTemplate::Robot)
					a.face.hair = HairStyle::None;
			}
			a.face.eyeShape = a.species == Species::Human ? EyeShape::Natural : a.face.eyeShape;
		}
	}
	a.avatarId = kind;
	a.fx.dynamicDirt = false; // chaque salissure serait un maillage de plus
	a.sounds.resize(std::min<size_t>(a.sounds.size(), ClipLimits{}.sounds));

	if (const NodePtr palette = node->Get("palette"); palette && palette->IsObject())
		Colors(a, draw, palette);
	Face &f = a.face;
	Set(f.hair, draw, node, "hair", HairStyleId);
	if (a.rig.gender != Gender::Feminine) {
		Set(f.beard, draw, node, "beard", BeardStyleId);
		Set(f.mustache, draw, node, "mustache", MustacheStyleId);
	}
	Set(f.headShape, draw, node, "head", HeadShapeId);
	Set(f.eyeShape, draw, node, "eyes", EyeShapeId);
	Set(f.mouth, draw, node, "mouth", MouthShapeId);
	Set(f.nose, draw, node, "nose", NoseShapeId);
	Set(f.brow, draw, node, "brows", BrowShapeId);
	Set(f.ears, draw, node, "ears", EarShapeId);
	Set(f.defaultExpression, draw, node, "expression", ExpressionId);
	f.eyeEmission = Num(node, "eyeGlow", f.eyeEmission);
	a.fx.wear = std::clamp(Num(node, "worn", a.fx.wear), 0.f, 1.f);
	if (const NodePtr p = node->Get("proportions"); p && p->IsObject()) {
		Proportions &r = a.rig.proportions;
		for (const auto &[name, value] : {std::pair<const char *, float *>{"globalScale", &r.globalScale}, {"shoulderWidth", &r.shoulderWidth}, {"waist", &r.waist}, {"torsoDepth", &r.torsoDepth}, {"torsoLength", &r.torsoLength}, {"headScale", &r.headScale}, {"legLength", &r.legLength}, {"armLength", &r.armLength}, {"armThickness", &r.armThickness}, {"bust", &r.bust}})
			if (const auto n = draw.Number(p->Get(name), name))
				*value = *n;
	}
	if (const NodePtr wear = node->Get("wear"); wear && wear->IsArray())
		for (size_t i = 0; i < wear->Size(); ++i) {
			const std::string field = std::format("wear.{}", i);
			if (const auto w = Choose(draw, wear->At(i), field))
				Wear(a, draw, *w, field);
		}
	if (const NodePtr clips = node->Get("animations"); clips && clips->IsArray())
		for (const NodePtr &c : clips->AsArray())
			if (auto clip = c && c->IsString() ? MakeClip(a, c->AsString()) : std::nullopt)
				a.clips.push_back(std::move(*clip));
	Sanitize(a);
	(void)FitToWorld(a);

	if (const NodePtr held = node->Get("held"); held && held->IsObject()) {
		out.right = draw.Word(held, "right");
		out.left = draw.Word(held, "left");
	}
	if (const NodePtr armor = node->Get("armor"); armor && armor->IsObject())
		for (size_t i = 0; const char *slot : {"head", "chest", "legs", "feet"})
			out.armor[i++] = draw.Word(armor, slot);
	out.look = std::make_shared<const Appearance>(std::move(a));
	return out;
}

std::vector<std::string> UnknownNpcPieces(const NodePtr &node) {
	std::vector<std::string> out;
	const auto check = [&](const NodePtr &n) {
		const std::string id = n->IsObject() ? Text(n, "piece") : std::string(n->AsString());
		if (!id.empty() && !FindPart(id) && !FindSocket(id) && !MakePiece(Appearance{}, id))
			out.push_back(id);
	};
	if (const NodePtr wear = node && node->IsObject() ? node->Get("wear") : nullptr; wear && wear->IsArray())
		for (const NodePtr &entry : wear->AsArray()) {
			if (entry->IsArray())
				std::ranges::for_each(entry->AsArray(), check);
			else
				check(entry);
		}
	if (const NodePtr clips = node && node->IsObject() ? node->Get("animations") : nullptr; clips && clips->IsArray())
		for (const NodePtr &c : clips->AsArray())
			if (!MakeClip(Appearance{}, c->AsString()))
				out.emplace_back(c->AsString());
	return out;
}

// ── Accessoires d'un modèle quelconque ───────────────────────────────────────

namespace {

struct Volume {
	FVector3 center{}, half{};
};
/// Volume d'une partie avant sa rotation de repos : sa plus grande boîte, ou l'enveloppe de son maillage.
std::optional<Volume> VolumeOf(const voxel::ModelPart &part) {
	const voxel::ModelBox *best = nullptr;
	const auto size = [](const voxel::ModelBox &b) { return b.size.x * b.size.y * b.size.z; };
	for (const voxel::ModelBox &b : part.boxes)
		if (b.visible && (!best || size(b) > size(*best)))
			best = &b;
	if (best)
		return Volume{best->from + best->size * 0.5f, best->size * 0.5f + FVector3(best->inflate)};
	if (part.vertices.empty())
		return std::nullopt;
	FVector3 lo = part.vertices[0].position, hi = lo;
	for (const voxel::MeshVertex &v : part.vertices) {
		lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
		hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
	}
	return Volume{(lo + hi) * 0.5f, (hi - lo) * 0.5f};
}

} // namespace

std::vector<AccessoryImage> Accessorize(voxel::Model &model, const NodePtr &node, std::string_view kind, int variant) {
	std::vector<AccessoryImage> images;
	const NodePtr wear = node && node->IsObject() ? node->Get("wear") : nullptr;
	if (!wear || !wear->IsArray())
		return images;
	const Draw draw(kind, variant);
	const int first = model.Materials();
	for (size_t i = 0; i < wear->Size(); ++i) {
		const std::string field = std::format("wear.{}", i);
		const auto w = Choose(draw, wear->At(i), field);
		if (!w)
			continue;
		Appearance bare = DefaultAppearance();
		bare.layers.clear();
		bare.face.hair = HairStyle::None;
		auto piece = MakePiece(bare, w->id);
		if (!piece)
			continue;
		Tint(*piece, draw, w->more, field);
		const bool onHead = piece->anchor == BodyAnchor::Head;
		const std::string name = w->more ? Text(w->more, "part", onHead ? "head" : "body") : std::string(onHead ? "head" : "body");
		const auto target = std::ranges::find(model.parts, name, &voxel::ModelPart::name);
		const std::optional<Volume> to = target == model.parts.end() ? std::nullopt : VolumeOf(*target);
		if (!to) {
			core::log::Warn("créature {} : pas de partie « {} » pour {}", kind, name, w->id);
			continue;
		}
		bare.pieces.push_back(std::move(*piece));
		const auto baked = std::make_shared<const AvatarModel>(bare, std::span<const uint8_t>{}, 0, ModelScope{.hideBody = true, .onlyPart = {}, .onlySocket = {}, .onlyPiece = 0, .lods = 1});
		AvatarInstance instance;
		instance.SetModel(baked);
		std::vector<voxel::ModelVertex> verts;
		AvatarFrame frame;
		frame.simulate = false;
		(void)instance.Build(frame, verts);
		if (verts.empty())
			continue;
		// Le volume humain qui portait la pièce devient celui de la partie : ce qui était dehors reste dehors.
		const RigGeom &rig = baked->Rig();
		const FVector3 human = onHead ? FVector3{rig.headW, rig.headH * 0.5f, rig.headD} : FVector3{rig.TorsoHalf(rig.bodyTop * 0.5f), rig.bodyTop * 0.5f, rig.TorsoDepth()};
		const FVector3 center = instance.At(size_t(onHead ? AvatarPart::Head : AvatarPart::Body), {0.f, human.y, 0.f});
		const std::array<float, 3> t = w->more ? VecOf(w->more, "turn", {0.f, 0.f, 0.f}) : std::array{0.f, 0.f, 0.f};
		const FVector3 turn{t[0], t[1], t[2]};
		FVector3 reach{}; // demi-tailles du volume humain une fois tourné
		for (const FVector3 &axis : {FVector3{human.x, 0, 0}, FVector3{0, human.y, 0}, FVector3{0, 0, human.z}}) {
			const FVector3 r = voxel::RotateEuler(axis, turn);
			reach += {std::fabs(r.x), std::fabs(r.y), std::fabs(r.z)};
		}
		const FVector3 fit{to->half.x / std::max(reach.x, 1e-3f), to->half.y / std::max(reach.y, 1e-3f), to->half.z / std::max(reach.z, 1e-3f)};
		voxel::ModelPart part;
		part.name = target->name;
		part.pivot = target->pivot;
		part.rotation = target->rotation;
		part.walk = target->walk, part.idle = target->idle, part.walkPos = target->walkPos, part.idlePos = target->idlePos;
		part.look = target->look;
		part.material = first + int(images.size());
		part.vertices.reserve(verts.size());
		for (const voxel::ModelVertex &v : verts) {
			const FVector3 p = FVector3{v.x, v.y, v.z} - center;
			const FVector3 q = voxel::RotateEuler({-p.x, p.y, -p.z}, turn); // les personnages regardent vers −Z, les modèles vers +Z
			part.indices.push_back(uint32_t(part.vertices.size()));
			part.vertices.push_back({to->center + FVector3{q.x * fit.x, q.y * fit.y, q.z * fit.z}, {v.u, v.v}});
		}
		model.parts.push_back(std::move(part));
		images.push_back({AvatarModel::kAtlas, baked->AtlasHeight(), {baked->Atlas().begin(), baked->Atlas().end()}});
	}
	return images;
}

} // namespace voxelia::avatar
