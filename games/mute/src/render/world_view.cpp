// Définitions de mute/render/world_view.hpp
#include "mute/render/world_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

#include <jobs/jobs.hpp>

#include "mute/core/props.hpp"

namespace mute {

namespace {

using math::FMatrix4;
using math::FVector4;

constexpr float kSight = 40.f; ///< au-delà, le brouillard a tout avalé (m)
constexpr size_t kPaintBatch = 16;
constexpr FVector4 kWhite{1.f, 1.f, 1.f, 1.f};

FMatrix4 Yaw(float angle) { return FMatrix4::Rotation({0.f, 1.f, 0.f}, angle); }

/// Bruit continu 0..1 d'une lampe.
float Waver(float t) {
	const auto at = [](int i) {
		uint32_t h = uint32_t(i) * 2654435761u;
		h ^= h >> 15;
		h *= 2246822519u;
		h ^= h >> 13;
		return float(h & 0xffff) / 65535.f;
	};
	const float f = std::floor(t), k = t - f;
	return at(int(f)) + (at(int(f) + 1) - at(int(f))) * k * k * (3.f - 2.f * k);
}

FVector3 LinearOf(uint32_t rgb) { return sdl3::Srgb(rgb); }

/// Ajoute une boîte, texturée à l'échelle du monde ; `base` : sol de la pièce.
struct Builder {
	sdl3::MeshData data;
	math::FAABB box{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};

	void Quad(const std::array<FVector3, 4> &p, const FVector3 &n, const std::array<math::FVector2, 4> &uv) {
		const uint32_t at = uint32_t(data.vertices.size());
		for (size_t i = 0; i < 4; ++i) {
			data.vertices.push_back({p[i], n, uv[i]});
			box.min = math::Min(box.min, p[i]);
			box.max = math::Max(box.max, p[i]);
		}
		for (const uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u})
			data.indices.push_back(at + i);
	}
};

/// Nappe horizontale couvrant une pièce à l'altitude `y`.
Builder Surfaced(const math::FAABB &b, float y) {
	Builder sheet;
	const float u = (b.max.x - b.min.x) / 2.2f, v = (b.max.z - b.min.z) / 2.2f;
	sheet.Quad({{{b.min.x, y, b.max.z}, {b.max.x, y, b.max.z}, {b.max.x, y, b.min.z}, {b.min.x, y, b.min.z}}}, {0.f, 1.f, 0.f}, {{{0.f, v}, {u, v}, {u, 0.f}, {0.f, 0.f}}});
	return sheet;
}

SurfaceRole RoleOf(int face) { return face == 2 ? SurfaceRole::Floor : face == 3 ? SurfaceRole::Ceiling : SurfaceRole::Wall; }

/// Coins (sens direct vu de l'extérieur) et normale d'une face : 0 +x, 1 −x, 2 +y, 3 −y, 4 +z, 5 −z.
std::pair<std::array<FVector3, 4>, FVector3> FaceOf(const FVector3 &a, const FVector3 &b, int face) {
	switch (face) {
	case 0: return {{{{b.x, a.y, b.z}, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}}}, {1.f, 0.f, 0.f}};
	case 1: return {{{{a.x, a.y, a.z}, {a.x, a.y, b.z}, {a.x, b.y, b.z}, {a.x, b.y, a.z}}}, {-1.f, 0.f, 0.f}};
	case 2: return {{{{a.x, b.y, b.z}, {b.x, b.y, b.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z}}}, {0.f, 1.f, 0.f}};
	case 3: return {{{{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z}}}, {0.f, -1.f, 0.f}};
	case 4: return {{{{a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}}}, {0.f, 0.f, 1.f}};
	default: return {{{{b.x, a.y, a.z}, {a.x, a.y, a.z}, {a.x, b.y, a.z}, {b.x, b.y, a.z}}}, {0.f, 0.f, -1.f}};
	}
}

/// Rond ridé, raccordable : relief d'une eau presque immobile.
std::vector<uint8_t> Ripples(uint32_t n) {
	std::vector<uint8_t> out(size_t(n) * n * 4, 255);
	for (uint32_t y = 0; y < n; ++y)
		for (uint32_t x = 0; x < n; ++x) {
			const float u = float(x) / float(n) * 2.f * kPi, v = float(y) / float(n) * 2.f * kPi;
			const float h = std::sin(2.f * u + v + std::sin(v)) + std::sin(3.f * v - u + std::sin(2.f * u)) + 0.6f * std::sin(5.f * u + 4.f * v) + 0.4f * std::sin(7.f * v - 6.f * u);
			out[(size_t(y) * n + x) * 4 + 3] = uint8_t(std::clamp(127.f + h * 42.f, 0.f, 255.f));
		}
	return out;
}

} // namespace

uint32_t PlayerColor(uint16_t id) noexcept {
	constexpr std::array<uint32_t, kMaxSquad> kColors = {0xd99a2b, 0x3f8fc4, 0xb8483c, 0x5fa05a, 0x9a6bb8, 0xc9c4b4, 0x3fa79a, 0xc77aa0};
	return kColors[id == 0 ? 0 : size_t(id - 1) % kColors.size()];
}

float WorldView::Random() noexcept {
	m_dice ^= m_dice << 13;
	m_dice ^= m_dice >> 17;
	m_dice ^= m_dice << 5;
	return float(m_dice & 0xffffff) / 16777215.f;
}

