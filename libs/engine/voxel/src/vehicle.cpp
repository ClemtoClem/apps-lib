#include "voxel/vehicle.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "voxel/world.hpp"

namespace voxel {

namespace {
constexpr float kGravity = 24.f; // celle de `World::SimulateEntities`

float Toward(float from, float to, float step) noexcept { return from < to ? std::min(to, from + step) : std::max(to, from - step); }

math::FVector3 Ahead(float yaw) noexcept { return {std::sin(yaw), 0.f, -std::cos(yaw)}; }
math::FVector3 Right(float yaw) noexcept { return {std::cos(yaw), 0.f, std::sin(yaw)}; }
} // namespace

float VehicleDef::Wheelbase() const noexcept {
	float lo = 1e9f, hi = -1e9f;
	for (const VehicleWheel &w : wheels) {
		lo = std::min(lo, w.position.z);
		hi = std::max(hi, w.position.z);
	}
	return std::max(hi - lo, 0.3f);
}

std::optional<math::FAABB> VehiclePartBounds(const Model &model, std::string_view part, float scale) {
	const auto box = PartBounds(model, part);
	if (!box)
		return std::nullopt;
	const math::FVector3 &lo = box->min, &hi = box->max;
	const float unit = scale / std::max(model.unitsPerBlock, 1.f);
	return math::FAABB{{-hi.x * unit, lo.y * unit, -hi.z * unit}, {-lo.x * unit, hi.y * unit, -lo.z * unit}}; // demi-tour : +Z → −Z
}

std::optional<VehicleDef> ParseVehicle(const dataio::NodePtr &json, const Model *model, float scale) {
	if (!json || !json->IsObject())
		return std::nullopt;
	VehicleDef def;
	const auto number = [&](const char *section, const char *key, float &out, float lo, float hi) {
		out = std::clamp((*(*json)[section])[key]->AsFloat(out), lo, hi);
	};
	const auto vector = [](const dataio::NodePtr &n, math::FVector3 &out) {
		if (!n->IsArray() || n->Size() < 3)
			return false;
		out = {(*n)[0]->AsFloat(), (*n)[1]->AsFloat(), (*n)[2]->AsFloat()};
		return true;
	};
	for (const dataio::NodePtr &w : (*json)["wheels"]->AsArray()) {
		VehicleWheel wheel;
		wheel.part = std::string((*w)["part"]->AsString());
		const auto bounds = model ? VehiclePartBounds(*model, wheel.part, scale) : std::nullopt;
		if (bounds) {
			wheel.position = bounds->Center();
			wheel.radius = bounds->Extent().y;
		}
		if (!vector((*w)["position"], wheel.position) && !bounds)
			continue; // ni partie, ni position
		wheel.radius = std::clamp((*w)["radius"]->AsFloat(wheel.radius), 0.05f, 4.f);
		wheel.steered = (*w)["steered"]->AsBool(false);
		wheel.driven = (*w)["driven"]->AsBool(true);
		def.wheels.push_back(std::move(wheel));
	}
	if (def.wheels.empty())
		return std::nullopt;
	number("engine", "topSpeed", def.topSpeed, 0.f, 100.f);
	number("engine", "reverseSpeed", def.reverseSpeed, 0.f, 100.f);
	number("engine", "acceleration", def.acceleration, 0.f, 200.f);
	number("engine", "braking", def.braking, 0.f, 200.f);
	number("engine", "coasting", def.coasting, 0.f, 200.f);
	number("steering", "angle", def.steerAngle, 0.f, 80.f);
	number("steering", "response", def.steerResponse, 0.1f, 60.f);
	number("steering", "highSpeed", def.highSpeedSteer, 0.f, 1.f);
	def.steerPart = std::string((*(*json)["steering"])["part"]->AsString());
	number("steering", "tilt", def.steerTilt, -90.f, 90.f);
	number("steering", "ratio", def.steerRatio, 0.f, 20.f);
	number("tyres", "grip", def.grip, 0.f, 10.f);
	number("tyres", "drift", def.drift, 0.f, 1.f);
	number("suspension", "frequency", def.frequency, 0.5f, 8.f);
	number("suspension", "damping", def.damping, 0.f, 2.f);
	number("suspension", "travel", def.travel, 0.01f, 2.f);
	const dataio::NodePtr &chassis = (*json)["chassis"];
	(void)vector((*chassis)["centreOfMass"], def.centreOfMass);
	if (!vector((*chassis)["size"], def.size)) { // l'empattement et la voie, roues comprises
		def.size = {0.4f, 1.f, def.Wheelbase()};
		for (const VehicleWheel &w : def.wheels)
			def.size.x = std::max(def.size.x, 2.f * std::fabs(w.position.x));
	}
	number("chassis", "clearance", def.clearance, 0.f, 4.f);
	number("chassis", "maxTilt", def.maxTilt, 0.f, 80.f);
	number("chassis", "slopeEffect", def.slopeEffect, 0.f, 2.f);
	number("chassis", "stepHeight", def.stepHeight, 0.f, 4.f);
	return def;
}

// ── Pose ────────────────────────────────────────────────────────────────────

math::FVector3 VehiclePose::Direction(math::FVector3 v) const noexcept {
	const float cr = std::cos(roll), sr = std::sin(roll), cp = std::cos(pitch), sp = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
	v = {v.x * cr - v.y * sr, v.x * sr + v.y * cr, v.z};
	v = {v.x, v.y * cp - v.z * sp, v.y * sp + v.z * cp};
	return {v.x * cy - v.z * sy, v.y, v.x * sy + v.z * cy};
}

math::FVector3 VehiclePose::LocalDirection(math::FVector3 v) const noexcept {
	const float cr = std::cos(roll), sr = std::sin(roll), cp = std::cos(pitch), sp = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
	v = {v.x * cy + v.z * sy, v.y, -v.x * sy + v.z * cy};
	v = {v.x, v.y * cp + v.z * sp, -v.y * sp + v.z * cp};
	return {v.x * cr + v.y * sr, -v.x * sr + v.y * cr, v.z};
}

math::FMatrix4 VehiclePose::Matrix() const noexcept {
	math::FMatrix4 m = math::FMatrix4::Identity();
	for (int axis = 0; axis < 3; ++axis) {
		math::FVector3 unit{};
		unit[axis] = 1.f;
		const math::FVector3 to = Direction(unit);
		for (int row = 0; row < 3; ++row)
			m.m[axis][row] = to[row];
	}
	const math::FVector3 at = Point({});
	for (int row = 0; row < 3; ++row)
		m.m[3][row] = at[row];
	return m;
}

VehiclePose VehiclePose::Upright(const Transform &t, const Body &body) noexcept {
	return {.origin = t.position - math::FVector3{0.f, body.halfExtents.y, 0.f}, .yaw = t.yaw};
}

int VehicleState::Contacts() const noexcept { return int(std::ranges::count(wheels, true, &Wheel::contact)); }

VehiclePose VehicleState::Pose(const VehicleDef &def, const Transform &t) const noexcept {
	// Le centre de gravité reste à l'aplomb de l'entité : le châssis tourne autour de lui.
	VehiclePose pose{.centre = def.centreOfMass, .yaw = t.yaw, .pitch = pitch, .roll = roll};
	const math::FVector3 flat = Right(t.yaw) * def.centreOfMass.x - Ahead(t.yaw) * def.centreOfMass.z;
	pose.origin = {t.position.x + flat.x, height + def.centreOfMass.y, t.position.z + flat.z};
	return pose;
}

// ── Conduite ────────────────────────────────────────────────────────────────

void DriveVehicle(const VehicleDef &def, VehicleState &s, Transform &t, Velocity &velocity, Body &body, float dt) {
	if (dt <= 0.f || !s.ready)
		return;
	body.stepHeight = def.stepHeight;
	body.friction = 0.f; // les pneus s'en chargent
	body.jumpSpeed = 0.f; // un mur l'arrête : seules les créatures sautent les marches
	const VehicleInput &in = s.input;
	const math::FVector3 ahead = Ahead(t.yaw), right = Right(t.yaw);
	float v = velocity.value.Dot(ahead), side = velocity.value.Dot(right);
	const math::FVector3 lost{velocity.value.x - s.lastVelocity.x, 0.f, velocity.value.z - s.lastVelocity.z};
	s.impact = lost.Length();

	size_t driven = 0, driving = 0;
	for (size_t i = 0; i < def.wheels.size(); ++i)
		if (def.wheels[i].driven) {
			++driven;
			driving += s.wheels[i].contact;
		}
	const float touching = float(s.Contacts()) / float(def.wheels.size()), traction = driven ? float(driving) / float(driven) : 0.f;
	const float top = std::max(def.topSpeed * in.power, 0.1f), back = def.reverseSpeed * in.power;
	// En porte-à-faux, tout le poids tire vers le vide et les pneus ne retiennent presque rien.
	const float hold = s.tipping ? 0.12f : 1.f, weight = s.tipping ? 1.f : def.slopeEffect;
	const float tyres = def.grip * in.grip * kGravity * touching * hold * (in.handbrake ? def.drift : 1.f);

	// Tremplin : le véhicule quitte la pente avec l'élan qu'il y avait.
	if (s.lastGround && !body.onGround && s.climb > 1.5f && velocity.value.y <= 0.f)
		velocity.value.y = std::min(s.climb, 14.f);
	s.lastGround = body.onGround;

	const float throttle = std::clamp(in.throttle, -1.f, 1.f);
	const bool stopping = in.brake || (throttle < 0.f && v > 0.5f) || (throttle > 0.f && v < -0.5f);
	const float downhill = -kGravity * weight * std::sin(s.pitch) * touching;
	if (stopping || throttle == 0.f) {
		const float slowing = (stopping ? def.braking : def.coasting) * touching * hold;
		v = Toward(v + downhill * dt, 0.f, slowing * dt); // à l'arrêt, les freins tiennent la pente
	} else {
		const float limit = throttle > 0.f ? top : back, pace = std::fabs(v);
		// Le moteur faiblit près de sa vitesse de pointe ; au-delà, l'air freine.
		const float push = pace < limit ? def.acceleration * in.power * std::min(1.f, 6.f * (1.f - pace / std::max(limit, 0.1f))) * traction : -(pace - limit) * 2.f;
		v += (std::copysign(1.f, throttle) * push * std::fabs(throttle) + downhill) * dt;
	}
	// La carrosserie dépasse de la boîte de collision : contre un mur, elle s'arrête et ressort.
	const auto leave = [](float depth) { return std::min(depth * 8.f, 2.f); };
	if (s.frontInWall > 0.f && s.backInWall > 0.f)
		v = 0.f;
	else if (s.frontInWall > 0.f)
		v = std::min(v, -leave(s.frontInWall));
	else if (s.backInWall > 0.f)
		v = std::max(v, leave(s.backInWall));
	side -= kGravity * weight * std::sin(s.roll) * dt;
	side = Toward(side, 0.f, tyres * dt);

	const float pace = std::clamp(std::fabs(v) / top, 0.f, 1.f);
	const float wanted = std::clamp(in.steer, -1.f, 1.f) * def.steerAngle * math::DEG2RAD * math::Lerp(1.f, def.highSpeedSteer, pace);
	s.steer += (wanted - s.steer) * (1.f - std::exp(-def.steerResponse * dt));
	float turn = v * std::tan(s.steer) / def.Wheelbase() * (in.handbrake ? 1.35f : 1.f);
	if (const float most = def.grip * in.grip * kGravity * touching / std::max(std::fabs(v), 0.1f); std::fabs(turn) > most)
		turn = std::copysign(most, turn); // les pneus ne tournent pas plus court
	t.yaw += turn * dt;

	velocity.value.x = ahead.x * v + right.x * side;
	velocity.value.z = ahead.z * v + right.z * side;
	s.speed = v;
	s.slide = side;
	s.lastVelocity = velocity.value;
}

// ── Suspension ──────────────────────────────────────────────────────────────

void SuspendVehicle(const World &world, const VehicleDef &def, VehicleState &s, const Transform &t, const Body &body, float dt, bool measureSteer) {
	const float feet = t.position.y - body.halfExtents.y;
	const math::IVec3 cell = math::FloorToInt(t.position);
	if (dt <= 0.f || !world.IsLoaded(cell.x, cell.y, cell.z))
		return;
	// Le sol est relu au moins cinquante fois par seconde : un serveur fait des pas plus longs.
	if (const int parts = int(std::ceil(std::min(dt, 0.1f) * 50.f - 1e-3f)); parts > 1 && s.ready && (t.position - s.lastPosition).LengthSq() <= 16.f) {
		const math::FVector3 from = s.lastPosition;
		const float yaw = s.lastYaw, turn = std::remainder(t.yaw - yaw, math::TAU);
		for (int i = 1; i <= parts; ++i) {
			const float k = float(i) / float(parts);
			SuspendVehicle(world, def, s, {from + (t.position - from) * k, i == parts ? t.yaw : yaw + turn * k}, body, dt / float(parts), measureSteer);
		}
		return;
	}
	const size_t count = def.wheels.size();
	const bool fresh = !s.ready || s.wheels.size() != count || (t.position - s.lastPosition).LengthSq() > 16.f;
	if (fresh) { // apparition ou téléportation : posé à plat
		const VehicleInput input = s.input;
		s = {};
		s.input = input;
		s.wheels.resize(count);
		for (VehicleState::Wheel &w : s.wheels)
			w.ground = feet;
		s.height = feet;
		s.lastPosition = t.position;
		s.lastYaw = t.yaw;
		s.ready = true;
	}
	dt = std::min(dt, 0.05f);

	// Mouvement mesuré : élan vers l'avant et de côté, montée, braquage.
	const math::FVector3 moved = (t.position - s.lastPosition) * (1.f / dt);
	const float turning = std::remainder(t.yaw - s.lastYaw, math::TAU) / dt, along = moved.Dot(Ahead(t.yaw));
	const float easing = 1.f - std::exp(-10.f * dt);
	if (measureSteer) {
		s.forwardAccel += ((along - s.speed) / dt - s.forwardAccel) * easing * 0.5f;
		s.speed = along;
		s.steer += ((std::fabs(along) > 1.f ? std::atan(turning * def.Wheelbase() / along) : 0.f) - s.steer) * easing;
	} else {
		s.forwardAccel += ((s.speed - along) / dt * 0.5f - s.forwardAccel) * easing; // `speed` : vitesse voulue pour le pas suivant
	}
	s.sideAccel += (along * turning - s.sideAccel) * easing;
	s.climb += (moved.y - s.climb) * (1.f - std::exp(-20.f * dt));
	s.lastPosition = t.position;
	s.lastYaw = t.yaw;

	// Sol sous chaque pneu : un cercle roule sur le relief, trois points suffisent.
	const float pace = std::fabs(along), climbRate = 3.f + pace * 2.2f;
	const VehiclePose pose = s.Pose(def, t);
	std::vector<float> rising(count, 0.f);
	for (size_t i = 0; i < count; ++i) {
		const VehicleWheel &w = def.wheels[i];
		const math::FVector3 bottom = pose.Point(w.position - math::FVector3{0.f, w.radius, 0.f});
		const float highest = bottom.y + def.stepHeight + 0.15f;
		std::optional<float> ground;
		bool wall = false;
		for (const float k : {-0.7f, 0.f, 0.7f}) {
			const math::FVector3 at = pose.Point(w.position + math::FVector3{0.f, -w.radius, k * w.radius});
			const auto h = world.GroundHeight({at.x, highest, at.z}, 3.f + def.stepHeight);
			if (h && *h > highest + 1e-3f)
				wall = true; // la carrosserie s'en occupe
			else if (h)
				ground = std::max(ground.value_or(-1e9f), *h - w.radius * (1.f - std::sqrt(1.f - k * k)));
		}
		VehicleState::Wheel &wheel = s.wheels[i];
		const float before = wheel.ground, to = ground.value_or(wall ? before : -1e6f); // contre un mur, le pneu garde son sol
		wheel.ground = std::min(to, std::max(before, bottom.y - 0.5f) + climbRate * dt); // une marche se monte, elle ne téléporte pas
		if (wheel.contact && !fresh)
			rising[i] = std::clamp((wheel.ground - before) / dt, -pace * 2.f, pace * 2.f); // arrêté : le sol ne bouge pas
	}
	// Dessous de caisse : il se pose sur une arête quand les roues la dépassent.
	std::array<std::pair<math::FVector3, float>, 9> belly;
	for (size_t i = 0; i < belly.size(); ++i) {
		const math::FVector3 local{(float(i % 3) - 1.f) * def.size.x * 0.4f, def.clearance, (float(i / 3) - 1.f) * def.size.z * 0.4f};
		const math::FVector3 at = pose.Point(local);
		const auto h = world.GroundHeight({at.x, at.y + 0.5f, at.z}, 1.5f);
		belly[i] = {local, h && *h <= at.y + 0.5f ? *h : -1e6f};
	}

	// Pare-chocs : partie de la carrosserie entrée dans un mur, au-dessus de ce que les roues franchissent.
	const auto inWall = [&](float sign) {
		constexpr float kStep = 0.05f;
		const float bumper = def.size.z * 0.5f, reach = std::min(body.halfExtents.x, body.halfExtents.z);
		for (float z = reach; z < bumper; z += kStep)
			for (const float x : {-0.4f, 0.f, 0.4f}) {
				const math::FVector3 at = pose.Point({x * def.size.x, def.stepHeight + 0.1f, -sign * z});
				float top = 0.f;
				bool sloped = false;
				if (world.Collide({at - math::FVector3(1e-3f), at + math::FVector3(1e-3f)}, 1, -1.f, top, nullptr, &sloped) && !sloped)
					return bumper - z;
			}
		return 0.f;
	};
	s.frontInWall = inWall(1.f);
	s.backInWall = inWall(-1.f);

	const math::FVector3 heart = pose.Point(def.centreOfMass);
	s.tipping = !world.GroundHeight(heart, def.centreOfMass.y + def.stepHeight + 0.6f);

	const float gravity = measureSteer ? kGravity : kGravity * std::max(body.gravity, 0.f); // sur un client, la chute vient du serveur
	const float omega = math::TAU * def.frequency, spring = omega * omega / float(count), damper = 2.f * def.damping * omega / float(count);
	const float sag = kGravity / float(count) / spring;
	const float pitchInertia = std::max((def.size.z * def.size.z + def.size.y * def.size.y) / 12.f, 0.05f);
	const float rollInertia = std::max((def.size.x * def.size.x + def.size.y * def.size.y) / 12.f, 0.05f);
	const float limit = def.maxTilt * math::DEG2RAD;
	const float carried = s.height + moved.y * dt; // en l'air, la caisse monte et descend avec sa boîte
	const int steps = std::max(1, int(std::ceil(dt * 120.f)));
	const float h = dt / float(steps);
	for (int step = 0; step < steps; ++step) {
		const VehiclePose now = [&] {
			VehiclePose p = s.Pose(def, t);
			p.yaw = 0.f; // bras de levier dans le repère du véhicule
			return p;
		}();
		float lift = -gravity, pitching = 0.f, rolling = 0.f;
		const auto push = [&](const math::FVector3 &arm, float force) {
			lift += force;
			pitching += force * -arm.z / pitchInertia;
			rolling += force * arm.x / rollInertia;
		};
		const auto rate = [&](const math::FVector3 &arm) { return s.heave - s.pitchRate * arm.z + s.rollRate * arm.x; };
		int contacts = 0;
		for (size_t i = 0; i < count; ++i) {
			const VehicleWheel &w = def.wheels[i];
			const math::FVector3 arm = now.Direction(w.position - math::FVector3{0.f, w.radius, 0.f} - def.centreOfMass);
			const float squeeze = s.wheels[i].ground - (now.origin.y + arm.y); // > 0 : ressort écrasé
			VehicleState::Wheel &wheel = s.wheels[i];
			wheel.contact = squeeze > -sag;
			wheel.lift = std::clamp(squeeze, -std::min(def.travel, sag * 1.5f), def.travel);
			if (!wheel.contact)
				continue;
			++contacts;
			float force = spring * (squeeze + sag) + damper * (rising[i] - rate(arm));
			if (squeeze > def.travel) // butée
				force += spring * 5.f * (squeeze - def.travel);
			push(arm, std::max(force, 0.f));
		}
		for (const auto &[local, ground] : belly) {
			const math::FVector3 arm = now.Direction(local - def.centreOfMass);
			if (const float deep = ground - (now.origin.y + arm.y); deep > 0.f)
				push(arm, std::max(0.f, spring * 6.f * deep - damper * 2.f * rate(arm)));
		}
		// Transfert de charge : l'avant plonge au freinage, la caisse penche vers l'extérieur du virage.
		if (contacts > 0) {
			const float share = float(contacts) / float(count);
			pitching += std::clamp(s.forwardAccel, -30.f, 30.f) * def.centreOfMass.y * share * 0.5f / pitchInertia;
			rolling += std::clamp(s.sideAccel, -40.f, 40.f) * def.centreOfMass.y * share * 0.5f / rollInertia;
		} else { // en l'air, il se remet lentement à plat
			pitching -= s.pitch * 4.f + s.pitchRate * 1.5f;
			rolling -= s.roll * 4.f + s.rollRate * 1.5f;
		}
		s.heave = std::clamp(s.heave + lift * h, -50.f, 30.f);
		s.pitchRate = std::clamp(s.pitchRate + pitching * h, -12.f, 12.f);
		s.rollRate = std::clamp(s.rollRate + rolling * h, -12.f, 12.f);
		s.height += s.heave * h;
		const auto turn = [&](float &angle, float &speed) {
			angle += speed * h;
			if (std::fabs(angle) > limit) {
				angle = std::copysign(limit, angle);
				speed = 0.f;
			}
		};
		turn(s.pitch, s.pitchRate);
		turn(s.roll, s.rollRate);
	}
	if (!body.onGround && s.height < carried) {
		s.height = carried;
		s.heave = std::max(s.heave, std::clamp(moved.y, -50.f, 30.f));
	}
	// Le châssis ne s'éloigne pas de la boîte qui le porte.
	const float slack = (body.halfExtents.x + body.halfExtents.z) * 1.1f + 0.3f;
	if (const float kept = std::clamp(s.height, feet - slack, feet + 2.5f); kept != s.height) {
		s.height = kept;
		s.heave = std::clamp(moved.y, -50.f, 30.f);
	}
	for (size_t i = 0; i < count; ++i)
		s.wheels[i].spin = std::remainder(s.wheels[i].spin + along / def.wheels[i].radius * dt, math::TAU);
}

void PoseVehicleParts(const VehicleDef &def, const VehicleState &s, const Model &model, float scale, std::vector<PartOffset> &pose) {
	if (s.wheels.size() != def.wheels.size())
		return;
	pose.resize(std::max(pose.size(), model.parts.size()));
	const float unit = scale / std::max(model.unitsPerBlock, 1.f);
	const auto turn = [&](std::string_view name, const math::FVector3 &degrees, float lift) {
		const auto box = PartBounds(model, name);
		if (!box)
			return;
		for (size_t i = 0; i < model.parts.size(); ++i) {
			const ModelPart &part = model.parts[i];
			if (part.name != name)
				continue;
			// Autour du milieu de la pièce, où que soit son pivot.
			const math::FVector3 arm = box->Center() - part.pivot;
			pose[i].rotation += degrees;
			pose[i].position += RotateEuler(arm, part.rotation) - RotateEuler(arm, part.rotation + degrees) + math::FVector3{0.f, lift / std::max(unit, 1e-4f), 0.f};
		}
	};
	const float steer = -s.steer * math::RAD2DEG;
	for (size_t i = 0; i < def.wheels.size(); ++i)
		turn(def.wheels[i].part, {s.wheels[i].spin * math::RAD2DEG, def.wheels[i].steered ? steer : 0.f, 0.f}, s.wheels[i].lift);
	// Volant : autour de sa colonne inclinée, rendu en angles X puis Y puis Z.
	const float a = s.steer * def.steerRatio, tilt = def.steerTilt * math::DEG2RAD;
	const math::FVector3 axis{0.f, -std::sin(tilt), std::cos(tilt)};
	const auto around = [&](const math::FVector3 &v) { return v * std::cos(a) + axis.Cross(v) * std::sin(a) + axis * (axis.Dot(v) * (1.f - std::cos(a))); };
	const math::FVector3 x = around({1, 0, 0}), y = around({0, 1, 0}), z = around({0, 0, 1});
	turn(def.steerPart, math::FVector3{std::atan2(y.z, z.z), std::asin(std::clamp(-x.z, -1.f, 1.f)), std::atan2(x.y, x.x)} * math::RAD2DEG, 0.f);
}

} // namespace voxel
