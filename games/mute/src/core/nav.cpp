// Définitions de mute/core/nav.hpp
#include "mute/core/nav.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

namespace mute {

void NavGrid::Resize(float minX, float minZ, float maxX, float maxZ, int storeys) {
	m_minX = minX;
	m_minZ = minZ;
	m_width = std::max(1, int(std::ceil((maxX - minX) / kCell)));
	m_depth = std::max(1, int(std::ceil((maxZ - minZ) / kCell)));
	m_storeys = std::max(1, storeys);
	m_cells.assign(size_t(m_width) * size_t(m_depth) * size_t(m_storeys), {});
	m_barred.clear();
}

NavGrid::Ref NavGrid::FromIndex(size_t i) const noexcept {
	const size_t w = size_t(m_width), layer = w * size_t(m_depth);
	return {int(i / layer), int(i % w), int(i % layer / w)};
}

math::FVector3 NavGrid::Center(const Ref &r) const noexcept {
	const Cell *c = At(r);
	return {m_minX + (float(r.x) + 0.5f) * kCell, c ? c->height : 0.f, m_minZ + (float(r.z) + 0.5f) * kCell};
}

std::optional<NavGrid::Ref> NavGrid::Locate(const math::FVector3 &p) const noexcept {
	Ref r{0, int(std::floor((p.x - m_minX) / kCell)), int(std::floor((p.z - m_minZ) / kCell))};
	std::optional<Ref> best;
	float bestGap = 1.8f; // au-delà, `p` n'est pas à cet étage
	for (r.storey = 0; r.storey < m_storeys; ++r.storey) {
		const Cell *c = At(r);
		if (!c || !Open(*c))
			continue;
		const float gap = std::abs(c->height - p.y);
		if (gap < bestGap) {
			bestGap = gap;
			best = r;
		}
	}
	return best;
}

math::FVector3 NavGrid::Nearest(const math::FVector3 &p, float radius) const {
	if (const auto here = Locate(p))
		return {p.x, At(*here)->height, p.z};
	const int cx = int(std::floor((p.x - m_minX) / kCell)), cz = int(std::floor((p.z - m_minZ) / kCell)), reach = int(radius / kCell);
	math::FVector3 best = p;
	float bestD = 1e30f;
	for (int s = 0; s < m_storeys; ++s)
		for (int z = cz - reach; z <= cz + reach; ++z)
			for (int x = cx - reach; x <= cx + reach; ++x) {
				const Cell *c = At({s, x, z});
				if (!c || !Open(*c))
					continue;
				const math::FVector3 at = Center({s, x, z});
				const float dy = (at.y - p.y) * 3.f; // changer d'étage coûte plus que faire un pas
				const float d = (at.x - p.x) * (at.x - p.x) + (at.z - p.z) * (at.z - p.z) + dy * dy;
				if (d < bestD) {
					bestD = d;
					best = at;
				}
			}
	return best;
}

bool NavGrid::Allows(const Cell &c, Pass pass) const noexcept {
	switch (pass) {
	case Pass::Open: return Open(c);
	case Pass::Rubble: return c.walkable && c.crowd == 0 && !c.sealed && !Barred(c.door);
	case Pass::Furniture: return c.walkable && c.rubble == 0;
	case Pass::All: return c.walkable;
	}
	return false;
}

template <typename Fn> void NavGrid::ForNeighbours(const Ref &r, Pass pass, Fn &&fn) const {
	const Cell &from = m_cells[Index(r)];
	const auto passable = [&](const Ref &n) {
		const Cell *c = At(n);
		return c && Allows(*c, pass) && std::abs(c->height - from.height) <= kMaxStep;
	};
	if (from.shaft)
		for (const int ds : {-1, 1})
			if (const Ref n{r.storey + ds, r.x, r.z}; At(n) && At(n)->shaft && Allows(*At(n), pass))
				fn(n, 12.f);
	for (int ds = -1; ds <= 1; ++ds)
		for (int dz = -1; dz <= 1; ++dz)
			for (int dx = -1; dx <= 1; ++dx) {
				if (dx == 0 && dz == 0)
					continue;
				const Ref n{r.storey + ds, r.x + dx, r.z + dz};
				if (!passable(n))
					continue;
				// En diagonale, les deux côtés doivent être libres (pas de coin de mur coupé).
				if (dx != 0 && dz != 0 && (!passable({n.storey, r.x + dx, r.z}) || !passable({n.storey, r.x, r.z + dz})))
					continue;
				const Cell &c = m_cells[Index(n)];
				const float barrier = pass == Pass::Furniture && !Open(c) ? 14.f : 0.f; // le moins d'obstacles possible
				fn(n, (dx != 0 && dz != 0 ? 1.4142f : 1.f) + (c.door != 0 ? 0.8f : 0.f) + 2.f * std::abs(c.height - from.height) + barrier);
			}
}

bool NavGrid::Straight(const Ref &a, const Ref &b) const {
	if (a.storey != b.storey)
		return false;
	const float height = m_cells[Index(a)].height;
	const int steps = std::max(std::abs(b.x - a.x), std::abs(b.z - a.z)) * 3;
	for (int i = 0; i <= steps; ++i) {
		const float t = steps > 0 ? float(i) / float(steps) : 0.f;
		const float x = float(a.x) + float(b.x - a.x) * t, z = float(a.z) + float(b.z - a.z) * t;
		for (const float ox : {-0.3f, 0.3f}) // largeur du corps
			for (const float oz : {-0.3f, 0.3f}) {
				const Cell *c = At({a.storey, int(std::floor(x + ox + 0.5f)), int(std::floor(z + oz + 0.5f))});
				if (!c || !Open(*c) || c->door != 0 || std::abs(c->height - height) > 0.02f)
					return false;
			}
	}
	return true;
}

std::vector<NavGrid::Ref> NavGrid::Search(const Ref &start, const Ref &goal, Pass pass) const {
	// Tampons gardés d'un appel à l'autre : une marque évite de les effacer.
	thread_local std::vector<float> cost;
	thread_local std::vector<uint32_t> parent, mark;
	thread_local uint32_t stamp = 0;
	if (mark.size() != m_cells.size()) {
		mark.assign(m_cells.size(), 0);
		cost.assign(m_cells.size(), 0.f);
		parent.assign(m_cells.size(), 0);
		stamp = 0;
	}
	if (++stamp == 0) {
		std::fill(mark.begin(), mark.end(), 0u);
		stamp = 1;
	}
	const math::FVector3 target = Center(goal);
	const auto guess = [&](const Ref &r) {
		const math::FVector3 c = Center(r);
		return (std::hypot(c.x - target.x, c.z - target.z) + 2.f * std::abs(c.y - target.y)) / kCell;
	};
	using Open_ = std::pair<float, uint32_t>;
	std::priority_queue<Open_, std::vector<Open_>, std::greater<>> open;
	const uint32_t first = uint32_t(Index(start)), last = uint32_t(Index(goal));
	mark[first] = stamp;
	cost[first] = 0.f;
	parent[first] = first;
	open.push({guess(start), first});
	bool found = false;
	while (!open.empty()) {
		const auto [f, i] = open.top();
		open.pop();
		if (i == last) {
			found = true;
			break;
		}
		const Ref r = FromIndex(i);
		if (f > cost[i] + guess(r) + 1e-3f)
			continue; // entrée périmée
		ForNeighbours(r, pass, [&](const Ref &n, float step) {
			const uint32_t k = uint32_t(Index(n));
			const float c = cost[i] + step;
			if (mark[k] == stamp && cost[k] <= c)
				return;
			mark[k] = stamp;
			cost[k] = c;
			parent[k] = i;
			open.push({c + guess(n), k});
		});
	}
	if (!found)
		return {};
	std::vector<Ref> cells;
	for (uint32_t i = last;; i = parent[i]) {
		cells.push_back(FromIndex(i));
		if (i == first)
			break;
	}
	std::reverse(cells.begin(), cells.end());
	return cells;
}

std::vector<math::FVector3> NavGrid::Smoothed(const std::vector<Ref> &cells) const {
	std::vector<math::FVector3> path;
	for (size_t i = 0; i + 1 < cells.size();) {
		size_t j = i + 1;
		while (j + 1 < cells.size() && j - i < 40 && Straight(cells[i], cells[j + 1]))
			++j;
		path.push_back(Center(cells[j]));
		i = j;
	}
	return path;
}

std::vector<math::FVector3> NavGrid::FindPath(const math::FVector3 &from, const math::FVector3 &to) const {
	const auto start = Locate(Nearest(from)), goal = Locate(Nearest(to));
	if (!start || !goal)
		return {};
	if (*start == *goal)
		return {Center(*goal)};
	return Smoothed(Search(*start, *goal, Pass::Open));
}

std::vector<math::FVector3> NavGrid::Approach(const math::FVector3 &from, const math::FVector3 &to, Barrier &barrier) const {
	const auto start = Locate(Nearest(from)), goal = Locate(Nearest(to));
	if (!start || !goal || *start == *goal)
		return {};
	std::vector<Ref> cells = Search(*start, *goal, Pass::Furniture);
	const auto shut = std::ranges::find_if(cells, [&](const Ref &r) { return !Open(m_cells[Index(r)]); });
	if (shut == cells.end())
		return {};
	const Cell &c = m_cells[Index(*shut)];
	barrier = {Center(*shut), Barred(c.door) ? c.door : uint16_t(0)};
	cells.erase(shut, cells.end());
	std::vector<math::FVector3> path = Smoothed(cells);
	if (path.empty())
		path.push_back(Center(*start));
	return path;
}

float NavGrid::PathLength(const math::FVector3 &from, const math::FVector3 &to) const {
	const std::vector<math::FVector3> path = FindPath(from, to);
	if (path.empty())
		return -1.f;
	float length = from.Distance(path.front());
	for (size_t i = 1; i < path.size(); ++i)
		length += path[i - 1].Distance(path[i]);
	return length;
}

int NavGrid::KeepReachable(const math::FVector3 &from) {
	const auto start = Locate(Nearest(from));
	std::vector<uint8_t> seen, free;
	const std::vector<Ref> first = start ? std::vector<Ref>{*start} : std::vector<Ref>{};
	(void)Flood(first, Pass::All, seen);
	const int kept = Flood(first, Pass::Rubble, free);
	for (size_t i = 0; i < m_cells.size(); ++i) {
		m_cells[i].walkable = m_cells[i].walkable && seen[i];
		m_cells[i].sealed = m_cells[i].walkable && !free[i];
	}
	return kept;
}

int NavGrid::Flood(std::vector<Ref> stack, Pass pass, std::vector<uint8_t> &seen) const {
	seen.assign(m_cells.size(), 0);
	for (const Ref &r : stack)
		seen[Index(r)] = 1;
	int reached = 0;
	while (!stack.empty()) {
		const Ref r = stack.back();
		stack.pop_back();
		++reached;
		ForNeighbours(r, pass, [&](const Ref &n, float) {
			if (uint8_t &s = seen[Index(n)]; !s) {
				s = 1;
				stack.push_back(n);
			}
		});
	}
	return reached;
}

int NavGrid::CountReachable(const math::FVector3 &from, bool digging) const {
	const auto start = Locate(Nearest(from));
	std::vector<uint8_t> seen;
	return start ? Flood({*start}, digging ? Pass::Rubble : Pass::Open, seen) : 0;
}

int NavGrid::CountOpen(bool digging) const noexcept {
	return int(std::ranges::count_if(m_cells, [&](const Cell &c) { return Allows(c, digging ? Pass::Rubble : Pass::Open); }));
}

std::vector<int> NavGrid::Regions(const math::FVector3 &at, float radius) const {
	const auto here = Locate(Nearest(at));
	if (!here)
		return {};
	const int reach = int(std::ceil(radius / kCell)), side = 2 * reach + 1;
	const int x0 = int(std::floor((at.x - m_minX) / kCell)) - reach, z0 = int(std::floor((at.z - m_minZ) / kCell)) - reach;
	const auto slot = [&](const Ref &r) { return size_t(r.z - z0) * size_t(side) + size_t(r.x - x0); };
	std::vector<int> label(size_t(side) * size_t(side), 0);
	std::vector<Ref> stack;
	int next = 0;
	for (int z = z0; z < z0 + side; ++z)
		for (int x = x0; x < x0 + side; ++x) {
			const Ref first{here->storey, x, z};
			const Cell *c = At(first);
			if (!c || !Allows(*c, Pass::Open) || label[slot(first)] != 0)
				continue;
			label[slot(first)] = ++next;
			stack.assign(1, first);
			while (!stack.empty()) {
				const Ref r = stack.back();
				stack.pop_back();
				ForNeighbours(r, Pass::Open, [&](const Ref &n, float) {
					if (n.storey != here->storey || n.x < x0 || n.z < z0 || n.x >= x0 + side || n.z >= z0 + side || label[slot(n)] != 0)
						return;
					label[slot(n)] = next;
					stack.push_back(n);
				});
			}
		}
	return label;
}

void NavGrid::Unseal() {
	// De proche en proche, depuis les cellules libres qui touchent un recoin fermé.
	std::vector<Ref> stack;
	for (size_t i = 0; i < m_cells.size(); ++i)
		if (m_cells[i].sealed && m_cells[i].crowd == 0) {
			bool beside = false;
			ForNeighbours(FromIndex(i), Pass::Rubble, [&](const Ref &, float) { beside = true; });
			if (beside)
				stack.push_back(FromIndex(i));
		}
	for (const Ref &r : stack)
		m_cells[Index(r)].sealed = false;
	while (!stack.empty()) {
		const Ref r = stack.back();
		stack.pop_back();
		ForNeighbours(r, Pass::All, [&](const Ref &n, float) {
			if (Cell &c = m_cells[Index(n)]; c.sealed && c.crowd == 0) {
				c.sealed = false;
				stack.push_back(n);
			}
		});
	}
}

void NavGrid::SetBarred(uint16_t door, bool barred) {
	if (door >= m_barred.size())
		m_barred.resize(size_t(door) + 1, 0);
	m_barred[door] = barred;
}

void NavGrid::ClearRubble(uint16_t rubble) noexcept {
	for (Cell &c : m_cells)
		if (c.rubble == rubble)
			c.rubble = 0;
}

} // namespace mute