std::unique_ptr<WorldView> WorldView::Create(sdl3::GpuDevice &device, std::string *error) {
	auto view = std::unique_ptr<WorldView>(new WorldView);
	view->m_renderer = sdl3::Renderer3D::Create(device, 1024);
	if (!view->m_renderer) {
		if (error)
			*error = "Renderer3D";
		return nullptr;
	}
	for (const char *set : {"props", "structures", "loot", "characters", "vehicle", "cart", "machines"})
		if (const std::string why = view->m_models.Load(*view->m_renderer, set); !why.empty()) {
			if (error)
				*error = why;
			return nullptr;
		}
	view->m_buckets.resize(size_t(view->m_models.MeshCount()) * 2);
	view->m_cube = view->m_renderer->Upload(sdl3::MeshData::Cube(1.f));
	view->m_ball = view->m_renderer->Upload(sdl3::MeshData::Sphere(0.5f, 8, 5));
	view->m_water = view->m_renderer->Upload(sdl3::MeshData::Plane(1.f, 1.f));
	view->m_ripples = view->m_renderer->CreateTexture(Ripples(256), 256, 256, false);
	for (int i = 0; i < 240; ++i)
		view->m_motes.push_back({{view->Random() * 14.f, view->Random() * 7.f, view->Random() * 14.f}, view->Random() * 100.f});
	return view;
}

WorldView::~WorldView() = default;

void WorldView::ReleaseLevel() {
	for (RoomView &room : m_rooms)
		for (Chunk &chunk : room.chunks)
			m_renderer->Release(chunk.mesh);
	for (const sdl3::TextureId id : m_levelTextures)
		m_renderer->ReleaseTexture(id);
	for (const Sheet &sheet : m_sheets)
		m_renderer->Release(sheet.mesh);
	m_sheets.clear();
	m_ghosts.clear();
	m_rooms.clear();
	m_levelTextures.clear();
	m_lamps.clear();
	m_flicker.clear();
	m_presence.clear();
	m_shards.clear();
	m_chestLids.clear();
	m_beams.clear();
	m_rigs.Clear();
}

void WorldView::Build(const LevelData &level, int quality) {
	ReleaseLevel();
	m_lamps = level.lights;
	m_flicker.assign(m_lamps.size(), 1.f);
	m_presence.assign(m_lamps.size(), 0.f);
	m_extraction = level.extractionCenter;
	m_extractionHalf = level.extractionHalf;
	m_dice = uint32_t(level.seed * 2654435761u) | 1u;
	BuildChunks(level, quality);
	PlaceProps(level);
}

void WorldView::BuildChunks(const LevelData &level, int quality) {
	const size_t count = level.rooms.size();
	float height = 3.2f;
	for (size_t i = 0; i < count; ++i) {
		const Room &r = level.rooms[i];
		RoomView view;
		view.box = r.box;
		view.box.min.y -= 0.3f;
		view.box.max.y += 0.4f;
		view.storey = r.storey;
		view.open = r.outdoor || r.kind == RoomKind::Stairs || r.kind == RoomKind::Atrium || r.kind == RoomKind::Turbine || r.kind == RoomKind::Filter || r.kind == RoomKind::Lift;
		m_rooms.push_back(std::move(view));
		if (r.kind != RoomKind::Bay)
			height = r.box.max.y - r.box.min.y;
	}
	RoomView outside;
	outside.box = {{-1e4f, -1e4f, -1e4f}, {1e4f, 1e4f, 1e4f}};
	outside.open = true;
	m_rooms.push_back(std::move(outside));

	// Une texture par (matière, usure, rôle) ; un maillage par pièce, texture et teinte.
	using Key = std::tuple<size_t, SurfaceKey, uint32_t>;
	std::map<Key, Builder> parts;
	for (const LevelBox &b : level.statics) {
		if (!b.visible)
			continue;
		const size_t room = b.room >= 0 && size_t(b.room) < count ? size_t(b.room) : count;
		const Wear wear = room < count ? level.rooms[room].wear : Wear::None;
		const float base = room < count ? level.rooms[room].box.min.y : 0.f;
		const FVector3 lo = b.center - b.half, hi = b.center + b.half;
		for (int face = 0; face < 6; ++face) {
			const auto [corners, normal] = FaceOf(lo, hi, face);
			SurfaceKey key{b.surface, wear, RoleOf(face)};
			if (b.surface == Surface::Steel || b.surface == Surface::Hazard || b.surface == Surface::Glass || b.emissive)
				key.wear = wear == Wear::Rust ? Wear::Rust : Wear::None;
			std::array<math::FVector2, 4> uv;
			for (size_t i = 0; i < 4; ++i) {
				const FVector3 &p = corners[i];
				uv[i] = face == 2 || face == 3 ? math::FVector2{p.x, p.z} : math::FVector2{face < 2 ? p.z : p.x, base - p.y};
				uv[i] = {uv[i].x / kSurfaceSpan, uv[i].y / kSurfaceSpan};
			}
			parts[{room, key, b.emissive ? b.color | 0xff000000u : b.color}].Quad(corners, normal, uv);
		}
	}
	const uint32_t size = quality <= 0 ? 512 : 1024;
	const SurfacePainter painter(size, level.seed + uint64_t(level.map) * 131u, height);
	std::map<SurfaceKey, sdl3::TextureId> textures;
	for (const auto &[key, part] : parts)
		textures.try_emplace(std::get<SurfaceKey>(key), 0u);
	// Peinture sur tous les cœurs, par lots : une image de 1024 px occupe 4 Mo avant son envoi.
	std::vector<std::pair<const SurfaceKey, sdl3::TextureId> *> wanted;
	for (auto &entry : textures)
		wanted.push_back(&entry);
	for (size_t first = 0; first < wanted.size(); first += kPaintBatch) {
		const size_t last = std::min(first + kPaintBatch, wanted.size());
		std::array<std::vector<uint8_t>, kPaintBatch> images;
		jobs::ParallelFor(first, last, 1, [&](size_t i) { images[i - first] = painter.Paint(wanted[i]->first); });
		for (size_t i = first; i < last; ++i) {
			wanted[i]->second = m_renderer->CreateTexture(images[i - first], size, size, true);
			m_levelTextures.push_back(wanted[i]->second);
		}
	}
	for (auto &[key, part] : parts) {
		const auto &[room, surface, color] = key;
		const sdl3::TextureId texture = textures.at(surface);
		const SurfaceLook look = SurfacePainter::LookOf(surface);
		Chunk chunk;
		chunk.mesh = m_renderer->Upload(part.data);
		chunk.box = part.box;
		chunk.material = sdl3::Material::Pbr({1.f, 1.f, 1.f}, look.metallic, look.roughness);
		chunk.material.texture = texture;
		chunk.material.bump = look.bump;
		if ((color & 0xff000000u) != 0) {
			chunk.material = sdl3::Material::Emissive(LinearOf(color & 0xffffffu), 1.5f);
		} else if (color != 0) {
			const FVector3 c = LinearOf(color);
			chunk.material.color = c * (1.f / std::max({c.x, c.y, c.z, 0.05f})) * 0.9f;
		}
		m_rooms[room].chunks.push_back(chunk);
	}
	for (size_t i = 0; i < count; ++i)
		if (level.rooms[i].wear == Wear::Flooded) { // une main d'eau noire, sauf au-dessus des vides
			const math::FAABB &b = level.rooms[i].box;
			if (m_rooms[i].open && level.rooms[i].storey > 0)
				continue;
			const Builder sheet = Surfaced(b, b.min.y + 0.035f);
			Chunk chunk;
			chunk.mesh = m_renderer->Upload(sheet.data);
			chunk.box = sheet.box;
			chunk.material = Water(0.55f);
			m_rooms[i].chunks.push_back(chunk);
		}
	if (level.flood) // l'eau du sous-sol : une nappe par pièce, que la pompe fait descendre
		for (const Room &r : level.rooms)
			if (r.annex == level.flood->id && r.storey < 0)
				m_sheets.push_back({m_renderer->Upload(Surfaced(r.box, 0.f).data), r.box});
}

