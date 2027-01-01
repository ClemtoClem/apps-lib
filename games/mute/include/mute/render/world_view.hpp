#pragma once
/**
 * @file world_view.hpp
 * @brief Image du monde de MUTE : bâtiment texturé selon son état d'abandon, mobilier, portes,
 *        gravats, objets, robots et créatures, éclairés par les plafonniers survivants et par les
 *        lampes des robots.
 *
 * Le décor est découpé par pièce : on ne dessine que les pièces proches, au même niveau et dans le
 * champ. Chaque plafonnier n'éclaire que sa pièce (aucune lumière ne traverse les murs) ; la lampe
 * du joueur porte de vraies ombres. Rien ici ne modifie la simulation.
 */
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "mute/core/world.hpp"
#include "mute/render/rig.hpp"
#include "mute/render/surface_painter.hpp"

namespace mute {

/// Couleur d'un robot, d'après son identifiant (0xRRGGBB).
[[nodiscard]] uint32_t PlayerColor(uint16_t id) noexcept;

struct ViewSettings {
	int quality = 1; ///< 0 basse, 1 moyenne, 2 haute
	float brightness = 1.f;
	bool ownBody = false; ///< vue de l'extérieur : dessine aussi son propre robot
};

class WorldView {
public:
	/// Charge les modèles ; nul et message dans `error` si le rendu 3D est impossible.
	[[nodiscard]] static std::unique_ptr<WorldView> Create(sdl3::GpuDevice &device, std::string *error);
	~WorldView();
	WorldView(const WorldView &) = delete;
	WorldView &operator=(const WorldView &) = delete;

	/// (Re)construit le décor d'un niveau : textures peintes d'après sa graine, maillages par pièce.
	void Build(const LevelData &level, int quality);
	/// Débris et poussière d'un choc, d'une porte, de gravats.
	void Notice(const SimEvent &event);
	/// Éclat bref (créature qui surgit, coup reçu) : la caméra tremble.
	void Shake(float strength) noexcept;

	/// Dessine l'image vue par `camera`. `self` : robot du joueur, non dessiné (0 : aucun).
	void Render(sdl3::GpuCommandBuffer &cmd, sdl3::RenderTarget3D &target, const MissionSimulation &sim, uint16_t self, sdl3::Camera3D camera, const ViewSettings &settings, float dt);

	/// Trajet : l'escouade assise dans le camion, vue par `self`. `look` : regard, -1 … 1 sur chaque
	/// axe ; `progress` : 0 départ … 1 arrivée. Ne dépend d'aucun niveau.
	void RenderCabin(sdl3::GpuCommandBuffer &cmd, sdl3::RenderTarget3D &target, const std::vector<uint16_t> &squad, uint16_t self, sdl3::FPoint look, float progress, const ViewSettings &settings, float dt);

	[[nodiscard]] sdl3::Renderer3D &Renderer() noexcept { return *m_renderer; }
	[[nodiscard]] const sdl3::RenderStats &Stats() const noexcept { return m_renderer->Stats(); }
	[[nodiscard]] int VisibleRooms() const noexcept { return m_visibleRooms; }

private:
	struct Chunk {
		sdl3::MeshId mesh = 0;
		sdl3::Material material;
		math::FAABB box{};
	};
	struct Placed {
		const Model *model = nullptr;
		math::FMatrix4 world;
		math::FVector3 center{};
		float reach = 30.f; ///< distance au-delà de laquelle on ne le dessine plus (m)
		bool running = false;
		int lamp = -1;		///< plafonnier dont il partage le clignotement
		int prop = -1;		///< rang dans `Level().props` (portes animées)
	};
	struct RoomView {
		math::FAABB box{};
		int storey = 0;
		bool open = false; ///< hall à vides ou escalier : visible d'un étage à l'autre
		std::vector<Chunk> chunks;
		std::vector<Placed> props;
	};
	struct Shard {
		math::FVector3 position{}, velocity{}, spin{};
		math::FVector3 turn{};
		float size = 0.03f, life = 0.f, floor = 0.f;
		math::FVector4 tint{1.f, 1.f, 1.f, 1.f};
		bool hot = false; ///< étincelle : elle éclaire et s'éteint vite
	};
	/// Nappe d'eau d'une pièce, modelée à l'altitude 0.
	struct Sheet {
		sdl3::MeshId mesh = 0;
		math::FAABB box{};
	};
	/// Objet que la plateforme vient d'enlever : il monte en tournant, puis s'efface.
	struct Ghost {
		ItemKind kind = ItemKind::Vase;
		math::FVector3 position{};
		float age = 0.f;
	};
	struct Mote {
		math::FVector3 position{};
		float seed = 0.f;
	};

