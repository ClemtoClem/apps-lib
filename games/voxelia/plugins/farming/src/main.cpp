// Cultures : la pousse et les récoltes sont dans `blocks/crops.json` (« simulation.randomTick », « drops »).
// Ce fichier ajoute la récolte au clic droit (section « crop » d'un plant mûr), la faux et les graines de l'herbe.
#include <map>
#include <string>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

struct Crop {
	std::string again, item; ///< premier stade ; ce que donne la récolte
	int count = 1;
};
struct Fields {
	std::map<std::string, Crop> ripe; ///< par bloc mûr
	std::vector<std::string> seeds;	  ///< tout ce qui se sème
};

/// Récolte un plant mûr : une part sert à le replanter.
bool Harvest(Cell at) {
	const Fields &fields = State<Fields>();
	const auto it = fields.ripe.find(std::string(world::Get(at)));
	if (it == fields.ripe.end())
		return false;
	const Crop &crop = it->second;
	world::Set(at, crop.again);
	(void)world::Drop(crop.item, std::max(crop.count - 1, 1), at.Center());
	return true;
}

bool Use(const Event &ev) {
	const Cell at = ev.At();
	if (ev.Str("item") != "farming:scythe") {
		if (!Harvest(at))
			return true;
		game::Sound("plant_dug", at.Center());
		return false;
	}
	const int reach = int(voxel::Setting("scythe_radius").AsNumber(2));
	bool any = false;
	for (int z = -reach; z <= reach; ++z)
		for (int y = -1; y <= 1; ++y)
			for (int x = -reach; x <= reach; ++x)
				any = Harvest(at + Cell{x, y, z}) || any;
	if (any)
		game::Sound("swing", at.Center());
	return !any;
}

/// Potager d'exposition : une plante mûre de chaque sorte devant le joueur.
std::string Garden(Entity sender, const Args &) {
	const Vec3 f = entity::Forward(sender);
	const auto plant = [=](auto &&again) -> void { // le terrain peut encore se charger
		if (!entity::Exists(sender))
			return;
		const Vec3 at = entity::Pos(sender) + Vec3{f.x * 4, 0, f.z * 4};
		const bool alongX = std::abs(f.z) > std::abs(f.x);
		const int side = (alongX ? f.z : f.x) < 0 ? -1 : 1;
		constexpr int kRow = 10;
		int n = 0;
		for (const auto &[ripe, crop] : State<Fields>().ripe) {
			const int along = n % kRow - kRow / 2, away = side * (n / kRow) * 2;
			++n;
			Cell c{at.X() + (alongX ? along : away), at.Y(), at.Z() + (alongX ? away : along)};
			if (!world::Loaded(c)) {
				(void)voxel::After(0.5, [=] { again(again); });
				return;
			}
			if (const auto top = world::Surface(c.x, c.z))
				c.y = *top;
			world::Set(c, "vanilla:farmland");
			world::Set(c + Cell{0, 1, 0}, ripe);
		}
	};
	plant(plant);
	return {};
}

void Init() {
	Fields &fields = State<Fields>();
	for (const std::string &id : content::Ids("block", "ripe")) {
		const Value def = content::Get("block", id);
		const Value crop = def["crop"], drops = def["gameplay"]["drops"];
		// Sans section « crop » (cultures de vanilla) : le premier stade porte le même nom, terminé par Digit0.
		const std::string again = crop ? crop.Str("again") : id.substr(0, id.rfind('_')) + "Digit0";
		if (!world::Find(again))
			continue;
		fields.ripe[id] = {again, drops.Str("item"), int(drops.Num("count", 1))};
		if (crop)
			fields.seeds.push_back(crop.Str("seed"));
	}
	voxel::On("block_use", Use);
	voxel::Command("garden", i18n::Msg("plugin.farming.command.garden.usage"), i18n::Msg("plugin.farming.command.garden.description"), {.roles = "creative"}, Garden);
	voxel::On("block_broken", [](const Event &ev) {
		const std::string block = ev.Str("block");
		if (!block.ends_with("_grass") || !content::BlockHasTag(block, "plant") || State<Fields>().seeds.empty())
			return;
		if (Random() < voxel::Setting("seed_chance").AsNumber(0.12))
			(void)world::Drop(RandomOf(State<Fields>().seeds), 1, ev.At().Center());
	});
}

} // namespace

VOXELIA_PLUGIN(Init)