sdl3::Material WorldView::Water(float opacity) const {
	sdl3::Material m = sdl3::Material::Pbr({0.012f, 0.018f, 0.016f}, 0.f, 0.06f);
	m.opacity = opacity;
	m.texture = m_ripples;
	m.bump = 0.012f;
	m.castShadow = false;
	return m;
}

void WorldView::PlaceProps(const LevelData &level) {
	for (size_t propIndex = 0; propIndex < level.props.size(); ++propIndex) {
		const PropSpawn &p = level.props[propIndex];
		const PropDefinition &def = PropDef(p.kind);
		const Model *model = m_models.Find(std::string("Prop_") + def.id);
		if (!model)
			continue;
		Placed placed;
		placed.model = model;
		placed.prop = int(propIndex);
		placed.running = p.running || p.kind == PropKind::Truck || p.kind == PropKind::ExitSign;
		const size_t room = p.room >= 0 && size_t(p.room) + 1 < m_rooms.size() ? size_t(p.room) : m_rooms.size() - 1;
		FMatrix4 turn = Yaw(p.Yaw());
		if (p.kind == PropKind::CeilingLamp) {
			turn = Yaw(float(p.quarter) * kPi * 0.5f);
			if (p.lean != 0.f) // un crochet a cédé : elle pend d'un bout
				turn = turn * FMatrix4::Translation({-0.6f, 0.08f, 0.f}) * FMatrix4::Rotation({0.f, 0.f, 1.f}, -p.lean) * FMatrix4::Translation({0.6f, -0.08f, 0.f});
			for (size_t i = 0; i < level.lights.size(); ++i)
				if (level.lights[i].room == p.room && math::FVector3{level.lights[i].position.x - p.position.x, 0.f, level.lights[i].position.z - p.position.z}.Length() < 0.2f)
					placed.lamp = int(i);
		} else if (p.kind == PropKind::StreetLamp) {
			for (size_t i = 0; i < level.lights.size(); ++i)
				if (level.lights[i].room == p.room && level.lights[i].position.y > 3.5f && math::FVector3{level.lights[i].position.x - p.position.x, 0.f, level.lights[i].position.z - p.position.z}.Length() < 1.2f)
					placed.lamp = int(i);
		}
		math::FVector3 scale{p.scale, p.scale, p.scale};
		if (p.kind == PropKind::Column && size_t(p.room) < level.rooms.size()) // du sol au plafond
			scale.y = (level.rooms[size_t(p.room)].box.max.y - level.rooms[size_t(p.room)].box.min.y) / def.size.y;
		placed.world = FMatrix4::Translation(p.position) * turn * FMatrix4::Scale(scale);
		placed.center = p.position + math::FVector3{0.f, def.size.y * 0.5f, 0.f};
		const float bulk = std::max({def.size.x, def.size.y, def.size.z});
		placed.reach = std::clamp(12.f + bulk * 14.f, 18.f, kSight);
		m_rooms[room].props.push_back(placed);
	}
	// Encadrements des portes, dans la pièce sans mur : ils appartiennent aux deux côtés.
	if (const Model *frame = m_models.Find("Frame_door"))
		for (const Door &d : level.doors)
			m_rooms.back().props.push_back({frame, FMatrix4::Translation(d.center) * Yaw(d.alongX ? 0.f : kPi * 0.5f) * FMatrix4::Scale({d.width / 1.1f, d.height / 2.1f, 1.f}), d.center + math::FVector3{0.f, 1.f, 0.f}, 26.f, false, -1, -1});
}

void WorldView::Shake(float strength) noexcept { m_shake = std::max(m_shake, strength); }

