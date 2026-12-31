// Définitions de mute/core/building.hpp
#include "mute/core/building.hpp"
#include "mute/core/loot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <set>

namespace mute {

namespace {

using RK = RoomKind;
using PK = PropKind;
using S = Surface;

constexpr float kWall = 0.1f;		 ///< demi-épaisseur d'une cloison (une face par pièce)
constexpr float kSlab = 0.3f;		 ///< plafond + plancher
constexpr float kDoorWidth = 1.1f, kDoorHeight = 2.1f;
constexpr float kStairLength = 9.f, kStairDepth = 5.f, kLanding = 1.5f;
constexpr int kStairSteps = 18;
constexpr float kShaftWidth = 3.5f, kShaftDepth = 3.f, kLiftGate = 1.8f;
constexpr float kWaterLine = -0.9f; ///< eau du sous-sol, sous le rez-de-chaussée

/// Rectangle au sol.
struct Rect {
	float x0 = 0.f, z0 = 0.f, x1 = 0.f, z1 = 0.f;
	[[nodiscard]] float Width() const noexcept { return x1 - x0; }
	[[nodiscard]] float Depth() const noexcept { return z1 - z0; }
	[[nodiscard]] bool Overlaps(const Rect &o) const noexcept { return x0 < o.x1 && o.x0 < x1 && z0 < o.z1 && o.z0 < z1; }
	[[nodiscard]] Rect Grown(float m) const noexcept { return {x0 - m, z0 - m, x1 + m, z1 + m}; }
	[[nodiscard]] bool Holds(float x, float z) const noexcept { return x > x0 && x < x1 && z > z0 && z < z1; }
};

/// `from` privé des trous : au plus quatre morceaux par trou.
std::vector<Rect> Cut(const Rect &from, const std::vector<Rect> &holes) {
	std::vector<Rect> parts{from};
	for (const Rect &h : holes) {
		std::vector<Rect> next;
		for (const Rect &p : parts) {
			if (!p.Overlaps(h)) {
				next.push_back(p);
				continue;
			}
			const float x0 = std::max(p.x0, h.x0), x1 = std::min(p.x1, h.x1), z0 = std::max(p.z0, h.z0), z1 = std::min(p.z1, h.z1);
			for (const Rect &r : {Rect{p.x0, p.z0, x0, p.z1}, Rect{x1, p.z0, p.x1, p.z1}, Rect{x0, p.z0, x1, z0}, Rect{x0, z1, x1, p.z1}})
				if (r.Width() > 0.01f && r.Depth() > 0.01f)
					next.push_back(r);
		}
		parts = std::move(next);
	}
	return parts;
}

struct Finish {
	S floor, wall, ceiling;
};

/// Recette d'un lieu.
struct Theme {
	MapId map;
	int storeys;
	float width;			///< longueur du hall (m)
	float wing;				///< profondeur d'une aile
	float height;			///< sous plafond
	float hall;				///< largeur du hall
	bool atrium;			///< hall ouvert sur les étages
	RK hallKind;
	Finish hallFinish;
	float roomMin, roomMax; ///< largeur d'une pièce
	float split;			///< probabilité d'une arrière-pièce
	float links;			///< probabilité d'une porte entre voisines
	float open;				///< probabilité d'une grande ouverture au lieu d'une porte
	std::vector<RK> ground, upper;
	std::vector<Wear> wear;
	float wearChance;
	float lightsOn;			///< part des plafonniers qui marchent encore
	math::FVector3 lamp;
	int loot;
	std::vector<ItemKind> treasure; ///< objets propres au lieu, tirés plus souvent
	float lift, flood, lock;		///< probabilité d'un monte-charge, d'un sous-sol noyé, d'une porte de sécurité
};

const Theme &ThemeOf(MapId map) {
	using I = ItemKind;
	static const std::vector<Theme> kThemes = {
		{MapId::Mall, 3, 42.f, 11.f, 3.7f, 11.f, true, RK::Atrium, {S::Tiles, S::Plaster, S::CeilingPanel}, 7.f, 11.f, 0.35f, 0.4f, 0.55f,
		 {RK::Shop, RK::Grocery, RK::Cafe, RK::Clothing, RK::Shop, RK::Storage}, {RK::Clothing, RK::Shop, RK::Shop, RK::Cafe, RK::Storage, RK::Office},
		 {Wear::Overgrown, Wear::Flooded, Wear::Overgrown}, 0.45f, 0.34f, {0.92f, 0.95f, 1.f}, 30, {I::Jewels, I::Monitor, I::Radio, I::Clock, I::SmallSafe}, 0.75f, 0.4f, 0.5f},
		{MapId::Apartments, 3, 34.f, 10.f, 2.8f, 2.5f, false, RK::Corridor, {S::Carpet, S::Wallpaper, S::Plaster}, 5.f, 7.f, 0.7f, 0.45f, 0.f,
		 {RK::Living, RK::Bedroom, RK::Kitchen, RK::Bathroom, RK::Storage}, {RK::Living, RK::Bedroom, RK::Kitchen, RK::Bedroom, RK::Bathroom, RK::Living},
		 {Wear::Burnt, Wear::Flooded, Wear::Overgrown}, 0.4f, 0.3f, {1.f, 0.82f, 0.58f}, 26, {I::Vase, I::Clock, I::Radio, I::Painting, I::Jewels}, 0.35f, 1.f, 0.4f},
		{MapId::Offices, 2, 40.f, 11.f, 3.0f, 3.f, false, RK::Corridor, {S::Carpet, S::PaintedWall, S::CeilingPanel}, 6.f, 13.f, 0.4f, 0.55f, 0.2f,
		 {RK::Reception, RK::OpenSpace, RK::Office, RK::Archive, RK::Meeting, RK::Cafe}, {RK::OpenSpace, RK::Office, RK::Meeting, RK::Office, RK::Server, RK::Archive},
		 {Wear::Flooded, Wear::Burnt, Wear::Overgrown}, 0.32f, 0.42f, {0.95f, 0.98f, 0.9f}, 25, {I::Monitor, I::ServerDrive, I::ArchiveTape, I::SmallSafe}, 0.5f, 0.35f, 1.f},
		{MapId::Museum, 2, 40.f, 13.f, 4.4f, 5.f, false, RK::Corridor, {S::Marble, S::PaintedWall, S::Plaster}, 9.f, 14.f, 0.3f, 0.6f, 0.65f,
		 {RK::Gallery, RK::Exhibit, RK::Gallery, RK::Reception, RK::Storage, RK::Exhibit}, {RK::Gallery, RK::Exhibit, RK::Gallery, RK::Archive, RK::Workshop},
		 {Wear::Overgrown, Wear::Flooded}, 0.3f, 0.3f, {1.f, 0.88f, 0.7f}, 24, {I::Painting, I::Statue, I::Vase, I::Jewels, I::Painting, I::Crystal}, 0.4f, 0.4f, 1.f},
		{MapId::PowerPlant, 2, 40.f, 10.f, 4.6f, 12.f, true, RK::Turbine, {S::DarkConcrete, S::MetalPanel, S::Concrete}, 7.f, 11.f, 0.35f, 0.4f, 0.15f,
		 {RK::Electrical, RK::Workshop, RK::Pumps, RK::Storage, RK::Control}, {RK::Control, RK::Electrical, RK::Office, RK::Workshop, RK::Archive},
		 {Wear::Rust, Wear::Burnt, Wear::Rust}, 0.6f, 0.36f, {1.f, 0.78f, 0.5f}, 24, {I::ServerDrive, I::Toolbox, I::GoldBar, I::Safe}, 1.f, 0.45f, 0.4f},
		{MapId::Research, 2, 38.f, 11.f, 3.1f, 3.f, false, RK::Corridor, {S::WhiteTiles, S::PaintedWall, S::CeilingPanel}, 6.f, 10.f, 0.45f, 0.5f, 0.1f,
		 {RK::Lab, RK::Chemical, RK::Office, RK::Lab, RK::Storage, RK::Reception}, {RK::Lab, RK::Cryo, RK::Server, RK::Lab, RK::Office, RK::Control},
		 {Wear::Burnt, Wear::Flooded, Wear::Overgrown}, 0.35f, 0.44f, {0.86f, 0.95f, 1.f}, 25, {I::Specimen, I::Microscope, I::Crystal, I::ServerDrive, I::Specimen}, 0.45f, 0.35f, 1.f},
		{MapId::WaterWorks, 2, 40.f, 10.f, 4.2f, 11.f, true, RK::Filter, {S::Concrete, S::Tiles, S::Concrete}, 7.f, 11.f, 0.35f, 0.4f, 0.15f,
		 {RK::Pumps, RK::Chemical, RK::Workshop, RK::Pumps, RK::Storage}, {RK::Control, RK::Lab, RK::Pumps, RK::Office, RK::Electrical},
		 {Wear::Flooded, Wear::Rust, Wear::Overgrown, Wear::Flooded}, 0.65f, 0.34f, {0.8f, 1.f, 0.92f}, 24, {I::Toolbox, I::Microscope, I::Specimen, I::SmallSafe}, 0.45f, 1.f, 0.4f},
	};
	for (const Theme &t : kThemes)
		if (t.map == map)
			return t;
	return kThemes.front();
}

/// Matières d'une pièce ; celles du lieu quand la fonction ne les impose pas.
Finish FinishOf(RK kind, const Theme &theme) {
	const S wall = theme.hallFinish.wall, ceiling = theme.hallFinish.ceiling;
	switch (kind) {
	case RK::Bay: return {S::DarkConcrete, S::MetalPanel, S::Concrete};
	case RK::Stairs: return {S::Concrete, S::Concrete, S::Concrete};
	case RK::Office:
	case RK::OpenSpace:
	case RK::Meeting: return {S::Carpet, S::PaintedWall, S::CeilingPanel};
	case RK::Archive: return {S::Linoleum, S::Plaster, S::CeilingPanel};
	case RK::Server: return {S::MetalPlate, S::MetalPanel, S::CeilingPanel};
	case RK::Reception: return {S::Marble, S::PaintedWall, S::CeilingPanel};
	case RK::Living: return {S::Parquet, S::Wallpaper, S::Plaster};
	case RK::Bedroom: return {S::Carpet, S::Wallpaper, S::Plaster};
	case RK::Kitchen: return {S::Linoleum, S::WhiteTiles, S::Plaster};
	case RK::Bathroom: return {S::Tiles, S::WhiteTiles, S::Plaster};
	case RK::Shop:
	case RK::Clothing: return {S::Parquet, S::PaintedWall, S::CeilingPanel};
	case RK::Grocery:
	case RK::Cafe: return {S::Linoleum, S::WhiteTiles, S::CeilingPanel};
	case RK::Storage: return {S::Concrete, S::Brick, S::Concrete};
	case RK::Gallery: return {S::Parquet, S::PaintedWall, S::Plaster};
	case RK::Exhibit: return {S::Marble, S::Plaster, S::Plaster};
	case RK::Electrical:
	case RK::Workshop:
	case RK::Control: return {S::DarkConcrete, S::MetalPanel, S::Concrete};
	case RK::Lab:
	case RK::Cryo:
	case RK::Chemical: return {S::WhiteTiles, S::WhiteTiles, S::CeilingPanel};
	case RK::Pumps: return {S::MetalPlate, S::Tiles, S::Concrete};
	default: return {theme.hallFinish.floor, wall, ceiling};
	}
}

enum class Gap : uint8_t { Door, Arch, Rubble };

/// Ouverture entre deux pièces : sur la ligne `line` (z si `alongX`), de `from` à `to`.
struct Opening {
	int a = -1, b = -1;
	bool alongX = true;
	float line = 0.f, from = 0.f, to = 0.f;
	Gap kind = Gap::Door;
	bool locked = false; ///< porte de sécurité
	[[nodiscard]] float Middle() const noexcept { return (from + to) * 0.5f; }
	[[nodiscard]] float Height(float ceiling) const noexcept { return kind == Gap::Arch ? std::min(2.7f, ceiling - 0.2f) : kDoorHeight; }
};

struct Flight {
	Rect lane;
	int storey = 0;
	bool rising = true; ///< monte vers +x
};

class Builder {
public:
	Builder(MapId map, uint64_t seed) : m_theme(ThemeOf(map)), m_seed(seed), m_dice(seed * 1000003ull + uint64_t(map) * 7919ull + 17ull), m_fate(seed * 7368787ull + uint64_t(map) * 15485863ull + 3ull) {
		m_level.map = map;
		m_level.seed = seed;
		m_pitch = m_theme.height + kSlab;
	}

