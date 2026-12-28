// Serveur sans fenêtre : joueurs, rôles, autorisations, commandes.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <format>
#include <map>
#include <utility>
#include <fstream>
#include <set>
#include <thread>
#include <string>
#include <vector>

#include <unistd.h>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/sdl3.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/game/game.hpp"

using namespace voxelia;

namespace {
namespace fs = std::filesystem;

/// Dossier du jeu, d'après ce fichier : les tests ne dépendent pas du dossier courant.
fs::path GameDirectory() { return fs::path(__FILE__).parent_path().parent_path(); }

/// Charge les textes du jeu dans cette langue.
bool LoadTexts(std::string_view code) {
	i18n::SetupOptions o;
	o.appName = "voxelia";
	o.directory = GameDirectory() / "i18n";
	o.language = std::string(code);
	return i18n::Setup(o).ok && i18n::CurrentLanguage() == code;
}

/// Ce que les clients auraient reçu.
struct TestSink : GameSink {
	std::vector<std::pair<uint64_t, std::string>> said;
	int sounds = 0, uis = 0;
	void Say(ecs::Entity to, std::string_view text, sdl3::Color) override { said.emplace_back(to.Bits(), std::string(text)); }
	void Sound(std::string_view, const math::FVector3 &, float) override { ++sounds; }
	void Ambient(ecs::Entity, std::string_view, float, std::string_view, bool, float, float, bool) override {}
	void StopAmbient(ecs::Entity, std::string_view, float) override {}
	void Particles(const math::IVec3 &, voxel::BlockId, int, float, float, float) override {}
	std::map<std::string, Value, std::less<>> shown; // dernier contenu envoyé, par sorte
	void OpenUi(ecs::Entity, std::string_view kind, const Value &spec) override {
		++uis;
		shown.insert_or_assign(std::string(kind), spec);
	}
	void CloseUi(ecs::Entity) override {}
	void Highlight(ecs::Entity, std::string_view, const math::FVector3 &, const math::FVector3 &, sdl3::Color) override {}
	void Swing(const math::IVec3 &, voxel::BlockId, uint8_t) override {}
	void Gesture(ecs::Entity, int) override {}
	void PostEffect(ecs::Entity, std::string_view, float) override {}
};

struct TestServer {
	fs::path dir = fs::temp_directory_path() / std::format("voxelia-commands-{}", ::getpid());
	jobs::ThreadPool pool{4};
	Content content;
	Settings settings;
	PluginSettingsStore pluginSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	TestSink sink;
	std::unique_ptr<Game> game;
	explicit TestServer(std::string gamePlugin = {}) {
		fs::remove_all(dir);
		fs::create_directories(dir);
		if (!content.Load(GameDirectory() / "plugins", Content::Selection({}, std::move(gamePlugin), true), pool))
			return;
		if (!LoadTexts("fr")) // dossier i18n trouvé d'avance : ApplyLanguage n'a pas à le chercher
			return;
		content.ApplyLanguage("fr");
		settings.viewDistance = 3;
		settings.verticalDistance = 2;
		game = std::make_unique<Game>(content, settings, pluginSettings, pool, nullptr, ui);
		WorldSettings w;
		w.seed = 42;
		w.gameMode = 0;
		GameOptions o;
		o.headless = true;
		o.sink = &sink;
		if (!game->Open(dir, w, o))
			game.reset();
	}
	~TestServer() {
		game.reset();
		fs::remove_all(dir);
	}
	void Run(float seconds) {
		for (float t = 0; t < seconds; t += 0.05f) {
			game->Update({}, 0.05f);
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
	}
	/// Réponse telle qu'elle part sur le réseau : clés et arguments.
	std::string Raw(ecs::Entity e, Role role, std::string_view line) { return game->RunCommand(e, game->PlayerName(e), role, line); }
	/// Réponse lue par un joueur, dans la langue chargée.
	std::string Do(ecs::Entity e, Role role, std::string_view line) { return i18n::Localize(Raw(e, role, line)); }
	float Health(ecs::Entity e) {
		const auto *h = game->Ecs().Get<voxel::Health>(e);
		return h ? h->current : -1.f;
	}
};
bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }
} // namespace