void WorldView::Notice(const SimEvent &e) {
	int count = 0;
	float speed = 2.f, size = 0.03f;
	uint32_t color = 0x8a8a88;
	bool hot = false;
	switch (e.type) {
	case SimEvent::Type::RepairTick:
	case SimEvent::Type::Repaired: // étincelles, ou gouttes d'une conduite sous pression
		hot = SystemKind(e.kind) != SystemKind::Hydraulic;
		count = e.type == SimEvent::Type::Repaired ? 26 : 9;
		speed = hot ? 2.6f : 1.8f;
		size = hot ? 0.014f : 0.02f;
		color = hot ? 0xffc060 : 0x6f8890;
		break;
	case SimEvent::Type::ToolWorn: count = 7; size = 0.02f; color = ItemDef(e.Item()).color; break;
	case SimEvent::Type::Extract: m_ghosts.push_back({e.Item(), e.position, 0.f}); return;
	case SimEvent::Type::Break: count = 34; speed = 3.4f; size = 0.05f; color = ItemDef(e.Item()).color; break;
	case SimEvent::Type::Crack: count = 9; color = ItemDef(e.Item()).color; break;
	case SimEvent::Type::RubbleHit: count = 12; speed = 1.6f; size = 0.04f; color = 0x76777a; break;
	case SimEvent::Type::RubbleCleared: count = 40; speed = 2.4f; size = 0.06f; color = 0x76777a; break;
	case SimEvent::Type::DoorSlam: count = 6; speed = 1.f; size = 0.015f; break;
	default: return;
	}
	const FVector3 tint = LinearOf(color);
	for (int i = 0; i < count && m_shards.size() < 400; ++i) {
		Shard s;
		const float a = Random() * 2.f * kPi, up = 0.3f + Random();
		s.position = e.position + math::FVector3{Random() - 0.5f, Random() - 0.5f, Random() - 0.5f} * 0.25f;
		s.velocity = math::FVector3{std::cos(a), up, std::sin(a)} * (speed * (0.3f + 0.7f * Random()));
		s.spin = {Random() * 14.f - 7.f, Random() * 14.f - 7.f, Random() * 14.f - 7.f};
		s.size = size * (0.35f + Random());
		s.life = hot ? 0.25f + Random() * 0.5f : 2.5f + Random() * 3.f;
		s.hot = hot;
		s.floor = e.position.y - 1.6f;
		const float k = 0.6f + 0.6f * Random();
		s.tint = {tint.x * k, tint.y * k, tint.z * k, 1.f};
		m_shards.push_back(s);
	}
}

void WorldView::Add(const ModelMesh &mesh, const FMatrix4 &world, const FVector4 &tint, bool lit) {
	Bucket &b = m_buckets[size_t(mesh.index) * 2 + (mesh.glow && !lit ? 1 : 0)];
	b.mesh = &mesh;
	b.instances.push_back({world, tint});
}

void WorldView::AddModel(const Model &model, const FMatrix4 &world, bool lit, float glow) {
	for (const ModelPart &part : model.parts)
		AddPart(part, world * FMatrix4::Translation(part.pivot), lit, glow);
}

void WorldView::AddPart(const ModelPart &part, const FMatrix4 &at, bool lit, float glow) {
	for (const ModelMesh &mesh : part.meshes)
		Add(mesh, at, mesh.glow ? FVector4{glow, glow, glow, 1.f} : kWhite, lit);
}

/// Meuble à portes : `door_l_k`, `door_r_k` et `drawer_k` suivent l'ouverture du compartiment `k`.
void WorldView::AddFurniture(const Placed &p, const FMatrix4 &world, const MissionSimulation &sim, float glow) {
	const auto shapes = CompartmentsOf(sim.Level().props[size_t(p.prop)].kind);
	for (const ModelPart &part : p.model->parts) {
		FMatrix4 at = world * FMatrix4::Translation(part.pivot);
		const bool drawer = part.name.starts_with("drawer_");
		if (const size_t k = part.name.empty() ? shapes.size() : size_t(part.name.back() - '0'); k < shapes.size()) {
			const float open = sim.ContainerOpen(size_t(p.prop), k), eased = open * open * (3.f - 2.f * open);
			if (drawer)
				at = at * FMatrix4::Translation({0.f, 0.f, shapes[k].travel * open});
			else if (part.name.starts_with("door_"))
				at = at * Yaw(part.name[5] == 'l' ? -kLeafAngle * eased : kLeafAngle * eased);
		}
		AddPart(part, at, p.running || sim.Level().props[size_t(p.prop)].running, glow); // réparée, elle s'allume
	}
}

void WorldView::Flush() {
	for (size_t i = 0; i < m_buckets.size(); ++i) {
		Bucket &b = m_buckets[i];
		if (b.instances.empty())
			continue;
		sdl3::Material material = b.mesh->material;
		if (i % 2 == 1) { // éteinte : un verre gris
			material.emissive = {};
			material.color = material.color * 0.25f;
		}
		m_renderer->DrawInstances(b.mesh->mesh, material, b.instances);
		b.instances.clear();
	}
}

void WorldView::DrawRooms(const sdl3::Camera3D &camera, float aspect, const MissionSimulation &sim) {
	const math::FFrustum frustum = math::FFrustum::FromMatrix(camera.ViewProjection(aspect));
	const FVector3 eye = camera.position;
	int here = -1, storey = 0;
	bool open = true;
	for (size_t i = 0; i + 1 < m_rooms.size(); ++i)
		if (m_rooms[i].box.Contains(eye)) {
			here = int(i);
			storey = m_rooms[i].storey;
			open = m_rooms[i].open;
		}
	m_visibleRooms = 0;
	for (size_t i = 0; i < m_rooms.size(); ++i) {
		const RoomView &room = m_rooms[i];
		const bool common = i + 1 == m_rooms.size();
		if (!common) {
			if (here >= 0 && room.storey != storey && !room.open && !open)
				continue;
			if (std::abs(room.storey - storey) > 1 && !(room.open && open))
				continue;
			if (!room.box.IntersectsSphere(eye, kSight) || !frustum.Intersects(room.box))
				continue;
			++m_visibleRooms;
		}
		for (const Chunk &chunk : room.chunks)
			if (!common || frustum.Intersects(chunk.box))
				m_renderer->Draw(chunk.mesh, FMatrix4::Identity(), chunk.material);
		for (const Placed &p : room.props) {
			if (p.prop >= 0 && Movable(sim.Level().props[size_t(p.prop)].kind) && sim.PropMoved(size_t(p.prop)))
				continue;
			const float d = p.center.Distance(eye);
			if (d > p.reach || !frustum.Intersects({p.center - math::FVector3{3.2f, 3.2f, 3.2f}, p.center + math::FVector3{3.2f, 3.2f, 3.2f}}))
				continue;
			const float glow = p.lamp >= 0 ? m_flicker[size_t(p.lamp)] : 1.f;
			if (p.prop >= 0 && size_t(p.prop) < sim.Level().props.size() && HasOpenable(sim.Level().props[size_t(p.prop)].kind))
				AddFurniture(p, p.world, sim, glow);
			else
				AddModel(*p.model, p.world, p.running || (p.prop >= 0 && size_t(p.prop) < sim.Level().props.size() && sim.Level().props[size_t(p.prop)].running), glow);
		}
	}
	DrawMoved(camera, frustum, sim);
}