	LevelData Build() {
		Plan();
		Connect();
		Block();
		Lock();
		Shell();
		Stairs();
		Equip();
		Furnish();
		Truck();
		Navigate();
		Lights();
		Decay();
		Loot();
		Spawns();
		Clutter();
		IndexProps(m_level);
		return std::move(m_level);
	}

private:
	[[nodiscard]] float Base(int storey) const noexcept { return float(storey) * m_pitch; }
	[[nodiscard]] Rect Floor(int room) const noexcept {
		const math::FAABB &b = m_level.rooms[size_t(room)].box;
		return {b.min.x, b.min.z, b.max.x, b.max.z};
	}

	int AddRoom(RK kind, int storey, const Rect &r) {
		Room room;
		room.kind = kind;
		room.storey = storey;
		room.box = {{r.x0, Base(storey), r.z0}, {r.x1, Base(storey) + m_theme.height, r.z1}};
		const Finish f = kind == m_theme.hallKind ? m_theme.hallFinish : FinishOf(kind, m_theme);
		room.floor = f.floor;
		room.wall = f.wall;
		room.ceiling = f.ceiling;
		if (kind != RK::Bay && kind != RK::Stairs && m_dice.Chance(m_theme.wearChance))
			room.wear = m_dice.Pick(m_theme.wear);
		if (storey > 0 && kind == m_theme.hallKind && m_theme.atrium && m_theme.map != MapId::Mall)
			room.floor = S::MetalPlate; // passerelles au-dessus des machines
		room.steps = room.wear == Wear::Flooded ? FloorKind::Water : FloorOf(room.floor);
		m_level.rooms.push_back(room);
		return int(m_level.rooms.size()) - 1;
	}

	RK PickKind(int storey) {
		const std::vector<RK> &pool = storey == 0 ? m_theme.ground : m_theme.upper;
		RK kind = m_dice.Pick(pool);
		for (int tries = 0; kind == m_lastKind && tries < 4; ++tries)
			kind = m_dice.Pick(pool);
		return m_lastKind = kind;
	}

	/// Pièces d'une aile entre `x0` et `x1`. `near` : ligne du hall, `far` : façade.
	void FillWing(int storey, float x0, float x1, float near, float far, std::vector<int> &front) {
		float x = x0;
		while (x1 - x > 0.5f) {
			const float left = x1 - x;
			float w = std::round(m_dice.Range(m_theme.roomMin, m_theme.roomMax));
			if (left - w < m_theme.roomMin) // le reste serait trop étroit
				w = left < m_theme.roomMax * 1.35f ? left : std::round(left * 0.5f);
			const float depth = std::abs(far - near), side = far > near ? 1.f : -1.f;
			const RK kind = PickKind(storey);
			if (depth >= 8.f && m_dice.Chance(m_theme.split)) {
				const float cut = near + side * std::round(depth * m_dice.Range(0.5f, 0.62f));
				front.push_back(AddRoom(kind, storey, {x, std::min(near, cut), x + w, std::max(near, cut)}));
				AddRoom(PickKind(storey), storey, {x, std::min(cut, far), x + w, std::max(cut, far)});
			} else {
				front.push_back(AddRoom(kind, storey, {x, std::min(near, far), x + w, std::max(near, far)}));
			}
			x += w;
		}
	}

	void Plan() {
		const Theme &t = m_theme;
		const float c0 = 0.f, c1 = t.hall, w = t.width;
		// Quai de chargement, à l'ouest du rez-de-chaussée.
		const float bay = 9.f, middle = std::round((c0 + c1) * 0.5f);
		m_bay = AddRoom(RK::Bay, 0, {-bay, middle - 5.f, 0.f, middle + 5.f});
		const bool lift = m_fate.Chance(t.lift), flood = m_fate.Chance(t.flood);
		m_stairs = {Rect{3.f, c1, 3.f + kStairLength, c1 + kStairDepth}, Rect{w - 4.f - kStairLength, c0 - kStairDepth, w - 4.f, c0}};
		for (int s = 0; s < t.storeys; ++s) {
			const int hall = AddRoom(t.hallKind, s, {0.f, c0, w, c1});
			m_halls.push_back(hall);
			std::vector<int> front;
			for (size_t k = 0; k < m_stairs.size(); ++k) {
				const Rect &st = m_stairs[k];
				const bool south = k == 0;
				const float near = south ? c1 : c0, far = south ? c1 + t.wing : c0 - t.wing;
				m_stairRooms.push_back(AddRoom(RK::Stairs, s, st));
				FillWing(s, 0.f, st.x0, near, far, front);
				if (s == 0 && south && lift) { // le monte-charge s'ouvre sur le hall ; un débarras occupe le fond
					const float edge = st.x1 + kShaftWidth;
					m_shaft = AddRoom(RK::Lift, 0, {st.x1, near, edge, near + kShaftDepth});
					(void)AddRoom(RK::Storage, 0, {st.x1, near + kShaftDepth, edge, far});
					FillWing(s, edge, w, near, far, front);
				} else {
					FillWing(s, st.x1, w, near, far, front);
				}
				// Réduit derrière la cage.
				AddRoom(s == 0 ? RK::Storage : PickKind(s), s,
						south ? Rect{st.x0, st.z1, st.x1, far} : Rect{st.x0, far, st.x1, st.z0});
			}
			m_front.push_back(std::move(front));
			if (t.atrium && s > 0) // vides du hall, coupés par des passerelles
				for (float x = 3.f; x + 5.f < w; x += 12.f)
					m_voids.push_back({s, {x, c0 + 2.5f, std::min(x + 9.f, w - 3.f), c1 - 2.5f}});
		}
		if (lift) { // sous le hall, à l'ouest : on n'y descend que par le monte-charge
			const float x = m_stairs[0].x1;
			m_pit = AddRoom(RK::Lift, -1, {x, c1, x + kShaftWidth, c1 + kShaftDepth});
			m_vault = AddRoom(RK::Storage, -1, {9.5f, c1 - 8.f, 18.f, c1});
			(void)AddRoom(RK::Archive, -1, {x + kShaftWidth, c1, 25.f, c1 + 7.f});
			(void)AddRoom(m_fate.Pick(std::vector<RK>{RK::Workshop, RK::Electrical, RK::Storage}), -1, {2.f, c1 - 8.f, 9.5f, c1});
		}
		if (flood) { // à l'est, sous l'escalier du fond : noyé jusqu'aux premières marches
			m_sunk = AddRoom(RK::Stairs, -1, m_stairs[1]);
			m_basin = AddRoom(RK::Pumps, -1, {w - 8.f, 0.f, w, 7.f});
			const int store = AddRoom(RK::Storage, -1, {w - 4.f, -7.f, w, 0.f}), rear = AddRoom(RK::Archive, -1, {w - 8.f, 7.f, w, 12.f});
			for (const int room : {m_sunk, m_basin, store, rear}) {
				m_level.rooms[size_t(room)].wear = Wear::Flooded;
				m_level.rooms[size_t(room)].steps = FloorKind::Water;
			}
		}
	}

	/// Bord commun de deux pièces d'un même étage : (suit X, ligne, début, fin).
	[[nodiscard]] std::optional<Opening> Shared(int a, int b) const {
		if (m_level.rooms[size_t(a)].storey != m_level.rooms[size_t(b)].storey)
			return std::nullopt;
		const Rect p = Floor(a), q = Floor(b);
		Opening o;
		o.a = a;
		o.b = b;
		if (std::abs(p.z1 - q.z0) < 0.01f || std::abs(p.z0 - q.z1) < 0.01f) {
			o.alongX = true;
			o.line = std::abs(p.z1 - q.z0) < 0.01f ? p.z1 : p.z0;
			o.from = std::max(p.x0, q.x0);
			o.to = std::min(p.x1, q.x1);
		} else if (std::abs(p.x1 - q.x0) < 0.01f || std::abs(p.x0 - q.x1) < 0.01f) {
			o.alongX = false;
			o.line = std::abs(p.x1 - q.x0) < 0.01f ? p.x1 : p.x0;
			o.from = std::max(p.z0, q.z0);
			o.to = std::min(p.z1, q.z1);
		} else {
			return std::nullopt;
		}
		return o.to - o.from > 1.9f ? std::optional(o) : std::nullopt;
	}

	/// Perce une ouverture entre deux pièces voisines ; faux si le mur commun n'a pas la place.
	bool Pierce(int a, int b, Gap kind, float width = kDoorWidth, std::optional<float> at = std::nullopt) {
		std::optional<Opening> o = Shared(a, b);
		if (!o)
			return false;
		const float lo = o->from + 0.45f + width * 0.5f, hi = o->to - 0.45f - width * 0.5f;
		if (lo > hi)
			return false;
		const float line = o->line;
		const bool alongX = o->alongX;
		for (int tries = 0; tries < 8; ++tries) {
			float mid = at ? *at : m_dice.Range(lo, hi);
			mid = std::clamp(std::floor(mid * 2.f) * 0.5f + 0.25f, lo, hi); // au centre d'une cellule de navigation
			if (std::abs(mid * 2.f - 0.5f - std::round(mid * 2.f - 0.5f)) > 0.02f)
				mid = std::floor(mid * 2.f) * 0.5f + 0.25f;
			const float from = mid - width * 0.5f, to = mid + width * 0.5f;
			if (from < o->from + 0.2f || to > o->to - 0.2f)
				continue;
			const bool clash = std::any_of(m_openings.begin(), m_openings.end(), [&](const Opening &e) {
				return e.alongX == alongX && std::abs(e.line - line) < 0.01f && m_level.rooms[size_t(e.a)].storey == m_level.rooms[size_t(a)].storey &&
					   e.from < to + 0.4f && from < e.to + 0.4f;
			});
			if (clash)
				continue;
			o->from = from;
			o->to = to;
			o->kind = kind;
			m_openings.push_back(*o);
			return true;
		}
		return false;
	}

	[[nodiscard]] int Doors(int room) const {
		return int(std::count_if(m_openings.begin(), m_openings.end(), [&](const Opening &o) { return o.a == room || o.b == room; }));
	}

	void Connect() {
		const Theme &t = m_theme;
		(void)Pierce(m_bay, m_halls[0], Gap::Arch, std::min(3.1f, t.hall - 1.2f));
		if (m_shaft >= 0) {
			const float middle = m_stairs[0].x1 + kShaftWidth * 0.5f;
			(void)Pierce(m_shaft, m_halls[0], Gap::Arch, kLiftGate, middle);
			(void)Pierce(m_pit, m_vault, Gap::Arch, kLiftGate, middle);
		}
		if (m_sunk >= 0)
			(void)Pierce(m_sunk, m_basin, Gap::Door, kDoorWidth, m_stairs[1].x1 - 0.75f);
		for (int s = 0; s < t.storeys; ++s) {
			const int hall = m_halls[size_t(s)];
			// Cages d'escalier : la porte donne sur le palier d'où part (ou arrive) la volée.
			for (size_t k = 0; k < m_stairs.size(); ++k) {
				const Rect &st = m_stairs[k];
				const float x = s % 2 == 0 ? st.x0 + 0.75f : st.x1 - 0.75f;
				(void)Pierce(m_stairRooms[size_t(s) * m_stairs.size() + k], hall, Gap::Door, kDoorWidth, x);
			}
			for (const int room : m_front[size_t(s)]) {
				const Rect r = Floor(room);
				const bool open = r.Width() >= 6.f && m_dice.Chance(t.open);
				(void)Pierce(room, hall, open ? Gap::Arch : Gap::Door, open ? 3.1f : kDoorWidth);
				if (r.Width() >= 10.f)
					(void)Pierce(room, hall, Gap::Door);
			}
		}
		// Voisines : des boucles pour semer un poursuivant.
		const int n = int(m_level.rooms.size());
		for (int a = 0; a < n; ++a)
			for (int b = a + 1; b < n; ++b) {
				if (IsPassage(a) || IsPassage(b) || !Shared(a, b))
					continue;
				const bool behind = Shared(a, b)->alongX; // arrière-pièce : toujours une porte
				if (behind || m_dice.Chance(t.links))
					(void)Pierce(a, b, Gap::Door);
			}
		// Toute pièce doit rejoindre le hall.
		for (bool changed = true; changed;) {
			changed = false;
			const std::vector<bool> reached = Reached();
			const auto shaft = [&](int room) { return m_level.rooms[size_t(room)].kind == RK::Stairs || m_level.rooms[size_t(room)].kind == RK::Lift; };
			for (int a = 0; a < n && !changed; ++a)
				for (int b = 0; b < n && !changed; ++b)
					if (reached[size_t(a)] && !reached[size_t(b)] && !shaft(a) && !shaft(b))
						changed = Pierce(a, b, Gap::Door);
		}
	}

