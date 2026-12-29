#include "vanilla.hpp"

namespace vanilla {

namespace {
std::string NameKey(std::string_view category, std::string_view id) {
	std::string dotted(id);
	std::ranges::replace(dotted, ':', '.');
	return std::format("{}.{}.name", category, dotted);
}
} // namespace

std::string NameMessage(std::string_view category, std::string_view id) {
	return content::Text(category, id);
}

std::string ItemMessage(std::string_view id) { return NameMessage(content::Get("item", id) ? "item" : "block", id); }

std::string TitleMessage(std::string_view block, std::string_view title) {
	const std::string key = NameKey("block", block);
	return !block.empty() && i18n::Has(key) ? i18n::Msg(key) : std::string(title);
}

std::optional<world::Hit> Aim(Entity who, double reach) { return world::Raycast(player::Eye(), entity::Forward(who), reach); }

std::optional<int> GroundBetween(int x, int z, int top, int bottom) {
	bool openAbove = !world::Info(x, top + 1, z).solid;
	for (int y = top; y >= bottom; --y) {
		const bool solid = world::Info(x, y, z).solid;
		if (solid && openAbove)
			return y;
		openAbove = !solid;
	}
	return std::nullopt;
}

double Timer(Entity e, std::string_view key, double dt) {
	const double t = entity::Prop(e, key).AsNumber() - dt;
	entity::SetProp(e, key, t);
	return t;
}

double GoToward(Entity e, Vec3 target, double speed) {
	const Vec3 d = target - entity::Pos(e);
	const double distance = std::max(0.01, std::hypot(d.x, d.z));
	entity::Move(e, d.x / distance, d.z / distance, speed);
	entity::LookToward(e, d.x, d.z);
	return distance;
}

void Melee(Entity e, Entity target, const Value &params, double dt) {
	constexpr double kReach = 2.6;
	if (Timer(e, "attack_cd", dt) > 0 || DistanceSq(entity::Pos(e), entity::Pos(target)) >= kReach * kReach)
		return;
	entity::Animate(e, "attack");
	entity::Damage(target, params.Num("damage"), e);
	if (params["effect"])
		entity::Effect(target, params.Str("effect"), 8);
	entity::SetProp(e, "attack_cd", 1.1);
}

} // namespace vanilla
