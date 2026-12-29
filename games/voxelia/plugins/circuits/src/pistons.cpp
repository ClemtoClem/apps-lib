// Pistons. L'avant d'un piston est le « haut » de son orientation ; déployé, il occupe deux cases (corps et tête).
#include "circuits.hpp"

namespace circuits {

namespace {

enum class Kind { Free, Fragile, Movable, Fixed };

struct Kinds {
	std::map<BlockId, Kind> known;
};

Kind KindOf(Cell c) {
	const BlockId id = At(c);
	if (id == kAir)
		return Kind::Free;
	auto &known = State<Kinds>().known;
	if (const auto it = known.find(id); it != known.end())
		return it->second;
	const std::string name = world::Name(id);
	const Value def = content::Get("block", name);
	const Part &p = PartOf(id);
	const Value fixed = content::Config("circuits.fixed");
	const auto listed = [&] {
		return std::ranges::any_of(fixed.Items(), [&](const Value &v) {
			const std::string t = v.ToString();
			return t == name || (t.starts_with('#') && content::BlockHasTag(name, std::string_view(t).substr(1)));
		});
	};
	Kind kind = Kind::Movable;
	if (const world::BlockInfo info = world::Info(c.x, c.y, c.z); info.liquid)
		kind = Kind::Free;
	else if (p.role == Role::Head || (p.role == Role::Piston && p.on) || listed() || def["container"] || def["furnace"] || def["parts"] || def["partOf"] || def["portal"] || def["gameplay"].Num("hardness", 1) < 0)
		kind = Kind::Fixed;
	else if (!info.solid || p.attached || p.floor)
		kind = Kind::Fragile;
	return known.emplace(id, kind).first->second;
}

/// Pousse ce qui se tient dans les cases que les blocs vont occuper, et ce qui est posé dessus.
void Carry(const std::vector<Cell> &cells, Cell dir) {
	if (cells.empty())
		return;
	std::vector<Entity> moved;
	for (const Cell c : cells)
		for (const Entity e : world::Near(c.Center(), 2.5)) {
			const auto at = entity::FindPos(e);
			const auto body = entity::GetBody(e);
			if (!at || !body || std::ranges::contains(moved, e))
				continue;
			const Vec3 d = *at - c.Center();
			const bool inside = std::abs(d.x) < 0.49 + body->half.x && std::abs(d.y) < 0.49 + body->half.y && std::abs(d.z) < 0.49 + body->half.z;
			if (inside)
				moved.push_back(e);
		}
	for (const Entity e : moved) {
		entity::SetPos(e, entity::Pos(e) + Vec3{dir.x * 1.02, dir.y * 1.02, dir.z * 1.02});
		if (dir.y > 0)
			entity::Impulse(e, {0, 5, 0});
	}
}

bool Extend(Cell c, const Part &p, int orient) {
	const Cell dir = UpOf(orient);
	const int most = int(features::Num("circuits:pistons", "maxPush", 12));
	std::vector<Cell> line; // cases poussées, de la plus proche à la plus lointaine
	for (Cell at = c + dir;; at = at + dir) {
		if (!world::Loaded(at))
			return false;
		const Kind kind = KindOf(at);
		if (kind == Kind::Free)
			break;
		if (kind == Kind::Fixed || int(line.size()) >= most)
			return false;
		if (kind == Kind::Fragile) {
			Break(at);
			break;
		}
		line.push_back(at);
	}
	std::vector<Cell> filled{c + dir};
	for (const Cell at : line)
		filled.push_back(at + dir);
	for (size_t i = line.size(); i-- > 0;) {
		const Cell at = line[i], to = at + dir;
		(void)world::Set(to.x, to.y, to.z, At(at), world::Param(at));
	}
	const Cell front = c + dir;
	(void)world::Set(front.x, front.y, front.z, p.head, orient);
	(void)world::Set(c.x, c.y, c.z, p.other, orient);
	Carry(filled, dir);
	Touch(c);
	for (const Cell at : filled)
		Touch(at);
	return true;
}

void Retract(Cell c, const Part &p, int orient) {
	const Cell dir = UpOf(orient), front = c + dir, far = front + dir;
	(void)world::Set(c.x, c.y, c.z, p.other, orient);
	if (PartAt(front).role == Role::Head)
		(void)world::Set(front, "vanilla:air");
	if (p.sticky && world::Loaded(far) && KindOf(far) == Kind::Movable && At(front) == kAir) {
		(void)world::Set(front.x, front.y, front.z, At(far), world::Param(far));
		(void)world::Set(far, "vanilla:air");
		Touch(far);
	}
	Touch(c);
	Touch(front);
}

} // namespace

void MovePiston(Cell c, bool out) {
	const Part p = PartAt(c);
	const int orient = world::Param(c);
	if (out) {
		if (Extend(c, p, orient))
			game::Sound("circuits:piston_extend", c.Center(), 0.6);
	} else {
		Retract(c, p, orient);
		game::Sound("circuits:piston_retract", c.Center(), 0.6);
	}
}

/// Corps ou tête cassés : l'autre moitié disparaît avec.
void PistonBroken(Cell c, std::string_view block, int orient) {
	const Part &p = PartOf(world::Find(block).value_or(kAir));
	const Cell dir = UpOf(orient), rest = p.role == Role::Head ? c - dir : c + dir;
	const Part &half = PartAt(rest);
	if ((p.role == Role::Head && half.role == Role::Piston && half.on) || (p.role == Role::Piston && p.on && half.role == Role::Head)) {
		(void)world::Set(rest, "vanilla:air");
		Touch(rest);
	}
}

} // namespace circuits