void WorldView::DrawMoved(const sdl3::Camera3D &camera, const math::FFrustum &frustum, const MissionSimulation &sim) {
	for (const PropView &v : sim.MovedProps()) {
		const PropSpawn &spawn = sim.Level().props[v.prop];
		const PropDefinition &def = PropDef(spawn.kind);
		const math::FVector3 center = v.position + math::FVector3{0.f, def.size.y * 0.5f, 0.f};
		const Model *model = m_models.Find(std::string("Prop_") + def.id);
		if (!model || center.Distance(camera.position) > kSight || !frustum.Intersects({center - math::FVector3{1.8f, 1.8f, 1.8f}, center + math::FVector3{1.8f, 1.8f, 1.8f}}))
			continue;
		const FMatrix4 world = FMatrix4::Translation(v.position) * Yaw(v.yaw) * FMatrix4::Scale(math::FVector3{1.f, 1.f, 1.f} * spawn.scale);
		if (HasOpenable(spawn.kind)) {
			Placed placed;
			placed.model = model;
			placed.prop = v.prop;
			AddFurniture(placed, world, sim, 1.f);
		} else {
			AddModel(*model, world, false);
		}
	}
}

/// Contour du meuble que le robot peut saisir, de l'installation ou du bouton qu'il peut actionner.
void WorldView::DrawAimedProp(const MissionSimulation &sim, uint16_t self) {
	const Aim aim = self != 0 ? sim.AimOf(self) : Aim{};
	const LevelData &level = sim.Level();
	const auto outline = [&](const PropSpawn &p) {
		const math::FVector3 h = PropDef(p.kind).size * 0.5f;
		m_renderer->WireBox({math::FVector3{-h.x, 0.01f, -h.z} * 1.02f, math::FVector3{h.x, 2.f * h.y, h.z} * 1.02f}, FMatrix4::Translation(p.position) * Yaw(p.Yaw()), sdl3::LineStyle{232, 190, 96, 90, 1.5f, false});
	};
	const auto button = [&](const math::FVector3 &at, const math::FVector3 &half) { m_renderer->WireBox({at - half, at + half}, FMatrix4::Identity(), sdl3::LineStyle{232, 190, 96, 130, 1.5f, false}); };
	switch (aim.kind) {
	case Aim::Kind::Prop: outline(level.props[aim.id]); break;
	case Aim::Kind::System: outline(level.props[size_t(level.systems[aim.id].prop)]); break;
	case Aim::Kind::Button: button(level.ExtractionConsole(aim.id) + math::FVector3{0.f, 0.95f, 0.f}, {0.17f, 0.13f, 0.17f}); break;
	case Aim::Kind::FireAlarm:
		if (level.trapButton)
			button(level.trapButton->position, {0.14f, 0.14f, 0.14f});
		break;
	case Aim::Kind::Lift:
		if (const auto lift = sim.Lift())
			button(lift->shaft->Panel(aim.id, lift->platform.y), {0.12f, 0.18f, 0.12f});
		break;
	default: break;
	}
}

void WorldView::DrawPassages(const MissionSimulation &sim) {
	const Model *wood = m_models.Find("Door_wood"), *steel = m_models.Find("Door_steel");
	for (const DoorView &d : sim.Doors()) {
		const Model *model = d.door->surface == Surface::Wood ? wood : steel;
		if (model)
			AddModel(*model, d.transform * FMatrix4::Scale({d.door->width / 1.1f, d.door->height / 2.1f, 1.f}), false);
	}
	std::array<const Model *, 5> blocks{};
	for (size_t i = 0; i < blocks.size(); ++i)
		blocks[i] = m_models.Find("Rubble_" + std::to_string(i));
	for (const RubbleView &r : sim.RubbleHeaps()) {
		// Tas régulier de graine fixe, vidé par le haut à mesure qu'on dégage.
		constexpr int kBlocks = 46;
		Dice dice(uint64_t(r.id) * 977u + 5u);
		const int left = int(std::lround(float(kBlocks) * (1.f - r.cleared)));
		const FMatrix4 at = FMatrix4::Translation(r.rubble->center) * Yaw(r.rubble->alongX ? 0.f : kPi * 0.5f);
		for (int i = 0; i < kBlocks; ++i) {
			const float t = (float(i) + 0.5f) / float(kBlocks), y = t * r.rubble->height * 0.95f;
			const float deep = 0.55f * (1.f - 0.6f * t);
			const FMatrix4 place = FMatrix4::Translation({dice.Range(-0.42f, 0.42f) * r.rubble->width, y + dice.Range(-0.04f, 0.1f), dice.Range(-deep, deep)}) * Yaw(dice.Range(0.f, 6.28f)) *
								   FMatrix4::Rotation({1.f, 0.f, 0.f}, dice.Range(-0.7f, 0.7f)) * FMatrix4::Scale(math::FVector3{1.f, 1.f, 1.f} * dice.Range(0.7f, 1.15f));
			const Model *model = blocks[size_t(i % 11 == 7 ? 4 : dice.Int(0, 3))];
			if (i < left && model)
				AddModel(*model, at * place, false);
		}
	}
}

