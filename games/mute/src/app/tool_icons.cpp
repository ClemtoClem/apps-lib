// Définitions de tool_icons.hpp
#include "tool_icons.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace mute {

void DrawToolIcon(sdl3::Canvas &c, const sdl3::FRect &r, ItemKind kind, sdl3::Color color) {
	// Repère de -1 à 1, x à droite, y vers le bas ; les outils longs sont couchés sur la diagonale.
	const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, k = std::min(r.w, r.h) * 0.5f, pen = std::max(1.4f, k * 0.15f);
	const auto line = [&](std::initializer_list<sdl3::FPoint> points, float width = 1.f, bool tilted = true) {
		std::vector<float> xy;
		for (const sdl3::FPoint &p : points) {
			const float x = tilted ? (p.x - p.y) * 0.7071f : p.x, y = tilted ? (p.x + p.y) * 0.7071f : p.y;
			xy.push_back(cx + x * k);
			xy.push_back(cy - y * k);
		}
		c.Polyline(xy.data(), xy.size() / 2, color, pen * width);
	};
	const auto ring = [&](float x, float y, float radius, float width = 1.f) {
		std::vector<float> xy;
		for (int i = 0; i <= 20; ++i) {
			const float a = float(i) * 0.314159f;
			xy.push_back(cx + (x + std::cos(a) * radius) * k);
			xy.push_back(cy - (y + std::sin(a) * radius) * k);
		}
		c.Polyline(xy.data(), xy.size() / 2, color, pen * width);
	};
	switch (kind) {
	case ItemKind::Wrench:
		line({{-0.95f, 0.f}, {0.4f, 0.f}}, 1.9f);
		line({{0.98f, 0.34f}, {0.62f, 0.36f}, {0.4f, 0.12f}, {0.4f, -0.12f}, {0.62f, -0.36f}, {0.98f, -0.34f}}, 1.5f);
		break;
	case ItemKind::Screwdriver:
		line({{-0.98f, 0.f}, {-0.25f, 0.f}}, 3.4f);
		line({{-0.2f, 0.f}, {0.95f, 0.f}}, 1.1f);
		line({{0.95f, 0.14f}, {0.95f, -0.14f}}, 1.1f);
		break;
	case ItemKind::Fuse:
		line({{-0.55f, 0.3f}, {0.55f, 0.3f}, {0.55f, -0.3f}, {-0.55f, -0.3f}, {-0.55f, 0.3f}}, 1.f, false);
		line({{-0.95f, 0.f}, {-0.55f, 0.f}}, 1.6f, false);
		line({{0.55f, 0.f}, {0.95f, 0.f}}, 1.6f, false);
		line({{-0.3f, 0.f}, {-0.1f, 0.12f}, {0.1f, -0.12f}, {0.3f, 0.f}}, 0.8f, false);
		break;
	case ItemKind::Wire:
		ring(0.f, 0.05f, 0.78f);
		ring(0.f, 0.05f, 0.5f);
		line({{0.52f, -0.52f}, {0.8f, -0.8f}, {0.95f, -0.62f}}, 1.f, false);
		break;
	case ItemKind::ValveKey:
		line({{-0.75f, 0.f}, {0.7f, 0.f}}, 1.3f);
		line({{-0.75f, 0.55f}, {-0.75f, -0.55f}}, 1.6f);
		line({{0.62f, 0.f}, {0.95f, 0.f}}, 3.f);
		break;
	case ItemKind::Multimeter:
		line({{-0.6f, 0.92f}, {0.6f, 0.92f}, {0.6f, -0.92f}, {-0.6f, -0.92f}, {-0.6f, 0.92f}}, 1.f, false);
		line({{-0.34f, 0.5f}, {0.34f, 0.5f}}, 2.4f, false);
		ring(0.f, -0.3f, 0.27f);
		line({{0.f, -0.3f}, {0.14f, -0.12f}}, 1.f, false);
		break;
	case ItemKind::Plunger:
		line({{-0.98f, 0.f}, {0.2f, 0.f}}, 1.3f);
		line({{0.85f, 0.5f}, {0.4f, 0.42f}, {0.18f, 0.f}, {0.4f, -0.42f}, {0.85f, -0.5f}, {0.85f, 0.5f}}, 1.2f);
		break;
	default: break;
	}
}

} // namespace mute
