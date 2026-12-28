#pragma once
// Voxelia — rechargement à chaud : surveillance des fichiers des plugins.
#include <filesystem>
#include <map>
#include <vector>

#include <jobs/jobs.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/common.hpp"

namespace voxelia {

// ── Rechargement à chaud : surveillance des fichiers des plugins ─────────────
/// Fichiers modifiés depuis la dernière analyse, par nature.
struct FileChanges {
	std::vector<fs::path> sources;	   // code des plugins : recompilé puis rechargé (monde conservé)
	std::vector<fs::path> definitions; // JSON de contenu, maillages .obj/.b3d : blocs redéfinis
	std::vector<fs::path> textures;	   // .png : couches de texture recalculées
	std::vector<fs::path> models;	   // models/*.json : catalogue de l'atelier
	[[nodiscard]] bool Empty() const noexcept { return sources.empty() && definitions.empty() && textures.empty() && models.empty(); }
	[[nodiscard]] size_t Count() const noexcept { return sources.size() + definitions.size() + textures.size() + models.size(); }
};

/// Analyse des dates de modification des fichiers des plugins, une fois par seconde, sur un
/// thread du pool (aucun blocage de l'image) ; le thread principal applique les changements.
class HotReload {
public:
	bool enabled = true;
	void Update(const voxel::PluginManager &plugins, jobs::ThreadPool &pool);
	/// Changements détectés depuis le dernier appel (et oubliés).
	[[nodiscard]] FileChanges Take();
	/// Le fichier vient d'être écrit par le Studio : changement appliqué à la prochaine analyse.
	[[nodiscard]] uint64_t Scans() const noexcept { return m_scans; }

private:
	using Snapshot = std::map<fs::path, fs::file_time_type>;
	struct ScanResult {
		Snapshot snapshot;
		FileChanges changes;
	};
	Snapshot m_known;
	bool m_primed = false;
	uint64_t m_next = 0, m_scans = 0;
	jobs::AsyncValue<ScanResult> m_scan;
	FileChanges m_pending;
};

} // namespace voxelia
