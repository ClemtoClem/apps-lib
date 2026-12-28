#pragma once
/**
 * @file world.hpp
 * @brief Monde voxel : table de hachage spatiale des chunks actifs, chargement et
 *        sauvegarde asynchrones sur le module `sql`, grille spatiale d'entités par
 *        chunk, maillage en tâche de fond, physique AABB et lancer de rayon.
 *
 * Flux de chargement / sauvegarde
 * 1. Le joueur avance : `Update(focus)` calcule les chunks à afficher (cylindre
 *    de rayon `viewDistance`, triés par distance) et ceux à décharger.
 * 2. Requête DB : un thread du pool calcule la clé de Morton et interroge le
 *    `RegionStore` (module sql). Absent → génération procédurale.
 * 3. Désérialisation : les voxels remplissent le tableau plat 1D ; les entités
 *    sauvegardées sont décodées en `EntityRecord` puis, sur le thread principal,
 *    réinstanciées en composants ECS.
 * 4. Mise en cache : le chunk est inséré dans la `core::RobinMap` active (clé de Morton).
 * 5. Déchargement : les chunks hors du champ de vision sont sérialisés (voxels +
 *    entités), envoyés à la base de manière asynchrone puis retirés de la table.
 *
 * Grille spatiale d'entités
 * - Chaque chunk maintient la liste des entités qu'il contient ; le composant
 *   `GridCell` mémorise le chunk et le rang → retrait O(1) par swap-remove.
 * - `UpdateEntityGrid` détecte en parallèle les entités qui ont franchi une
 *   frontière de chunk, puis les désinscrit de A et les inscrit dans B.
 * - `ForEachEntityNear(pos, n)` interroge le chunk courant et ses voisins dans un
 *   rayon de `n` chunks (configurable) : chaque voisin est une recherche O(1).
 */
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <core/paths.hpp>
#include <core/robin_map.hpp>
#include <ecs/ecs.hpp>
#include <jobs/jobs.hpp>
#include <math/math.hpp>

#include "blocks.hpp"
#include "chunk.hpp"
#include "entities.hpp"
#include "palette.hpp"
#include "mesher.hpp"
#include "plugins.hpp"
#include "storage.hpp"
#include "terrain.hpp"

namespace voxel {

struct WorldConfig {
	std::filesystem::path directory = core::AppDataDir("voxelia") / "worlds" / "default";
	uint64_t seed = 1337;
	TerrainSettings terrain;	// lu dans la base si le monde existe déjà
	StructureLookup structures; // structures des règles de génération (plugins)
	dataio::NodePtr terrainContent; // blocs et créatures du terrain (config.json des plugins, clé « terrain »)
	/// Blocs ajoutés aux plugins après la première version du jeu (« addedBlocks » des plugin.json) :
	/// absents de la numérotation des mondes enregistrés sans liste de noms.
	std::vector<std::string> lateBlocks;
	int viewDistance = 8;		 // rayon horizontal de chargement (chunks)
	int verticalDistance = 4;	 // rayon vertical (chunks)
	int simulationDistance = 4;	 // rayon de simulation des entités (chunks)
	int entityQueryRadius = 1;	 // rayon par défaut des recherches de voisinage (chunks)
	int maxPendingLoads = 48;	 // requêtes DB/génération simultanées
	int maxPendingMeshes = 24;	 // maillages simultanés
	int maxIntegratePerFrame = 32;
	int maxUnloadPerFrame = 32;
	bool fallingBlocks = true; // sable, gravier… tombent (physique des blocs)
	bool liquidFlow = true;	   // les liquides s'écoulent
	/// Monde d'un serveur : les chunks arrivent par `DeliverChunk`, rien n'est généré ni enregistré, la
	/// physique des blocs tourne sur le serveur.
	bool remote = false;
};

struct RayHit {
	IVec3 block;
	IVec3 normal; // face touchée
	BlockId id = kAir;
	float distance = 0.f;
};

struct MeshResult {
	ChunkKey key;
	IVec3 coord;
	uint32_t version;
	MeshData mesh;
};

struct WorldStats {
	size_t loadedChunks = 0;
	size_t materializedChunks = 0;
	size_t pendingLoads = 0;
	size_t pendingMeshes = 0;
	size_t entities = 0;
	size_t gridMoves = 0;
	uint64_t chunksLoadedFromDisk = 0;
	uint64_t chunksGenerated = 0;
	uint64_t chunksSaved = 0;
	uint64_t chunksUnloaded = 0;
	size_t memoryBytes = 0;
};

class World {
public:
	World(BlockRegistry &blocks, ecs::World &ecs, jobs::ThreadPool &pool, WorldConfig config);
	~World();
	World(const World &) = delete;
	World &operator=(const World &) = delete;

