// Définitions de mute/core/systems.hpp
#include "mute/core/systems.hpp"

#include <algorithm>

namespace mute {

const SystemDefinition &SystemDef(SystemKind kind) noexcept {
	static constexpr std::array<SystemDefinition, size_t(SystemKind::Count)> kAll = {{
		{SystemKind::Hydraulic, "hydraulic", PropKind::Pump, 5.f, 62.f, 3200.f, SurfaceMaterial::Metal},
		{SystemKind::Electrical, "electrical", PropKind::ElectricCabinet, 4.f, 57.f, 7000.f, SurfaceMaterial::Electronics},
		{SystemKind::Electronic, "electronic", PropKind::ServerRack, 3.f, 52.f, 8000.f, SurfaceMaterial::Electronics},
	}};
	return kAll[std::min(size_t(kind), kAll.size() - 1)];
}

const char *EffectName(SystemEffect effect) noexcept {
	switch (effect) {
	case SystemEffect::OpenElevator: return "elevator";
	case SystemEffect::DrainWater: return "water";
	case SystemEffect::UnlockDoor: return "door";
	default: return "power";
	}
}

} // namespace mute
