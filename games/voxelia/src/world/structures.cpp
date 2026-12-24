// Voxelia — structures de blocs des mods : transformations, tracés de formules, fichiers.
#include "voxelia/world/structures.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <map>
#include <unordered_set>

#include <dataio/json.hpp>

#include "voxelia/scripting/formula.hpp"

namespace voxelia {

namespace {

constexpr size_t kMaxCells = size_t(64) << 20; // 64 Mi cellules au plus (≈ 192 Mo)

bool Solid(voxel::BlockId id) noexcept { return id != kVoidBlock && id != voxel::kAir; }

} // namespace

void Clip::Resize(const math::IVec3 &s, voxel::BlockId fill) {
	size = {std::max(0, s.x), std::max(0, s.y), std::max(0, s.z)};
	const size_t n = size_t(size.x) * size_t(size.y) * size_t(size.z);
	cells.assign(n, fill);
	orient.assign(n, 0);
}

size_t Clip::Blocks() const noexcept {
	return size_t(std::ranges::count_if(cells, [](voxel::BlockId id) { return Solid(id); }));
}

void Clip::RotateY(int quarters) {
	quarters = ((quarters % 4) + 4) % 4;
	for (int q = 0; q < quarters; ++q) {
		Clip r;
		r.Resize({size.z, size.y, size.x});
		for (int y = 0; y < size.y; ++y)
			for (int z = 0; z < size.z; ++z)
				for (int x = 0; x < size.x; ++x) {
					// Quart de tour horaire vu du dessus : (x, z) → (sz − 1 − z, x).
					const size_t from = Index(x, y, z);
					r.Set(size.z - 1 - z, y, x, cells[from], orient[from]);
				}
		r.anchor = {size.z - 1 - anchor.z, anchor.y, anchor.x};
		*this = std::move(r);
	}
}

void Clip::Mirror(int axis) {
	if (axis < 0 || axis > 2)
		return;
	Clip r;
	r.Resize(size);
	for (int y = 0; y < size.y; ++y)
		for (int z = 0; z < size.z; ++z)
			for (int x = 0; x < size.x; ++x) {
				math::IVec3 d{x, y, z};
				d[axis] = size[axis] - 1 - d[axis];
				const size_t from = Index(x, y, z);
				r.Set(d.x, d.y, d.z, cells[from], orient[from]);
			}
	r.anchor = anchor;
	r.anchor[axis] = size[axis] - 1 - anchor[axis];
	*this = std::move(r);
}

void Clip::Hollow(int ignoreAxis) {
	static constexpr int kDirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
	std::vector<size_t> inner;
	for (int y = 0; y < size.y; ++y)
		for (int z = 0; z < size.z; ++z)
			for (int x = 0; x < size.x; ++x) {
				if (!Solid(At(x, y, z)))
					continue;
				bool enclosed = true;
				for (int d = 0; d < 6 && enclosed; ++d) {
					if (ignoreAxis >= 0 && kDirs[d][ignoreAxis] != 0)
						continue;
					enclosed = Solid(At(x + kDirs[d][0], y + kDirs[d][1], z + kDirs[d][2]));
				}
				if (enclosed)
					inner.push_back(Index(x, y, z));
			}
	for (size_t i : inner)
		cells[i] = kVoidBlock;
}

void Clip::Trim() {
	math::IVec3 lo{size.x, size.y, size.z}, hi{-1, -1, -1};
	for (int y = 0; y < size.y; ++y)
		for (int z = 0; z < size.z; ++z)
			for (int x = 0; x < size.x; ++x)
				if (At(x, y, z) != kVoidBlock) {
					lo = {std::min(lo.x, x), std::min(lo.y, y), std::min(lo.z, z)};
					hi = {std::max(hi.x, x), std::max(hi.y, y), std::max(hi.z, z)};
				}
	if (hi.x < 0) {
		Resize({0, 0, 0});
		return;
	}
	if (lo == math::IVec3{0, 0, 0} && hi == size - math::IVec3{1, 1, 1})
		return;
	Clip r;
	r.Resize(hi - lo + 1);
	for (int y = lo.y; y <= hi.y; ++y)
		for (int z = lo.z; z <= hi.z; ++z)
			for (int x = lo.x; x <= hi.x; ++x)
				r.Set(x - lo.x, y - lo.y, z - lo.z, At(x, y, z), orient[Index(x, y, z)]);
	r.anchor = anchor - lo;
	*this = std::move(r);
}

Clip CopyBox(const math::IVec3 &a, const math::IVec3 &b, const BlockReader &get) {
	const math::IVec3 lo{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
	const math::IVec3 hi{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
	Clip c;
	const math::IVec3 size = hi - lo + 1;
	if (size_t(size.x) * size_t(size.y) * size_t(size.z) > kMaxCells)
		return c;
	c.Resize(size);
	for (int y = 0; y < size.y; ++y)
		for (int z = 0; z < size.z; ++z)
			for (int x = 0; x < size.x; ++x) {
				const auto [id, o] = get(lo.x + x, lo.y + y, lo.z + z);
				c.Set(x, y, z, id, o);
			}
	return c;
}

size_t PasteClip(const Clip &clip, const math::IVec3 &at, bool keepAir, const BlockWriter &set) {
	size_t changed = 0;
	const math::IVec3 origin = at - clip.anchor;
	for (int y = 0; y < clip.size.y; ++y)
		for (int z = 0; z < clip.size.z; ++z)
			for (int x = 0; x < clip.size.x; ++x) {
				const size_t i = clip.Index(x, y, z);
				const voxel::BlockId id = clip.cells[i];
				if (id == kVoidBlock || (id == voxel::kAir && !keepAir))
					continue;
				changed += set(origin.x + x, origin.y + y, origin.z + z, id, clip.orient[i]) ? size_t{1} : size_t{0};
			}
	return changed;
}

// ── Tracés ────────────────────────────────────────────────────────────────
namespace {

struct CellKey {
	int x, y, z;
	bool operator==(const CellKey &) const = default;
};
struct CellHash {
	size_t operator()(const CellKey &k) const noexcept {
		return (size_t(uint32_t(k.x)) * 73856093u) ^ (size_t(uint32_t(k.y)) * 19349663u) ^ (size_t(uint32_t(k.z)) * 83492791u);
	}
};

Clip FromCells(const std::unordered_set<CellKey, CellHash> &cells, voxel::BlockId block) {
	Clip c;
	if (cells.empty())
		return c;
	math::IVec3 lo{INT32_MAX, INT32_MAX, INT32_MAX}, hi{INT32_MIN, INT32_MIN, INT32_MIN};
	for (const CellKey &k : cells) {
		lo = {std::min(lo.x, k.x), std::min(lo.y, k.y), std::min(lo.z, k.z)};
		hi = {std::max(hi.x, k.x), std::max(hi.y, k.y), std::max(hi.z, k.z)};
	}
	c.Resize(hi - lo + 1);
	for (const CellKey &k : cells)
		c.Set(k.x - lo.x, k.y - lo.y, k.z - lo.z, block);
	c.anchor = math::IVec3{0, 0, 0} - lo; // l'origine de la formule tombe au point de collage
	return c;
}

} // namespace

Result<Clip, std::string> Plot(const PlotSpec &spec, voxel::BlockId block) {
	using Clock = std::chrono::steady_clock;
	const auto start = Clock::now();
	const double limit = std::max(0.1, spec.timeLimit);
	size_t evaluations = 0;
	auto timedOut = [&] { return (++evaluations & 4095) == 0 && std::chrono::duration<double>(Clock::now() - start).count() > limit; };
	const double s = spec.scale > 0 ? spec.scale : 1.0;
	// Voxel (vx, vy, vz) ↔ formule (x, y, z) ; z vers le haut : y et z échangés.
	auto toVoxel = [&](double fx, double fy, double fz) {
		return CellKey{int(std::lround(fx * s)), int(std::lround((spec.zUp ? fz : fy) * s)), int(std::lround((spec.zUp ? fy : fz) * s))};
	};
	auto tooBig = [&](const math::IVec3 &size) {
		return size.x > spec.maxSize.x || size.y > spec.maxSize.y || size.z > spec.maxSize.z;
	};

	if (spec.kind == "implicit") {
		const std::string vars[] = {"x", "y", "z"};
		auto prog = formula::Program::Compile(spec.expression, vars);
		if (!prog)
			return Err(std::format("formule : {}", prog.Error()));
		// Boîte en voxels (unités de la formule × échelle), axes du monde.
		const int fx0 = int(std::floor(std::min(spec.box[0], spec.box[3]) * s)), fx1 = int(std::ceil(std::max(spec.box[0], spec.box[3]) * s));
		const int fy0 = int(std::floor(std::min(spec.box[1], spec.box[4]) * s)), fy1 = int(std::ceil(std::max(spec.box[1], spec.box[4]) * s));
		const int fz0 = int(std::floor(std::min(spec.box[2], spec.box[5]) * s)), fz1 = int(std::ceil(std::max(spec.box[2], spec.box[5]) * s));
		const math::IVec3 lo{fx0, spec.zUp ? fz0 : fy0, spec.zUp ? fy0 : fz0}, hi{fx1, spec.zUp ? fz1 : fy1, spec.zUp ? fy1 : fz1};
		const math::IVec3 size = hi - lo + 1;
		if (tooBig(size))
			return Err(std::format("tracé trop grand : {}×{}×{} (au plus {}×{}×{})", size.x, size.y, size.z, spec.maxSize.x, spec.maxSize.y, spec.maxSize.z));
		Clip c;
		c.Resize(size);
		const bool relation = prog.Value().IsRelation();
		auto eval = [&](double vx, double vy, double vz) {
			const double fx = vx / s, fy = (spec.zUp ? vz : vy) / s, fz = (spec.zUp ? vy : vz) / s;
			const double v[] = {fx, fy, fz};
			return prog.Value().Eval(v);
		};
		if (relation) {
			for (int y = 0; y < size.y; ++y)
				for (int z = 0; z < size.z; ++z)
					for (int x = 0; x < size.x; ++x) {
						if (timedOut())
							return Err(std::format("calcul trop long (plus de {:.0f} s)", limit));
						if (eval(lo.x + x, lo.y + y, lo.z + z) != 0.0)
							c.Set(x, y, z, block);
					}
			if (spec.hollow)
				c.Hollow();
		} else {
			// Surface f = 0 : une cellule est retenue si f ≤ 0 en son centre et f > 0 au centre
			// d'une voisine (6-connexité) — coque fine et étanche. Grille des centres avec une
			// marge d'une cellule, calculée une fois.
			const int gx = size.x + 2, gy = size.y + 2, gz = size.z + 2;
			std::vector<double> value(size_t(gx) * size_t(gy) * size_t(gz));
			auto gi = [&](int x, int y, int z) { return size_t(x + 1) + size_t(z + 1) * size_t(gx) + size_t(y + 1) * size_t(gx) * size_t(gz); };
			for (int y = -1; y <= size.y; ++y)
				for (int z = -1; z <= size.z; ++z)
					for (int x = -1; x <= size.x; ++x) {
						if (timedOut())
							return Err(std::format("calcul trop long (plus de {:.0f} s)", limit));
						value[gi(x, y, z)] = eval(lo.x + x, lo.y + y, lo.z + z);
					}
			static constexpr int kN[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
			for (int y = 0; y < size.y; ++y)
				for (int z = 0; z < size.z; ++z)
					for (int x = 0; x < size.x; ++x) {
						const double v = value[gi(x, y, z)];
						if (!std::isfinite(v) || v > 0.0)
							continue;
						bool edge = v == 0.0;
						for (int k = 0; k < 6 && !edge; ++k) {
							const double n = value[gi(x + kN[k][0], y + kN[k][1], z + kN[k][2])];
							edge = std::isfinite(n) && n > 0.0;
						}
						if (edge)
							c.Set(x, y, z, block);
					}
		}
		c.anchor = math::IVec3{0, 0, 0} - lo;
		c.Trim();
		if (c.Empty())
			return Err(std::string("le tracé est vide (aucun point dans la boîte)"));
		return Ok(std::move(c));
	}

	// ── Paramétrés : courbe (t ou u), surface (u, v), solide (u, v, w) ───
	const int dims = spec.kind == "curve" ? 1 : spec.kind == "surface" ? 2 : spec.kind == "solid" ? 3 : 0;
	if (dims == 0)
		return Err(std::format("type de tracé inconnu « {} » (implicit, curve, surface, solid)", spec.kind));
	const std::string vars[] = {"u", "v", "w", "t"};
	formula::Program axes[3];
	const std::string *exprs[3] = {&spec.x, &spec.y, &spec.z};
	for (int a = 0; a < 3; ++a) {
		auto p = formula::Program::Compile(*exprs[a], vars);
		if (!p)
			return Err(std::format("{}(…) : {}", "xyz"[a], p.Error()));
		axes[a] = std::move(p.Value());
	}
	int n[3] = {1, 1, 1};
	for (int d = 0; d < dims; ++d) {
		n[d] = std::clamp(int(spec.range[d][2]), 1, 100000);
		if (!std::isfinite(spec.range[d][0]) || !std::isfinite(spec.range[d][1]))
			return Err(std::string("intervalle de paramètre invalide"));
	}
	if (double(n[0]) * n[1] * n[2] > 4e7)
		return Err(std::string("trop d'échantillons"));
	auto param = [&](int d, int i) {
		const double a = spec.range[d][0], b = spec.range[d][1];
		return n[d] <= 1 ? a : a + (b - a) * double(i) / double(n[d] - 1);
	};
	auto point = [&](int i, int j, int k) {
		const double u = param(0, i), v = dims > 1 ? param(1, j) : 0.0, w = dims > 2 ? param(2, k) : 0.0;
		const double values[] = {u, v, w, u}; // t = u (courbes)
		return toVoxel(axes[0].Eval(values), axes[1].Eval(values), axes[2].Eval(values));
	};
	std::unordered_set<CellKey, CellHash> cells;
	// Segment voxelisé (pas d'un demi-bloc) : les échantillons espacés restent reliés.
	auto line = [&](CellKey a, CellKey b) {
		const int steps = std::max({std::abs(b.x - a.x), std::abs(b.y - a.y), std::abs(b.z - a.z), 1});
		if (steps > 4096) {
			cells.insert(a);
			cells.insert(b);
			return;
		}
		for (int i = 0; i <= steps; ++i) {
			const double t = double(i) / steps;
			cells.insert({int(std::lround(a.x + (b.x - a.x) * t)), int(std::lround(a.y + (b.y - a.y) * t)), int(std::lround(a.z + (b.z - a.z) * t))});
		}
	};
	math::IVec3 lo{INT32_MAX, INT32_MAX, INT32_MAX}, hi{INT32_MIN, INT32_MIN, INT32_MIN};
	for (int k = 0; k < n[2]; ++k)
		for (int j = 0; j < n[1]; ++j)
			for (int i = 0; i < n[0]; ++i) {
				if (timedOut())
					return Err(std::format("calcul trop long (plus de {:.0f} s)", limit));
				const CellKey p = point(i, j, k);
				if (std::abs(p.x) > 1 << 20 || std::abs(p.y) > 1 << 20 || std::abs(p.z) > 1 << 20)
					continue; // valeur non finie ou démesurée
				lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
				hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
				if (tooBig(hi - lo + 1))
					return Err(std::format("tracé trop grand (au plus {}×{}×{})", spec.maxSize.x, spec.maxSize.y, spec.maxSize.z));
				if (i > 0)
					line(point(i - 1, j, k), p);
				if (j > 0)
					line(point(i, j - 1, k), p);
				if (k > 0)
					line(point(i, j, k - 1), p);
				cells.insert(p);
			}
	if (cells.empty())
		return Err(std::string("le tracé est vide"));
	Clip c = FromCells(cells, block);
	if (tooBig(c.size))
		return Err(std::format("tracé trop grand (au plus {}×{}×{})", spec.maxSize.x, spec.maxSize.y, spec.maxSize.z));
	return Ok(std::move(c));
}

// ── Fichiers ──────────────────────────────────────────────────────────────
std::string StructureFormat(std::string_view file) {
	auto ends = [&](std::string_view suffix) { return file.size() >= suffix.size() && file.substr(file.size() - suffix.size()) == suffix; };
	if (ends(".vxs.json") || ends(".vxs"))
		return "vxs";
	if (ends(".json"))
		return "json";
	if (ends(".we"))
		return "we";
	if (ends(".mts"))
		return "mts";
	return {};
}

namespace {

dataio::NodePtr IntArray(std::initializer_list<int> v) {
	dataio::NodePtr a = dataio::Node::MakeArray();
	for (int x : v)
		a->Push(dataio::Node::MakeInt(x));
	return a;
}

Result<std::string, std::string> WriteNative(const Clip &c, const BlockNamer &name) {
	std::map<voxel::BlockId, int> index;
	dataio::NodePtr palette = dataio::Node::MakeArray();
	dataio::NodePtr cells = dataio::Node::MakeArray(), orient = dataio::Node::MakeArray();
	auto run = [](dataio::NodePtr &arr, int count, int value) {
		dataio::NodePtr r = dataio::Node::MakeArray();
		r->Push(dataio::Node::MakeInt(count));
		r->Push(dataio::Node::MakeInt(value));
		arr->Push(r);
	};
	int prev = INT32_MIN, count = 0, prevO = -1, countO = 0;
	bool anyOrient = false;
	for (size_t i = 0; i < c.cells.size(); ++i) {
		int v = -1;
		if (c.cells[i] != kVoidBlock) {
			auto [it, fresh] = index.try_emplace(c.cells[i], int(index.size()));
			if (fresh)
				palette->Push(dataio::Node::MakeString(name(c.cells[i])));
			v = it->second;
		}
		if (v == prev)
			++count;
		else {
			if (count)
				run(cells, count, prev);
			prev = v;
			count = 1;
		}
		const int o = c.orient[i];
		anyOrient |= o != 0;
		if (o == prevO)
			++countO;
		else {
			if (countO)
				run(orient, countO, prevO);
			prevO = o;
			countO = 1;
		}
	}
	if (count)
		run(cells, count, prev);
	if (countO)
		run(orient, countO, prevO);
	dataio::NodePtr root = dataio::Node::MakeObject();
	root->Set("format", dataio::Node::MakeString("voxelia.structure"));
	root->Set("version", dataio::Node::MakeInt(1));
	root->Set("size", IntArray({c.size.x, c.size.y, c.size.z}));
	root->Set("anchor", IntArray({c.anchor.x, c.anchor.y, c.anchor.z}));
	root->Set("palette", palette);
	root->Set("cells", cells); // [nombre, indice de palette (−1 : vide)], ordre x, z, y
	if (anyOrient)
		root->Set("orient", orient);
	return Ok(std::string(dataio::WriteJson(root, -1)));
}

Result<Clip, std::string> ReadNative(const dataio::NodePtr &root, const BlockResolver &resolve, std::vector<std::string> &unknown) {
	const auto &sz = (*root)["size"];
	if (!sz->IsArray() || sz->GetSize() != 3)
		return Err(std::string("structure : « size » manquant"));
	const math::IVec3 size{int((*sz)[size_t(0)]->AsInt()), int((*sz)[size_t(1)]->AsInt()), int((*sz)[size_t(2)]->AsInt())};
	if (size.x <= 0 || size.y <= 0 || size.z <= 0 || size_t(size.x) * size_t(size.y) * size_t(size.z) > kMaxCells)
		return Err(std::string("structure : taille invalide"));
	std::vector<voxel::BlockId> palette;
	for (const auto &p : (*root)["palette"]->AsArray()) {
		const std::string n(p->AsString());
		if (auto id = resolve(n))
			palette.push_back(*id);
		else {
			palette.push_back(kVoidBlock);
			if (std::ranges::find(unknown, n) == unknown.end())
				unknown.push_back(n);
		}
	}
	Clip c;
	c.Resize(size);
	size_t at = 0;
	for (const auto &r : (*root)["cells"]->AsArray()) {
		const int64_t count = (*r)[size_t(0)]->AsInt(), v = (*r)[size_t(1)]->AsInt(-1);
		for (int64_t k = 0; k < count && at < c.cells.size(); ++k, ++at)
			c.cells[at] = v >= 0 && size_t(v) < palette.size() ? palette[size_t(v)] : kVoidBlock;
	}
	at = 0;
	for (const auto &r : (*root)["orient"]->AsArray()) {
		const int64_t count = (*r)[size_t(0)]->AsInt(), v = (*r)[size_t(1)]->AsInt(0);
		for (int64_t k = 0; k < count && at < c.orient.size(); ++k, ++at)
			c.orient[at] = uint8_t(v);
	}
	const auto &an = (*root)["anchor"];
	if (an->IsArray() && an->GetSize() == 3)
		c.anchor = {int((*an)[size_t(0)]->AsInt()), int((*an)[size_t(1)]->AsInt()), int((*an)[size_t(2)]->AsInt())};
	return Ok(std::move(c));
}

constexpr std::string_view kPaletteChars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789#$%&*+-=@!?:;<>~^_/|";

Result<std::string, std::string> WriteModStructure(const Clip &c, const BlockNamer &name) {
	std::map<voxel::BlockId, char> chars;
	dataio::NodePtr palette = dataio::Node::MakeObject();
	for (voxel::BlockId id : c.cells) {
		if (id == kVoidBlock || chars.contains(id))
			continue;
		if (chars.size() >= kPaletteChars.size())
			return Err(std::format("trop de blocs différents pour ce format (au plus {})", kPaletteChars.size()));
		const char ch = kPaletteChars[chars.size()];
		chars.emplace(id, ch);
		palette->Set(std::string(1, ch), dataio::Node::MakeString(name(id)));
	}
	dataio::NodePtr layers = dataio::Node::MakeArray();
	for (int y = c.size.y - 1; y >= 0; --y) { // du haut vers le bas
		dataio::NodePtr rows = dataio::Node::MakeArray();
		for (int z = 0; z < c.size.z; ++z) {
			std::string row;
			for (int x = 0; x < c.size.x; ++x) {
				const voxel::BlockId id = c.At(x, y, z);
				row += id == kVoidBlock ? ' ' : chars[id];
			}
			rows->Push(dataio::Node::MakeString(row));
		}
		layers->Push(rows);
	}
	dataio::NodePtr root = dataio::Node::MakeObject();
	root->Set("type", dataio::Node::MakeString("structure"));
	root->Set("id", dataio::Node::MakeString("structure"));
	root->Set("anchor", IntArray({c.anchor.x, c.anchor.y, c.anchor.z}));
	root->Set("palette", palette);
	root->Set("layers", layers);
	return Ok(std::string(dataio::WriteJson(root, 1)));
}

Result<Clip, std::string> ReadModStructure(dataio::NodePtr root, const BlockResolver &resolve, std::vector<std::string> &unknown) {
	if (root->IsArray()) // fichier de mod : la première structure
		root = root->GetSize() ? (*root)[size_t(0)] : nullptr;
	if (!root || !root->IsObject() || !(*root)["layers"]->IsArray())
		return Err(std::string("structure de mod : « layers » attendu"));
	std::map<char, voxel::BlockId> palette;
	for (const auto &[key, v] : (*root)["palette"]->AsObject()) {
		if (key.IsEmpty())
			continue;
		std::string n(v->AsString());
		if (const size_t at = n.find('@'); at != std::string::npos)
			n.resize(at); // orientation de palette (« bloc@axis=y ») : non reprise
		if (auto id = resolve(n))
			palette[key.CStr()[0]] = *id;
		else if (std::ranges::find(unknown, n) == unknown.end())
			unknown.push_back(n);
	}
	const auto layers = (*root)["layers"]->AsArray();
	int sx = 0, sz = 0;
	for (const auto &l : layers) {
		sz = std::max(sz, int(l->GetSize()));
		for (const auto &row : l->AsArray())
			sx = std::max(sx, int(row->AsString().size()));
	}
	const int sy = int(layers.size());
	if (sx == 0 || sy == 0 || sz == 0)
		return Err(std::string("structure de mod vide"));
	Clip c;
	c.Resize({sx, sy, sz});
	for (int ly = 0; ly < sy; ++ly) {
		const int y = sy - 1 - ly;
		const auto rows = layers[size_t(ly)]->AsArray();
		for (int z = 0; z < int(rows.size()); ++z) {
			const std::string row(rows[size_t(z)]->AsString());
			for (int x = 0; x < int(row.size()); ++x)
				if (const auto it = palette.find(row[size_t(x)]); it != palette.end())
					c.Set(x, y, z, it->second);
		}
	}
	const auto &an = (*root)["anchor"];
	if (an->IsArray() && an->GetSize() == 3)
		c.anchor = {int((*an)[size_t(0)]->AsInt()), int((*an)[size_t(1)]->AsInt()), int((*an)[size_t(2)]->AsInt())};
	return Ok(std::move(c));
}

Result<std::string, std::string> WriteWorldEdit(const Clip &c, const BlockNamer &name) {
	std::string out = "5:return {";
	bool first = true;
	for (int y = 0; y < c.size.y; ++y)
		for (int z = 0; z < c.size.z; ++z)
			for (int x = 0; x < c.size.x; ++x) {
				const voxel::BlockId id = c.At(x, y, z);
				if (!Solid(id))
					continue;
				out += std::format("{}{{[\"x\"] = {}, [\"y\"] = {}, [\"z\"] = {}, [\"name\"] = \"{}\"", first ? "" : ", ", x - c.anchor.x, y - c.anchor.y,
								   z - c.anchor.z, name(id));
				if (const uint8_t o = c.orient[c.Index(x, y, z)])
					out += std::format(", [\"param2\"] = {}", o);
				out += "}";
				first = false;
			}
	out += "}";
	return Ok(std::move(out));
}

/// WorldEdit de Minetest (version 4 ou 5) : liste de tables Lua {x, y, z, name[, param2]}.
Result<Clip, std::string> ReadWorldEdit(std::string_view text, const BlockResolver &resolve, std::vector<std::string> &unknown) {
	if (const size_t colon = text.find(':'); colon != std::string_view::npos && colon < 4)
		text.remove_prefix(colon + 1);
	if (const size_t ret = text.find("return"); ret != std::string_view::npos)
		text.remove_prefix(ret + 6);
	const size_t open = text.find('{');
	if (open == std::string_view::npos)
		return Err(std::string("WorldEdit : table Lua attendue"));
	struct Node {
		int x = 0, y = 0, z = 0, param2 = 0;
		std::string name;
	};
	std::vector<Node> nodes;
	size_t pos = open + 1;
	while (true) {
		const size_t a = text.find('{', pos);
		if (a == std::string_view::npos)
			break;
		const size_t b = text.find('}', a);
		if (b == std::string_view::npos)
			break;
		const std::string_view entry = text.substr(a + 1, b - a - 1);
		pos = b + 1;
		Node n;
		bool hasName = false;
		// Champs « x = 1 », « ["x"] = 1 », « name = "…" ».
		for (size_t i = 0; i < entry.size();) {
			while (i < entry.size() && (entry[i] == ' ' || entry[i] == ',' || entry[i] == '[' || entry[i] == '"' || entry[i] == '\n' || entry[i] == '\t'))
				++i;
			size_t k = i;
			while (k < entry.size() && (std::isalnum(static_cast<unsigned char>(entry[k])) || entry[k] == '_'))
				++k;
			const std::string_view key = entry.substr(i, k - i);
			size_t eq = entry.find('=', k);
			if (key.empty() || eq == std::string_view::npos)
				break;
			size_t v = eq + 1;
			while (v < entry.size() && entry[v] == ' ')
				++v;
			if (v < entry.size() && entry[v] == '"') {
				const size_t end = entry.find('"', v + 1);
				if (end == std::string_view::npos)
					break;
				if (key == "name") {
					n.name = std::string(entry.substr(v + 1, end - v - 1));
					hasName = true;
				}
				i = end + 1;
			} else {
				size_t end = v;
				while (end < entry.size() && entry[end] != ',' && entry[end] != '}')
					++end;
				const int value = int(std::strtol(std::string(entry.substr(v, end - v)).c_str(), nullptr, 10));
				if (key == "x")
					n.x = value;
				else if (key == "y")
					n.y = value;
				else if (key == "z")
					n.z = value;
				else if (key == "param2")
					n.param2 = value;
				i = end;
			}
		}
		if (hasName)
			nodes.push_back(std::move(n));
	}
	if (nodes.empty())
		return Err(std::string("WorldEdit : aucun bloc"));
	math::IVec3 lo{INT32_MAX, INT32_MAX, INT32_MAX}, hi{INT32_MIN, INT32_MIN, INT32_MIN};
	for (const Node &n : nodes) {
		lo = {std::min(lo.x, n.x), std::min(lo.y, n.y), std::min(lo.z, n.z)};
		hi = {std::max(hi.x, n.x), std::max(hi.y, n.y), std::max(hi.z, n.z)};
	}
	const math::IVec3 size = hi - lo + 1;
	if (size_t(size.x) * size_t(size.y) * size_t(size.z) > kMaxCells)
		return Err(std::string("WorldEdit : structure trop grande"));
	Clip c;
	c.Resize(size);
	for (const Node &n : nodes) {
		std::optional<voxel::BlockId> id = resolve(n.name);
		if (!id && n.name.find(':') != std::string::npos) // « default:stone » → « core:stone »
			id = resolve("core:" + n.name.substr(n.name.find(':') + 1));
		if (!id) {
			if (std::ranges::find(unknown, n.name) == unknown.end())
				unknown.push_back(n.name);
			continue;
		}
		c.Set(n.x - lo.x, n.y - lo.y, n.z - lo.z, *id, uint8_t(n.param2 & 0xFF));
	}
	c.anchor = math::IVec3{0, 0, 0} - lo;
	return Ok(std::move(c));
}

} // namespace

Result<std::string, std::string> WriteStructure(const Clip &clip, std::string_view format, const BlockNamer &name) {
	if (clip.Empty())
		return Err(std::string("structure vide"));
	if (format == "vxs")
		return WriteNative(clip, name);
	if (format == "json")
		return WriteModStructure(clip, name);
	if (format == "we")
		return WriteWorldEdit(clip, name);
	if (format == "mts")
		return Err(std::string("format .mts (schéma binaire de Minetest) non pris en charge : utilisez .we"));
	return Err(std::format("format inconnu « {} » (.vxs.json, .json, .we)", format));
}

Result<Clip, std::string> ReadStructure(std::string_view text, std::string_view format, const BlockResolver &resolve, std::vector<std::string> &unknown) {
	if (format == "we")
		return ReadWorldEdit(text, resolve, unknown);
	if (format == "mts")
		return Err(std::string("format .mts (schéma binaire de Minetest) non pris en charge : utilisez .we"));
	auto parsed = dataio::ParseJson(std::string(text));
	if (!parsed)
		return Err(std::format("JSON invalide : {}", std::string(parsed.Error().Format())));
	const dataio::NodePtr root = parsed.Value();
	if (root->IsObject() && std::string_view((*root)["format"]->AsString()) == "voxelia.structure")
		return ReadNative(root, resolve, unknown);
	return ReadModStructure(root, resolve, unknown);
}

} // namespace voxelia