	/// Ouvre la base du monde ; lit/écrit la graine. Appeler `SetMeshContext` ensuite.
	bool Open();
	/// Sauvegarde tous les chunks chargés modifiés ou peuplés, puis la base (synchrone).
	void SaveAll();
	/// Boîtes solides hors de la grille (plateformes, cabines) : prises en compte par `MoveBody`.
	/// À remplir entre deux images, jamais pendant la simulation.
	std::vector<SolidBox> obstacles;
	/// Retire un bloc de l'image sans l'enlever du monde (il est dessiné à part : porte en mouvement).
	void SetHidden(const IVec3 &p, bool hidden);
	/// Enregistre tout et vide le monde (chunks et entités, sauf celles marquées `Transient`).
	void CloseAll();
	/// Tables de rendu des blocs (après résolution des textures).
	void SetMeshContext(std::shared_ptr<const MeshContext> ctx) noexcept { m_meshContext = std::move(ctx); }

	/// Streaming : requêtes, intégration des résultats, déchargements, maillages.
	/// `dt` (secondes) pilote la physique des blocs (chute, écoulement) de façon
	/// indépendante de la fréquence d'images.
	void Update(const math::FVector3 &focus, float dt) { Update(std::span(&focus, 1), dt); }
	/// Autour de plusieurs points (joueurs d'un serveur) ; aucun : le monde attend.
	void Update(std::span<const math::FVector3> foci, float dt);
	/// Monde distant : chunk demandé au serveur, puis reçu (contenu encodé, numéros du serveur traduits
	/// par `toLocal`).
	std::function<void(const IVec3 &coord)> onRequestChunk;
	bool DeliverChunk(const IVec3 &coord, std::span<const uint8_t> blob, std::span<const BlockId> toLocal);
	/// Monde distant : le serveur n'enverra pas ce chunk (trop loin) ; il pourra être redemandé.
	void ForgetChunk(const IVec3 &coord);
	/// Contenu d'un chunk prêt à envoyer à un client (numéros en mémoire, sans entités) ; vide s'il n'est
	/// pas chargé.
	[[nodiscard]] std::vector<uint8_t> EncodeForNetwork(const IVec3 &coord);

	// ── Accès aux chunks et voxels ───────────────────────────────────────
	[[nodiscard]] Chunk *GetChunk(ChunkKey key) noexcept;
	[[nodiscard]] Chunk *GetChunkAt(const IVec3 &coord) noexcept { return GetChunk(MakeChunkKey(coord)); }
	[[nodiscard]] Chunk *ReadyChunk(ChunkKey key) noexcept;
	[[nodiscard]] BlockId GetBlock(int x, int y, int z) const noexcept;
	/// Orientation du bloc (0 = identité) ; 0 si le voxel n'est pas chargé.
	[[nodiscard]] uint8_t GetOrient(int x, int y, int z) const noexcept;
	/// Modifie un voxel (chunk chargé requis) ; remaille le chunk et ses voisins touchés.
	bool SetBlock(int x, int y, int z, BlockId id, uint8_t orient = 0);
	/// Cellule d'une édition groupée (position locale au chunk).
	struct CellEdit {
		uint8_t x, y, z;
		BlockId id;
	};
	/// Écrit des cellules d'un chunk d'un coup, pour un état qui se recalcule (neige, feuilles mortes) : ni
	/// évènement, ni physique, et un chunk intact le reste (il ne sera pas enregistré). Un seul remaillage.
	bool EditCells(const IVec3 &coord, std::span<const CellEdit> cells);
	/// Place une structure préfabriquée, origine (ancre) en (x, y, z), orientée par `orient`.
	/// Retourne le nombre de blocs posés.
	size_t PlaceStructure(const Structure &st, int x, int y, int z, uint8_t orient = 0);
	[[nodiscard]] bool IsSolid(int x, int y, int z) const noexcept { return m_blocks.IsSolid(GetBlock(x, y, z)); }
	[[nodiscard]] bool IsLoaded(int x, int y, int z) const noexcept;
	[[nodiscard]] size_t LoadedChunkCount() const noexcept { return m_chunks.Size(); }
	template <typename Fn> void ForEachChunk(Fn &&fn) {
		for (auto &e : m_chunks)
			fn(*e.value);
	}