	[[nodiscard]] bool IsPassage(int room) const {
		const RK k = m_level.rooms[size_t(room)].kind;
		return k == RK::Stairs || k == RK::Bay || k == RK::Lift || std::find(m_halls.begin(), m_halls.end(), room) != m_halls.end();
	}

	/// Pièces reliées au quai par des ouvertures (les escaliers relient les étages) ; `skip` : ouverture ignorée.
	[[nodiscard]] std::vector<bool> Reached(int skip = -1, bool rubble = true) const {
		std::vector<bool> seen(m_level.rooms.size(), false);
		for (const int hall : m_halls)
			seen[size_t(hall)] = true;
		for (const int below : {m_pit, m_sunk})
			if (below >= 0)
				seen[size_t(below)] = true;
		for (bool changed = true; changed;) {
			changed = false;
			for (size_t i = 0; i < m_openings.size(); ++i) {
				const Opening &o = m_openings[i];
				if (int(i) == skip || (!rubble && (o.kind == Gap::Rubble || o.locked)))
					continue;
				if (seen[size_t(o.a)] != seen[size_t(o.b)])
					seen[size_t(o.a)] = seen[size_t(o.b)] = changed = true;
			}
		}
		return seen;
	}

	/// Bouche des passages par des gravats : quelques raccourcis, et une pièce au trésor par étage.
	void Block() {
		for (int s = 0; s < m_theme.storeys; ++s) {
			std::vector<size_t> dead, loops;
			for (size_t i = 0; i < m_openings.size(); ++i) {
				const Opening &o = m_openings[i];
				if (o.kind != Gap::Door || m_level.rooms[size_t(o.a)].storey != s || m_level.rooms[size_t(o.a)].kind == RK::Stairs)
					continue;
				const std::vector<bool> open = Reached(int(i), false);
				const auto lost = std::count(open.begin(), open.end(), false) - std::count(m_cut.begin(), m_cut.end(), true);
				if (lost == 0)
					loops.push_back(i);
				else if (lost == 1 && (Doors(o.a) == 1 || Doors(o.b) == 1))
					dead.push_back(i);
			}
			if (!dead.empty()) {
				Opening &o = m_openings[m_dice.Pick(dead)];
				o.kind = Gap::Rubble;
				const int room = Doors(o.a) == 1 ? o.a : o.b;
				m_level.rooms[size_t(room)].treasure = true;
				m_cut.push_back(true);
			}
			if (loops.size() > 3)
				m_openings[m_dice.Pick(loops)].kind = Gap::Rubble;
		}
	}

	/// Choisit une pièce que fermera une porte de sécurité : un seul accès, les autres sont murés.
	void Lock() {
		if (!m_fate.Chance(m_theme.lock) && !m_level.rooms.empty() && (m_shaft >= 0 || m_sunk >= 0)) // jamais un lieu sans rien à réparer
			return;
		std::vector<std::pair<float, int>> order;
		for (int i = 0; i < int(m_level.rooms.size()); ++i)
			if (const Room &r = m_level.rooms[size_t(i)]; !IsPassage(i) && !r.treasure && r.storey >= 0 && r.Area() >= 14.f)
				order.push_back({m_fate.Range(0.f, 6.f) - 3.f * float(r.storey) + 0.05f * r.Area() + 2.f * float(Doors(i)), i});
		std::ranges::sort(order);
		for (const auto &[score, room] : order) {
			const std::vector<Opening> before = m_openings;
			const auto touches = [&](const Opening &o) { return o.a == room || o.b == room; };
			const auto from = [&](const Opening &o) { return IsPassage(o.a == room ? o.b : o.a); };
			auto kept = std::ranges::find_if(m_openings, [&](const Opening &o) { return touches(o) && o.kind == Gap::Door && from(o); });
			if (kept == m_openings.end())
				kept = std::ranges::find_if(m_openings, [&](const Opening &o) { return touches(o) && o.kind == Gap::Door; });
			if (kept == m_openings.end())
				continue;
			kept->locked = true;
			std::erase_if(m_openings, [&](const Opening &o) { return touches(o) && !o.locked; });
			// Aucune autre pièce ne doit y perdre son accès, même derrière des gravats.
			const std::vector<bool> open = Reached(-1, false), dug = Reached();
			if (std::count(open.begin(), open.end(), false) == std::ptrdiff_t(m_cut.size()) + 1 && std::ranges::all_of(dug, std::identity{})) {
				m_safe = room;
				return;
			}
			m_openings = before;
		}
	}

	LevelBox &AddBox(const math::FVector3 &min, const math::FVector3 &max, S surface, int room) {
		LevelBox b;
		b.center = (min + max) * 0.5f;
		b.half = (max - min) * 0.5f;
		b.surface = surface;
		b.room = int16_t(room);
		m_level.statics.push_back(std::move(b));
		return m_level.statics.back();
	}

	[[nodiscard]] std::vector<Rect> HolesAt(int storey) const { // percés dans le plancher de cet étage
		std::vector<Rect> holes;
		for (const auto &[s, r] : m_voids)
			if (s == storey)
				holes.push_back(r);
		if (storey > 0)
			for (const Rect &st : m_stairs)
				holes.push_back(Lane(st, storey - 1));
		if (storey == 0 && m_shaft >= 0)
			holes.push_back(Floor(m_shaft));
		if (storey == 0 && m_sunk >= 0)
			holes.push_back(Lane(m_stairs[1], -1));
		return holes;
	}

	/// Couloir de la volée qui part de `storey` (deux volées tête-bêche).
	[[nodiscard]] static Rect Lane(const Rect &st, int storey) {
		const float mid = (st.z0 + st.z1) * 0.5f;
		return storey % 2 == 0 ? Rect{st.x0 + kLanding, st.z0, st.x1 - kLanding, mid} : Rect{st.x0 + kLanding, mid, st.x1 - kLanding, st.z1};
	}

	/// Murs, planchers et plafonds.
	void Shell() {
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room room = m_level.rooms[size_t(i)];
			const Rect r = Floor(i);
			const float y0 = room.box.min.y, y1 = y0 + m_pitch;
			const std::vector<Rect> below = HolesAt(room.storey), above = HolesAt(room.storey + 1);
			for (const Rect &p : Cut(r, below))
				(void)AddBox({p.x0, y0 - 0.2f, p.z0}, {p.x1, y0, p.z1}, room.floor, i);
			if (room.kind != RK::Stairs || room.storey == m_theme.storeys - 1)
				for (const Rect &p : Cut(r, above))
					(void)AddBox({p.x0, room.box.max.y, p.z0}, {p.x1, room.box.max.y + 0.1f, p.z1}, room.ceiling, i);
			Wall(i, true, r.z0, r.z0 + kWall, r.x0, r.x1, y0, y1);
			Wall(i, true, r.z1 - kWall, r.z1, r.x0, r.x1, y0, y1);
			Wall(i, false, r.x0, r.x0 + kWall, r.z0, r.z1, y0, y1);
			Wall(i, false, r.x1 - kWall, r.x1, r.z0, r.z1, y0, y1);
		}
		// Garde-corps des vides, et chant de la dalle qu'on voit d'en bas.
		for (const auto &[s, v] : m_voids) {
			const int hall = m_halls[size_t(s)];
			const float y = Base(s), t = 0.05f;
			for (const Rect &side : {Rect{v.x0 - t, v.z0 - t, v.x1 + t, v.z0}, Rect{v.x0 - t, v.z1, v.x1 + t, v.z1 + t}, Rect{v.x0 - t, v.z0, v.x0, v.z1}, Rect{v.x1, v.z0, v.x1 + t, v.z1}}) {
				(void)AddBox({side.x0, y - kSlab, side.z0}, {side.x1, y + 0.95f, side.z1}, m_theme.map == MapId::Mall ? S::Plaster : S::Hazard, hall);
				(void)AddBox({side.x0 - 0.03f, y + 0.95f, side.z0 - 0.03f}, {side.x1 + 0.03f, y + 1.02f, side.z1 + 0.03f}, S::Steel, hall);
			}
		}
		for (Opening &o : m_openings) {
			const float y = Base(m_level.rooms[size_t(o.a)].storey);
			const math::FVector3 center = o.alongX ? math::FVector3{o.Middle(), y, o.line} : math::FVector3{o.line, y, o.Middle()};
			const uint16_t id = uint16_t(m_level.doors.size() + m_level.rubble.size() + 1);
			if (o.kind == Gap::Door) {
				Door d;
				d.id = id;
				d.center = center;
				d.width = o.to - o.from;
				d.alongX = o.alongX;
				// S'ouvre dans la pièce (ou la cage), jamais dans le hall ; gond du côté du mur le plus proche.
				const auto hall = [&](int r) { return std::find(m_halls.begin(), m_halls.end(), r) != m_halls.end(); };
				const Rect f = Floor(hall(o.b) ? o.a : o.b);
				d.swing = (o.alongX ? (f.z0 + f.z1) * 0.5f > o.line : (f.x0 + f.x1) * 0.5f > o.line) ? 1 : -1;
				d.hinge = o.Middle() > (o.alongX ? f.x0 + f.x1 : f.z0 + f.z1) * 0.5f ? 1 : -1;
				const RK ka = m_level.rooms[size_t(o.a)].kind, kb = m_level.rooms[size_t(o.b)].kind;
				const bool metal = ka == RK::Stairs || kb == RK::Stairs || m_theme.hallFinish.wall == S::MetalPanel || ka == RK::Storage || kb == RK::Storage;
				d.surface = metal || o.locked ? S::Steel : S::Wood;
				d.lock = o.locked; // numéro définitif posé par `Equip`
				m_level.doors.push_back(d);
			} else if (o.kind == Gap::Rubble) {
				m_level.rubble.push_back({id, center, o.to - o.from, kDoorHeight, o.alongX});
			}
		}
	}

	/// Une face de cloison, percée des ouvertures de la pièce. `lo`..`hi` : son épaisseur.
	void Wall(int room, bool alongX, float lo, float hi, float from, float to, float y0, float y1) {
		const S surface = m_level.rooms[size_t(room)].wall;
		const auto add = [&](float a, float b, float bottom, float top) {
			if (b - a < 0.005f || top - bottom < 0.005f)
				return;
			if (alongX)
				(void)AddBox({a, bottom, lo}, {b, top, hi}, surface, room);
			else
				(void)AddBox({lo, bottom, a}, {hi, top, b}, surface, room);
		};
		std::vector<Opening> here;
		for (const Opening &o : m_openings)
			if ((o.a == room || o.b == room) && o.alongX == alongX && o.line > lo - 0.02f && o.line < hi + 0.02f)
				here.push_back(o);
		std::sort(here.begin(), here.end(), [](const Opening &a, const Opening &b) { return a.from < b.from; });
		float at = from;
		for (const Opening &o : here) {
			add(at, o.from, y0, y1);
			add(o.from, o.to, y0 + o.Height(m_theme.height), y1); // linteau
			at = o.to;
		}
		add(at, to, y0, y1);
	}

	void Stairs() {
		const float rise = m_pitch / float(kStairSteps);
		for (int s = m_sunk >= 0 ? -1 : 0; s + 1 < m_theme.storeys; ++s)
			for (size_t k = s < 0 ? size_t(1) : size_t(0); k < m_stairs.size(); ++k) {
				const Rect lane = Lane(m_stairs[k], s);
				const int room = s < 0 ? m_sunk : m_stairRooms[size_t(std::max(s, 0)) * m_stairs.size() + k];
				const float run = lane.Width() / float(kStairSteps), y = Base(s);
				const bool up = s % 2 == 0;
				m_flights.push_back({lane, s, up});
				for (int i = 0; i < kStairSteps; ++i) {
					const float x = up ? lane.x0 + run * float(i) : lane.x1 - run * float(i + 1);
					const float top = y + rise * float(i + 1);
					(void)AddBox({x, std::max(y, top - rise - 0.14f), lane.z0 + kWall}, {x + run, top, lane.z1 - kWall}, S::Concrete, room);
				}
				const float mid = (m_stairs[k].z0 + m_stairs[k].z1) * 0.5f; // mur d'échiffre entre les volées
				(void)AddBox({lane.x0, y, mid - 0.06f}, {lane.x1, y + m_pitch, mid + 0.06f}, S::Concrete, room);
			}
	}