TEST(Permissions_DefaultsChangesAndCheats) {
	Permissions p;
	DeclareCommands(p);
	CHECK(AllCommands().size() >= 100);
	// Défauts selon la fonction de la commande.
	CHECK(p.Allowed("help", Role::Visitor));
	CHECK(!p.Allowed("give", Role::Survival) && p.Allowed("give", Role::Developer));
	CHECK(p.Allowed("fill", Role::Creative) && !p.Allowed("fill", Role::Survival));
	CHECK(p.Allowed("ban", Role::Admin) && !p.Allowed("ban", Role::Developer));
	CHECK(!p.Allowed("action.build", Role::Visitor) && p.Allowed("action.build", Role::Survival));
	// L'administrateur change les rôles et l'état.
	p.SetRoles("give", RoleMask(p.Roles("give") | MaskOf(Role::Survival)));
	CHECK(p.Allowed("give", Role::Survival) && p.Modified("give"));
	p.SetEnabled("give", false);
	CHECK(!p.Allowed("give", Role::Admin));
	// Triches coupées : toutes les commandes de triche, pas les autres.
	p.cheats = false;
	CHECK(!p.Allowed("tp", Role::Admin) && p.Allowed("help", Role::Survival));
	// /perm et /help ne peuvent pas être perdues.
	p.SetEnabled("perm", false);
	p.SetRoles("perm", 0);
	CHECK(p.Allowed("perm", Role::Admin));
	// Écriture puis relecture.
	Permissions q;
	DeclareCommands(q);
	q.FromJson(p.ToJson());
	CHECK(!q.Enabled("give") && (q.Roles("give") & MaskOf(Role::Survival)));
	q.Reset("give");
	CHECK(q.Enabled("give") && !q.Modified("give"));
	// Aucun nom en double, et des textes pour chaque commande.
	REQUIRE(LoadTexts("fr"));
	std::set<std::string> names;
	for (const CommandDef &c : AllCommands()) {
		CHECK(names.insert(std::string(c.id)).second);
		for (const String &a : String(std::string(c.aliases)).Split(' '))
			if (!std::string(a).empty())
				CHECK(names.insert(std::string(a)).second);
		CHECK(c.run != nullptr);
		CHECK(i18n::Localize(CommandUsage(c)).starts_with('/'));
		CHECK(i18n::I18n().Contains(std::format("command.{}.description", c.id)));
		CHECK(i18n::I18n().Contains(std::format("command.category.{}", c.category)));
		CHECK(i18n::Localize(CommandDescription(c)) != std::format("command.{}.description", c.id));
	}
	for (const AbilityInfo &a : Abilities())
		CHECK(i18n::I18n().Contains(a.label) && i18n::I18n().Contains(a.description));
}

TEST(Server_RepliesAreTranslatedByTheReader) {
	TestServer s;
	REQUIRE(s.game != nullptr);
	const ecs::Entity ada = s.game->AddPlayer("Ada", Role::Admin, "", "");
	const std::string help = s.Raw(ada, Role::Admin, "/help tp"), who = s.Raw(ada, Role::Admin, "/whoami"), missing = s.Raw(ada, Role::Admin, "/heal Zoe");
	CHECK(Has(i18n::Localize(help), "Rôles autorisés"));
	CHECK(Has(i18n::Localize(who), "Administrateur"));
	CHECK(Has(i18n::Localize(missing), "joueur introuvable : Zoe"));
	// Une catégorie : son id, ou son nom dans la langue courante.
	CHECK(Has(s.Do(ada, Role::Admin, "/help world"), "/summon"));
	CHECK(Has(s.Do(ada, Role::Admin, "/help monde"), "/summon"));
	CHECK(!Has(s.Do(ada, Role::Admin, "/help world"), "/ban"));
	// Un joueur ne peut pas fabriquer de message dans ce qu'il écrit.
	CHECK(!Has(s.Raw(ada, Role::Admin, "/heal \x1E" "command.ping.reply\x1D"), "\x1E" "command.ping.reply"));
	// Les mêmes réponses, lues par un client japonais : le serveur n'a rien à recharger.
	REQUIRE(LoadTexts("ja"));
	CHECK(Has(i18n::Localize(help), "使えるロール"));
	CHECK(Has(i18n::Localize(who), "管理者"));
	CHECK(Has(i18n::Localize(missing), "プレイヤーが見つかりません：Zoe"));
	CHECK(!Has(i18n::Localize(help), "Rôles"));
	REQUIRE(LoadTexts("fr"));
}