	// ── Entités et grille spatiale ───────────────────────────────────────
	ecs::Entity SpawnEntity(const EntityRecord &record);
	void DespawnEntity(ecs::Entity e);
	/// Recalcule l'appartenance des entités aux chunks (après le déplacement).
	void UpdateEntityGrid();
	/// Simule les créatures des chunks proches (errance, gravité, collisions) en parallèle.
	void SimulateEntities(const math::FVector3 &focus, float dt) { SimulateEntities(std::span(&focus, 1), dt); }
	void SimulateEntities(std::span<const math::FVector3> foci, float dt);
	/// Simule la chute des blocs (sable, gravier) et l'écoulement des liquides
	/// (viscosité), un budget de cellules par image.
	void TickBlocks(float dt);
	/// Explosion réaliste (type Minecraft) : rayons échantillonnés, atténuation par la
	/// résistance aux explosions des blocs, destruction et dégâts/recul des entités.
	/// Retourne les blocs explosifs atteints (TNT) à enchaîner. `destroyBlocks` = faux
	/// pour ne pas casser de blocs (règle « mobGriefing »).
	std::vector<IVec3> Explode(const math::FVector3 &center, float power, float damage, bool destroyBlocks = true);
	/// Appelle `fn(ecs::Entity)` pour chaque entité des chunks à moins de `radius`
	/// chunks de `pos` (radius < 0 : `entityQueryRadius` de la configuration).
	template <typename Fn> void ForEachEntityNear(const math::FVector3 &pos, int radius, Fn &&fn) {
		if (radius < 0)
			radius = m_config.entityQueryRadius;
		const IVec3 c = ChunkOfPosition(pos);
		for (int dy = -radius; dy <= radius; ++dy)
			for (int dz = -radius; dz <= radius; ++dz)
				for (int dx = -radius; dx <= radius; ++dx)
					if (Chunk *ch = GetChunk(MakeChunkKey(c.x + dx, c.y + dy, c.z + dz)))
						for (ecs::Entity e : ch->entities)
							fn(e);
	}
	/// Entités à moins de `radius` mètres (filtre exact sur la position), triées par distance.
	size_t QueryEntities(const math::FVector3 &pos, float radius, std::vector<ecs::Entity> &out, std::string_view kind = {});

	// ── Physique et rayons ───────────────────────────────────────────────
	/// Déplace une boîte (centre `position`, demi-étendues) en balayage axe par axe.
	void MoveBody(math::FVector3 &position, math::FVector3 &velocity, Body &body, float dt) const;
	[[nodiscard]] std::optional<RayHit> Raycast(const math::FVector3 &origin, const math::FVector3 &dir, float maxDistance) const;
	[[nodiscard]] bool BoxIntersectsSolid(const math::FAABB &box) const;
	/// Vrai si le point `p` est **dans** une boîte de collision d'un bloc solide (et pas
	/// seulement dans sa cellule) : vérifie les AABB de `BlockDef::collision`, ou le cube
	/// plein s'il n'y en a pas. Permet de distinguer « devant une porte » de « dans la porte ».
	[[nodiscard]] bool PointInSolid(const math::FVector3 &p) const;
	/// Collision avec les boîtes des blocs solides (cube plein, ou `BlockDef::collision`) ;
	/// `axis` ≥ 0 : `contact` reçoit le plan de contact le plus proche dans le sens `dir`, et `sloped` s'il
	/// appartient à une face inclinée.
	[[nodiscard]] bool Collide(const math::FAABB &box, int axis, float dir, float &contact, const math::FAABB *from = nullptr, bool *sloped = nullptr) const;
	/// Hauteur du sol sous un point : la plus haute surface entre `p.y - reach` et `p.y` (au-dessus de `p.y`
	/// si le point est dans la matière). Vide : rien à portée.
	[[nodiscard]] std::optional<float> GroundHeight(const math::FVector3 &p, float reach) const;

