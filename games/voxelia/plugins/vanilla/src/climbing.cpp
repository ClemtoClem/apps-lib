// Grimper : échelles et lianes (blocs à l'étiquette « climbable »).
//
// Avancer ou sauter : on monte. Accroupi : on reste en place. Sinon on descend doucement. La gravité est coupée
// dans survival.cpp tant que « climbing » est posé ; une descente n'est pas une chute (« climbed_at »).
#include "vanilla.hpp"

namespace vanilla {

namespace {

struct Climbable {
	std::map<BlockId, bool> blocks;
};
bool CanClimb(Vec3 at) {
	const BlockId id = world::At(at.X(), at.Y(), at.Z());
	auto &known = State<Climbable>().blocks;
	const auto it = known.find(id);
	return it != known.end() ? it->second : known.emplace(id, content::BlockHasTag(world::Name(id), "climbable")).first->second;
}

void Climb(Entity p) {
	const auto body = entity::GetBody(p);
	if (!body)
		return;
	const Vec3 at = entity::Pos(p), v = entity::Velocity(p);
	const bool was = entity::Prop(p, "climbing").Truthy();
	const bool on = !body->flying && (CanClimb({at.x, at.y - body->half.y + 0.1, at.z}) || CanClimb(at)) && features::Enabled("vanilla:climbing");
	if (on != was)
		entity::SetProp(p, "climbing", on);
	if (!on) {
		if (was && v.y > 1) // arrivé en haut : petit élan pour passer le rebord
			entity::SetVelocity(p, {v.x, 4.5, v.z});
		return;
	}
	entity::SetProp(p, "climbed_at", game::Tick());
	const double speed = features::Num("vanilla:climbing", "speed", 3);
	const player::Input keys = player::GetInput();
	const double vy = keys.jump || keys.forward > 0 ? speed : keys.sneak ? 0 : -0.6 * speed;
	entity::SetVelocity(p, {v.x, vy, v.z});
}

} // namespace

void RegisterClimbing() {
	voxel::System("climbing", [](double) { std::ranges::for_each(entity::Players(), Climb); }, {.perPlayer = true});
}

} // namespace vanilla