	WorldView() = default;
	void BuildChunks(const LevelData &level, int quality);
	void PlaceProps(const LevelData &level);
	void DrawRooms(const sdl3::Camera3D &camera, float aspect, const MissionSimulation &sim);
	void DrawActors(const MissionSimulation &sim, uint16_t hidden, float dt);
	void DrawCart(const MissionSimulation &sim, uint16_t self, float dt);
	void DrawItems(const MissionSimulation &sim, uint16_t self, float dt);
	void DrawPassages(const MissionSimulation &sim);
	// ── world_machines.cpp ─────────────────────────────────────────────────
	/// Voyants des installations, serrures, monte-charge, eau du sous-sol, plateforme du camion.
	void DrawMachines(const MissionSimulation &sim, float dt);
	void DrawLift(const LiftView &lift);
	void DrawPlatform(const PlatformView &platform, float dt, bool ghosts = true);
	/// L'outil choisi, dans le bas de l'image à la première personne.
	void DrawOwnTool(const MissionSimulation &sim, uint16_t self, const sdl3::Camera3D &camera);
	void LightMachines(const MissionSimulation &sim);
	/// Ligne d'afficheur à points, centrée sur le plan `screen` qui regarde -z ; `most` : pas maximal.
	void DrawText(const math::FMatrix4 &screen, const std::string &text, float y, float most, float width, uint32_t color);
	void Lamp(const math::FVector3 &at, float radius, uint32_t color, float strength);
	[[nodiscard]] static std::string Money(uint32_t value); ///< « 1 250 $ »
	[[nodiscard]] sdl3::Material Water(float opacity) const;
	void DrawParticles(const sdl3::Camera3D &camera, float dt);
	void LightScene(const MissionSimulation &sim, uint16_t self, const sdl3::Camera3D &camera, const ViewSettings &settings, float dt);
	void Add(const ModelMesh &mesh, const math::FMatrix4 &world, const math::FVector4 &tint, bool lit);
	void AddModel(const Model &model, const math::FMatrix4 &world, bool lit, float glow = 1.f);
	void AddPart(const ModelPart &part, const math::FMatrix4 &at, bool lit, float glow);
	void AddFurniture(const Placed &placed, const math::FMatrix4 &world, const MissionSimulation &sim, float glow);
	/// Meubles sortis de leur place : dessinés là où ils sont maintenant.
	void DrawMoved(const sdl3::Camera3D &camera, const math::FFrustum &frustum, const MissionSimulation &sim);
	void DrawAimedProp(const MissionSimulation &sim, uint16_t self);
	void Flush();
	void ReleaseLevel();

	std::unique_ptr<sdl3::Renderer3D> m_renderer;
	ModelLibrary m_models;
	Rigs m_rigs;
	std::vector<RoomView> m_rooms; ///< la dernière porte le décor sans pièce
	std::vector<LightSpawn> m_lamps;
	std::vector<float> m_flicker;  ///< éclat courant de chaque plafonnier, 0..1
	std::vector<float> m_presence; ///< part de chaque lampe dans l'éclairage (fondu à l'entrée dans la sélection)
	std::vector<sdl3::TextureId> m_levelTextures;
	math::FVector3 m_extraction{}, m_extractionHalf{};
	/// Instances de l'image, par maillage : [0, n) allumées, [n, 2n) éteintes.
	struct Bucket {
		const ModelMesh *mesh = nullptr;
		std::vector<sdl3::MeshInstance> instances;
	};
	std::vector<Bucket> m_buckets;
	sdl3::MeshId m_cube = 0, m_ball = 0, m_water = 0;
	sdl3::TextureId m_ripples = 0;
	std::vector<Shard> m_shards;
	std::map<uint16_t, float> m_chestLids; ///< couvercle des caisses à outils, lissé (0 … 1)
	std::vector<Sheet> m_sheets;
	std::vector<Ghost> m_ghosts;
	std::vector<Mote> m_motes;
	sdl3::Lighting m_lighting;
	float m_beamReach = 5.f; ///< distance du mur éclairé par la lampe du joueur, lissée (m)
	std::map<uint16_t, math::FVector3> m_beams; ///< direction lissée de chaque lampe
	float m_cartRoll = 0.f; ///< angle des roues du chariot
	float m_time = 0.f, m_shake = 0.f;
	float m_road = 0.f; ///< distance parcourue par le camion (m)
	int m_visibleRooms = 0;
	uint32_t m_dice = 12345;
	[[nodiscard]] float Random() noexcept; ///< 0..1
};

} // namespace mute