	// ── Résultats pour le rendu ──────────────────────────────────────────
	void DrainMeshes(std::vector<MeshResult> &out);
	void DrainUnloaded(std::vector<ChunkKey> &out);

	// ── Divers ───────────────────────────────────────────────────────────
	[[nodiscard]] WorldStats Stats() const;
	[[nodiscard]] WorldConfig &Config() noexcept { return m_config; }
	[[nodiscard]] WorldStorage &Storage() noexcept { return *m_storage; }
	[[nodiscard]] const TerrainGenerator &Terrain() const noexcept { return *m_terrain; }
	[[nodiscard]] BlockRegistry &Blocks() noexcept { return m_blocks; }
	[[nodiscard]] ecs::World &Ecs() noexcept { return m_ecs; }
	[[nodiscard]] int64_t Tick() const noexcept { return m_tick; }
	/// Altitude du sol en (x, z) (chunks chargés, sinon générateur).
	[[nodiscard]] int SurfaceHeight(int x, int z) const;
	/// Colonnes à ciel ouvert : carré `size`² depuis (x0, z0), vues du ciel jusqu'à l'altitude `y`
	/// comprise (chunks chargés, sinon relief du générateur). `open` rangé z, x.
	void SkyColumns(int x0, int z0, int size, int y, std::span<uint8_t> open);
	/// Recharge tous les chunks (après un changement de contenu).
	void RemeshAll();

	/// Complète chaque chunk **neuf** (jamais un chunk relu du disque) sur le fil principal, avant
	/// son maillage : générateurs des applications. `voxels` : kChunkVolume blocs (`VoxelIndex`).
	/// Le résultat doit être déterministe (graine) : un chunk non modifié n'est pas enregistré.
	using GenerationHook = std::function<void(const IVec3 &coord, std::span<BlockId> voxels)>;
	void SetGenerationHook(GenerationHook hook) { m_generationHook = std::move(hook); }

	/// Notifié à chaque modification de bloc (journal, événements de plugins).
	std::function<void(const IVec3 &pos, BlockId oldId, BlockId newId)> onBlockChanged;

private:
	struct LoadResult {
		IVec3 coord;
		DecodedChunk data;
		bool fromDisk = false;
	};

	void RequestLoads();
	void IntegrateLoaded();
	void UnloadFar();
	void UnloadChunk(Chunk &chunk);
	void ScheduleMeshes();
	/// Les 26 voisins à portée sont chargés : le maillage n'aura ni couture ni fausse lumière.
	[[nodiscard]] bool NeighborsReady(const IVec3 &coord) noexcept;
	/// Cube plein entouré de cubes pleins : aucune face à dessiner.
	[[nodiscard]] bool Buried(const Chunk &chunk) noexcept;
	/// Copie le chunk et sa marge dans `job` (rangées contiguës, fil du monde).
	void CaptureNeighborhood(const Chunk &chunk, MeshJob &job);
	/// Plus haute surface du générateur dans la colonne de chunks (gardée en mémoire).
	[[nodiscard]] int GeneratedSurface(int cx, int cz);
	[[nodiscard]] std::unique_ptr<MeshJob> TakeMeshJob();
	void IntegrateMeshes();
	void MarkDirty(const IVec3 &coord);
	std::vector<IVec3> m_hidden; // blocs retirés de l'image
	void RegisterEntity(ecs::Entity e, Chunk &chunk);
	void UnregisterEntity(ecs::Entity e);
	/// À portée d'un des points de chargement.
	[[nodiscard]] bool InRange(const IVec3 &c, int extra) const noexcept;
	/// Programme la simulation de `pos` et de ses voisins (chute / écoulement).
	void ScheduleBlockPhysics(const IVec3 &pos);
	/// Un bloc peut-il être remplacé par un liquide ou un bloc qui tombe ?
	[[nodiscard]] bool Replaceable(BlockId id) const noexcept;
	/// Met à jour une cellule liquide : réaction, alimentation, chute, étalement.
	void UpdateLiquid(const IVec3 &p, const BlockDef &def);
	void ScheduleLiquid(const IVec3 &p, float seconds);
	/// Avance les blocs en chute libre (gravité en m/s², une cellule par image au plus).
	void AdvanceFalling(float dt);