	// ── Installations en panne ─────────────────────────────────────────────

	/// Crée les installations du lieu et ce qu'elles commandent, puis leur trouve une place.
	void Equip() {
		uint16_t next = uint16_t(m_level.doors.size() + m_level.rubble.size() + 1);
		const auto add = [&](SystemKind kind, SystemEffect effect, ItemKind first, ItemKind second) {
			RepairSystem s;
			s.id = next++;
			s.kind = kind;
			s.effect = effect;
			s.tools = {first, second};
			m_level.systems.push_back(s);
			return int(m_level.systems.size()) - 1;
		};
		using I = ItemKind;
		int power = -1;
		if (m_shaft >= 0) {
			power = add(SystemKind::Electrical, SystemEffect::OpenElevator, I::Screwdriver, I::Fuse);
			const Rect f = Floor(m_shaft);
			Elevator e;
			e.id = m_level.systems.back().id;
			e.center = {(f.x0 + f.x1) * 0.5f, 0.f, (f.z0 + f.z1) * 0.5f};
			e.half = {f.Width() * 0.5f - kWall, 0.f, f.Depth() * 0.5f - kWall};
			e.drop = m_pitch;
			e.gate = {(f.x0 + f.x1) * 0.5f, 0.f, f.z0};
			for (const Opening &o : m_openings)
				if (o.a == m_shaft || o.b == m_shaft) {
					e.gate.x = o.Middle();
					e.gateHeight = o.Height(m_theme.height);
				}
			e.gateWidth = kLiftGate;
			e.system = power;
			m_level.elevator = e;
			for (int i = m_pit; i < m_vault + 3; ++i)
				m_level.rooms[size_t(i)].annex = e.id;
		}
		if (m_sunk >= 0) {
			if (power < 0 && m_fate.Chance(0.6f))
				power = add(SystemKind::Electrical, SystemEffect::RestorePower, I::Screwdriver, I::Fuse);
			const bool clogged = m_theme.map != MapId::WaterWorks && m_theme.map != MapId::PowerPlant && m_fate.Chance(0.5f);
			const int pump = add(SystemKind::Hydraulic, SystemEffect::DrainWater, clogged ? I::Plunger : I::ValveKey, I::Wrench);
			m_level.systems.back().needs = power;
			const Rect lane = Lane(m_stairs[1], -1);
			Flood w;
			w.id = m_level.systems.back().id;
			w.surface = kWaterLine;
			w.floor = -m_pitch;
			w.system = pump;
			// La volée descend vers +x : on perd pied là où la marche passe sous `kWade`.
			const float x = lane.x0 + (Flood::kWade - kWaterLine) / m_pitch * lane.Width();
			w.stopHalf = {0.06f, m_pitch * 0.5f + 0.9f, lane.Depth() * 0.5f};
			w.stop = {x, w.floor + w.stopHalf.y, (lane.z0 + lane.z1) * 0.5f};
			m_level.flood = w;
			for (int i = m_sunk; i < m_basin + 3; ++i)
				m_level.rooms[size_t(i)].annex = w.id;
		}
		if (m_safe >= 0) {
			(void)add(SystemKind::Electronic, SystemEffect::UnlockDoor, I::Multimeter, I::Wire);
			RepairSystem &s = m_level.systems.back();
			m_level.rooms[size_t(m_safe)].annex = s.id;
			for (Door &d : m_level.doors)
				if (d.lock != 0) {
					d.lock = s.id;
					s.door = d.id;
				}
		}
		for (size_t i = 0; i < m_level.systems.size(); ++i)
			Mount(int(i));
	}

	/// Adosse une installation dans une pièce qu'on atteint sans rien réparer ni dégager.
	void Mount(int index) {
		RepairSystem &s = m_level.systems[size_t(index)];
		static const std::array<std::vector<RK>, size_t(SystemKind::Count)> kHomes = {{
			{RK::Pumps, RK::Bathroom, RK::Kitchen, RK::Chemical, RK::Storage, RK::Cafe, RK::Workshop, RK::Grocery},
			{RK::Electrical, RK::Control, RK::Workshop, RK::Storage, RK::Pumps, RK::Server, RK::Kitchen},
			{RK::Server, RK::Control, RK::Office, RK::OpenSpace, RK::Lab, RK::Reception, RK::Archive, RK::Shop, RK::Living},
		}};
		const std::vector<RK> &homes = kHomes[size_t(s.kind)];
		const std::vector<bool> open = Reached(-1, false);
		std::vector<std::pair<float, int>> order;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &r = m_level.rooms[size_t(i)];
			if (IsPassage(i) || r.annex != 0 || r.treasure || !open[size_t(i)] || r.Area() < 9.f)
				continue;
			const auto rank = std::ranges::find(homes, r.kind) - homes.begin();
			const bool shared = std::ranges::any_of(m_level.systems, [&](const RepairSystem &o) { return o.room == i; });
			order.push_back({float(rank) + m_fate.Range(0.f, 3.5f) + (shared ? 40.f : 0.f), i});
		}
		std::ranges::sort(order);
		const PK kind = SystemDef(s.kind).prop;
		const math::FVector3 size = PropDef(kind).size;
		for (const auto &[score, room] : order) {
			KeepPassages(room);
			m_taken = m_reserved[room];
			const Rect f = Floor(room);
			for (int tries = 0; tries < 60; ++tries) {
				const int side = m_fate.Int(0, 3);
				const bool alongX = side < 2;
				const float in = size.z * 0.5f + kWall + 0.03f, reach = size.x * 0.5f + 0.3f;
				const float along = alongX ? m_fate.Range(f.x0 + reach, f.x1 - reach) : m_fate.Range(f.z0 + reach, f.z1 - reach);
				const float x = alongX ? along : side == 2 ? f.x0 + in : f.x1 - in, z = alongX ? (side == 0 ? f.z0 + in : f.z1 - in) : along;
				if (!Place(room, kind, x, z, side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3, 0.02f))
					continue;
				PropSpawn &p = m_level.props.back();
				p.running = false;
				p.system = index;
				s.room = room;
				// La place de celui qui répare reste libre.
				const math::FVector3 front = p.Point({0.f, 0.f, size.z * 0.5f + 0.55f});
				m_taken.push_back({front.x - 0.55f, front.z - 0.55f, front.x + 0.55f, front.z + 0.55f});
				m_reserved[room] = m_taken;
				return;
			}
		}
	}

	/// Devant chaque passage, une bande libre ; dans une pièce profonde, elle va jusqu'au milieu.
	void KeepPassages(int room) {
		m_keep.clear();
		for (const Opening &o : m_openings) {
			if (o.a != room && o.b != room)
				continue;
			const bool lift = m_level.rooms[size_t(o.a)].kind == RK::Lift || m_level.rooms[size_t(o.b)].kind == RK::Lift;
			const float reach = 1.5f, side = lift ? 0.75f : 0.25f;
			m_keep.push_back(o.alongX ? Rect{o.from - side, o.line - reach, o.to + side, o.line + reach} : Rect{o.line - reach, o.from - side, o.line + reach, o.to + side});
		}
		for (const auto &[s, v] : m_voids)
			if (s == m_level.rooms[size_t(room)].storey)
				m_keep.push_back(v.Grown(0.1f));
	}

	// ── Mobilier ───────────────────────────────────────────────────────────

	/// Pose un meuble s'il tient, sans toucher les autres (marge `gap`) ni gêner une porte.
	bool Place(int room, PK kind, float x, float z, int quarter, float gap, float lean = 0.f, float lift = 0.f) {
		PropSpawn p;
		p.kind = kind;
		p.quarter = uint8_t(quarter & 3);
		p.position = {x, m_level.rooms[size_t(room)].box.min.y + lift, z};
		p.lean = lean;
		p.room = room;
		p.running = PropDef(kind).noiseDb > 0.f && m_dice.Chance(0.3f);
		const math::FVector3 h = p.Half();
		const Rect r{x - h.x, z - h.z, x + h.x, z + h.z}, f = Floor(room);
		if (r.x0 < f.x0 + kWall || r.z0 < f.z0 + kWall || r.x1 > f.x1 - kWall || r.z1 > f.z1 - kWall)
			return false;
		// Des gravats au pied d'une porte l'empêcheraient de s'ouvrir.
		if (kind == PK::Debris && std::ranges::any_of(m_level.doors, [&](const Door &d) { return SweepsOver(d, {p.position - math::FVector3{h.x, 0.f, h.z}, p.position + math::FVector3{h.x, 2.f * h.y, h.z}}); }))
			return false;
		if (PropDef(kind).solid) {
			for (const Rect &k : m_keep)
				if (k.Overlaps(r))
					return false;
			for (const Rect &t : m_taken)
				if (t.Overlaps(r.Grown(gap)))
					return false;
			m_taken.push_back(r);
		}
		m_level.props.push_back(p);
		return true;
	}

