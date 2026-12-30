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

template <typename Fn> void NavGrid::ForNeighbours(const Ref &r, bool throughRubble, Fn &&fn) const {
	const Cell &from = m_cells[Index(r)];
	const auto passable = [&](const Ref &n) {
		const Cell *c = At(n);
		return c && (throughRubble ? c->walkable : Open(*c)) && std::abs(c->height - from.height) <= kMaxStep;
	};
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
				fn(n, (dx != 0 && dz != 0 ? 1.4142f : 1.f) + (c.door != 0 ? 0.8f : 0.f) + 2.f * std::abs(c.height - from.height));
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

std::vector<math::FVector3> NavGrid::FindPath(const math::FVector3 &from, const math::FVector3 &to) const {
	const auto start = Locate(Nearest(from)), goal = Locate(Nearest(to));
	if (!start || !goal)
		return {};
	if (*start == *goal)
		return {Center(*goal)};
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
	const math::FVector3 target = Center(*goal);
	const auto guess = [&](const Ref &r) {
		const math::FVector3 c = Center(r);
		return (std::hypot(c.x - target.x, c.z - target.z) + 2.f * std::abs(c.y - target.y)) / kCell;
	};
	using Open_ = std::pair<float, uint32_t>;
	std::priority_queue<Open_, std::vector<Open_>, std::greater<>> open;
	const uint32_t first = uint32_t(Index(*start)), last = uint32_t(Index(*goal));
	mark[first] = stamp;
	cost[first] = 0.f;
	parent[first] = first;
	open.push({guess(*start), first});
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
		ForNeighbours(r, false, [&](const Ref &n, float step) {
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
	// Lissage : on garde un point seulement si la ligne droite vers le suivant est barrée.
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
	std::vector<uint8_t> seen(m_cells.size(), 0);
	int kept = 0;
	if (const auto start = Locate(Nearest(from))) {
		std::vector<Ref> stack{*start};
		seen[Index(*start)] = 1;
		while (!stack.empty()) {
			const Ref r = stack.back();
			stack.pop_back();
			++kept;
			ForNeighbours(r, true, [&](const Ref &n, float) {
				if (uint8_t &s = seen[Index(n)]; !s) {
					s = 1;
					stack.push_back(n);
				}
			});
		}
	}
	for (size_t i = 0; i < m_cells.size(); ++i)
		if (!seen[i])
			m_cells[i].walkable = false;
	return kept;
}

void NavGrid::ClearRubble(uint16_t rubble) noexcept {
	for (Cell &c : m_cells)
		if (c.rubble == rubble)
			c.rubble = 0;
}

} // namespace mute
