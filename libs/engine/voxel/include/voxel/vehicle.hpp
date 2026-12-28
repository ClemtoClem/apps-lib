// voxel/vehicle.hpp — véhicule à roues : châssis suspendu, pneus et moteur.
//
// L'entité garde sa boîte droite (`Body`) pour les murs et le sol ; le châssis repose sur ses roues par
// des ressorts. Chaque roue pousse selon le sol qu'elle trouve sous elle : la hauteur, le tangage et le
// roulis viennent de l'équilibre de ces forces autour du centre de gravité. Une roue dans le vide ne
// porte plus rien, et le véhicule penche de ce côté.
//
// Repère du véhicule : +x à droite, +y en haut, −z devant ; origine au sol, au milieu.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include <dataio/json.hpp>
#include <math/math.hpp>

#include "entities.hpp"
#include "model.hpp"

namespace voxel {

class World;

struct VehicleWheel {
	std::string part;		   // partie du modèle qui tourne (facultative)
	math::FVector3 position{}; // centre de la roue
	float radius = 0.25f;
	bool steered = false, driven = true;
};

/// Section « vehicle » d'une entité.
struct VehicleDef {
	std::vector<VehicleWheel> wheels;
	// engine
	float topSpeed = 15.f, reverseSpeed = 5.f; // m/s
	float acceleration = 9.f, braking = 22.f, coasting = 5.f; // m/s²
	// steering
	float steerAngle = 30.f;   // braquage (degrés)
	float steerResponse = 7.f; // rapidité du volant (1/s)
	float highSpeedSteer = 0.6f; // part du braquage gardée à pleine vitesse
	std::string steerPart;		 // volant
	float steerTilt = 0.f;		 // inclinaison de sa colonne (degrés ; 0 : face au pilote, 90 : guidon vertical)
	float steerRatio = 2.5f;	 // tours du volant par rapport aux roues
	// tyres
	float grip = 1.5f;	// adhérence latérale, en part de la gravité
	float drift = 0.3f; // part gardée au frein à main
	// suspension
	float frequency = 2.6f; // raideur : oscillations par seconde
	float damping = 0.5f;	// 0 : rebondit, 1 : aucun rebond
	float travel = 0.2f;	// débattement avant la butée
	// chassis
	math::FVector3 centreOfMass{0.f, 0.35f, 0.f};
	math::FVector3 size{1.7f, 1.f, 2.4f}; // encombrement : inertie et dessous de caisse
	float clearance = 0.12f;	// garde au sol
	float maxTilt = 60.f;		// degrés
	float slopeEffect = 0.35f;	// part de la gravité qui freine ou entraîne en pente
	float stepHeight = 0.6f;	// marche franchie

	[[nodiscard]] float Wheelbase() const noexcept;
};

/// Lit la section « vehicle » ; roue sans « position » : place et rayon pris dans la partie du modèle
/// (face vers +Z, posé sur y = 0), à l'échelle `scale`. Vide : pas de véhicule, ou aucune roue.
[[nodiscard]] std::optional<VehicleDef> ParseVehicle(const dataio::NodePtr &json, const Model *model, float scale);
/// Boîte d'une partie du modèle dans le repère du véhicule.
[[nodiscard]] std::optional<math::FAABB> VehiclePartBounds(const Model &model, std::string_view part, float scale);

struct VehicleInput {
	float throttle = 0.f; // −1 : recule ou freine, 1 : avance
	float steer = 0.f;	  // −1 : gauche, 1 : droite
	bool brake = false, handbrake = false;
	float power = 1.f; // multiplie vitesse de pointe et accélération
	float grip = 1.f;  // adhérence du sol
};

/// Position et inclinaison du châssis.
struct VehiclePose {
	math::FVector3 origin{}, centre{}; // point fixe des rotations : dans le monde, dans le véhicule
	float yaw = 0.f;
	float pitch = 0.f; // > 0 : l'avant se lève
	float roll = 0.f;  // > 0 : la droite se lève

	[[nodiscard]] math::FVector3 Direction(math::FVector3 local) const noexcept;
	[[nodiscard]] math::FVector3 Point(const math::FVector3 &local) const noexcept { return origin + Direction(local - centre); }
	[[nodiscard]] math::FVector3 LocalDirection(math::FVector3 world) const noexcept;
	[[nodiscard]] math::FVector3 LocalPoint(const math::FVector3 &world) const noexcept { return LocalDirection(world - origin) + centre; }
	[[nodiscard]] math::FMatrix4 Matrix() const noexcept;
	/// Entité sans roues : seul le cap compte.
	[[nodiscard]] static VehiclePose Upright(const Transform &t, const Body &body) noexcept;
};

struct VehicleState {
	struct Wheel {
		float ground = 0.f;	 // sol sous la roue
		float lift = 0.f;	 // déplacement de la roue par rapport au châssis
		float spin = 0.f;	 // rotation (radians)
		bool contact = false;
	};
	std::vector<Wheel> wheels;
	float height = 0.f, heave = 0.f; // bas du châssis (monde) et sa vitesse
	float pitch = 0.f, roll = 0.f, pitchRate = 0.f, rollRate = 0.f;
	float steer = 0.f; // braquage (radians)
	float speed = 0.f, slide = 0.f; // m/s, vers l'avant et vers la droite
	float impact = 0.f; // vitesse perdue contre un obstacle à ce pas
	float frontInWall = 0.f, backInWall = 0.f; // longueur de carrosserie entrée dans un mur
	bool ready = false;
	bool tipping = false; // centre de gravité au-dessus du vide
	VehicleInput input;

	[[nodiscard]] int Contacts() const noexcept;
	[[nodiscard]] VehiclePose Pose(const VehicleDef &def, const Transform &t) const noexcept;

	// Mesures du pas précédent.
	math::FVector3 lastPosition{}, lastVelocity{};
	float lastYaw = 0.f, climb = 0.f, forwardAccel = 0.f, sideAccel = 0.f;
	bool lastGround = false;
};

/// Moteur, freins, direction et adhérence : règle la vitesse et le cap de l'entité selon `state.input`.
void DriveVehicle(const VehicleDef &def, VehicleState &state, Transform &t, Velocity &v, Body &body, float dt);
/// Châssis sur ses ressorts, d'après le terrain sous les roues. Sur un client, l'entité est déplacée par le
/// serveur : ce pas suffit à l'incliner, et `measureSteer` retrouve le braquage dans la trajectoire.
void SuspendVehicle(const World &world, const VehicleDef &def, VehicleState &state, const Transform &t, const Body &body, float dt, bool measureSteer = false);
/// Roues (rotation, braquage, débattement) et volant ajoutés à la pose du modèle.
void PoseVehicleParts(const VehicleDef &def, const VehicleState &state, const Model &model, float scale, std::vector<PartOffset> &pose);

} // namespace voxel