void WorldView::DrawCart(const MissionSimulation &sim, uint16_t self, float dt) {
	// Cotes de l'écran : celles de `tools/make_cart.py`.
	constexpr float kWidth = 0.46f, kTilt = 38.f * kPi / 180.f;
	const Model *model = m_models.Find("Cart");
	if (!model || !sim.MissionActive())
		return;
	const CartView cart = sim.Cart();
	const FMatrix4 world = FMatrix4::Translation(cart.visualFeet) * Yaw(cart.yaw + kPi);
	m_cartRoll = std::fmod(m_cartRoll + cart.speed * dt / 0.12f, 2.f * kPi);
	for (const ModelPart &part : model->parts) {
		const FMatrix4 at = world * FMatrix4::Translation(part.pivot) * (part.name.empty() ? FMatrix4::Identity() : FMatrix4::Rotation({1.f, 0.f, 0.f}, m_cartRoll));
		for (const ModelMesh &mesh : part.meshes)
			Add(mesh, at, kWhite, true);
	}
	if (self != 0 && sim.AimOf(self).kind == Aim::Kind::Cart)
		m_renderer->WireBox({{-0.46f, 0.02f, -0.74f}, {0.46f, 0.7f, 0.74f}}, world, sdl3::LineStyle{232, 190, 96, 120, 1.5f, false});
	// Valeur, puis poids : un point lumineux par pixel. Le poids passe au rouge à la limite.
	const FMatrix4 screen = world * FMatrix4::Translation({0.f, 1.09f, -0.74f}) * FMatrix4::Rotation({1.f, 0.f, 0.f}, kTilt);
	DrawText(screen, Money(cart.value), 0.052f, 0.0115f, kWidth, 0x7fe0a0);
	DrawText(screen, std::to_string(int(std::lround(cart.weight))) + " / " + std::to_string(int(std::lround(cart.limit))) + " kg", -0.056f, 0.0082f, kWidth, cart.full ? 0xff3a28 : 0x7fe0a0);
}

void WorldView::DrawItems(const MissionSimulation &sim, uint16_t self, float dt) {
	const Aim aim = self != 0 ? sim.AimOf(self) : Aim{};
	for (const ItemView &item : sim.Items()) {
		if (item.state == net::kItemExtracted || item.state == net::kItemBroken || item.state == net::kItemPocket || item.state == net::kItemPacked)
			continue;
		if (item.state == net::kItemHidden) { // derrière une porte pleine et close, on ne le dessine pas
			const auto inside = sim.Container(uint16_t(std::max(0, item.container)));
			if (item.container < 0 || !inside || (inside->open < 0.01f && !CompartmentsOf(inside->kind)[inside->compartment].clear))
				continue;
		}
		const Model *model = m_models.Find(std::string("Loot_") + ItemDef(item.kind).id);
		if (!model)
			continue;
		const FMatrix4 base = FMatrix4::Translation(item.visualCenter - math::FVector3{0.f, item.half.y, 0.f}) * Yaw(item.yaw);
		if (item.kind == ItemKind::ToolChest) {
			float &lid = m_chestLids[item.id];
			lid += (item.chestOpen - lid) * (1.f - std::exp(-14.f * dt));
			const float eased = lid * lid * (3.f - 2.f * lid);
			for (const ModelPart &part : model->parts) {
				FMatrix4 at = base * FMatrix4::Translation(part.pivot);
				if (part.name == "lid")
					at = at * FMatrix4::Rotation({1.f, 0.f, 0.f}, 1.75f * eased);
				AddPart(part, at, true, 0.6f);
			}
		} else {
			AddModel(*model, base, true, 0.6f);
		}
		if (aim.kind == Aim::Kind::Item && aim.id == item.id && item.heldBy == 0)
			m_renderer->WireBox({item.half * -1.06f, item.half * 1.06f}, FMatrix4::Translation(item.visualCenter) * Yaw(item.yaw), sdl3::LineStyle{232, 190, 96, 120, 1.5f, false});
	}
}

void WorldView::DrawActors(const MissionSimulation &sim, uint16_t hidden, float dt) {
	const std::vector<PlayerView> players = sim.Players();
	if (const Model *robot = m_models.Find("Robot"))
		for (const PlayerView &p : players) {
			if (p.id == hidden)
				continue;
			if (p.nook >= 0) // derrière sa porte close, on ne le voit pas
				if (const auto nook = sim.Container(uint16_t(p.nook)); !nook || nook->open < 0.03f)
					continue;
			const FVector3 c = LinearOf(PlayerColor(p.id)) * 1.5f;
			PlayerView shown = p;
			if (p.carriedBy != 0) // couché en travers des bras de celui qui le porte
				for (const PlayerView &by : players)
					if (by.id == p.carriedBy) {
						shown.yaw = by.yaw;
						shown.visualFeet = by.visualFeet + ForwardXZ(by.yaw) * 0.5f - RightXZ(by.yaw) * 0.42f + FVector3{0.f, by.crouching ? 0.35f : 0.8f, 0.f};
					}
			if (p.seat != 0 && p.downed) { // replié au fond du bac, tête basse
				shown.downed = false;
				shown.crouching = true;
				shown.pitch = -0.7f;
				shown.yaw = sim.Cart().yaw;
			}
			const bool busy = p.heldItem != 0 || p.pushing || p.carriedMate != 0 || p.hauling >= 0;
			const Rigs::Grip grip = m_rigs.DrawRobot(*robot, shown, busy, dt, [&](const ModelMesh &mesh, const FMatrix4 &world) {
				Add(mesh, world, mesh.accent ? FVector4{c.x, c.y, c.z, 1.f} : kWhite, p.lamp && !p.downed);
			});
			// L'outil en main d'un côté, ceux rangés dans les emplacements 1 à 4 à la ceinture.
			const auto belt = [&](const ToolView &tool, size_t i, float scale) {
				const Model *model = tool.id != 0 ? m_models.Find(std::string("Loot_") + ItemDef(tool.kind).id) : nullptr;
				if (!model)
					return;
				const float around = (float(i) - 1.5f) * 0.13f;
				AddModel(*model, grip.belt * FMatrix4::Translation({around, 0.f, -0.17f}) * FMatrix4::Rotation({0.f, 0.f, 1.f}, kPi * 0.5f) * FMatrix4::Scale({scale, scale, scale}), true, 0.6f);
			};
			for (size_t i = 0; i < p.tools.size(); ++i)
				belt(p.tools[i], i, 0.8f);
			if (p.hand.id != 0) {
				const Model *tool = m_models.Find(std::string("Loot_") + ItemDef(p.hand.kind).id);
				if (tool) {
					if (!busy && !p.downed)
						AddModel(*tool, grip.hand * Yaw(-kPi * 0.5f), true, 0.6f);
					else
						belt(p.hand, 2, 0.72f);
				}
			}
		}
	for (const MonsterView &m : sim.Monsters())
		if (const Model *model = m_models.Find(std::string("Monster_") + SpeciesDef(m.species).id))
			m_rigs.DrawMonster(*model, m, m_time, dt, [&](const ModelMesh &mesh, const FMatrix4 &world) { Add(mesh, world, kWhite, true); });
}

