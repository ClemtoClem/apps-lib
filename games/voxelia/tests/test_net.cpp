// Couche réseau de Voxelia : messages, mots de passe, réglages, comptes et sauvegardes.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include <i18n/i18n.hpp>

#include "voxelia/net/protocol.hpp"
#include "voxelia/net/server_files.hpp"

using namespace voxelia;
using namespace voxelia::net;

namespace {
namespace fs = std::filesystem;

fs::path TempDir(std::string_view name) {
	fs::path p = fs::temp_directory_path() / std::format("voxelia-net-{}-{}", name, ::getpid());
	fs::remove_all(p);
	fs::create_directories(p);
	return p;
}
} // namespace

TEST(Net_WriterReaderRoundTrip) {
	Writer w;
	w.U8(7).U16(0xBEEF).U32(0xDEADBEEF).U64(0x123456789ABCDEF0ull);
	w.I32(-123).F32(3.5f).F64(2.25).Bool(true).Bool(false);
	w.Vec({1.f, 2.f, 3.f}).Cell({4, -5, 6});
	w.Text("héllo").Bytes(std::vector<uint8_t>{1, 2, 3, 4});
	Reader r(w.Data());
	CHECK_EQ(r.U8(), uint8_t{7});
	CHECK_EQ(r.U16(), uint16_t{0xBEEF});
	CHECK_EQ(r.U32(), uint32_t{0xDEADBEEF});
	CHECK_EQ(r.U64(), uint64_t{0x123456789ABCDEF0ull});
	CHECK_EQ(r.I32(), int32_t{-123});
	CHECK_EQ(r.F32(), 3.5f);
	CHECK_EQ(r.F64(), 2.25);
	CHECK(r.Bool());
	CHECK(!r.Bool());
	const math::FVector3 v = r.Vec();
	CHECK(v.x == 1.f && v.y == 2.f && v.z == 3.f);
	const math::IVec3 c = r.Cell();
	CHECK(c.x == 4 && c.y == -5 && c.z == 6);
	CHECK(r.Text() == "héllo");
	const auto b = r.Bytes();
	CHECK_EQ(b.size(), size_t{4});
	CHECK_EQ(b[0], uint8_t{1});
	CHECK(r.Ok() && r.AtEnd());
}

TEST(Net_ReaderRejectsTruncation) {
	Writer w;
	w.U32(0xDEADBEEF).U64(1).Text("trop long pour la trame");
	// On coupe avant la fin : la lecture doit échouer proprement.
	Reader r(w.Data().subspan(0, 6));
	CHECK_EQ(r.U32(), uint32_t{0xDEADBEEF});
	(void)r.U64();
	CHECK(!r.Ok());
}

TEST(Net_PasswordProof) {
	const auto salt = RandomBytes(16);
	const auto nonce = RandomBytes(64);
	const auto verifier = PasswordVerifier("mot-de-passe", salt);
	CHECK_EQ(verifier.size(), size_t{32});
	const auto proof = PasswordProof(verifier, nonce);
	// Déterministe : la même empreinte et le même nonce donnent la même preuve.
	CHECK(SameBytes(proof, PasswordProof(verifier, nonce)));
	// Un mauvais mot de passe ne produit pas la même preuve.
	const auto wrong = PasswordVerifier("autre", salt);
	CHECK(!SameBytes(proof, PasswordProof(wrong, nonce)));
	// Aller-retour hexadécimal.
	CHECK(SameBytes(verifier, FromHex(ToHex(verifier))));
}

TEST(Net_ValidName) {
	CHECK(ValidName("Bob"));
	CHECK(ValidName("Joueur_01"));
	CHECK(ValidName("x-y"));
	CHECK(!ValidName(""));
	CHECK(!ValidName("a"));
	CHECK(!ValidName("ce pseudo est trop long"));
	CHECK(!ValidName("espace interdit"));
	CHECK(!ValidName("é"));
}

TEST(Net_ServerConfigRoundTrip) {
	const fs::path dir = TempDir("cfg");
	ServerConfig c;
	c.name = "Mon serveur";
	c.motd = "Bienvenue !";
	c.port = 25123;
	CHECK(c.Set("maxPlayers", "42"));
	CHECK(!c.Set("maxPlayers", "pas-un-nombre")); // refusé
	CHECK(c.Set("cheats", "off"));
	CHECK(!c.cheats);
	c.SetRolePassword(Role::Admin, "secret");
	c.SetRolePassword(Role::Developer, "dév");
	c.disabledPlugins = {"elevators", "backrooms"};
	c.game = "arena";
	CHECK(c.roles[size_t(Role::Admin)].HasPassword());
	CHECK(c.Save(dir));
	const auto d = ServerConfig::Load(dir);
	REQUIRE(d.has_value());
	CHECK(d->name == "Mon serveur");
	CHECK_EQ(d->maxPlayers, 42);
	CHECK(!d->cheats);
	CHECK(d->roles[size_t(Role::Admin)].HasPassword());
	CHECK(!d->roles[size_t(Role::Admin)].verifier.empty());
	CHECK_EQ(d->disabledPlugins.size(), size_t{2});
	CHECK(d->game == "arena");
	// « open.… » : rôle ouvert à tous.
	CHECK(c.Set("open.creative", "true"));
	CHECK(c.roles[size_t(Role::Creative)].open);
	CHECK(c.Get("open.creative") == "true");
	fs::remove_all(dir);
}