	/// Garnit les murs, meuble après meuble, dos au mur ; `fill` : part des emplacements occupés.
	void Walls(int room, const std::vector<PK> &kinds, float fill, float step = 0.15f) {
		const Rect f = Floor(room);
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1;
			// Quarts de tour : l'avant (+z) regarde l'intérieur de la pièce.
			const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
			for (float at = from + 0.3f; at < to - 0.3f;) {
				const PK kind = m_dice.Pick(kinds);
				const math::FVector3 size = PropDef(kind).size;
				const float w = size.x, d = size.z * 0.5f + kWall + 0.03f;
				if (at + w > to - 0.2f)
					break;
				const float c = at + w * 0.5f;
				if (m_dice.Chance(fill) && (alongX ? Place(room, kind, c, side == 0 ? f.z0 + d : f.z1 - d, quarter, 0.02f)
												   : Place(room, kind, side == 2 ? f.x0 + d : f.x1 - d, c, quarter, 0.02f)))
					at += w + step;
				else
					at += 0.6f;
			}
		}
	}

	/// Rangées régulières au centre, séparées par des allées.
	void Rows(int room, PK kind, float aisleX, float aisleZ, float fill, std::optional<PK> companion = std::nullopt) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		const float margin = 1.5f, stepX = size.x + aisleX, stepZ = size.z + aisleZ;
		const float w = f.Width() - 2.f * margin, d = f.Depth() - 2.f * margin;
		const int nx = int((w + aisleX) / stepX), nz = int((d + aisleZ) / stepZ);
		if (nx < 1 || nz < 1)
			return;
		const float x0 = (f.x0 + f.x1) * 0.5f - float(nx - 1) * stepX * 0.5f, z0 = (f.z0 + f.z1) * 0.5f - float(nz - 1) * stepZ * 0.5f;
		for (int iz = 0; iz < nz; ++iz)
			for (int ix = 0; ix < nx; ++ix) {
				if (!m_dice.Chance(fill))
					continue;
				const float x = x0 + float(ix) * stepX, z = z0 + float(iz) * stepZ;
				if (Place(room, kind, x, z, 0, 0.3f) && companion && m_dice.Chance(0.75f)) {
					const float back = size.z * 0.5f + PropDef(*companion).size.z * 0.5f + 0.06f;
					(void)Place(room, *companion, x + m_dice.Range(-0.2f, 0.2f), z - back, 0, 0.f, m_dice.Range(-0.5f, 0.5f));
				}
			}
	}

	void Center(int room, PK kind, int quarter = 0) {
		const Rect f = Floor(room);
		(void)Place(room, kind, (f.x0 + f.x1) * 0.5f, (f.z0 + f.z1) * 0.5f, quarter, 0.8f);
	}

	void Scatter(int room, const std::vector<PK> &kinds, int count, float gap = 0.7f) {
		const Rect f = Floor(room);
		for (int i = 0; i < count; ++i) {
			const PK kind = m_dice.Pick(kinds);
			for (int tries = 0; tries < 6; ++tries)
				if (Place(room, kind, m_dice.Range(f.x0 + 0.6f, f.x1 - 0.6f), m_dice.Range(f.z0 + 0.6f, f.z1 - 0.6f), m_dice.Int(0, 3), gap, m_dice.Range(-0.15f, 0.15f)))
					break;
		}
	}

	/// Ajoute un meuble des nouveaux systèmes contre un mur, sans consommer le hasard de la génération.
	bool Accent(int room, PK kind) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		const float w = size.x, off = size.z * 0.5f + kWall + 0.05f;
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1;
			if (to - from < w + 0.8f)
				continue;
			const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
			const float spots[] = {from + w * 0.5f + 0.35f, to - w * 0.5f - 0.35f, (from + to) * 0.5f};
			for (const float s : spots) {
				const float x = alongX ? s : (side == 2 ? f.x0 + off : f.x1 - off);
				const float z = alongX ? (side == 0 ? f.z0 + off : f.z1 - off) : s;
				if (Place(room, kind, x, z, quarter, 0.28f))
					return true;
			}
		}
		return false;
	}

	/// Les nouveaux meubles sont ajoutés après le mobilier historique, aux mêmes dimensions fixes.
	void Accents(int room) {
		const Room &r = m_level.rooms[size_t(room)];
		switch (r.kind) {
		case RK::Meeting:
			(void)Accent(room, PK::TVStand);
			(void)Accent(room, PK::Nightstand);
			break;
		case RK::Living:
			(void)Accent(room, PK::TVStand);
			(void)Accent(room, PK::Nightstand);
			(void)Accent(room, PK::Wheelchair);
			break;
		case RK::Bedroom:
			(void)Accent(room, PK::Nightstand);
			break;
		case RK::Office:
		case RK::OpenSpace:
			(void)Accent(room, PK::ToolCabinet);
			(void)Accent(room, PK::Nightstand);
			(void)Accent(room, PK::Wheelchair);
			break;
		case RK::Control:
			(void)Accent(room, PK::TVStand);
			(void)Accent(room, PK::ToolCabinet);
			break;
		case RK::Workshop:
		case RK::Storage:
		case RK::Lab:
			(void)Accent(room, PK::ToolCabinet);
			break;
		case RK::Corridor:
		case RK::Atrium:
			if (r.storey == 0)
				(void)Accent(room, PK::Wheelchair);
			break;
		default: break;
		}
	}

	/// Table entourée de sièges.
	void Dinette(int room, PK table, PK seat, float x, float z) {
		if (!Place(room, table, x, z, 0, 0.7f))
			return;
		const math::FVector3 size = PropDef(table).size;
		const int perSide = std::max(1, int(size.x / 0.85f));
		for (int i = 0; i < perSide; ++i) {
			const float sx = x - size.x * 0.5f + size.x * (float(i) + 0.5f) / float(perSide), off = size.z * 0.5f + PropDef(seat).size.z * 0.5f + 0.05f;
			if (m_dice.Chance(0.8f))
				(void)Place(room, seat, sx, z - off, 0, 0.f, m_dice.Range(-0.35f, 0.35f));
			if (m_dice.Chance(0.8f))
				(void)Place(room, seat, sx, z + off, 2, 0.f, m_dice.Range(-0.35f, 0.35f));
		}
	}

	void Furnish() {
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			KeepPassages(i);
			m_taken = m_reserved[i];
			FurnishRoom(i);
		}
		for (PropSpawn &p : m_level.props) // même encombrement : la table de réunion devient une table à combiné
			if (p.kind == PK::MeetingTable)
				p.kind = PK::ConferenceTable;
	}

	void FurnishRoom(int i) {
		const Room room = m_level.rooms[size_t(i)];
		const Rect f = Floor(i);
		const float cx = (f.x0 + f.x1) * 0.5f, cz = (f.z0 + f.z1) * 0.5f;
		switch (room.kind) {
		case RK::Bay:
			(void)Place(i, PK::Truck, f.x0 + 2.6f, cz, 1, 0.f);
			(void)Place(i, PK::Workbench, f.x0 + 5.8f, f.z0 + 0.55f, 0, 0.f);
			for (const float x : {7.38f, 8.36f})
				(void)Place(i, PK::ToolLocker, f.x0 + x, f.z0 + 0.36f, 0, 0.f);
			(void)Place(i, PK::Locker, f.x0 + 7.9f, f.z1 - 0.38f, 2, 0.f);
			(void)Place(i, PK::Crate, f.x0 + 6.6f, f.z1 - 0.7f, 0, 0.f);
			(void)Place(i, PK::Crate, f.x0 + 5.4f, f.z1 - 0.75f, 0, 0.f);
			break;
		case RK::Stairs:
		case RK::Lift: break;
		case RK::Corridor:
			Walls(i, {PK::Bench, PK::TrashBin, PK::Planter, PK::VendingMachine, PK::Locker, PK::Crate}, f.Depth() > 4.f ? 0.10f : f.Depth() > 2.6f ? 0.045f : 0.f);
			if (f.Depth() > 4.5f)
				Rows(i, m_theme.map == MapId::Museum ? PK::Pedestal : PK::Bench, 5.5f, 9.f, 0.8f);
			break;
		case RK::Atrium:
			if (room.storey == 0) {
				Rows(i, PK::Kiosk, 9.f, 9.f, 0.55f);
				Scatter(i, {PK::Bench, PK::Planter, PK::Planter, PK::ShoppingCart, PK::TrashBin, PK::VendingMachine}, 16, 1.0f);
			} else {
				Walls(i, {PK::Bench, PK::Planter, PK::TrashBin, PK::VendingMachine}, 0.08f);
			}
			break;
		case RK::Turbine:
			if (room.storey == 0) {
				for (float x = f.x0 + 6.f; x < f.x1 - 5.f; x += 9.5f)
					(void)Place(i, PK::Turbine, x, cz, 1, 1.2f);
				Scatter(i, {PK::Generator, PK::Barrel, PK::Crate, PK::PipeRack, PK::ElectricCabinet}, 9, 1.0f);
			} else {
				Walls(i, {PK::ElectricCabinet, PK::PipeRack, PK::Barrel}, 0.07f);
			}
			break;
		case RK::Filter:
			if (room.storey == 0) {
				for (float x = f.x0 + 5.5f; x < f.x1 - 5.f; x += 8.f)
					(void)Place(i, PK::Basin, x, cz, 1, 1.2f);
				Scatter(i, {PK::Pump, PK::Barrel, PK::PipeRack, PK::Crate}, 8, 1.0f);
			} else {
				Walls(i, {PK::PipeRack, PK::Pump, PK::Barrel}, 0.07f);
			}
			break;
		case RK::Office:
			Walls(i, {PK::FilingCabinet, PK::Bookshelf, PK::Bookshelf, PK::TrashBin}, 0.35f);
			Rows(i, PK::Desk, 1.6f, 1.9f, 0.85f, PK::OfficeChair);
			break;
		case RK::OpenSpace:
			Rows(i, PK::Desk, 0.9f, 1.7f, 0.85f, PK::OfficeChair);
			Walls(i, {PK::FilingCabinet, PK::Bookshelf, PK::Planter, PK::VendingMachine}, 0.18f);
			break;
		case RK::Meeting:
			Dinette(i, PK::MeetingTable, PK::OfficeChair, cx, cz);
			Walls(i, {PK::Bookshelf, PK::Television, PK::Planter}, 0.2f);
			break;
		case RK::Archive:
			Rows(i, PK::Bookshelf, 0.05f, 1.35f, 0.92f);
			Walls(i, {PK::FilingCabinet, PK::FilingCabinet, PK::Crate, PK::Desk}, 0.35f);
			break;
		case RK::Server:
			Rows(i, PK::ServerRack, 0.05f, 1.4f, 0.9f);
			Walls(i, {PK::ElectricCabinet, PK::Desk}, 0.25f);
			break;
		case RK::Reception:
			(void)Place(i, PK::ShopCounter, cx, cz, 0, 0.8f);
			(void)Place(i, PK::ShopCounter, cx + 2.05f, cz, 0, 0.f);
			Walls(i, {PK::Sofa, PK::Planter, PK::Bench, PK::VendingMachine}, 0.35f);
			break;
		case RK::Living:
			(void)Place(i, PK::Sofa, cx, cz - 0.6f, 0, 0.6f);
			(void)Place(i, PK::Television, cx, f.z1 - 0.4f, 2, 0.2f);
			Walls(i, {PK::Bookshelf, PK::Wardrobe, PK::Dresser, PK::Planter, PK::Desk, PK::Chair}, 0.38f);
			Dinette(i, PK::DiningTable, PK::Chair, f.x0 + 1.9f, f.z0 + 1.8f);
			break;
		case RK::Bedroom:
			(void)Place(i, PK::Bed, cx, f.z0 + 1.2f, 0, 0.5f);
			Walls(i, {PK::Wardrobe, PK::Dresser, PK::Desk, PK::Chair, PK::Bookshelf}, 0.4f);
			break;
		case RK::Kitchen:
			Walls(i, {PK::KitchenCounter, PK::KitchenCounter, PK::Fridge, PK::Sink}, 0.6f, 0.02f);
			Dinette(i, PK::DiningTable, PK::Chair, cx, cz);
			break;
		case RK::Bathroom: Walls(i, {PK::Toilet, PK::Sink, PK::Sink, PK::Locker}, 0.6f, 0.35f); break;
		case RK::Shop:
			Rows(i, PK::ShopShelf, 0.05f, 1.5f, 0.85f);
			Walls(i, {PK::ShopShelf, PK::ShopCounter, PK::Crate}, 0.4f);
			break;
		case RK::Grocery:
			Rows(i, PK::ShopShelf, 0.05f, 1.45f, 0.95f);
			Walls(i, {PK::Fridge, PK::Fridge, PK::ShopCounter, PK::ShoppingCart}, 0.5f);
			break;
		case RK::Clothing:
			Rows(i, PK::ClothesRack, 1.2f, 1.6f, 0.8f);
			Walls(i, {PK::Mannequin, PK::Mannequin, PK::ShopCounter, PK::ClothesRack}, 0.4f, 0.6f);
			break;
		case RK::Cafe:
			for (float x = f.x0 + 1.9f; x < f.x1 - 1.5f; x += 3.3f)
				for (float z = f.z0 + 1.9f; z < f.z1 - 1.5f; z += 3.1f)
					if (m_dice.Chance(0.85f))
						Dinette(i, PK::DiningTable, PK::Chair, x, z);
			Walls(i, {PK::KitchenCounter, PK::Fridge, PK::VendingMachine, PK::TrashBin}, 0.3f, 0.05f);
			break;
		case RK::Storage:
			Walls(i, {PK::Crate, PK::Crate, PK::Barrel, PK::Locker, PK::ShopShelf}, 0.55f);
			Scatter(i, {PK::Crate, PK::Pallet, PK::Barrel}, int(room.Area() / 14.f), 0.75f);
			break;
		case RK::Gallery:
			Rows(i, PK::Showcase, 2.4f, 2.6f, 0.75f);
			Hang(i, PK::WallPainting, 1.45f, 2.2f, 0.8f);
			Walls(i, {PK::Bench, PK::Pedestal}, 0.12f);
			break;
		case RK::Exhibit:
			Rows(i, PK::StoneStatue, 3.0f, 3.0f, 0.75f);
			Walls(i, {PK::Pedestal, PK::Pedestal, PK::Bench, PK::Showcase}, 0.25f, 0.8f);
			break;
		case RK::Control:
			Rows(i, PK::ControlPanel, 0.1f, 2.0f, 0.9f, PK::OfficeChair);
			Walls(i, {PK::ElectricCabinet, PK::Desk, PK::Television, PK::FilingCabinet}, 0.4f);
			break;
		case RK::Electrical:
			Walls(i, {PK::ElectricCabinet, PK::ElectricCabinet, PK::Generator, PK::Barrel}, 0.6f);
			Scatter(i, {PK::Generator, PK::Crate}, 2, 1.f);
			break;
		case RK::Workshop:
			Walls(i, {PK::Workbench, PK::Workbench, PK::Locker, PK::PipeRack, PK::Barrel}, 0.5f);
			Rows(i, PK::Workbench, 1.8f, 2.4f, 0.6f);
			break;
		case RK::Lab:
			Rows(i, PK::LabBench, 1.0f, 1.8f, 0.85f, PK::OfficeChair);
			Walls(i, {PK::LabBench, PK::Locker, PK::Fridge, PK::Sink, PK::FilingCabinet}, 0.4f);
			break;
		case RK::Cryo:
			Rows(i, PK::CryoPod, 1.3f, 1.9f, 0.85f);
			Walls(i, {PK::ControlPanel, PK::Tank, PK::ElectricCabinet}, 0.3f);
			break;
		case RK::Pumps:
			Rows(i, PK::Pump, 1.6f, 2.0f, 0.75f);
			Walls(i, {PK::PipeRack, PK::Tank, PK::Barrel, PK::ElectricCabinet}, 0.4f);
			break;
		case RK::Chemical:
			Walls(i, {PK::Barrel, PK::Barrel, PK::Locker, PK::Tank, PK::LabBench}, 0.5f);
			Rows(i, PK::LabBench, 1.4f, 2.0f, 0.6f);
			break;
		case RK::Count: break;
		}
		Accents(i);
	}

	/// Accroche des éléments sans collision sur les murs, à la hauteur `y`.
	void Hang(int room, PK kind, float y, float step, float fill) {
		const Rect f = Floor(room);
		const float w = PropDef(kind).size.x * 0.5f + 0.15f, d = kWall + PropDef(kind).size.z * 0.5f + 0.005f;
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1, line = side == 0 ? f.z0 : side == 1 ? f.z1 : side == 2 ? f.x0 : f.x1;
			for (float at = from + w; at < to - w; at += step) {
				const bool blocked = std::any_of(m_openings.begin(), m_openings.end(), [&](const Opening &o) {
					return (o.a == room || o.b == room) && o.alongX == alongX && std::abs(o.line - line) < 0.01f && o.from < at + w && at - w < o.to;
				});
				if (blocked || !m_dice.Chance(fill))
					continue;
				PropSpawn p;
				p.kind = kind;
				p.quarter = uint8_t(side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3);
				const float in = side == 0 || side == 2 ? line + d : line - d;
				p.position = alongX ? math::FVector3{at, m_level.rooms[size_t(room)].box.min.y + y, in} : math::FVector3{in, m_level.rooms[size_t(room)].box.min.y + y, at};
				p.room = room;
				if (!Covered(p, 0.f))
					m_level.props.push_back(p);
			}
		}
	}

	/// Un meuble creux, ou plus haut que `tall`, est adossé là où l'on accrocherait `p`, qui le traverserait.
	[[nodiscard]] bool Covered(const PropSpawn &p, float tall) const {
		const math::FVector3 h = p.Half();
		return std::ranges::any_of(m_level.props, [&](const PropSpawn &o) {
			const PropDefinition &def = PropDef(o.kind);
			return o.room == p.room && def.solid && def.size.y > tall && (tall > 0.f || HasOpenable(o.kind)) && p.position.y < o.position.y + def.size.y && std::abs(o.position.x - p.position.x) < o.Half().x + h.x &&
				   std::abs(o.position.z - p.position.z) < o.Half().z + h.z;
		});
	}

	// ── Navigation ─────────────────────────────────────────────────────────

	void OpenCells() {
		const Theme &t = m_theme;
		NavGrid &nav = m_level.nav;
		const int below = m_shaft >= 0 || m_sunk >= 0 ? 1 : 0; // le sous-sol est la première couche
		nav.Resize(-9.f, -t.wing - 0.5f, t.width + 0.5f, t.hall + t.wing + 0.5f, t.storeys + below);
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &room = m_level.rooms[size_t(i)];
			const Rect r = Floor(i);
			const std::vector<Rect> holes = room.kind == RK::Lift ? std::vector<Rect>{} : HolesAt(room.storey);
			for (float z = r.z0 + 0.25f; z < r.z1; z += 0.5f)
				for (float x = r.x0 + 0.25f; x < r.x1; x += 0.5f) {
					const NavGrid::Ref ref{room.storey + below, int(std::floor((x - nav.MinX()) / NavGrid::kCell)), int(std::floor((z - nav.MinZ()) / NavGrid::kCell))};
					NavGrid::Cell *c = nav.At(ref);
					if (!c || std::any_of(holes.begin(), holes.end(), [&](const Rect &h) { return h.Holds(x, z); }))
						continue;
					c->height = room.box.min.y;
					c->walkable = true;
					for (const Flight &fl : m_flights)
						if (fl.storey == room.storey && fl.lane.Holds(x, z)) {
							const float along = fl.rising ? x - fl.lane.x0 : fl.lane.x1 - x;
							c->height += m_pitch * std::clamp(along / fl.lane.Width(), 0.f, 1.f);
						}
				}
		}
	}

	/// Construit la navigation ; une pièce dont le mobilier enferme un passage est dégagée.
	void Navigate() {
		std::set<uint16_t> flipped;
		for (;;) {
			OpenCells();
			BlockNavigation(m_level);
			(void)m_level.nav.KeepReachable(BaySpot());
			// Encombrée : une pièce qu'on atteint par un passage sans pouvoir rejoindre un autre des siens.
			std::vector<uint8_t> open(m_level.rooms.size(), 0), shut(m_level.rooms.size(), 0);
			for (const Opening &o : m_openings)
				for (const int room : {o.a, o.b}) {
					const Rect f = Floor(room);
					const float in = (o.alongX ? (f.z0 + f.z1) * 0.5f > o.line : (f.x0 + f.x1) * 0.5f > o.line) ? 0.75f : -0.75f;
					const float y = m_level.rooms[size_t(room)].box.min.y;
					const math::FVector3 p = o.alongX ? math::FVector3{o.Middle(), y, o.line + in} : math::FVector3{o.line + in, y, o.Middle()};
					const auto cell = m_level.nav.Locate(p);
					(cell && std::abs(m_level.nav.At(*cell)->height - y) < 0.5f ? open : shut)[size_t(room)] = 1;
				}
			const auto owned = [&](const PropSpawn &p) { return p.room >= 0 && p.system < 0 && open[size_t(p.room)] && shut[size_t(p.room)] && PropDef(p.kind).solid; };
			if (std::any_of(m_level.props.begin(), m_level.props.end(), owned)) {
				std::erase_if(m_level.props, owned);
				continue;
			}
			// Une installation qu'on ne peut plus approcher : la pièce est vidée autour d'elle.
			std::vector<int> crowded;
			for (const PropSpawn &p : m_level.props)
				if (p.system >= 0) {
					const math::FVector3 at = p.Point({0.f, 0.f, PropDef(p.kind).size.z * 0.5f + 0.55f}), near = m_level.nav.Nearest(at, 1.f);
					if (!m_level.nav.Walkable(near) || std::hypot(near.x - at.x, near.z - at.z) > 0.7f || std::abs(near.y - at.y) > 1.f)
						crowded.push_back(p.room);
				}
			if (std::erase_if(m_level.props, [&](const PropSpawn &p) { return p.system < 0 && PropDef(p.kind).solid && std::ranges::contains(crowded, p.room); }) > 0)
				continue;
			// Pièce murée par un vantail rabattu devant son entrée : on change ce vantail de côté,
			// et s'il gêne encore, c'est une porte arrachée.
			bool changed = false;
			for (const Opening &o : m_openings) {
				if (open[size_t(o.a)] && open[size_t(o.b)])
					continue;
				const float y = m_level.rooms[size_t(o.a)].box.min.y;
				const math::FVector3 at = o.alongX ? math::FVector3{o.Middle(), y, o.line} : math::FVector3{o.line, y, o.Middle()};
				for (size_t d = 0; d < m_level.doors.size();) {
					Door &door = m_level.doors[d];
					const bool near = std::abs(door.center.y - y) < 1.f && std::hypot(door.center.x - at.x, door.center.z - at.z) < 2.6f;
					if (near && flipped.insert(door.id).second) {
						door.hinge = decltype(door.hinge)(-door.hinge);
						changed = true;
					} else if (near && door.lock == 0) {
						m_level.doors.erase(m_level.doors.begin() + std::ptrdiff_t(d));
						changed = true;
						continue;
					}
					++d;
				}
			}
			if (!changed)
				return;
		}
	}

	[[nodiscard]] math::FVector3 BaySpot() const {
		const Rect f = Floor(m_bay);
		return {f.x1 - 2.6f, 0.f, (f.z0 + f.z1) * 0.5f};
	}

	// ── Lumière, dégradations, objets ──────────────────────────────────────

	void Lights() {
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			Room &room = m_level.rooms[size_t(i)];
			const Rect f = Floor(i);
			const bool longX = f.Width() >= f.Depth(), bay = room.kind == RK::Bay;
			const float length = longX ? f.Width() : f.Depth(), across = longX ? f.Depth() : f.Width();
			const int count = std::max(1, int(std::round(length / 5.5f))), lines = across > 8.5f && room.kind != RK::Stairs ? 2 : 1;
			int lit = 0;
			for (int l = 0; l < lines; ++l)
				for (int k = 0; k < count; ++k) {
					const float a = (longX ? f.x0 : f.z0) + length * (float(k) + 0.5f) / float(count);
					const float b = (longX ? f.z0 : f.x0) + across * (lines == 1 ? 0.5f : l == 0 ? 0.16f : 0.84f);
					const float x = longX ? a : b, z = longX ? b : a;
					const std::vector<Rect> above = HolesAt(room.storey + 1);
					if (std::any_of(above.begin(), above.end(), [&](const Rect &h) { return h.Grown(0.7f).Holds(x, z); }))
						continue; // pas de plafond ici
					LightSpawn lamp;
					lamp.position = {x, room.box.max.y - 0.16f, z};
					lamp.color = m_theme.lamp;
					lamp.on = bay || m_dice.Chance(room.wear == Wear::Burnt ? m_theme.lightsOn * 0.4f : m_theme.lightsOn);
					lamp.flicker = bay ? 0.f : m_dice.Chance(0.35f) ? m_dice.Range(0.4f, 1.f) : 0.f;
					lamp.intensity = bay ? 13.f : m_dice.Range(5.f, 9.f);
					lamp.range = std::max(8.f, m_theme.height * 2.6f);
					lamp.room = i;
					PropSpawn p;
					p.kind = PK::CeilingLamp;
					p.position = {x, room.box.max.y - 0.1f, z};
					p.quarter = longX ? 0 : 1;
					p.room = i;
					p.running = lamp.on;
					p.lean = !bay && m_dice.Chance(0.12f) ? 0.35f : 0.f; // décrochée d'un côté
					m_level.props.push_back(p);
					m_level.lights.push_back(lamp);
					lit += lamp.on;
				}
			room.light = std::clamp(0.06f + 0.6f * float(lit) / float(std::max(1, count * lines)), 0.06f, 0.75f);
		}
		// Issues de secours : une lueur verte au-dessus de chaque cage d'escalier.
		for (const Opening &o : m_openings) {
			const bool stairs = m_level.rooms[size_t(o.a)].kind == RK::Stairs || m_level.rooms[size_t(o.b)].kind == RK::Stairs;
			if (!stairs || m_dice.Chance(0.15f))
				continue;
			const int hall = m_level.rooms[size_t(o.a)].kind == RK::Stairs ? o.b : o.a;
			const Rect f = Floor(hall);
			const float side = (f.z0 + f.z1) * 0.5f > o.line ? 1.f : -1.f, y = m_level.rooms[size_t(hall)].box.min.y + 2.32f;
			PropSpawn p;
			p.kind = PK::ExitSign;
			p.position = {o.Middle(), y, o.line + side * (kWall + 0.05f)};
			p.quarter = side > 0.f ? 0 : 2;
			p.room = hall;
			p.running = true;
			m_level.props.push_back(p);
			LightSpawn glow;
			glow.position = {o.Middle(), y - 0.1f, o.line + side * 0.5f};
			glow.color = {0.2f, 1.f, 0.45f};
			glow.intensity = 1.6f;
			glow.range = 4.5f;
			glow.room = hall;
			glow.sign = true;
			m_level.lights.push_back(glow);
		}
	}

	void Decay() {
		m_keep.clear();
		m_taken.clear();
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room room = m_level.rooms[size_t(i)];
			const bool industrial = m_theme.map == MapId::PowerPlant || m_theme.map == MapId::WaterWorks;
			if (room.kind == RK::Stairs || room.kind == RK::Lift)
				continue;
			const int mess = int(room.Area() / 22.f);
			if (room.wear == Wear::Overgrown) {
				Hang(i, PK::Vines, 0.f, 1.9f, 0.5f);
				Scatter(i, {PK::Debris}, mess);
			} else if (room.wear == Wear::Burnt) {
				Scatter(i, {PK::Debris}, mess + 1);
				Dangle(i, 0.6f);
			} else if (room.wear == Wear::Flooded || room.wear == Wear::Rust) {
				Dangle(i, 0.3f);
				Scatter(i, {PK::Debris}, mess / 2);
			} else if (m_dice.Chance(0.4f)) {
				Scatter(i, {PK::Debris}, 1);
			}
			if (industrial)
				Hang(i, PK::WallPipe, room.box.max.y - room.box.min.y - 0.75f, 2.0f, 0.75f);
			// Façades : fenêtres condamnées.
			const Rect f = Floor(i);
			const bool facade = room.storey >= 0 && (f.z0 < -m_theme.wing + 0.1f || f.z1 > m_theme.hall + m_theme.wing - 0.1f);
			if (facade && !industrial && room.kind != RK::Storage && room.kind != RK::Server)
				for (float x = f.x0 + 1.4f; x < f.x1 - 1.3f; x += 3.f) {
					PropSpawn p;
					p.kind = PK::BoardedWindow;
					const bool south = f.z1 > m_theme.hall + m_theme.wing - 0.1f;
					p.position = {x, room.box.min.y + 1.0f, south ? f.z1 - kWall - 0.065f : f.z0 + kWall + 0.065f};
					p.quarter = south ? 2 : 0;
					p.room = i;
					// Un meuble haut adossé à la façade cache la fenêtre : ses planches n'y entrent pas.
					if (!Covered(p, 1.05f))
						m_level.props.push_back(p);
				}
		}
	}

	/// Câbles arrachés du plafond.
	void Dangle(int room, float chance) {
		const Room r = m_level.rooms[size_t(room)];
		for (int k = 0; k < std::max(1, int(r.Area() / 25.f)); ++k) {
			if (!m_dice.Chance(chance))
				continue;
			PropSpawn p;
			p.kind = PK::HangingCables;
			p.position = {m_dice.Range(r.box.min.x + 0.8f, r.box.max.x - 0.8f), r.box.max.y - 1.f, m_dice.Range(r.box.min.z + 0.8f, r.box.max.z - 0.8f)};
			p.lean = m_dice.Range(-3.f, 3.f);
			p.room = room;
			const std::vector<Rect> above = HolesAt(r.storey + 1);
			if (std::none_of(above.begin(), above.end(), [&](const Rect &h) { return h.Grown(0.5f).Holds(p.position.x, p.position.z); }))
				m_level.props.push_back(p);
		}
	}

	void Loot() {
		struct Spot {
			math::FVector3 at;
			int room;
			float yaw;
			bool shelf;
			float room_; ///< largeur utile du plateau
		};
		std::vector<Spot> spots;
		for (const PropSpawn &p : m_level.props) {
			if (p.kind == PK::TVStand || p.kind == PK::Nightstand || p.kind == PK::Wheelchair)
				continue; // les nouveaux meubles ont leur butin contextuel, sans déplacer le tirage historique
			const PropDefinition &def = PropDef(p.kind);
			if (def.surface > 0.f && def.surface < 1.35f && p.room != m_bay)
				spots.push_back({p.position + math::FVector3{0.f, def.surface, 0.f}, p.room, p.Yaw(), true, std::min(def.size.x, def.size.z)});
		}
		for (int i = 0; i < int(m_level.rooms.size()); ++i) { // quelques places au sol, dans les coins
			if (IsPassage(i))
				continue;
			const Rect f = Floor(i);
			for (int k = 0; k < 3; ++k)
				spots.push_back({{m_dice.Range(f.x0 + 0.8f, f.x1 - 0.8f), m_level.rooms[size_t(i)].box.min.y, m_dice.Range(f.z0 + 0.8f, f.z1 - 0.8f)}, i, m_dice.Range(0.f, 6.f), false, 2.f});
		}
		std::vector<int> perRoom(m_level.rooms.size(), 0);
		const auto place = [&](const Spot &s, ItemKind kind) {
			LootSpawn l;
			l.kind = kind;
			l.half = ItemDef(kind).half;
			if (int(std::lround(s.yaw / (kPi * 0.5f))) % 2 != 0)
				std::swap(l.half.x, l.half.z);
			l.center = s.at + math::FVector3{0.f, l.half.y + 0.012f, 0.f};
			l.yaw = s.yaw;
			l.room = s.room;
			if (2.f * std::min(l.half.x, l.half.z) > s.room_ + 0.02f)
				return false;
			const math::FAABB box{l.center - l.half, l.center + l.half};
			const auto hits = [&](const math::FAABB &o) {
				return box.min.x < o.max.x && o.min.x < box.max.x && box.min.y < o.max.y && o.min.y < box.max.y && box.min.z < o.max.z && o.min.z < box.max.z;
			};
			for (const LootSpawn &o : m_level.loots)
				if (hits({o.center - o.half, o.center + o.half}))
					return false;
			for (const PropSpawn &p : m_level.props)
				if (p.room == s.room)
					for (const math::FAABB &b : PropBoxes(p))
						if (hits(b))
							return false;
			// À portée de main depuis une cellule accessible du même étage.
			const math::FVector3 base{s.at.x, m_level.rooms[size_t(s.room)].box.min.y, s.at.z}, near = m_level.nav.Nearest(base, 2.f);
			if (!m_level.nav.Walkable(near) || std::hypot(near.x - base.x, near.z - base.z) > 1.4f || std::abs(near.y - base.y) > 0.5f)
				return false;
			l.id = uint16_t(m_level.loots.size() + 1);
			m_level.loots.push_back(l);
			++perRoom[size_t(s.room)];
			return true;
		};
		const auto pick = [&](bool rich) {
			if (rich)
				return m_dice.Pick(std::vector<ItemKind>{ItemKind::GoldBar, ItemKind::Crystal, ItemKind::Safe, ItemKind::Jewels, ItemKind::Statue});
			return m_dice.Chance(0.6f) ? m_dice.Pick(m_theme.treasure) : ItemKind(m_dice.Int(0, int(ItemKind::RubberDuck)));
		};
		// Meubles TV et tables de réunion : la télévision est posée sur son emplacement, le combiné
		// filaire sur la table une fois sur deux. Le reste de leur butin vient des compartiments.
		Dice bonus(m_seed * 0x9e3779b97f4a7c15ull + uint64_t(m_level.map) * 0xbf58476d1ce4e5b9ull + 0x94d049bb133111ebull);
		const auto socket_point = [&](const PropSpawn &p, int prop, const PropSocket &s, ItemKind kind) {
			LootSpawn l;
			l.kind = kind;
			l.half = ItemDef(kind).half;
			l.center = p.Point(s.local) + math::FVector3{0.f, l.half.y + 0.012f, 0.f};
			l.yaw = p.Yaw();
			l.room = p.room;
			l.socketProp = int16_t(prop);
			l.id = uint16_t(m_level.loots.size() + 1);
			return l;
		};
		for (size_t pi = 0; pi < m_level.props.size(); ++pi) {
			const PropSpawn &p = m_level.props[pi];
			if (p.room < 0 || p.room == m_bay || IsPassage(p.room) || m_level.rooms[size_t(p.room)].annex != 0)
				continue;
			if (p.kind == PK::TVStand) {
				if (const PropSocket *top = FindSocket(p.kind, "sock_tv_top")) {
					LootSpawn l = socket_point(p, int(pi), *top, ItemKind::Television);
					l.plugged = true;
					m_level.loots.push_back(l);
				}
			} else if (p.kind == PK::ConferenceTable || p.kind == PK::MeetingTable) {
				if (const PropSocket *phone = FindSocket(p.kind, "sock_phone"); phone && bonus.Chance(0.4f))
					m_level.loots.push_back(socket_point(p, int(pi), *phone, ItemKind::CordedPhone));
				if (const PropSocket *notes = FindSocket(p.kind, "sock_notes"); notes && bonus.Chance(0.35f))
					m_level.loots.push_back(socket_point(p, int(pi), *notes, ItemKind::Paper));
			}
		}
		// Une caisse à outils portative près de l'établi du quai (elle se remplit au déploiement).
		for (const PropSpawn &p : m_level.props)
			if (p.kind == PK::Workbench && p.room == m_bay) {
				LootSpawn l;
				l.kind = ItemKind::ToolChest;
				l.half = ItemDef(l.kind).half;
				l.center = p.Point({-0.55f, PropDef(p.kind).surface + l.half.y + 0.012f, 0.12f});
				l.yaw = p.Yaw();
				l.room = p.room;
				l.id = uint16_t(m_level.loots.size() + 1);
				m_level.loots.push_back(l);
				break;
			}
		// Les compartiments accessibles reçoivent des objets tirés de la table de butin de leur meuble,
		// répartis entre les pièces pour rester lisibles et ne pas surcharger les niveaux.
		std::vector<int> stowed(m_level.rooms.size(), 0);
		size_t contextual = 0;
		const size_t contextualGoal = std::max<size_t>(6, size_t(m_theme.loot / 4));
		for (size_t pi = 0; pi < m_level.props.size() && contextual < contextualGoal; ++pi) {
			const PropSpawn &prop = m_level.props[pi];
			const auto shapes = CompartmentsOf(prop.kind);
			if (shapes.empty() || prop.room < 0 || prop.system >= 0 || IsPassage(prop.room) || prop.room == m_bay || m_level.rooms[size_t(prop.room)].annex != 0)
				continue;
			const LootContext context = LootContextOf(prop.kind);
			if (context == LootContext::General)
				continue;
			const math::FVector3 before = prop.Point({0.f, 0.f, PropDef(prop.kind).size.z * 0.5f + 0.45f}), near = m_level.nav.Nearest(before, 1.f);
			if (!m_level.nav.Walkable(near) || std::hypot(near.x - before.x, near.z - before.z) > 0.6f || std::abs(near.y - before.y) > 0.5f)
				continue; // on ne peut pas se tenir devant
			const float chance = prop.kind == PK::Bookshelf || prop.kind == PK::ShopShelf ? 0.6f : 0.72f;
			for (size_t k = 0; k < shapes.size() && contextual < contextualGoal; ++k) {
				if (stowed[size_t(prop.room)] >= 2 || !bonus.Chance(chance))
					continue;
				const Compartment &c = shapes[k];
				ItemKind chosen = ItemKind::Count;
				for (int tries = 0; tries < 24 && chosen == ItemKind::Count; ++tries) {
					const ItemKind candidate = SampleLoot(m_level.map, context, bonus, m_level.rooms[size_t(prop.room)].kind);
					// Les outils de réparation restent sur le quai : les autres meubles n'en cachent pas.
					if (IsTool(candidate) || candidate == ItemKind::Count || candidate == ItemKind::Television)
						continue;
					if (FitsIn(c, ItemDef(candidate).half))
						chosen = candidate;
				}
				if (chosen == ItemKind::Count)
					continue;
				LootSpawn l;
				l.kind = chosen;
				l.half = ItemDef(chosen).half;
				l.center = prop.Point(c.inside);
				l.room = prop.room;
				l.container = int16_t(pi);
				l.compartment = uint8_t(k);
				l.id = uint16_t(m_level.loots.size() + 1);
				m_level.loots.push_back(l);
				++stowed[size_t(prop.room)];
				++contextual;
			}
		}
		std::vector<int> order(spots.size());
		std::iota(order.begin(), order.end(), 0);
		for (size_t i = order.size(); i > 1; --i)
			std::swap(order[i - 1], order[size_t(m_dice.Int(0, int(i) - 1))]);
		// Derrière une panne : la récompense de qui l'a réparée. Elle ne compte pas dans l'objectif.
		std::map<uint16_t, int> prizes;
		for (const int k : order)
			if (const size_t room = size_t(spots[size_t(k)].room); m_level.rooms[room].annex != 0 && perRoom[room] < 2 && prizes[m_level.rooms[room].annex] < (int(room) == m_safe ? 2 : 4))
				prizes[m_level.rooms[room].annex] += place(spots[size_t(k)], pick(true));
		for (int i = 0; i < int(m_level.rooms.size()); ++i) // jamais une réparation pour rien
			if (const uint16_t annex = m_level.rooms[size_t(i)].annex; annex != 0 && !IsPassage(i))
				for (int tries = 0; prizes[annex] == 0 && tries < 80; ++tries) {
					const Rect f = Floor(i);
					const math::FVector3 at{m_fate.Range(f.x0 + 0.5f, f.x1 - 0.5f), m_level.rooms[size_t(i)].box.min.y, m_fate.Range(f.z0 + 0.5f, f.z1 - 0.5f)};
					prizes[annex] += place({at, i, 0.f, false, 2.f}, tries < 40 ? ItemKind::Safe : ItemKind::Jewels);
				}
		const int extra = int(contextual) + std::accumulate(prizes.begin(), prizes.end(), 0, [](int sum, const auto &p) { return sum + p.second; });
		// D'abord les pièces murées, puis le reste, au plus trois objets par pièce.
		for (const int k : order)
			if (m_level.rooms[size_t(spots[size_t(k)].room)].treasure && perRoom[size_t(spots[size_t(k)].room)] < 2)
				(void)place(spots[size_t(k)], pick(true));
		for (const int cap : {1, 2, 3})
			for (const int k : order) {
				if (int(m_level.loots.size()) >= m_theme.loot + extra)
					return;
				const Spot &s = spots[size_t(k)];
				if (m_level.rooms[size_t(s.room)].annex == 0 && perRoom[size_t(s.room)] < cap && (s.shelf || cap > 1))
					(void)place(s, pick(false));
			}
	}

	/// Plateforme de récupération, derrière le camion, et son pupitre.
	void Truck() {
		const Rect f = Floor(m_bay);
		m_level.extractionCenter = m_level.cartPosition = {f.x1 - 3.f, 0.f, (f.z0 + f.z1) * 0.5f};
		m_level.extractionHalf = {1.7f, 0.5f, 2.2f};
		PlaceConsole(m_level);
	}

	void Spawns() {
		const Rect f = Floor(m_bay);
		const float cz = (f.z0 + f.z1) * 0.5f;
		for (int i = 0; i < int(kMaxSquad); ++i)
			m_level.playerSpawns.push_back({f.x1 - 0.9f - 1.0f * float(i % 4), 0.f, i < 4 ? cz - 2.9f : cz + 2.9f});
		// Créatures : loin du quai (chemin réel), une par pièce.
		std::vector<std::pair<float, math::FVector3>> far;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &room = m_level.rooms[size_t(i)];
			if (room.kind == RK::Bay || room.kind == RK::Stairs || room.treasure || room.annex != 0)
				continue;
			const math::FVector3 at = m_level.nav.Nearest({(room.box.min.x + room.box.max.x) * 0.5f, room.box.min.y, (room.box.min.z + room.box.max.z) * 0.5f}, 6.f);
			if (!m_level.nav.Walkable(at))
				continue;
			const float d = m_level.nav.PathLength(BaySpot(), at);
			if (d > 16.f)
				far.push_back({d, at});
		}
		std::sort(far.begin(), far.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		for (const auto &[d, at] : far)
			m_level.enemySpawns.push_back(at);
	}

	// ── Encombrement ───────────────────────────────────────────────────────

	/// Ajoute un meuble déplaçable dans un bâtiment déjà réglé, sans rien traverser ni couper aucune
	/// pièce. `barring` : porte qu'il condamne volontairement.
	bool Add(PK kind, const math::FVector3 &at, int quarter, float lean, int room, const Door *barring = nullptr) {
		PropSpawn p;
		p.kind = kind;
		p.position = at;
		p.quarter = uint8_t(quarter & 3);
		p.lean = lean;
		p.room = room;
		const math::FVector3 h = p.Half();
		const math::FAABB box{at + math::FVector3{-h.x, 0.005f, -h.z}, at + math::FVector3{h.x, 2.f * h.y, h.z}};
		const Rect r{box.min.x, box.min.z, box.max.x, box.max.z}, f = Floor(room);
		if (r.x0 < f.x0 + kWall || r.z0 < f.z0 + kWall || r.x1 > f.x1 - kWall || r.z1 > f.z1 - kWall)
			return false;
		const math::FAABB roomy{box.min - math::FVector3{0.03f, 0.f, 0.03f}, box.max + math::FVector3{0.03f, 0.f, 0.03f}};
		for (const PropSpawn &o : m_level.props)
			if (std::abs(o.position.x - at.x) < 5.f && std::abs(o.position.z - at.z) < 5.f)
				for (const math::FAABB &b : PropBoxes(o))
					if (b.Intersects(roomy))
						return false;
		for (const LootSpawn &l : m_level.loots) { // un objet, ou la porte du meuble qui le cache, reste accessible
			const math::FVector3 to = l.center - at;
			if (roomy.Intersects({l.center - l.half, l.center + l.half}) || (std::abs(to.y) < 2.f && std::hypot(to.x, to.z) < (l.container >= 0 ? 1.4f : 0.9f)))
				return false;
		}
		for (const Door &d : m_level.doors)
			if (&d != barring && SweepsOver(d, roomy))
				return false;
		for (const PropSpawn &o : m_level.props) // la place de celui qui répare
			if (o.system >= 0 && o.room == room && o.Point({0.f, 0.f, PropDef(o.kind).size.z * 0.5f + 0.5f}).Distance(at) < 1.1f)
				return false;
		for (const Opening &o : m_openings) {
			const math::FVector3 c = o.alongX ? math::FVector3{o.Middle(), 0.f, o.line} : math::FVector3{o.line, 0.f, o.Middle()};
			const bool own = barring && std::hypot(c.x - barring->center.x, c.z - barring->center.z) < 0.1f;
			if (!own && (o.a == room || o.b == room) && std::hypot(c.x - at.x, c.z - at.z) < (o.to - o.from) * 0.5f + 0.9f)
				return false;
		}
		for (const auto *spawns : {&m_level.playerSpawns, &m_level.enemySpawns})
			for (const math::FVector3 &s : *spawns)
				if (std::abs(s.y - at.y) < 1.f && std::hypot(s.x - at.x, s.z - at.z) < 1.3f)
					return false;
		// Rien d'autre que sa propre place ne doit devenir inaccessible.
		const auto cut = [&](bool digging) { return m_level.nav.CountOpen(digging) - m_level.nav.CountReachable(BaySpot(), digging); };
		const int apart = barring ? cut(false) : 0, buried = barring ? cut(true) : 0;
		constexpr float kAround = 3.f;
		const std::vector<int> zones = barring ? std::vector<int>{} : m_level.nav.Regions(at, kAround);
		m_level.props.push_back(p);
		SettleProp(m_level, m_level.props.size() - 1);
		if (barring)
			m_level.nav.SetBarred(barring->id, true);
		if (barring ? cut(false) <= apart && cut(true) <= buried : StillWhole(zones, m_level.nav.Regions(at, kAround)))
			return true;
		LiftProp(m_level, m_level.props.size() - 1);
		m_level.props.pop_back();
		m_level.nav.Unseal();
		if (barring)
			m_level.nav.SetBarred(barring->id, false);
		return false;
	}

	/// Chaque zone d'avant l'est-elle restée, à ses cellules occupées près ? Un carton se contourne de tout
	/// près : inutile de reparcourir le bâtiment.
	[[nodiscard]] static bool StillWhole(const std::vector<int> &before, const std::vector<int> &after) {
		if (before.empty() || before.size() != after.size())
			return false;
		std::vector<int> became(before.size() + 1, 0);
		for (size_t i = 0; i < before.size(); ++i) {
			if (before[i] == 0 || after[i] == 0)
				continue;
			int &zone = became[size_t(before[i])];
			if (zone != 0 && zone != after[i])
				return false;
			zone = after[i];
		}
		return true;
	}

	/// Cartons oubliés le long des murs ou empilés, et une ou deux portes que l'on a condamnées de
	/// l'intérieur : il faut faire le tour, et dégager le meuble. Dés à part : le reste n'en dépend pas.
	void Clutter() {
		Dice dice(m_level.seed * 2654435761ull + uint64_t(m_level.map) * 104729ull + 5ull);
		const math::FVector3 carton = PropDef(PK::CardboardBox).size;
		std::vector<size_t> doors(m_level.doors.size());
		std::iota(doors.begin(), doors.end(), size_t(0));
		for (size_t i = doors.size(); i > 1; --i)
			std::swap(doors[i - 1], doors[size_t(dice.Int(0, int(i) - 1))]);
		int barred = dice.Int(0, 2);
		for (const size_t k : doors) {
			if (barred == 0)
				break;
			const Door &d = m_level.doors[k];
			if (d.lock != 0)
				continue;
			const PK kind = dice.Pick(std::vector<PK>{PK::Chair, PK::Crate, PK::Barrel, PK::CardboardBox, PK::OfficeChair});
			const int quarter = d.alongX ? (d.swing > 0 ? 0 : 2) : (d.swing > 0 ? 1 : 3);
			PropSpawn probe;
			probe.kind = kind;
			probe.quarter = uint8_t(quarter);
			const float out = float(d.swing) * (kWall + 0.06f + (d.alongX ? probe.Half().z : probe.Half().x));
			const math::FVector3 at = d.center + (d.alongX ? math::FVector3{0.f, 0.f, out} : math::FVector3{out, 0.f, 0.f});
			const int room = m_level.RoomAt(at + math::FVector3{0.f, 0.1f, 0.f});
			if (room < 0 || IsPassage(room) || m_level.rooms[size_t(room)].treasure || Doors(room) < 2)
				continue;
			const bool stairs = std::ranges::any_of(m_openings, [&](const Opening &o) {
				return (m_level.rooms[size_t(o.a)].kind == RK::Stairs || m_level.rooms[size_t(o.b)].kind == RK::Stairs) && std::abs((o.alongX ? o.Middle() : o.line) - d.center.x) < 0.1f && std::abs((o.alongX ? o.line : o.Middle()) - d.center.z) < 0.1f;
			});
			if (!stairs && Add(kind, at, quarter, 0.f, room, &d))
				--barred;
		}
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			int most = 0;
			switch (m_level.rooms[size_t(i)].kind) {
			case RK::Storage: most = 5; break;
			case RK::Archive:
			case RK::Grocery: most = 4; break;
			case RK::Shop:
			case RK::Clothing:
			case RK::Workshop:
			case RK::Office:
			case RK::OpenSpace: most = 2; break;
			case RK::Living:
			case RK::Bedroom:
			case RK::Control: most = 1; break;
			default: break;
			}
			const Rect f = Floor(i);
			const float y = m_level.rooms[size_t(i)].box.min.y;
			for (int n = dice.Int(most / 2, most), tries = 0; n > 0 && tries < 14; ++tries) {
				const int side = dice.Int(0, 3);
				const bool alongX = side < 2;
				const float in = kWall + 0.05f + carton.z * 0.5f, along = alongX ? dice.Range(f.x0 + 0.5f, f.x1 - 0.5f) : dice.Range(f.z0 + 0.5f, f.z1 - 0.5f);
				const math::FVector3 at = side == 0 ? math::FVector3{along, y, f.z0 + in} : side == 1 ? math::FVector3{along, y, f.z1 - in} : side == 2 ? math::FVector3{f.x0 + in, y, along} : math::FVector3{f.x1 - in, y, along};
				const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
				if (!Add(PK::CardboardBox, at, quarter, dice.Range(-0.08f, 0.08f), i))
					continue;
				--n;
				if (dice.Chance(0.4f))
					(void)Add(PK::CardboardBox, at + math::FVector3{0.f, carton.y, 0.f}, quarter, dice.Range(-0.14f, 0.14f), i);
			}
		}
		for (size_t k = 0, count = m_level.props.size(); k < count; ++k) {
			const PropSpawn p = m_level.props[k];
			if (p.kind == PK::Crate && p.room >= 0 && p.room != m_bay && dice.Chance(0.25f))
				(void)Add(PK::CardboardBox, p.position + math::FVector3{dice.Range(-0.15f, 0.15f), PropDef(p.kind).size.y, dice.Range(-0.15f, 0.15f)}, dice.Int(0, 3), dice.Range(-0.1f, 0.1f), p.room);
		}
	}

	const Theme &m_theme;
	uint64_t m_seed = 0;
	Dice m_dice;
	Dice m_fate; ///< dés des installations en panne
	LevelData m_level;
	float m_pitch = 3.f;
	int m_bay = 0;
	int m_shaft = -1, m_pit = -1, m_vault = -1; ///< monte-charge : gaine en haut et en bas, pièce desservie
	int m_sunk = -1, m_basin = -1;				///< escalier noyé, première salle du bas
	int m_safe = -1;							///< pièce fermée par la porte de sécurité
	std::map<int, std::vector<Rect>> m_reserved; ///< places prises avant le mobilier, par pièce
	RK m_lastKind = RK::Count;
	std::vector<int> m_halls, m_stairRooms;
	std::vector<std::vector<int>> m_front; ///< pièces donnant sur le hall, par étage
	std::vector<Rect> m_stairs;
	std::vector<std::pair<int, Rect>> m_voids;
	std::vector<Opening> m_openings;
	std::vector<bool> m_cut; ///< une entrée par pièce déjà murée
	std::vector<Flight> m_flights;
	std::vector<Rect> m_keep, m_taken; ///< pièce en cours : passages à laisser libres, places prises
};

} // namespace

LevelData AssembleBuilding(MapId map, uint64_t seed) { return Builder(map, seed).Build(); }

} // namespace mute