void WorldView::DrawParticles(const sdl3::Camera3D &camera, float dt) {
	std::vector<sdl3::MeshInstance> shards, sparks;
	for (Shard &s : m_shards) {
		s.life -= dt;
		s.velocity.y -= 12.f * dt;
		s.position = s.position + s.velocity * dt;
		if (s.position.y < s.floor && s.velocity.y < 0.f) {
			s.position.y = s.floor;
			s.velocity = {s.velocity.x * 0.5f, -s.velocity.y * 0.25f, s.velocity.z * 0.5f};
			s.spin = s.spin * 0.5f;
		}
		s.turn = s.turn + s.spin * dt;
		const float k = s.size * std::min(1.f, s.life);
		(s.hot ? sparks : shards).push_back({FMatrix4::Translation(s.position) * Yaw(s.turn.y) * FMatrix4::Rotation({1.f, 0.f, 0.f}, s.turn.x) * FMatrix4::Scale({k, k * 0.35f, k * 0.8f}), s.tint});
	}
	std::erase_if(m_shards, [](const Shard &s) { return s.life <= 0.05f; });
	if (!shards.empty())
		m_renderer->DrawInstances(m_cube, sdl3::Material::Pbr({1.f, 1.f, 1.f}, 0.f, 0.6f), shards);
	if (!sparks.empty()) {
		sdl3::Material hot = sdl3::Material::Emissive(LinearOf(0xffc060), 5.f);
		hot.castShadow = false;
		m_renderer->DrawInstances(m_cube, hot, sparks);
	}
	// Poussière : un nuage périodique suit la caméra, éclairé par les lampes.
	std::vector<sdl3::MeshInstance> motes;
	for (const Mote &mote : m_motes) {
		const FVector3 drift = mote.position + FVector3{std::sin(m_time * 0.13f + mote.seed), -m_time * 0.03f + 0.2f * std::sin(m_time * 0.21f + mote.seed * 3.f), std::cos(m_time * 0.11f + mote.seed)};
		const FVector3 span{14.f, 7.f, 14.f};
		FVector3 at;
		for (int a = 0; a < 3; ++a) {
			const float rel = drift[a] - camera.position[a];
			at[a] = camera.position[a] + rel - span[a] * std::floor(rel / span[a] + 0.5f);
		}
		motes.push_back({FMatrix4::Translation(at) * FMatrix4::Scale(FVector3{1.f, 1.f, 1.f} * (0.0035f + 0.003f * Waver(mote.seed))), kWhite});
	}
	sdl3::Material dust = sdl3::Material::Pbr({0.75f, 0.72f, 0.66f}, 0.f, 1.f);
	dust.castShadow = dust.receiveShadow = false;
	m_renderer->DrawInstances(m_ball, dust, motes);
}