TEST(Net_AccountsRoundTrip) {
	const fs::path dir = TempDir("accounts");
	Accounts a;
	a.Load(dir);
	a.Get("Bob").role = Role::Developer;
	a.Get("Bob").named = true;
	a.Get("Eve").banned = true;
	a.Get("Eve").banReason = "triche";
	CHECK(a.Save());
	Accounts b;
	b.Load(dir);
	REQUIRE(b.Find("bob") != nullptr); // sans tenir compte des majuscules
	CHECK(b.Find("Bob")->role == Role::Developer);
	CHECK(b.Find("Bob")->named);
	CHECK(b.Find("Eve")->banned);
	CHECK(b.Find("Eve")->banReason == "triche");
	fs::remove_all(dir);
}

TEST(Net_BackupCreateListRestoreDelete) {
	const fs::path dir = TempDir("backups");
	fs::create_directories(dir / "world");
	{
		std::ofstream(dir / "world" / "meta.txt") << "donnée";
	}
	const auto created = MakeBackup(dir, "essai", 5);
	REQUIRE(created.IsOk());
	CHECK_EQ(ListBackups(dir).size(), size_t{1});
	// Restauration après effacement du monde.
	fs::remove_all(dir / "world");
	CHECK(RestoreBackup(dir, created.Value()).IsOk());
	CHECK(fs::exists(dir / "world" / "meta.txt"));
	// Suppression.
	CHECK(DeleteBackup(dir, created.Value()).IsOk());
	CHECK(ListBackups(dir).empty());
	// Refus de restaurer un identifiant inconnu ou mal formé.
	CHECK(!RestoreBackup(dir, "../etc").IsOk());
	CHECK(!RestoreBackup(dir, "inconnu").IsOk());
	fs::remove_all(dir);
}

TEST(Net_BeaconRoundTrip) {
	ServerBeacon b;
	b.name = "Mon serveur";
	b.motd = "Salut";
	b.address = "192.168.1.20";
	b.port = 25650;
	b.players = 3;
	b.maxPlayers = 10;
	b.whitelist = true;
	const auto enc = EncodeBeacon(b);
	const auto dec = DecodeBeacon(enc);
	REQUIRE(dec.has_value());
	CHECK(dec->name == "Mon serveur");
	CHECK(dec->motd == "Salut");
	CHECK_EQ(dec->port, uint16_t{25650});
	CHECK_EQ(dec->players, 3);
	CHECK(dec->whitelist);
	// Données invalides refusées.
	CHECK(!DecodeBeacon({}).has_value());
}

TEST(Net_MessageLocalizedByReader) {
	i18n::I18n().Add("net_test.joined", "{} joined as {}");
	i18n::I18n().Add("net_test.role", "Admin");
	Writer w;
	w.Text(i18n::Msg("net_test.joined", "Bob", i18n::Msg("net_test.role")));
	i18n::I18n().Add("net_test.joined", "{1} : {0}"); // langue du lecteur, autre ordre
	Reader r(w.Data());
	const std::string text = r.Text();
	CHECK(r.Ok() && r.AtEnd());
	CHECK_EQ(i18n::Localize(text), std::string("Admin : Bob"));
}

TEST(Net_PlayerTextCannotForgeMessage) {
	i18n::I18n().Add("net_test.kicked", "{} was kicked");
	const std::string forged = "salut " + i18n::Msg("net_test.kicked", "Bob");
	CHECK_EQ(i18n::Localize(forged), std::string("salut Bob was kicked"));
	const std::string clean = i18n::StripControls(forged);
	CHECK_EQ(i18n::Localize(clean), std::string("salut net_test.kickedBob"));
	// Dans un argument non plus : le texte reste celui du joueur.
	i18n::I18n().Add("net_test.reason", "Reason: {}");
	CHECK_EQ(i18n::Localize(i18n::Msg("net_test.reason", clean)), "Reason: " + clean);
}

TEST(Net_ActivityKeepsMessages) {
	const fs::path dir = TempDir("activity");
	i18n::I18n().Add("net_test.ban", "Ban");
	i18n::I18n().Add("net_test.ban_timed", "{} for {:.0f} min");
	const std::string by = i18n::Msg("net_test.console"), action = i18n::Msg("net_test.ban"), detail = i18n::Msg("net_test.ban_timed", "Eve", 30.0) + " — « triche »";
	AppendActivity(dir, by, action, detail);
	AppendActivity(dir, "Bob", action, "");
	{ // les marques sont échappées dans le fichier
		std::ifstream in(dir / "logs" / "activity.jsonl", std::ios::binary);
		const std::string raw{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		CHECK(raw.find('\x1E') == std::string::npos && raw.find('\x1F') == std::string::npos && raw.find('\x1D') == std::string::npos);
	}
	const auto all = ReadActivity(dir, 10);
	REQUIRE(all.size() == 2);
	CHECK(all[0].by == "Bob"); // plus récents d'abord
	CHECK(all[1].by == by && all[1].action == action && all[1].detail == detail);
	CHECK_EQ(i18n::Localize(all[1].action), std::string("Ban"));
	CHECK_EQ(i18n::Localize(all[1].detail), std::string("Eve for 30 min — « triche »"));
	fs::remove_all(dir);
}