TEST(Server_PlayersCommandsAndRoles) {
	TestServer s;
	REQUIRE(s.game != nullptr);
	Game &g = *s.game;
	const ecs::Entity ada = g.AddPlayer("Ada", Role::Admin, "", ""), bob = g.AddPlayer("Bob", Role::Survival, "", ""), vic = g.AddPlayer("Vic", Role::Visitor, "", "");
	s.Run(4.f); // le monde se charge autour d'eux
	CHECK_EQ(g.Players().size(), size_t{3});
	CHECK(Has(s.Do(ada, Role::Admin, "/list"), "Bob"));
	// Chacun son inventaire.
	CHECK(Has(s.Do(ada, Role::Admin, "/give Bob vanilla:diamond 3"), "Bob"));
	const ItemId diamond = s.content.FindItem("vanilla:diamond");
	int adaCount = 0, bobCount = 0;
	g.WithPlayer(ada, [&] { adaCount = g.CountOf(diamond); });
	g.WithPlayer(bob, [&] { bobCount = g.CountOf(diamond); });
	CHECK_EQ(adaCount, 0);
	CHECK_EQ(bobCount, 3);
	// Un survivant ne peut pas se donner d'objets, sauf si l'administrateur l'autorise.
	CHECK(Has(s.Do(bob, Role::Survival, "/giveme vanilla:diamond"), "réservée"));
	CHECK(Has(s.Do(ada, Role::Admin, "/perm allow giveme survival"), "survival"));
	CHECK(Has(s.Do(bob, Role::Survival, "/giveme vanilla:diamond"), "Bob"));
	CHECK(Has(s.Do(ada, Role::Admin, "/perm disable giveme"), "désactivée"));
	CHECK(Has(s.Do(ada, Role::Admin, "/giveme vanilla:diamond"), "désactivée"));
	CHECK(Has(s.Do(bob, Role::Survival, "/perm enable giveme"), "réservée"));
	// Triches coupées pour tous.
	CHECK(Has(s.Do(ada, Role::Admin, "/cheats off"), "désactivées"));
	CHECK(Has(s.Do(ada, Role::Admin, "/tp 0 90 0"), "triche"));
	CHECK(Has(s.Do(ada, Role::Admin, "/cheats on"), "activées"));
	// Téléportation, retour, coordonnées relatives.
	CHECK(Has(s.Do(ada, Role::Admin, "/tp 20 80 -5"), "20.0 80.0 -5.0"));
	CHECK(Has(s.Do(ada, Role::Admin, "/tp ~1 ~ ~-2"), "21.0"));
	CHECK(Has(s.Do(ada, Role::Admin, "/back"), "retour"));
	CHECK(std::fabs(g.Ecs().Get<voxel::Transform>(ada)->position.x - 20.f) < 0.1f);
	// Vie : dégâts, soins, invincibilité, mort et réapparition d'un seul joueur.
	s.Do(ada, Role::Admin, "/damage Bob 5");
	CHECK(s.Health(bob) < 20.f && s.Health(ada) == 20.f);
	s.Do(ada, Role::Admin, "/heal Bob");
	CHECK_EQ(s.Health(bob), 20.f);
	s.Do(ada, Role::Admin, "/god Bob on");
	s.Do(ada, Role::Admin, "/damage Bob 50");
	CHECK_EQ(s.Health(bob), 20.f);
	s.Do(ada, Role::Admin, "/god Bob off");
	s.Do(ada, Role::Admin, "/kill Bob");
	bool dead = false;
	g.WithPlayer(bob, [&] { dead = g.Dead(); });
	CHECK(dead);
	s.Run(4.5f);
	g.WithPlayer(bob, [&] { dead = g.Dead(); });
	CHECK(!dead);
	// Visiteur : ni dégâts, ni ramassage, ni construction.
	s.Do(ada, Role::Admin, "/damage Vic 5");
	CHECK_EQ(s.Health(vic), 20.f);
	bool build = true;
	g.WithPlayer(vic, [&] { build = g.AllowedAction("action.build"); });
	CHECK(!build);
	// Blocs, annulation, créatures.
	s.Do(ada, Role::Admin, "/tp 0.5 70 0.5");
	s.Run(3.f);
	CHECK(Has(s.Do(ada, Role::Admin, "/fill 0 70 0 3 72 3 vanilla:stone"), "48 bloc"));
	CHECK(g.World().GetBlock(1, 71, 1) == s.content.blocks.Find("vanilla:stone"));
	CHECK(Has(s.Do(ada, Role::Admin, "/count vanilla:stone 4"), "bloc"));
	CHECK(Has(s.Do(ada, Role::Admin, "/undo"), "48 bloc"));
	CHECK(g.World().GetBlock(1, 71, 1) == voxel::kAir);
	CHECK(Has(s.Do(ada, Role::Admin, "/summon sheep 2"), "apparaissent"));
	CHECK(Has(s.Do(ada, Role::Admin, "/killall sheep"), "supprimé"));
	CHECK(Has(s.Do(ada, Role::Admin, "/gamemode survie"), "Ada"));
	bool creative = true;
	g.WithPlayer(ada, [&] { creative = g.Creative(); });
	CHECK(!creative);
	// Commandes inconnues, aide selon le rôle.
	CHECK(Has(s.Do(bob, Role::Survival, "/hlep"), "/help"));
	CHECK(!Has(s.Do(bob, Role::Survival, "/help"), "/ban joueur"));
	CHECK(Has(s.Do(ada, Role::Admin, "/help tp"), "Rôles autorisés"));
	CHECK(Has(s.Do(ada, Role::Admin, "/kick Bob"), "serveur")); // pas de serveur réseau ici
	// Aucune commande ne casse le jeu, sans argument ou avec n'importe quoi.
	for (const CommandDef &c : AllCommands()) {
		(void)s.Do(ada, Role::Admin, std::format("/{}", c.id));
		(void)s.Do(ada, Role::Admin, std::format("/{} zz -1 \"x y\" 1e9 ~ nan @e[type=,r=x]", c.id));
		(void)g.RunCommand({}, "console", Role::Admin, std::format("/{} zz", c.id));
	}
	s.Run(0.5f);
	// Enregistrement d'un joueur puis retour.
	std::string saved;
	g.WithPlayer(bob, [&] {
		g.SetXp(120);
		saved = g.SavePlayerState();
	});
	g.RemovePlayer(bob);
	CHECK_EQ(g.Players().size(), size_t{2});
	const ecs::Entity again = g.AddPlayer("Bob", Role::Survival, "", saved);
	int xp = 0, diamonds = 0;
	g.WithPlayer(again, [&] {
		xp = g.Xp();
		diamonds = g.CountOf(diamond);
	});
	CHECK_EQ(xp, 120);
	CHECK(diamonds >= 0);
}

