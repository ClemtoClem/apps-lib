#pragma once
/**
 * @file palette.hpp
 * @brief Numérotation stable des blocs d'un monde.
 *
 * Les chunks enregistrés contiennent des numéros de blocs. Le numéro d'un bloc en mémoire
 * (`BlockId`) dépend de l'ordre de chargement des plugins : ajouter un bloc à un plugin décale
 * tous les suivants. Chaque monde garde donc **sa** liste de noms (`blocks.txt`, un nom par
 * ligne, le rang est le numéro enregistré) : on traduit à la lecture et à l'écriture. Un
 * nouveau bloc s'ajoute à la fin ; un bloc dont le plugin a disparu garde son numéro et son nom.
 *
 * Lecture depuis les fils de calcul (chunks relus), ajout depuis le fil principal.
 */
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "blocks.hpp"

namespace voxel {

class BlockPalette {
public:
	/// Relit `file` ; faux si absent. Un nom inconnu du registre y est recréé (bloc sans
	/// définition) pour ne pas être perdu au prochain enregistrement.
	bool Load(const std::filesystem::path &file, BlockRegistry &blocks);
	/// Liste initiale : l'ordre du registre, sans les noms de `excluded` (numérotation
	/// d'un monde enregistré avant l'existence de ces blocs).
	void Reset(const BlockRegistry &blocks, std::span<const std::string> excluded = {});
	/// Ajoute les blocs du registre absents de la liste ; vrai si elle a grandi (à enregistrer).
	bool Sync(const BlockRegistry &blocks);
	/// Écriture atomique (fichier temporaire puis renommage).
	bool Save(const std::filesystem::path &file) const;

	/// Numéros du monde → numéros en mémoire, sur place (numéro inconnu : air).
	void ToRuntime(std::span<BlockId> ids) const;
	/// Numéros en mémoire → numéros du monde, sur place.
	void ToWorld(std::span<BlockId> ids) const;
	[[nodiscard]] size_t Size() const;

private:
	struct Maps {
		std::vector<std::string> names;
		std::vector<BlockId> runtime; // numéro du monde → en mémoire
		std::vector<BlockId> world;	  // en mémoire → numéro du monde
		size_t synced = 0; // taille du registre au dernier ajout de noms
		bool identity = true;
	};
	[[nodiscard]] std::shared_ptr<const Maps> Get() const;
	void Set(std::shared_ptr<const Maps> maps);
	static void Index(Maps &m, const BlockRegistry &blocks);

	mutable std::mutex m_mutex;
	std::shared_ptr<const Maps> m_maps = std::make_shared<Maps>();
};

} // namespace voxel
