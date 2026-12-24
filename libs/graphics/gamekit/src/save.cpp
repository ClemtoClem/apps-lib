// Sauvegarde JSON : chargement validé et écriture atomique `.tmp` + rename.
#include "gamekit/save.hpp"

#include <system_error>
#include <utility>

#include <dataio/json.hpp>

namespace gamekit {

namespace {

Result<dataio::NodePtr, String> Validate(dataio::NodePtr root, const std::string &origin) {
	if (!root || !root->IsObject())
		return Err(String::Format("{}: la racine doit être un objet JSON", origin));
	const int version = SaveStore::Version(root);
	if (version > SaveStore::kSchemaVersion)
		return Err(String::Format("{}: version de sauvegarde {} plus récente que {} (migration requise)", origin, version,
								  SaveStore::kSchemaVersion));
	return Ok(std::move(root));
}

} // namespace

Result<dataio::NodePtr, String> SaveStore::Load() const { return Load(m_path); }

Result<bool, String> SaveStore::Save(const dataio::NodePtr &root) const { return Save(m_path, root); }

Result<dataio::NodePtr, String> SaveStore::Load(const std::filesystem::path &path) {
	std::error_code error;
	if (!std::filesystem::exists(path, error))
		return Err(String::Format("sauvegarde absente : {}", path.string()));

	auto loaded = dataio::LoadJsonFile(path.string());
	if (!loaded)
		return Err(String::Format("{}: {}", path.string(), loaded.Error().Format()));
	return Validate(std::move(loaded.Value()), path.string());
}

Result<bool, String> SaveStore::Save(const std::filesystem::path &path, const dataio::NodePtr &root) {
	if (!root || !root->IsObject())
		return Err(String("la sauvegarde doit être un objet JSON"));

	std::error_code error;
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), error);
	if (error)
		return Err(String::Format("création du dossier de {} impossible : {}", path.string(), error.message()));

	std::filesystem::path temporary = path;
	temporary += ".tmp";
	if (!dataio::SaveJsonFile(temporary.string(), root, 2)) {
		std::filesystem::remove(temporary, error);
		return Err(String::Format("écriture de {} impossible", temporary.string()));
	}

	std::filesystem::rename(temporary, path, error);
	if (error) {
		std::error_code ignored;
		std::filesystem::remove(temporary, ignored);
		return Err(String::Format("renommage de {} vers {} impossible : {}", temporary.string(), path.string(),
								  error.message()));
	}
	return Ok(true);
}

int SaveStore::Version(const dataio::NodePtr &root) noexcept {
	if (!root || !root->IsObject())
		return -1;
	const dataio::NodePtr version = (*root)["version"];
	return version && version->IsInt() ? static_cast<int>(version->AsInt()) : -1;
}

} // namespace gamekit