void WorldView::LightScene(const MissionSimulation &sim, uint16_t self, const sdl3::Camera3D &camera, const ViewSettings &settings, float dt) {
	const std::vector<MonsterView> monsters = sim.Monsters();
	m_lighting.points.clear();
	m_lighting.spots.clear();
	struct Choice {
		size_t index;
		float score;
	};
	std::vector<Choice> order;
	for (size_t i = 0; i < m_lamps.size(); ++i) {
		const LightSpawn &l = m_lamps[i];
		float level = l.on ? 1.f : 0.f, unrest = l.flicker;
		// Une créature proche affole les lampes : un indice pour qui lève les yeux.
		for (const MonsterView &m : monsters)
			if (!l.sign && m.visualFeet.Distance(l.position) < 7.5f)
				unrest = std::max(unrest, 0.85f);
		if (unrest > 0.f && !l.sign) {
			const float t = m_time * (5.f + 6.f * unrest) + float(i) * 17.3f;
			const float dip = Waver(t) < 0.42f * unrest ? 0.06f : 1.f;
			level *= Waver(m_time * 0.35f + float(i) * 5.1f) < 0.25f + 0.65f * unrest ? dip : 1.f; // par crises
		}
		m_flicker[i] = level;
		const float d2 = (l.position - camera.position).LengthSq();
		const bool near = l.on && d2 < kSight * kSight;
		if (near)
			order.push_back({i, l.intensity / (6.f + d2) * (0.4f + m_presence[i])}); // celles déjà allumées restent
	}
	std::sort(order.begin(), order.end(), [](const Choice &a, const Choice &b) { return a.score > b.score; });
	std::vector<bool> chosen(m_lamps.size(), false);
	for (size_t i = 0; i < std::min<size_t>(order.size(), sdl3::kMaxPointLights - 2); ++i)
		chosen[order[i].index] = true;
	std::vector<Choice> used;
	for (size_t i = 0; i < m_lamps.size(); ++i) {
		m_presence[i] = std::clamp(m_presence[i] + (chosen[i] ? dt * 3.f : -dt * 3.f), 0.f, 1.f);
		if (m_presence[i] > 0.f)
			used.push_back({i, m_presence[i]});
	}
	std::sort(used.begin(), used.end(), [](const Choice &a, const Choice &b) { return a.score > b.score; });
	for (const Choice &c : used) {
		if (m_lighting.points.size() >= sdl3::kMaxPointLights)
			break;
		const LightSpawn &l = m_lamps[c.index];
		sdl3::PointLight p;
		p.position = l.position - math::FVector3{0.f, 0.12f, 0.f};
		p.color = l.color;
		p.intensity = l.intensity * 0.85f * m_presence[c.index] * m_flicker[c.index];
		p.range = l.range;
		if (l.room >= 0 && size_t(l.room) + 1 < m_rooms.size()) {
			p.box = m_rooms[size_t(l.room)].box;
			if (m_rooms[size_t(l.room)].open)
				p.box = {p.box.min - math::FVector3{0.f, 6.f, 0.f}, p.box.max + math::FVector3{0.f, 0.2f, 0.f}};
		}
		m_lighting.points.push_back(p);
	}
	// Lampes des robots, la sienne d'abord ; elles suivent le regard avec un léger retard.
	const float reach = sim.ActiveRules().Of(RobotTrait::Lamp);
	const auto beam = [&](const PlayerView &p, bool own) {
		const FVector3 look = LookDirection(p.yaw, p.pitch);
		auto [it, fresh] = m_beams.try_emplace(p.id, look);
		if (!fresh)
			it->second = (it->second + (look - it->second) * (1.f - std::exp(-16.f * dt))).Normalized();
		if (!p.lamp || p.downed || m_lighting.spots.size() >= sdl3::kMaxSpotLights)
			return;
		sdl3::SpotLight s;
		const FVector3 eye = own && !settings.ownBody ? camera.position : p.nook >= 0 ? p.lookout : p.visualFeet + math::FVector3{0.f, p.eyeHeight, 0.f} + look * 0.2f;
		s.position = p.nook >= 0 ? eye : eye + RightXZ(p.yaw) * 0.16f - math::FVector3{0.f, 0.1f, 0.f}; // caché, elle passe par les fentes
		s.direction = it->second;
		s.color = {1.f, 0.94f, 0.84f};
		s.intensity = 135.f * reach / kLampRange;
		if (own) { // l'œil s'adapte : un mur tout proche n'éblouit pas
			const float open = sim.OpenDistance(eye, it->second, 5.f, p.id);
			m_beamReach += (open - m_beamReach) * (1.f - std::exp(-7.f * dt));
			s.intensity *= std::clamp(std::pow(m_beamReach / 5.f, 1.7f), 0.08f, 1.f);
		}
		s.range = reach + 7.f;
		s.angle = 0.5f;
		s.penumbra = 0.85f;
		s.castShadow = own || settings.quality >= 1;
		m_lighting.spots.push_back(s);
	};
	std::vector<PlayerView> players = sim.Players();
	std::sort(players.begin(), players.end(), [&](const PlayerView &a, const PlayerView &b) {
		return (a.id == self ? -1.f : a.visualFeet.Distance(camera.position)) < (b.id == self ? -1.f : b.visualFeet.Distance(camera.position));
	});
	for (const PlayerView &p : players)
		beam(p, p.id == self);
	if (settings.ownBody && !players.empty() && players.front().id == self) {
		// À la troisième personne, une lueur détache le robot du noir ; les créatures ne la voient pas.
		const FVector3 chest = players.front().visualFeet + math::FVector3{0.f, 1.2f, 0.f}, to = camera.position - chest;
		sdl3::PointLight fill;
		fill.position = chest + to * (1.1f / std::max(1.1f, to.Length())) + math::FVector3{0.f, 0.5f, 0.f};
		fill.color = {0.72f, 0.82f, 1.f};
		fill.intensity = 0.8f;
		fill.range = 2.4f;
		m_lighting.points.push_back(fill);
	}

	LightMachines(sim);

	const float bright = std::clamp(settings.brightness, 0.5f, 2.f);
	sdl3::Environment &env = m_lighting.environment;
	env.zenith = {0.030f, 0.036f, 0.044f};
	env.horizon = {0.022f, 0.026f, 0.030f};
	env.ground = {0.014f, 0.013f, 0.012f};
	env.intensity = 0.55f * bright;
	env.drawSky = false;
	env.background = {0.0012f, 0.0015f, 0.0018f};
	env.fogColor = {0.0035f, 0.0045f, 0.005f};
	env.fogDensity = 0.055f;
	m_lighting.sun.intensity = 0.f;
	m_lighting.sun.castShadow = false;
	m_lighting.exposure = 1.25f * bright;
	m_lighting.time = m_time;
	m_lighting.post.bloomStrength = settings.quality > 0 ? 0.32f : 0.f;
	m_lighting.post.bloomThreshold = 1.1f;
	m_lighting.post.raysStrength = 0.f;
	m_lighting.post.saturation = 0.82f;
	m_lighting.post.vignette = 0.5f;
	m_lighting.post.fxaa = settings.quality < 2;
	m_lighting.post.taa.enabled = settings.quality >= 2;
	m_lighting.post.ambient = {settings.quality > 0 ? 0.9f : 0.f, 0.45f};
}

void WorldView::Render(sdl3::GpuCommandBuffer &cmd, sdl3::RenderTarget3D &target, const MissionSimulation &sim, uint16_t self, sdl3::Camera3D camera, const ViewSettings &settings, float dt) {
	m_time += dt;
	m_shake *= std::exp(-5.f * dt);
	if (m_shake > 0.002f) {
		const FVector3 jolt = FVector3{Waver(m_time * 23.f) - 0.5f, Waver(m_time * 27.f + 40.f) - 0.5f, Waver(m_time * 21.f + 80.f) - 0.5f} * (m_shake * 0.16f);
		camera.target = camera.target + jolt;
	}
	LightScene(sim, self, camera, settings, dt);
	DrawRooms(camera, target.Aspect(), sim);
	DrawPassages(sim);
	DrawMachines(sim, dt);
	DrawCart(sim, self, dt);
	DrawItems(sim, self, dt);
	DrawAimedProp(sim, self);
	if (self != 0 && !settings.ownBody)
		DrawOwnTool(sim, self, camera);
	DrawActors(sim, settings.ownBody ? uint16_t(0) : self, dt);
	Flush();
	DrawParticles(camera, dt);
	m_renderer->Render(cmd, target, camera, m_lighting);
}

} // namespace mute
