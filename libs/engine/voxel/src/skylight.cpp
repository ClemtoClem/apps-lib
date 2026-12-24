#include "voxel/skylight.hpp"

#include <algorithm>
#include <vector>

namespace voxel {

void SpreadSkyLight(std::span<const uint8_t> cost, int size, std::span<const uint8_t> open, std::span<uint8_t> out) {
	const size_t s = size_t(size), layer = s * s;
	std::fill(out.begin(), out.end(), uint8_t{0});
	static thread_local std::vector<uint32_t> queue;
	queue.clear();
	// 1) Descente verticale depuis le ciel.
	for (size_t c = 0; c < layer; ++c) {
		if (!open[c])
			continue;
		int level = 15;
		for (size_t y = s; y-- > 0;) {
			const size_t i = y * layer + c;
			if (cost[i] == kLightOpaque)
				break;
			level -= cost[i];
			if (level <= 0)
				break;
			out[i] = uint8_t(level);
			queue.push_back(uint32_t(i));
		}
	}
	// 2) Diffusion : chaque cellule garde le plus fort niveau reçu.
	for (size_t head = 0; head < queue.size(); ++head) {
		const size_t i = queue[head];
		const int level = out[i];
		if (level <= 1)
			continue;
		const size_t x = i % s, z = (i / s) % s, y = i / layer;
		auto push = [&](size_t j) {
			if (cost[j] == kLightOpaque)
				return;
			const int next = level - 1 - cost[j];
			if (next <= int(out[j]))
				return;
			out[j] = uint8_t(next);
			queue.push_back(uint32_t(j));
		};
		if (x > 0) push(i - 1);
		if (x + 1 < s) push(i + 1);
		if (z > 0) push(i - s);
		if (z + 1 < s) push(i + s);
		if (y > 0) push(i - layer);
		if (y + 1 < s) push(i + layer);
	}
}

} // namespace voxel