	BlockRegistry &m_blocks;
	ecs::World &m_ecs;
	jobs::ThreadPool &m_pool;
	WorldConfig m_config;
	std::unique_ptr<WorldStorage> m_storage;
	std::unique_ptr<TerrainGenerator> m_terrain;
	BlockPalette m_palette; ///< numérotation des blocs de ce monde (fichier blocks.txt)
	/// Contenu d'un chunk prêt à enregistrer (numéros du monde).
	[[nodiscard]] std::vector<uint8_t> EncodeForSave(const Chunk &chunk, std::span<const EntityRecord> records);
	/// Relit un chunk enregistré (numéros en mémoire). Appelable depuis un fil de calcul.
	[[nodiscard]] bool DecodeSaved(std::span<const uint8_t> blob, DecodedChunk &out) const;
	/// Monde enregistré sans liste de noms : choisit, chunk par chunk, la numérotation qui
	/// correspond au terrain, puis réécrit tout avec la liste du monde (copie de sûreté gardée).
	void RepairNumbering();
	/// Mers vidées par l'ancienne simulation des liquides : là où le terrain d'origine est liquide
	/// et où la sauvegarde est vide, remet une source. Une seule fois par monde (méta `liquids`) ;
	/// un vide couvert par un toit (base sous-marine) n'est pas touché. Copie de sûreté gardée.
	void RepairLiquids();
	GenerationHook m_generationHook;
	std::shared_ptr<const MeshContext> m_meshContext;

	core::RobinMap<ChunkKey, std::unique_ptr<Chunk>> m_chunks;
	jobs::Channel<LoadResult> m_loaded;
	jobs::Channel<MeshResult> m_meshed;
	jobs::Channel<std::unique_ptr<MeshJob>> m_meshJobsDone; // tampons rendus par le pool
	std::vector<std::unique_ptr<MeshJob>> m_meshJobs;		// tampons libres
	core::RobinMap<uint64_t, int> m_surfaces;				// `GeneratedSurface` par colonne
	std::vector<LoadResult> m_loadScratch;
	std::vector<MeshResult> m_meshReady;
	std::vector<ChunkKey> m_unloaded;
	std::vector<IVec3> m_wanted;
	std::vector<IVec3> m_centers, m_lastCenters; // points de chargement (chunks)
	std::vector<IVec3> m_blockPhysics;   // file des cellules à simuler (chute / écoulement)
	size_t m_blockPhysicsHead = 0;		 // index de lecture de la file
	struct LiquidTick {
		double due;
		IVec3 pos;
	};
	std::vector<LiquidTick> m_liquidQueue;		  // tas : le plus proche d'abord
	core::RobinMap<uint64_t, uint8_t> m_liquidDue; // cellules déjà prévues
	double m_liquidClock = 0.0;
	struct FallState {
		float speed = 0.f;	 // vitesse de chute (m/s), accélérée par la gravité
		float progress = 0.f; // avancement dans la cellule courante (0..1)
	};
	core::RobinMap<uint64_t, FallState> m_falling; // état de chute par cellule (sable, gravier)
	std::vector<IVec3> m_fallingActive;			   // cellules actuellement en chute libre
	std::atomic<int> m_pendingLoads{0};
	std::atomic<int> m_pendingMeshes{0};
	int64_t m_tick = 0;
	size_t m_lastGridMoves = 0;
	uint64_t m_fromDisk = 0, m_generated = 0, m_saved = 0, m_unloadedCount = 0;
	std::shared_ptr<std::atomic<bool>> m_alive = std::make_shared<std::atomic<bool>>(true);
};

} // namespace voxel
