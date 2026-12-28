// Perdu : on se réveille parfois à Nulle Part. Une aiguille indique la sortie, et la brume pèse sur qui s'attarde.
#include <numbers>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr std::string_view kNeedle = "lost:needle", kPanel = "lost";

struct Lost {
	double since = 0;  ///< secondes passées à Nulle Part
	double panel = 0;  ///< avant le prochain affichage
	double start = -1; ///< distance à la sortie au premier relevé
	bool warned = false;
};

bool Inside() { return voxel::CallService("nowhere:inside").Truthy(); }

/// Flèche vers (dx, dz), vue par le joueur : ↑ droit devant.
std::string Arrow(Entity p, double dx, double dz) {
	static constexpr std::string_view kArrows[] = {"↑", "↗", "→", "↘", "↓", "↙", "←", "↖"};
	const Vec3 f = entity::Forward(p);
	const double turn = std::atan2(dx, -dz) - std::atan2(f.x, -f.z);
	return std::string(kArrows[size_t(Mod(int(std::lround(turn / (std::numbers::pi / 4))), 8))]);
}

void GetLost(Entity p) {
	if (voxel::CallService("nowhere:send", p).Truthy())
		game::Sound("teleport", entity::Pos(p));
}

void Wander(double dt) {
	Lost &lost = State<Lost>();
	if (!Inside())
		return;
	lost.since += dt;
	lost.panel -= dt;
	if (lost.panel > 0)
		return;
	lost.panel = 0.25;
	for (const Entity p : entity::Players()) {
		const Vec3 at = entity::Pos(p);
		const Value exit = voxel::CallService("nowhere:exit", at.x, at.z);
		const double distance = exit.Num("distance");
		if (lost.start < 0)
			lost.start = distance;
		// Sans l'aiguille, on sait seulement si l'on s'approche.
		const bool guided = entity::Held(p) == kNeedle;
		std::vector<game::BoardLine> lines{{i18n::Msg("plugin.lost.board.time"), std::format("{}:{:02}", int(lost.since) / 60, int(lost.since) % 60)}};
		if (guided)
			lines.push_back({i18n::Msg("plugin.lost.board.exit"), std::format("{} {} m", Arrow(p, exit.Num("x") - at.x, exit.Num("z") - at.z), int(distance))});
		else
			lines.push_back({i18n::Msg("plugin.lost.board.feeling"), i18n::Msg(distance < 40 ? "plugin.lost.board.close" : distance < lost.start * 0.7 ? "plugin.lost.board.warm" : "plugin.lost.board.cold")});
		game::Board(p, kPanel, i18n::Msg("plugin.lost.board.title"), lines);
	}
	// La brume engourdit peu à peu ; l'arche la dissipe.
	const double patience = voxel::Setting("patience").AsNumber(180);
	const double weight = patience <= 0 ? 0 : std::clamp((lost.since - patience) / 120, 0.0, 0.5);
	voxel::PostEffect("stun", weight);
	if (weight > 0 && !std::exchange(lost.warned, true))
		game::Say(i18n::Msg("plugin.lost.msg.heavy"));
}

void Init() {
	voxel::System("lost", Wander);
	voxel::On("player_sleep", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		if (!ev.Flag("night") || Inside() || Random() * 100 >= voxel::Setting("chance").AsNumber(15))
			return;
		(void)voxel::After(3, [p] { // le temps de s'endormir
			if (entity::Exists(p))
				GetLost(p);
		});
	});
	voxel::On("dimension_changed", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		State<Lost>() = {};
		voxel::PostEffect("stun", 0);
		if (Inside()) {
			game::Say(p, i18n::Msg(entity::CountOf(p, kNeedle) > 0 ? "plugin.lost.msg.arrived.needle" : "plugin.lost.msg.arrived"));
			return;
		}
		game::ClearBoard(p, kPanel);
	});
	// Trouver la sortie sans aide vaut une aiguille pour la prochaine fois.
	voxel::On("portal_used", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		if (!Inside())
			return;
		game::Say(p, i18n::Msg("plugin.lost.msg.found", int(State<Lost>().since)));
		if (entity::CountOf(p, kNeedle) == 0)
			(void)entity::Give(p, kNeedle);
	});
	voxel::Function("lost:needle", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		if (!Inside()) {
			game::Say(p, i18n::Msg("plugin.lost.msg.still"));
			return false;
		}
		const Vec3 at = entity::Pos(p);
		const Value exit = voxel::CallService("nowhere:exit", at.x, at.z);
		game::Say(p, i18n::Msg("plugin.lost.msg.points", Arrow(p, exit.Num("x") - at.x, exit.Num("z") - at.z), int(exit.Num("distance"))));
		return false;
	});
	voxel::Command("lost", "/lost", i18n::Msg("plugin.lost.command.description"), {.roles = "creative", .cheat = true}, [](Entity p, const Args &) {
		if (Inside())
			return i18n::Msg("plugin.lost.msg.already");
		GetLost(p);
		return std::string();
	});
}

} // namespace

VOXELIA_PLUGIN(Init)
