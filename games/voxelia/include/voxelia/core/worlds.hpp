#pragma once
// Voxelia — gestion des mondes enregistrés : liste, renommer, dupliquer, corbeille, taille.
#include <string>
#include <vector>

#include <core/result.hpp>

#include "voxelia/core/settings.hpp"

namespace voxelia {

/// Un monde enregistré (dossier de `worlds/`).
struct WorldEntry {
	std::string folder;
	WorldSettings settings;
	uint64_t bytes = 0;		 // place occupée
	int64_t lastWrite = 0;	 // dernière modification (secondes, pour trier)
	fs::path thumbnail;		 // vignette (vide : aucune)
};

enum class WorldSort : uint8_t { LastPlayed, Name, Created, Size };

/// Mondes de `dir`, triés.
[[nodiscard]] std::vector<WorldEntry> ListWorlds(const fs::path &dir, WorldSort sort = WorldSort::LastPlayed);
/// Nom de dossier libre dans `dir` pour un monde appelé `name`.
[[nodiscard]] std::string FreeWorldFolder(const fs::path &dir, std::string_view name);
/// Change le nom affiché (le dossier ne bouge pas : rien ne casse).
Result<bool, std::string> RenameWorld(const fs::path &dir, std::string_view folder, std::string_view name);
/// Copie un monde ; rend le dossier de la copie (« nom (copie) »).
Result<std::string, std::string> DuplicateWorld(const fs::path &dir, std::string_view folder);
/// Met un monde à la corbeille (`dir`/../trash) ; rend son chemin, pour pouvoir annuler.
Result<fs::path, std::string> TrashWorld(const fs::path &dir, std::string_view folder);
/// Remet un monde depuis la corbeille.
Result<bool, std::string> RestoreWorld(const fs::path &trashed, const fs::path &dir, std::string_view folder);
/// Taille lisible : « 3,1 Mo ».
[[nodiscard]] std::string SizeText(uint64_t bytes);
/// Vrai si le nom, la description ou la graine contient `query` (sans la casse).
[[nodiscard]] bool WorldMatches(const WorldSettings &w, std::string_view query);

} // namespace voxelia
