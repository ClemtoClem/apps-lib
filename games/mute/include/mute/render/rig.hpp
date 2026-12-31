#pragma once
/**
 * @file rig.hpp
 * @brief Animation par le code des robots et des créatures : chaque partie d'un modèle tourne autour
 *        de son pivot, d'après la vitesse, la posture et l'intention lues dans la simulation.
 */
#include <functional>
#include <map>

#include "mute/core/world.hpp"
#include "mute/render/model_library.hpp"

namespace mute {

/// Reçoit chaque maillage à dessiner et sa matrice.
using PartSink = std::function<void(const ModelMesh &mesh, const math::FMatrix4 &world)>;

class Rigs {
public:
	/// Repères où accrocher ce que porte un robot : paume droite, ceinture.
	struct Grip {
		math::FMatrix4 hand, belt;
	};
	/// Avance les cycles de marche ; à appeler une fois par image et par personnage.
	Grip DrawRobot(const Model &model, const PlayerView &player, bool holding, float dt, const PartSink &sink);
	/// Robot assis en `feet`, tourné vers `yaw` ; `sway` : ballottement du véhicule (rad).
	static void DrawSeated(const Model &model, uint16_t id, const math::FVector3 &feet, float yaw, float time, float sway, const PartSink &sink);
	void DrawMonster(const Model &model, const MonsterView &monster, float time, float dt, const PartSink &sink);
	void Clear() { m_motion.clear(); }

private:
	struct Motion {
		float phase = 0.f; ///< cycle de marche (rad)
		float pace = 0.f;  ///< vitesse lissée (m/s)
		float hold = 0.f, crouch = 0.f, down = 0.f, reach = 0.f, open = 0.f, alert = 0.f;
		math::FVector3 last{};
		float yaw = 0.f;
		bool started = false;
	};
	std::map<uint32_t, Motion> m_motion; ///< robots : id ; créatures : id + 65536
};

} // namespace mute
