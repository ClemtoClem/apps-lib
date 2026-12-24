#pragma once
/**
 * @file save.hpp
 * @brief Chargement / écriture atomique de la sauvegarde JSON.
 *
 * L'écriture passe par `<fichier>.tmp` puis `std::filesystem::rename` : un arrêt brutal
 * ne laisse jamais une sauvegarde à moitié écrite. Le numéro de version est vérifié au
 * chargement ; aucune migration silencieuse n'est faite ici.
 */
#include <filesystem>
#include <string>

#include <dataio/node.hpp>

namespace gamekit {

class SaveStore {
public:
	static constexpr int kSchemaVersion = 1;

	explicit SaveStore(std::filesystem::path path) : m_path(std::move(path)) {}

	[[nodiscard]] const std::filesystem::path &Path() const noexcept { return m_path; }

	/// Charge et valide la sauvegarde de l'instance.
	[[nodiscard]] Result<dataio::NodePtr, String> Load() const;
	/// Écrit atomiquement la sauvegarde de l'instance.
	[[nodiscard]] Result<bool, String> Save(const dataio::NodePtr &root) const;

	/// Charge `path` ; erreur si le fichier est absent, invalide, ou d'une version future.
	[[nodiscard]] static Result<dataio::NodePtr, String> Load(const std::filesystem::path &path);
	/// Écrit `root` atomiquement dans `path` (dossiers parents créés au besoin).
	[[nodiscard]] static Result<bool, String> Save(const std::filesystem::path &path, const dataio::NodePtr &root);

	/// Version lue dans `root` (-1 si absente ou non entière).
	[[nodiscard]] static int Version(const dataio::NodePtr &root) noexcept;

private:
	std::filesystem::path m_path;
};

} // namespace gamekit
