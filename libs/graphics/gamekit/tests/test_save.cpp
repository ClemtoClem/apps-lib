// Sauvegarde : aller-retour JSON et écriture atomique dans un dossier temporaire.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>

#include <gamekit/save.hpp>

using namespace gamekit;

namespace {

struct TempDir {
	std::filesystem::path path;

	explicit TempDir(const char *name) {
		path = std::filesystem::temp_directory_path() / name;
		std::error_code error;
		std::filesystem::remove_all(path, error);
		std::filesystem::create_directories(path, error);
	}
	~TempDir() {
		std::error_code error;
		std::filesystem::remove_all(path, error);
	}
};

dataio::NodePtr SampleSave() {
	dataio::NodePtr root = dataio::Node::MakeObject();
	root->Set("version", dataio::Node::MakeInt(SaveStore::kSchemaVersion));
	dataio::NodePtr wallet = dataio::Node::MakeObject();
	wallet->Set("blood", dataio::Node::MakeInt(12));
	wallet->Set("gold", dataio::Node::MakeInt(4));
	root->Set("wallet", std::move(wallet));
	root->Set("section_inconnue", dataio::Node::MakeString("conservée"));
	return root;
}

} // namespace

TEST(Save_RoundTripAndAtomicWrite) {
	TempDir dir("apps-lib-gamekit-save");
	const std::filesystem::path path = dir.path / "save.json";

	REQUIRE(SaveStore::Load(path).IsError()); // fichier absent
	const dataio::NodePtr root = SampleSave();
	auto saved = SaveStore::Save(path, root);
	REQUIRE(saved.IsOk());
	CHECK(saved.Value());
	CHECK(std::filesystem::exists(path));
	CHECK_FALSE(std::filesystem::exists(path.string() + ".tmp")); // le temporaire a été renommé

	auto loaded = SaveStore::Load(path);
	REQUIRE(loaded.IsOk());
	CHECK(loaded.Value()->Equals(root));
	CHECK_EQ(SaveStore::Version(loaded.Value()), SaveStore::kSchemaVersion);
	CHECK_EQ(std::string((*loaded.Value())["section_inconnue"]->AsString()), std::string("conservée"));

	// Version future : refusée explicitement (pas de migration silencieuse).
	dataio::NodePtr future = dataio::Node::MakeObject();
	future->Set("version", dataio::Node::MakeInt(SaveStore::kSchemaVersion + 1));
	const std::filesystem::path futurePath = dir.path / "future.json";
	REQUIRE(SaveStore::Save(futurePath, future).IsOk());
	CHECK(SaveStore::Load(futurePath).IsError());

	// JSON corrompu.
	const std::filesystem::path brokenPath = dir.path / "broken.json";
	{
		std::ofstream out(brokenPath, std::ios::binary | std::ios::trunc);
		out << "{ pas du json";
	}
	CHECK(SaveStore::Load(brokenPath).IsError());

	// L'instance liée à un chemin délègue aux mêmes opérations.
	SaveStore store(path);
	CHECK(store.Load().IsOk());
	CHECK_EQ(store.Path(), path);
}
