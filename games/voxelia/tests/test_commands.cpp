// Serveur sans fenêtre : joueurs, rôles, autorisations, commandes.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <format>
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
	void OpenUi(ecs::Entity, std::string_view, const script::Value &) override { ++uis; }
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
	ModSettingsStore modSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	TestSink sink;
	std::unique_ptr<Game> game;
	TestServer() {
		fs::remove_all(dir);
		fs::create_directories(dir);
		if (!content.Load(GameDirectory() / "mods", {}, pool))
			return;
		if (!LoadTexts("fr")) // dossier i18n trouvé d'avance : ApplyLanguage n'a pas à le chercher
			return;
		content.ApplyLanguage("fr");
		settings.viewDistance = 3;
		settings.verticalDistance = 2;
		game = std::make_unique<Game>(content, settings, modSettings, pool, nullptr, ui);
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
	CHECK(Has(s.Do(ada, Role::Admin, "/give Bob core:diamond 3"), "Bob"));
	const ItemId diamond = s.content.FindItem("core:diamond");
	int adaCount = 0, bobCount = 0;
	g.WithPlayer(ada, [&] { adaCount = g.CountOf(diamond); });
	g.WithPlayer(bob, [&] { bobCount = g.CountOf(diamond); });
	CHECK_EQ(adaCount, 0);
	CHECK_EQ(bobCount, 3);
	// Un survivant ne peut pas se donner d'objets, sauf si l'administrateur l'autorise.
	CHECK(Has(s.Do(bob, Role::Survival, "/giveme core:diamond"), "réservée"));
	CHECK(Has(s.Do(ada, Role::Admin, "/perm allow giveme survival"), "survival"));
	CHECK(Has(s.Do(bob, Role::Survival, "/giveme core:diamond"), "Bob"));
	CHECK(Has(s.Do(ada, Role::Admin, "/perm disable giveme"), "désactivée"));
	CHECK(Has(s.Do(ada, Role::Admin, "/giveme core:diamond"), "désactivée"));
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
	CHECK(Has(s.Do(ada, Role::Admin, "/fill 0 70 0 3 72 3 core:stone"), "48 bloc"));
	CHECK(g.World().GetBlock(1, 71, 1) == s.content.blocks.Find("core:stone"));
	CHECK(Has(s.Do(ada, Role::Admin, "/count core:stone 4"), "bloc"));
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