// Conduite vue du serveur : un client assis baisse les yeux, clique sur le volant et accélère.
TEST(Server_KartStartsFromItsWheel) {
	TestServer s("race");
	REQUIRE(s.game != nullptr);
	Game &g = *s.game;
	const ecs::Entity bob = g.AddPlayer("Bob", Role::Survival, "", "");
	s.Run(2.f);
	const auto at = g.Ecs().Get<voxel::Transform>(bob)->position;
	const ecs::Entity kart = g.SpawnCreature("karts:kart_red", at, false);
	REQUIRE(kart);
	CHECK_EQ(g.ControlsOf("karts:kart_red").size(), size_t{1});
	CHECK(g.ControlsOf("vanilla:cow").empty());
	bool mounted = false;
	g.WithPlayer(bob, [&] { mounted = g.Mount(kart, {0.f, 0.25f, 0.25f}); });
	REQUIRE(mounted);
	const auto drive = [&](float pitch, int clicks, float forward, float seconds) {
		for (float t = 0; t < seconds; t += 0.05f) {
			Game::RemoteInput in;
			g.WithPlayer(bob, [&] { in.yaw = g.Yaw(); });
			in.pitch = pitch;
			in.avatarState = int(voxel::AvatarState::Ride);
			in.secondaryPresses = std::exchange(clicks, 0);
			in.keys.moveZ = forward;
			g.UpdateRemotePlayer(bob, in, 0.05f);
			s.Run(0.05f);
		}
	};
	const auto gauge = [&](std::string_view key) { return s.sink.shown["gauge"].Get("spec").Get(key); };
	drive(0.f, 1, 1.f, 1.f); // un clic droit devant soi ne démarre rien
	CHECK(Has(gauge("label").ToString(), "karts.gauge.off"));
	CHECK_EQ(gauge("value").AsNumber(), 0.);
	drive(-0.82f, 1, 0.f, 0.5f);
	CHECK(Has(gauge("label").ToString(), "karts.gauge.on"));
	drive(-0.82f, 1, 0.f, 0.5f);
	CHECK(Has(gauge("label").ToString(), "karts.gauge.off"));
	g.WithPlayer(bob, [&] { g.Dismount(); });
	CHECK(gauge("label").IsNil()); // descendu : le cadran disparaît
	(void)s.Do(bob, Role::Admin, "/look 180 -47"); // en réseau, tourne le regard de qui l'écrit et le lui envoie
	CHECK(std::fabs(s.sink.shown["look"].Get("pitch").AsNumber() + 0.82) < 0.01);

	// Physique lue dans le JSON : quatre roues prises dans le modèle, deux qui tournent, deux qui poussent.
	const voxel::VehicleDef *def = g.VehicleOf("karts:kart_red");
	REQUIRE(def != nullptr);
	REQUIRE_EQ(def->wheels.size(), size_t{4});
	CHECK(g.VehicleOf("vanilla:cow") == nullptr);
	CHECK_EQ(std::ranges::count(def->wheels, true, &voxel::VehicleWheel::steered), 2);
	CHECK(def->wheels[0].position.x * def->wheels[1].position.x < 0.f);
	CHECK(def->wheels[0].position.z < 0.f); // l'avant est vers −z
	CHECK(std::fabs(def->wheels[2].radius - 0.25f) < 1e-4f);
	// Posé sur une pente à 45° du contenu de base, qui monte vers le sud : le nez vers le nord plonge.
	const auto &blocks = g.GetContent().blocks;
	const math::IVec3 base = math::FloorToInt(at) + math::IVec3{0, 3, 0};
	for (int z = -3; z <= 3; ++z)
		for (int x = -2; x <= 2; ++x)
			for (int y = -4; y <= z; ++y)
				g.World().SetBlock(base.x + x, base.y + y, base.z + z, blocks.Find(y == z ? "vanilla:stone_slope" : "vanilla:stone"));
	const ecs::Entity parked = g.SpawnCreature("karts:kart_blue", base.ToFloat() + math::FVector3{0.5f, 2.2f, 0.5f}, false);
	REQUIRE(parked);
	g.Ecs().Get<voxel::Transform>(parked)->yaw = 0.f;
	s.Run(3.f);
	const voxel::VehicleState *state = g.VehicleStateOf(parked);
	REQUIRE(state != nullptr);
	CHECK_EQ(state->Contacts(), 4);
	CHECK(std::fabs(state->pitch + math::PI * 0.25f) < 0.08f);
	CHECK(std::fabs(state->roll) < 0.05f);
	// Siège et pose suivent l'inclinaison.
	const math::FVector3 up = g.PoseOf(parked).Direction({0, 1, 0});
	CHECK(up.z < -0.5f);
}
