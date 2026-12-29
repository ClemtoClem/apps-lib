#pragma once
// Voxelia — partie en cours : joueur, monde, créatures, survie, HUD, formulaires des plugins.
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <app/application.hpp>
#include <ecs/ecs.hpp>
#include <jobs/jobs.hpp>
#include <voxelia/plugins/value.hpp>
#include <sdl3/core/time.hpp>
#include <sdl3/render/image_ops.hpp>
#include <ui/ui.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/avatar/mesh.hpp"
#include "voxelia/avatar/preview.hpp"
#include "voxelia/game/hud_view.hpp"
#include "voxelia/audio/audio.hpp"
#include "voxelia/content/content.hpp"
#include "voxelia/core/features.hpp"
#include "voxelia/commands/commands.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/game/session.hpp"
#include "voxelia/plugins/plugin_host.hpp"
#include "voxelia/world/structures.hpp"

namespace voxelia {

// ── Session de jeu ─────────────────────────────────────────────────────────
struct PlayerInput {
	float moveX = 0, moveZ = 0;
	bool jump = false, descend = false, sprint = false;
	bool crouch = false; // Maj (au sol) : s'accroupir
	float lookDX = 0, lookDY = 0;
	bool primary = false, secondary = false, use = false;
	int hotbarDelta = 0;
	int hotbarSelect = -1;
	// Évènements ponctuels de l'image (remis à zéro après chaque mise à jour).
	int gesture = 0;			   // `voxel::AvatarGesture` (0 : aucun)
	bool cycleSwimStyle = false;   // K : nage suivante (crawl, brasse, dos crawlé)
	bool cycleCamera = false;	   // F6 : première personne → vue de dos → vue de face → vue de côté
	bool swapHands = false;		   // X : échange main droite / main gauche
	bool pickBlock = false;		   // clic du milieu : sélectionne le bloc visé dans la barre d'outils
	bool drop = false;			   // Q : jette un objet de la main active
	bool dropStack = false;		   // Ctrl+Q : jette toute la pile tenue
};

/// Émotes de la roue, dans `PlayerInput::gesture` et sur le réseau : après les gestes du corps
/// viennent les expressions, puis les micro-expressions.
inline constexpr int kEmoteExpression = 64, kEmoteMicro = 96, kEmoteClear = 127, kEmoteClip = 128;

/// Objets tenus et armure d'un personnage.
struct AvatarGear {
	ItemStack right, left;
	std::array<ItemStack, size_t(ArmorSlot::Count)> armor{};
};

/// Personnage visible dans le monde : apparence, maillage animé, visage et équipement.
struct AvatarView {
	std::shared_ptr<const avatar::Appearance> look; // choisie par le joueur ; nulle : le skin seul
	avatar::ExpressionState expression;
	// Emote choisie dans la roue.
	std::optional<avatar::Expression> manual;
	avatar::MicroExpression micro = avatar::MicroExpression::None;
	float manualTime = 0.f, microTime = 0.f;
	float hurtTime = 0.f, healTime = 0.f, health = -1.f;
	avatar::ClipPlayer clips; // animations du personnage
	// Préparé pour le dessin (`Game::DressAvatar`).
	std::shared_ptr<const avatar::Appearance> source, base, worn; // `base` : `look` avec le bon skin ; `worn` : sali et en armure
	std::array<std::optional<sdl3::Color>, size_t(ArmorSlot::Count)> armor{};
	std::string skin;
	uint64_t wornHash = 0, key = 0;
	std::array<float, 3> dirt{}; // boue, poussière, neige (0 … 3)
	std::array<uint8_t, 3> dirtLevel{};
	avatar::AvatarInstance instance;
	float deploy = 0.f, flap = 0.f, lastTime = -1.f;
	math::FVector3 origin{};
	float yaw = 0.f;
	bool drawn = false; // dessiné à la dernière image : ses lueurs éclairent
	std::vector<voxel::ModelVertex> vertices; // posés à l'avance, en parallèle (foule de PNJ)
	avatar::AvatarRanges ranges;			  // tranches de `vertices`
	// Atlas 128×64 des objets tenus et de l'armure (et du skin, pour un rig retouché).
	std::string gearKey;
	std::vector<uint8_t> gearAtlas;
	uint64_t gearModel = 0;
};

/// Vue de la caméra du joueur.
enum class CameraMode : uint8_t { FirstPerson, ThirdBack, ThirdFront, ThirdSide, Count };

/// Météo du monde (inspirée de ClassiCube : pluie / neige et ciel nuageux).
enum class WeatherKind : uint8_t { Clear = 0, Rain = 1, Snow = 2, Count = 3 };
[[nodiscard]] const char *WeatherId(WeatherKind w) noexcept;
[[nodiscard]] std::optional<WeatherKind> ParseWeather(std::string_view id) noexcept;

// ── Saisons ── date de 0 à 4 : printemps [0, 1[, été [1, 2[, automne [2, 3[, hiver [3, 4[.
[[nodiscard]] const char *SeasonId(int season) noexcept; ///< « spring », « summer », « autumn », « winter »
[[nodiscard]] std::optional<int> ParseSeason(std::string_view id) noexcept;
/// Froid de la date : 1 au cœur de l'hiver, −1 au cœur de l'été.
[[nodiscard]] float SeasonChill(float date) noexcept;
/// Feuillage restant des arbres à feuilles caduques, et feuilles mortes au sol (0..1).
[[nodiscard]] float SeasonFoliage(float date) noexcept;
[[nodiscard]] float SeasonLitter(float date) noexcept;
struct SnowInput {
	int x = 0, y = 0, z = 0;
	float date = 0.f, pack = 0.f; // date dans l'année, manteau général (couches)
	float temperature = 0.f;	  // climat de la colonne (−1 glacial … 1 torride)
	bool canopy = false;		  // sous un arbre
};
/// Couches de neige (0..8) d'une case à ciel ouvert.
[[nodiscard]] int SnowLevel(const SnowInput &in, uint64_t seed) noexcept;

struct GameOptions {
	bool plugins = true;	 // exécuter les plugins (faux : fond animé du menu)
	bool persistent = true;	 // sauvegarder à la fermeture
	bool cinematic = false;	 // caméra en rotation lente (fond du menu)
	bool headless = false;	 // serveur : aucun joueur local, rien à dessiner
	ClientLink *link = nullptr; // client : partie d'un serveur
	GameSink *sink = nullptr;	 // serveur : sorties vers les clients
	int maxViewDistance = 0;	 // client : distance de vue du serveur (0 : aucune limite)
	bool preview = false;	 // aperçu du menu : monde partiel (surface seule), sans entités
};

/// Dimension décrite par un plugin (`world/dimensions/`) : un monde à part dans la sauvegarde.
struct Dimension {
	std::string id, label, generator; // générateur vide : terrain du monde (dimension principale)
	std::optional<math::FVector3> sky, fog; // couleurs (0..1) ; absentes : ciel du jour et de la nuit
	std::optional<float> fixedTime;			 // heure figée (0..1)
	bool skyLight = true;					 // faux : le ciel n'éclaire pas
	float minLight = 0.045f;				 // lumière au plus noir
	bool sun = true, clouds = true, stars = true; // astres (soleil et lune), nuages, étoiles
	float fogDistance = 0.f;				 // la brume cache tout au-delà, en blocs (0 : distance de vue)
	float gravity = 1.f;
};

/// Ce que vise le joueur, pour l'affichage en haut de l'écran.
struct TargetInfo {
	std::string name, description, facts; // `name` vide : rien de visé
	ItemId item = 0;					   // icône (0 : aucune)
};

class Game {
public:
	struct PlayerSlot; // game/players.cpp
	/// Effet de statut actif (« regeneration », « poison », « speed »…) : nom, durée, niveau.
	/// Le moteur ne fait que le décompte ; les scripts en donnent l'action.
	struct StatusEffect {
		std::string id;
		float remaining = 0.f; // secondes
		int level = 1;
	};
	Game(Content &content, Settings &settings, const PluginSettingsStore &pluginSettings, jobs::ThreadPool &pool, voxel::Renderer *renderer,
		 ui::Context &ui);
	~Game();

	bool Open(const fs::path &worldDir, const WorldSettings &world, GameOptions options = {});
	void Update(const PlayerInput &input, float dt);
	void Render(app::Application &ctx);
	/// HUD dans `area` : zone de contenu de la fenêtre (sous la barre de titre personnalisée).
	void DrawHud(sdl3::Canvas &canvas, float dt, const sdl3::FRect &area);
	void Save();
	void ApplySettings();
	void ApplyWorldSettings(const WorldSettings &w);
	/// Recharge la logique des plugins (scripts) sans redémarrer le monde :
	/// l'état (entités, blocs, base) est conservé, seuls les hooks, systèmes et
	/// commandes sont réenregistrés.
	void ReloadPlugins();
	/// Éclats des textures d'un bloc (casse, coups).
	void BlockParticles(const math::IVec3 &p, voxel::BlockId id, int count, float speed, float size, float life);
	/// Lumière des blocs (0..1) près de la caméra.
	[[nodiscard]] float BlockLightNear(const math::FVector3 &p) const;
	/// Lumière du ciel (0..1) : 1 dehors, 0 au fond d'une grotte.
	[[nodiscard]] float SkyLightNear(const math::FVector3 &p) const;
	[[nodiscard]] voxel::ParticleSystem &Particles() noexcept { return m_particles; }
	/// Demande un rechargement à chaud (différé : sûr depuis un script ou la console).
	void RequestReloadPlugins() noexcept { m_reloadPending = true; }
	/// Relâche les modèles rig des entités (poignées GPU) : les rigs modifiés par le
	/// Studio (modèles et créatures) sont re-téléversés à la prochaine image.
	void ReloadEntityModels();

	[[nodiscard]] voxel::World &World() noexcept { return *m_world; }
	[[nodiscard]] ecs::World &Ecs() noexcept { return m_ecs; }
	/// Joueur courant : le joueur local, ou celui pour qui le serveur agit (`WithPlayer`).
	[[nodiscard]] ecs::Entity Player() const noexcept { return m_player; }
	// ── Joueurs (game/players.cpp) ───────────────────────────────────────
	/// Tous les joueurs présents.
	[[nodiscard]] std::vector<PlayerRef> Players() const;
	[[nodiscard]] std::vector<ecs::Entity> PlayerEntities() const;
	[[nodiscard]] bool IsPlayer(ecs::Entity e) const noexcept;
	[[nodiscard]] std::string PlayerName(ecs::Entity e) const;
	/// Pseudos connus (complétion).
	[[nodiscard]] std::vector<std::string> KnownPlayerNames() const;
	[[nodiscard]] Role PlayerRole(ecs::Entity e) const;
	/// Exécute `fn` comme si `e` était le joueur courant (inventaire, vie, visée…) ; faux si `e` n'est pas un joueur.
	bool WithPlayer(ecs::Entity e, const std::function<void()> &fn);
	/// Comme `WithPlayer`, le temps d'une portée : `PlayerScope scope(game, entité);`.
	[[nodiscard]] PlayerSlot *EnterPlayer(ecs::Entity e);
	void LeavePlayer(PlayerSlot *s);
	/// Serveur : arrivée et départ d'un joueur. `saved` : son état enregistré (vide : nouveau).
	ecs::Entity AddPlayer(std::string_view name, Role role, std::string_view skin, std::string_view saved);
	/// Rend l'état du joueur, relevé après « player_leave » : ce que les plugins lui rendent en partant est gardé.
	std::string RemovePlayer(ecs::Entity e);
	void SetPlayerRole(ecs::Entity e, Role role);
	/// État complet du joueur courant (position, inventaire, vie…), en JSON.
	[[nodiscard]] std::string SavePlayerState() const;
	void LoadPlayerState(std::string_view json);
	/// Serveur : applique ce que le client a fait depuis la dernière fois.
	struct RemoteInput {
		math::FVector3 position{}, velocity{};
		float yaw = 0, pitch = 0;
		bool onGround = false, flying = false, crouching = false;
		int hotbar = 0, avatarState = 0, swimStyle = 0;
		int primaryPresses = 0, secondaryPresses = 0; // appuis depuis le dernier envoi
		PlayerInput keys;
	};
	void UpdateRemotePlayer(ecs::Entity e, const RemoteInput &in, float dt);
	/// Mode du joueur courant : 0 survie, 1 créatif, 2 visiteur.
	[[nodiscard]] int PlayerMode() const noexcept { return m_playerMode; }
	void SetPlayerMode(int mode);
	[[nodiscard]] bool Visitor() const noexcept { return m_playerMode == 2; }
	[[nodiscard]] bool God() const noexcept { return m_god; }
	void SetGod(bool on) noexcept { m_god = on; }
	[[nodiscard]] float SpeedScale() const noexcept { return m_speedScale; }
	void SetSpeedScale(float v) noexcept { m_speedScale = std::clamp(v, 0.f, 10.f); }
	[[nodiscard]] bool Frozen() const noexcept { return m_frozen; }
	void SetFrozen(bool on) noexcept { m_frozen = on; }
	/// Client : le serveur permet de voler.
	void SetMayFly(bool on) noexcept {
		m_mayFly = on;
		m_flying = m_flying && on;
	}
	/// Client : coup reçu par une entité (clignote en rouge).
	void MarkHurt(ecs::Entity e) { m_hurtTimes[e.Bits()] = m_entityAnimTime; }
	/// Client : fenêtre de cases fermée par le serveur.
	void DismissSlots() { m_slotsWindow.reset(); }
	[[nodiscard]] bool AllowedAction(std::string_view action) const;
	/// Autorisations de ce monde (commandes et actions).
	[[nodiscard]] Permissions &Rights() noexcept { return m_permissions; }
	[[nodiscard]] const Permissions &Rights() const noexcept { return m_permissions; }
	[[nodiscard]] commands::Memory &CommandMemory();
	[[nodiscard]] std::string UnknownCommand(std::string_view cmd) const;
	/// Lance une commande pour `sender` (nul : console) ; rend la réponse.
	std::string RunCommand(ecs::Entity sender, std::string_view name, Role role, std::string_view line);
	void SetServerControl(ServerControl *control) noexcept { m_control = control; }
	[[nodiscard]] ServerControl *Control() const noexcept { return m_control; }
	[[nodiscard]] ClientLink *Link() const noexcept { return m_options.link; }
	[[nodiscard]] bool Remote() const noexcept { return m_options.link != nullptr; }
	[[nodiscard]] bool Headless() const noexcept { return m_options.headless; }
	/// Message à un joueur (nul : à tous).
	void Tell(ecs::Entity to, std::string text, sdl3::Color c = {0, 0, 0, 0});
	/// Petit message éphémère au joueur courant.
	void Notify(std::string text, sdl3::Color c = {0, 0, 0, 0});
	[[nodiscard]] std::array<ItemStack, 41> InventorySnapshot() const; // 36 cases, 4 armures, main gauche
	[[nodiscard]] const ItemStack &Cursor() const noexcept { return m_cursor; }
	void SetCursor(const ItemStack &s) noexcept { m_cursor = s; }
	/// Remplace l'inventaire du joueur courant.
	void SetInventory(std::span<const ItemStack> stacks);
	void SetHotbar(int index) noexcept { m_hotbarIndex = std::clamp(index, 0, int(kHotbarSlots) - 1); }
	[[nodiscard]] int Hotbar() const noexcept { return m_hotbarIndex; }
	bool CraftRecipe(std::string_view id);
	/// Contenu de la fenêtre de cases ouverte : remplacé par celui du client.
	bool SetSlotsItems(const Value &items);
	[[nodiscard]] Value SlotsValue() const;
	[[nodiscard]] std::string SlotsId() const { return m_slotsWindow ? m_slotsWindow->id : std::string(); }
	void SubmitRemoteForm(std::string_view form, Value values);
	void CloseRemoteForm(std::string_view form);
	/// Minage en cours du joueur courant.
	[[nodiscard]] std::pair<math::IVec3, float> Mining() const noexcept { return {m_miningBlock, m_miningProgress}; }
	void SetMining(const math::IVec3 &p, float progress) noexcept { m_miningBlock = p, m_miningProgress = progress; }
	struct SeatState {
		bool seated = false, bed = false;
		math::FVector3 anchor{}, lie{0, 0, 1};
	};
	/// Joueur porté par une entité (game/riding.cpp) : siège dans le repère du véhicule, cap déjà suivi.
	struct Riding {
		ecs::Entity vehicle;
		math::FVector3 seat{};
		float yaw = 0, pitch = 0, roll = 0;
	};
	/// Assoit le joueur courant sur une entité ; s'accroupir en descend. Faux si c'est impossible.
	bool Mount(ecs::Entity vehicle, const math::FVector3 &seat);
	/// Commande qu'un passager peut viser (JSON « controls » de l'entité) : boîte d'une pièce du modèle,
	/// dans le repère du véhicule. Un clic dessus émet `entity_click` avec `control`.
	struct VehicleControl {
		std::string id, label; // texte sous le viseur (clé i18n)
		math::FVector3 min, max;
	};
	[[nodiscard]] std::vector<VehicleControl> ControlsOf(std::string_view kind) const;
	void Dismount();
	/// Véhicule à roues (JSON « vehicle ») : réglages de cette sorte d'entité, nul si ce n'en est pas un.
	[[nodiscard]] const voxel::VehicleDef *VehicleOf(std::string_view kind);
	/// Demi-dimensions de la boîte d'une entité (JSON « collision.size ») ; vide si elle n'en déclare pas.
	[[nodiscard]] std::optional<math::FVector3> HalfExtentsOf(std::string_view kind) const;
	/// Suspension, vitesse et commandes d'une entité ; nul si ce n'est pas un véhicule.
	[[nodiscard]] voxel::VehicleState *VehicleStateOf(ecs::Entity e);
	/// Place et inclinaison d'une entité (cap seul si elle n'a pas de roues).
	[[nodiscard]] voxel::VehiclePose PoseOf(ecs::Entity e) const;
	/// Siège (repère de l'entité, depuis le milieu de sa boîte) dans le monde.
	[[nodiscard]] math::FVector3 SeatIn(ecs::Entity vehicle, const math::FVector3 &seat) const;
	/// Fait tourner une entité sans à-coup entre deux pas de jeu (0 : arrêt).
	void SetSpin(ecs::Entity e, float radiansPerSecond);
	/// Taille d'un individu (1 : celle de son genre), pieds en place.
	void SetGrowth(ecs::Entity e, float scale);
	/// Joue l'animation `clip` du modèle ; vide : revient à l'allure.
	void PlayClip(ecs::Entity e, std::string_view clip, bool loop);
	[[nodiscard]] const std::optional<Riding> &Ridden() const noexcept { return m_riding; }
	/// Client : état décidé par le serveur.
	void SetRiding(std::optional<Riding> r);
	/// Joueurs portés par cette entité.
	[[nodiscard]] std::vector<ecs::Entity> Riders(ecs::Entity vehicle);
	struct Assembly {
		ecs::Entity entity;
		Clip clip;
		bool carry = false;
	};
	[[nodiscard]] const std::unordered_map<uint64_t, Assembly> &Assemblies() const noexcept { return m_assemblies; }
	/// Serveur : bloc changé (à envoyer aux clients).
	std::function<void(const math::IVec3 &, voxel::BlockId)> onBlock;
	[[nodiscard]] SeatState Seat() const noexcept;
	void SetSeat(const SeatState &s);
	[[nodiscard]] float DeathTimer() const noexcept { return m_deathTimer; }
	[[nodiscard]] const std::string &DeathCause() const noexcept { return m_deathCause; }
	void SetDeath(float timer, std::string cause) { m_deathTimer = timer, m_deathCause = std::move(cause); }
	void SetEffects(std::vector<StatusEffect> list) { m_effects = std::move(list); }
	/// Client : joueurs et créatures envoyés par le serveur (game/remote.cpp).
	struct Puppet {
		ecs::Entity entity;
		math::FVector3 from{}, to{};
		float yawFrom = 0, yawTo = 0, pitch = 0, time = 0;
		bool player = false;
		std::string name; // joueurs : nom affiché
		Role role = Role::Survival;
		voxel::AvatarPose pose;
		voxel::SwimStyle swim = voxel::SwimStyle::Crawl;
		voxel::AvatarGesture gesture = voxel::AvatarGesture::None;
		float gestureTime = 0, walkPhase = 0, animTime = 0, swing = 1.f;
		voxel::AvatarState state = voxel::AvatarState::Stand;
		bool crouching = false, flipped = false;
		float speed = 0;
		ItemId held = 0, offhand = 0;
		std::array<ItemId, 4> armor{};
		AvatarView view;
	};
	[[nodiscard]] std::unordered_map<uint64_t, Puppet> &Puppets() noexcept { return m_puppets; }
	ecs::Entity EnsurePuppet(uint64_t id, std::string_view kind, std::string_view skin, std::string_view props, bool player, float scale = 1.f);
	void RemovePuppet(uint64_t id);
	/// Client : message reçu, vie et temps du serveur.
	void StartSwing(const math::IVec3 &root, voxel::BlockId from, uint8_t orient);
	void ReceiveSay(std::string_view text, sdl3::Color color);
	void SetVitals(float health, float maxHealth);
	[[nodiscard]] Content &GetContent() noexcept { return m_content; }
	[[nodiscard]] PluginHost *PluginsHost() noexcept { return m_pluginHost.get(); }
	[[nodiscard]] WorldSettings &WorldInfo() noexcept { return m_worldSettings; }
	[[nodiscard]] const fs::path &WorldDir() const noexcept { return m_worldDir; }
	[[nodiscard]] float TimeOfDay() const noexcept { return m_timeOfDay; }
	/// Météo en cours, intensité lissée (0..1) et numéro de révision (synchronisation réseau).
	[[nodiscard]] WeatherKind CurrentWeather() const noexcept { return m_weather; }
	[[nodiscard]] float WeatherIntensity() const noexcept { return m_weatherIntensity; }
	[[nodiscard]] uint32_t WeatherRevision() const noexcept { return m_weatherRevision; }
	void SetWeather(WeatherKind kind, float seconds = 0.f);
	/// Saison en cours (0 printemps … 3 hiver), date exacte et manteau neigeux général (couches).
	[[nodiscard]] int Season() const noexcept { return std::clamp(int(m_season), 0, 3); }
	[[nodiscard]] float SeasonDate() const noexcept { return m_season; }
	[[nodiscard]] float SnowPack() const noexcept { return m_snowPack; }
	/// Les saisons agissent ici (fonctionnalité active, monde principal).
	[[nodiscard]] bool SeasonsOn() const;
	/// Change la date ; `settle` : la neige prend aussitôt l'épaisseur habituelle à cette date.
	void SetSeason(float date, bool settle = true);
	void SyncSeason(float date, float pack) noexcept { m_season = std::clamp(date, 0.f, 3.9999f), m_snowPack = std::clamp(pack, 0.f, 8.f); }
	/// Neige sur les plantes autour d'un point (0..1).
	[[nodiscard]] float SnowNear(const math::FVector3 &p) const;
	/// Bascule le bloc racine (porte, lampe) vers son autre état : orientation gardée, parties
	/// remplacées, mouvement des battants. Faux si le bloc ne bascule pas.
	bool ToggleBlock(const math::IVec3 &root);
	// ── Assemblages mobiles (game/assemblies.cpp) : un groupe de blocs qui se déplace ──
	/// Crée l'assemblage d'un presse-papiers, coin minimal en `corner` ; nul si le presse-papiers est
	/// vide. Sa vitesse est celle de l'entité ; `carry` : il emporte le joueur qui s'y trouve.
	ecs::Entity SpawnAssembly(const Clip &clip, const math::FVector3 &corner, bool carry);
	/// Remplace un bloc de l'assemblage (cellule locale).
	bool SetAssemblyBlock(ecs::Entity e, const math::IVec3 &cell, voxel::BlockId id);
	// ── Dimensions (game/dimensions.cpp) ─────────────────────────────────
	[[nodiscard]] const Dimension &CurrentDimension() const noexcept { return m_dimension; }
	[[nodiscard]] std::string MainDimension() const;
	/// Gravité du joueur : 1 normale, 0 aucune, −1 inversée.
	/// Œil du joueur : point de départ de sa visée.
	[[nodiscard]] math::FVector3 PlayerEye() const noexcept { return m_eye; }
	[[nodiscard]] float PlayerGravity() const noexcept { return m_playerGravity; }
	void SetPlayerGravity(float g) noexcept { m_playerGravity = std::clamp(g, -1.f, 1.f); }
	/// Dimension décrite par un plugin ; nul si elle est inconnue.
	[[nodiscard]] std::optional<Dimension> FindDimension(std::string_view id) const;
	/// Demande le voyage (fait au début de l'image suivante : sûr depuis un script). Sans
	/// position : là où le joueur avait quitté cette dimension, sinon son point d'arrivée.
	/// Le monde quitté est enregistré ; l'évènement « dimension_changed » suit le chargement.
	bool Travel(std::string_view id, std::optional<math::FVector3> at = std::nullopt);
	void SetTimeOfDay(float t) noexcept { m_timeOfDay = t - std::floor(t); }
	[[nodiscard]] bool Flying() const noexcept { return m_flying; }
	void SetFlying(bool f) noexcept { m_flying = f; }
	[[nodiscard]] bool CanFly() const noexcept;
	void Teleport(const math::FVector3 &p);
	/// Applique un skin au joueur (composant ECS `Skin`).
	void SetPlayerSkin(std::string_view id);
	/// Applique l'apparence complète (visage, palette, morphologie) au joueur.
	void SetPlayerAppearance(std::shared_ptr<const avatar::Appearance> appearance) { m_avatar.look = std::move(appearance); }
	/// Téléverse la texture de skin du joueur vers le renderer.
	[[nodiscard]] const voxel::Camera &Camera() const noexcept { return m_camera; }
	/// Caméra imposée (mode éditeur : caméra libre) ; le streaming des chunks la suit.
	void SetCameraOverride(std::optional<voxel::Camera> camera) noexcept { m_cameraOverride = camera; }
	[[nodiscard]] bool CameraOverridden() const noexcept { return m_cameraOverride.has_value(); }
	void Say(std::string text, sdl3::Color c = {0, 0, 0, 0});
	void Log(std::string text);
	/// Journalise et diffuse l'évènement aux plugins ; vrai si un gestionnaire l'a annulé.
	bool Emit(std::string_view type, const Value &payload, std::string_view plugin = "game");
	[[nodiscard]] std::deque<std::string> &ConsoleLines() noexcept { return m_console; }
	void ClearConsole() noexcept;
	/// Change à chaque message : dit quand refaire la mise en page du terminal.
	[[nodiscard]] uint64_t ConsoleRevision() const noexcept { return m_consoleRevision; }
	std::string ExecuteConsole(const std::string &line);
	size_t SpawnCrowd(std::string_view kind, size_t count, float radius);
	[[nodiscard]] voxel::BlockId SelectedBlock() const noexcept;
	[[nodiscard]] int64_t Tick() const noexcept { return m_tickCount; }
	[[nodiscard]] bool WorldLoaded() const noexcept { return m_worldLoadEmitted; }
	[[nodiscard]] double LastUpdateMs() const noexcept { return m_lastUpdateMs; }
	[[nodiscard]] const ecs::Schedule &Schedule() const noexcept { return m_schedule; }
	/// Lumières dynamiques (`LightEmitter`) les plus proches de `eye` (au plus 16).
	void CollectLights(const math::FVector3 &eye, std::vector<voxel::PointLight> &out);
	/// Construit le contenu mobile de la scène autour de `eye` (modèles texturés des entités,
	/// avatar du joueur, assemblages, objets) pour une caméra externe (Studio). Remplit les
	/// tampons internes et rend une vue valable jusqu'au prochain appel. `daylight`/`minLight`
	/// teintent les modèles ; `thirdPersonAvatar` dessine l'avatar entier (tête visible).
	[[nodiscard]] voxel::SceneContent BuildSceneContent(const math::FVector3 &eye, float daylight, float minLight, bool thirdPersonAvatar = false);
	/// Boîtes de collision des entités sans modèle, remplies par le dernier `BuildSceneContent`.
	[[nodiscard]] std::span<const voxel::BoxInstance> SceneBoxes() const noexcept { return m_boxes; }
	/// État d'animation déduit d'une créature (repos, marche, sprint, saut, chute, nage,
	/// sommeil, repas, vol, mort) : utilisé par le rendu et vérifiable par les tests.
	[[nodiscard]] voxel::MotionState CreatureMotionState(ecs::Entity e) const;
	/// Sons des entités (`SoundEmitter`) audibles depuis `listener`.
	void CollectSounds(const math::FVector3 &listener, std::vector<SoundSource> &out);
	/// Définit la force d'un effet de post-traitement (« underwater », « heat »,
	/// « glare », « stun », « suffocate ») depuis les scripts de plugins.
	void SetPostEffect(std::string_view name, float strength);
	/// Ouvre/ferme le menu d'inventaire (fabrication, four).
	void ToggleInventory() noexcept;
	[[nodiscard]] bool Creative() const noexcept { return m_playerMode == 1; }
	/// Difficulté courante (0 normale, 1 difficile) — réglage global.
	[[nodiscard]] int Difficulty() const noexcept { return m_worldSettings.difficulty >= 2 ? 1 : 0; }
	[[nodiscard]] bool Peaceful() const noexcept { return m_worldSettings.difficulty <= 0; }
	/// Multiplicateur de vie des créatures selon la difficulté.
	[[nodiscard]] float DifficultyHealthScale() const noexcept { return Difficulty() >= 1 ? 1.5f : 1.f; }

	// ── Survie (game/survival.cpp) : mécanismes seulement — les règles (faim, régénération,
	// chute, lave, alimentation, effets) sont écrites dans les scripts des plugins (plugin vanilla),
	// chacune activable et réglable dans le registre des fonctionnalités (`Features()`).
	/// Ajoute (ou prolonge / renforce) un effet sur une entité (le joueur par défaut).
	void AddEffect(ecs::Entity e, std::string_view id, float seconds, int level = 1);
	void RemoveEffect(ecs::Entity e, std::string_view id);
	/// Niveau de l'effet `id` (0 : absent).
	[[nodiscard]] int EffectLevel(ecs::Entity e, std::string_view id) const noexcept;
	[[nodiscard]] const std::vector<StatusEffect> &Effects(ecs::Entity e) const;
	/// Dégâts infligés au joueur (armure et effet « resistance » selon la fonctionnalité
	/// `vanilla:armor`, mort selon `vanilla:death`).
	/// Faux si rien n'a été perdu (mode créatif, répit, armure, refus d'un plugin).
	bool DamagePlayer(float amount, std::string_view cause);
	/// « entity_damage » : vrai si un plugin refuse ces dégâts.
	[[nodiscard]] bool DamageRefused(ecs::Entity target, float amount, ecs::Entity source, std::string_view cause);
	void HealPlayer(float amount);
	/// Clic droit avec un objet qui n'est ni un bloc ni une armure : évènement `item_use`
	/// (les plugins décident : manger, lancer, boire…). Vrai si un gestionnaire l'a pris en charge.
	bool UseItem(ItemId item);
	void AddXp(int amount);
	void SetXp(int total) noexcept { m_xp = std::max(0, total); }
	[[nodiscard]] int Xp() const noexcept { return m_xp; }
	[[nodiscard]] int XpLevel() const noexcept;
	[[nodiscard]] float XpProgress() const noexcept; // 0..1 vers le niveau suivant
	[[nodiscard]] float Hunger() const noexcept { return m_hunger; }
	void SetHunger(float v) noexcept { m_hunger = std::clamp(v, 0.f, 20.f); }
	[[nodiscard]] float Saturation() const noexcept { return m_saturation; }
	void SetSaturation(float v) noexcept { m_saturation = std::clamp(v, 0.f, 20.f); }
	[[nodiscard]] float Air() const noexcept { return m_air; }
	void SetAir(float v) noexcept { m_air = std::clamp(v, 0.f, 10.f); }
	[[nodiscard]] bool Dead() const noexcept { return m_deathTimer > 0.f; }
	void SetSpawnPoint(std::optional<math::FVector3> p) noexcept { m_spawnPoint = p; }
	[[nodiscard]] math::FVector3 SpawnPoint() const;
	/// Point de départ du monde (nouveaux joueurs, /spawn).
	void SetWorldSpawn(const math::FVector3 &p);
	/// Modificateurs posés par les scripts (effets speed/slowness, jump_boost, haste,
	/// slow_falling…) : multiplient la vitesse de marche, l'impulsion de saut, la vitesse de
	/// minage et la gravité du joueur. Remis à 1 par `player.reset_modifiers()`.
	struct MovementScale {
		float speed = 1.f, jump = 1.f, mining = 1.f, gravity = 1.f;
	};
	void SetMovementScale(const MovementScale &m) noexcept { m_movement = m; }
	[[nodiscard]] const MovementScale &Movement() const noexcept { return m_movement; }
	/// Fonctionnalités du jeu (plugins) avec les réglages du monde courant.
	[[nodiscard]] FeatureRegistry &Features() noexcept { return m_content.features; }
	[[nodiscard]] bool FeatureOn(std::string_view id, bool fallback = true) const { return m_content.features.Enabled(id, fallback); }

	// ── Créatures (game/creatures.cpp) : apparition d'après la définition, IA, mort ──
	/// Crée une entité d'après sa définition (taille, vie, errance, gravité) ; un genre sans
	/// définition donne une entité générique.
	ecs::Entity SpawnCreature(std::string_view kind, const math::FVector3 &at, bool wander = true);
	/// Dégâts infligés à une entité (joueur compris) : recul, rancune, sons, mort, butin.
	void DamageEntity(ecs::Entity e, float amount, ecs::Entity source = {}, std::string_view cause = {});
	/// Mort d'une créature : évènement, butin (« drops »), expérience (« xp »), retrait.
	void KillEntity(ecs::Entity e, ecs::Entity killer = {});
	/// Objet au sol (ramassé au contact du joueur).
	ecs::Entity DropItem(ItemId item, int count, const math::FVector3 &at);
	/// Étiquettes de la définition du genre d'une entité.
	[[nodiscard]] std::vector<std::string> EntityTags(ecs::Entity e);
	/// Vrai si l'entité appartient à la catégorie (« creature », « player », « item », ou genre exact).
	[[nodiscard]] bool EntityMatches(ecs::Entity e, std::string_view filter);
	/// Biome du monde en (x, z), identifiant de plugin (« vanilla:plains », « vanilla:swamp »…).
	[[nodiscard]] std::string BiomeAt(int x, int z) const;

	// ── Ambiances sonores par canal (game.ambient) ──────────────────────────
	void PlayAmbient(std::string sound, float volume, std::string channel, bool loop, float fadeIn, float fadeOut, bool music = false);
	/// Un plugin joue-t-il sa propre musique ? (la playlist du jeu se tait)
	[[nodiscard]] bool MusicTaken() const noexcept;
	/// Retire les ambiances arrivées au bout (fin de piste).
	void DropFinishedSounds(std::span<const uint64_t> keys);
	void StopAmbient(std::string_view channel, float fadeOut);
	// ── Surbrillances des plugins (game.highlight) : boîtes filaires ─────────
	struct Highlight {
		math::FVector3 min, max;
		sdl3::Color color;
	};
	void SetHighlight(std::string id, const math::FVector3 &min, const math::FVector3 &max, sdl3::Color color);
	/// Programme un tick du bloc (x, y, z) dans `seconds` : ses gestionnaires `voxel.block_tick`
	/// seront appelés (feu, mécanismes, croissance programmée…).
	void ScheduleBlockTick(const math::IVec3 &pos, float seconds);
	void ClearHighlight(std::string_view id);
	// ── Panneaux et titres des plugins (game.board, game.title) ──────────────
	/// Panneau au bord droit de l'écran du joueur courant : {title, lines: [[gauche, droite] | texte]} ; nul : retiré.
	void SetBoard(std::string_view id, const Value &spec);
	/// Grand titre au centre de l'écran du joueur courant : {text, subtitle, seconds}.
	void ShowTitle(const Value &spec);
	/// Cadran en bas à gauche de l'écran du joueur courant : {value, max, unit, label} ; nul : retiré.
	void SetGauge(std::string_view id, const Value &spec);
	[[nodiscard]] const std::map<std::string, Highlight, std::less<>> &Highlights() const noexcept { return m_highlights; }

	// ── Formulaires des plugins (game.open_ui(p, "form", spec)) — game/forms.cpp ──
	/// Ouvre un formulaire déclaratif : champs `label`, `text`, `number`, `slider`, `bool`,
	/// `choice`, `block` (avec `default`, `description`, `visible_if: {field, in: […]}`),
	/// boutons ; la validation émet `form_submit(p, form, v)` (`v._button` : bouton cliqué).
	void OpenForm(const Value &spec);
	void CloseForm(bool notify = true);
	[[nodiscard]] bool FormOpen() const noexcept { return m_form.has_value(); }
	/// Fenêtre modale du jeu ouverte (inventaire ou formulaire) : souris libre, joueur immobile.
	[[nodiscard]] bool ModalOpen() const noexcept { return m_emoteWheel || m_inventoryOpen || m_form.has_value() || m_slotsWindow.has_value(); }
	/// Fenêtre de cases (`game.open_ui(p, "slots", …)`) : le plugin donne le contenu et reçoit « slots_changed »
	/// à chaque modification, puis « slots_closed ».
	void OpenSlots(const Value &spec);
	void CloseSlots();
	/// Serveur : renvoie la fenêtre de cases telle qu'elle est ici.
	void ResendSlots();
	[[nodiscard]] bool SlotsOpen() const noexcept { return m_slotsWindow.has_value(); }
	/// Un champ de l'inventaire ou du coffre ouvert a le focus clavier (la saisie lui revient).
	[[nodiscard]] bool InventoryTextFocused() const noexcept { return m_invUi && m_invUi->HasKeyboardFocus(); }
	/// Commandes du joueur à cette image (celles des plugins : monter à l'échelle, conduire…).
	[[nodiscard]] const PlayerInput &Input() const noexcept { return m_input; }

	// ── Structures des plugins (structure.*) : presse-papiers en mémoire, fichiers ──
	[[nodiscard]] std::map<std::string, Clip, std::less<>> &Clips() noexcept { return m_clips; }
	/// Dossier des structures du monde (`structures/`), ou d'échange entre mondes (`shared`).
	[[nodiscard]] fs::path StructuresDir(bool shared) const {
		return shared ? m_worldDir.parent_path().parent_path() / "structures" : m_worldDir / "structures";
	}

	// ── Avatar du joueur : postures, nages, gestes ───────────────────────
	[[nodiscard]] voxel::AvatarState PlayerState() const noexcept { return m_avatarState; }
	[[nodiscard]] const voxel::AvatarPose &PlayerPose() const noexcept { return m_pose; }
	[[nodiscard]] voxel::SwimStyle SwimStyle() const noexcept { return m_swimStyle; }
	void SetSwimStyle(voxel::SwimStyle s) noexcept { m_swimStyle = s; }
	[[nodiscard]] bool Crouching() const noexcept { return m_crouching; }
	/// Coup de bras en cours.
	[[nodiscard]] bool Swinging() const noexcept { return m_swing < 1.f; }
	/// Joue un geste (coucou, grands signes, petit coucou, enfilage d'armure).
	void PlayGesture(voxel::AvatarGesture g);
	/// Joue le code d'une émote (`PlayerInput::gesture`) : geste du corps ou expression du visage.
	void PlayEmote(int code);
	static void ApplyEmote(AvatarView &v, int code);
	/// Posture du jeu animée par les clips du personnage, avec leurs sons.
	[[nodiscard]] voxel::AvatarPose AnimateAvatar(AvatarView &v, const voxel::AvatarInput &in, const math::FVector3 &at, float dt);
	/// Roue des émotes : gestes, expressions et micro-expressions.
	void ToggleEmoteWheel() { m_emoteWheel = !m_emoteWheel; }
	[[nodiscard]] bool EmoteWheelOpen() const noexcept { return m_emoteWheel; }
	void DrawEmoteWheel(sdl3::Canvas &c, const sdl3::FRect &area);
	[[nodiscard]] AvatarView &PlayerAvatar() noexcept { return m_avatar; }
	/// S'assoit sur le bloc (chaise) / se couche dans le lit en (x, y, z) ; faux si impossible.
	bool SitOn(const math::IVec3 &block);
	bool SleepIn(const math::IVec3 &block);
	/// Se relève (siège, lit).
	void StandUp();
	[[nodiscard]] CameraMode GetCameraMode() const noexcept { return m_cameraMode; }
	/// Oriente le regard (radians) ; sur un serveur, celui du client suit.
	void SetLook(float yaw, float pitch);
	[[nodiscard]] float Yaw() const noexcept { return m_yaw; }
	[[nodiscard]] float Pitch() const noexcept { return m_pitch; }
	/// Accroupi maintenu sans touche (scripts, accessibilité).
	void SetCrouchLock(bool on) noexcept { m_crouchLock = on; }
	/// Clic simulé sur l'objet visé à la prochaine mise à jour (1 : gauche, 2 : droit).
	void QueueClick(bool right) noexcept { m_pendingClick = right ? 2 : 1; }
	/// Texte de recherche de l'inventaire créatif.
	void SetCreativeSearch(std::string text) { m_creativeSearch = std::move(text); }
	void SetCameraMode(CameraMode m) noexcept { m_cameraMode = m; }

	// ── Inventaire ────────────────────────────────────────────────────────
	/// Ajoute `count` × `item` (barre d'outils puis inventaire) ; retourne le reste non rangé.
	int Give(ItemId item, int count);
	/// Retire jusqu'à `count` × `item` ; retourne le nombre retiré.
	int Take(ItemId item, int count);
	[[nodiscard]] int CountOf(ItemId item) const noexcept;
	/// Clic du milieu : sélectionne le bloc (ou l'objet au sol) visé dans la barre d'outils.
	/// En survie, cherche d'abord dans la barre puis échange avec le sac ; en créatif, remplace
	/// la case active. Faux si rien n'est visé ou si l'objet n'est pas dans l'inventaire.
	bool PickBlock();
	/// Jette l'objet tenu en main droite (`wholeStack` : toute la pile) devant le joueur.
	bool DropHeld(bool wholeStack);
	/// Retire `count` objets de l'inventaire et les jette devant le joueur (serveur : DropItem).
	bool DropFromInventory(ItemId item, int count);
	/// Trie le sac (cases 9..35) par nom et regroupe les piles identiques.
	void SortInventory();
	/// Objet tenu en main droite (case active de la barre) ou gauche.
	[[nodiscard]] const ItemStack &Held(bool rightHand = true) const noexcept;
	[[nodiscard]] const ItemStack &ArmorPiece(ArmorSlot s) const noexcept { return m_armor[size_t(s)]; }
	/// Équipe la pièce d'armure (anime le geste « enfiler ») ; l'ancienne pièce est rendue.
	bool EquipArmor(ItemId item);
	[[nodiscard]] int ArmorPoints() const noexcept;
	/// Son ponctuel à la position donnée (porte, lampe, bouton…).
	void PlaySound(std::string sound, const math::FVector3 &at, float volume = 1.f);
	[[nodiscard]] bool InventoryOpen() const noexcept { return m_inventoryOpen; }
	[[nodiscard]] const voxel::MechanicsStats &Mechanics() const noexcept { return m_mechanics; }
	/// Simulation suspendue (ticks, scripts, entités) : le streaming des chunks, le
	/// joueur et le rendu continuent (Studio : pause / pas à pas).
	void SetPaused(bool paused) noexcept { m_paused = paused; }
	[[nodiscard]] bool Paused() const noexcept { return m_paused; }
	/// Avance la simulation suspendue de `ticks` pas fixes.
	void Step(int ticks = 1) noexcept { m_stepRequests += ticks; }

private:
	void CreatePlayer();
	void LoadWorldSpawn();
	/// Branche le générateur de plugin du monde (`TerrainSettings::script`) sur les chunks neufs et
	/// place le joueur d'un monde neuf à son point d'apparition (après le chargement des scripts).
	void SetupScriptGenerator(bool newPlayer);
	void UpdatePlayer(const PlayerInput &in, float dt);
	void Interact(const PlayerInput &in, float dt);
	void FixedTick(float dt);
	void PumpMeshes();
	void DrawInventoryMenu(sdl3::Canvas &c, float dt);
	/// Dernier enfant des écrans d'inventaire : pile tenue par le curseur et info-bulle, au-dessus de tout.
	[[nodiscard]] ui::WidgetBuilder InventoryOverlay(float s);
	/// Arbre de l'inventaire (survie ou créatif), construit quand sa structure change.
	[[nodiscard]] ui::WidgetBuilder BuildInventory(float s, float width, float height);
	[[nodiscard]] ui::WidgetBuilder BuildSurvivalInventory(float s, float width);
	[[nodiscard]] ui::WidgetBuilder BuildCreativeInventory(float s, float width);
	/// Case d'inventaire : icône, quantité, survol ; le clic est traité par `ApplySlotClick`.
	void PaintSlot(sdl3::Canvas &c, const sdl3::FRect &r, const ItemStack &slot, bool hovered, float s, bool creativeSource = false,
				   std::optional<ArmorSlot> armor = std::nullopt, std::string_view placeholder = {});
	/// Case de la barre d'accès dans une fenêtre d'inventaire : celle en main est entourée.
	void PaintHotbarSlot(sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered, float s);
	/// Clic sur une case : prendre/poser/échanger, moitié/un, transfert rapide, armure, réserve créative.
	void ApplySlotClick(ItemStack &slot, bool leftClick, bool rightClick, bool shift, bool creativeSource = false,
						std::optional<ArmorSlot> armor = std::nullopt);
	std::unique_ptr<ui::Ui> m_invUi;		// écran d'inventaire ou de coffre (retenu)
	std::function<void()> m_invAction;	// action différée après l'affichage (fermer, changer d'onglet…)
	ItemId m_invHoverItem = 0;				// objet sous la souris (info-bulle)
	bool m_invHover = false;
	std::shared_ptr<const std::vector<ItemId>> m_creativeResults; // résultat filtré de l'inventaire créatif
	void UpdateCreativeResults();
	std::vector<std::pair<ItemId, ItemId>> m_smeltRows; // fours transformables, en cache
	uint64_t m_smeltRevision = UINT64_MAX;
	/// Case d'inventaire : icône, quantité, clic gauche (prendre/poser/échanger), clic droit (moitié/un).
	void DrawItemIcon(sdl3::Canvas &c, const sdl3::FRect &r, ItemId item, uint8_t alpha = 255);
	/// Nom, description et caractéristiques du bloc, de la créature ou de l'objet visé.
	[[nodiscard]] TargetInfo DescribeTarget() const;
	std::unique_ptr<HudView> m_hud; // interface retenue du HUD
	ItemId m_hudTargetItem = 0;		// icône de l'objet visé
	/// Ce que le HUD montre cette image.
	[[nodiscard]] HudModel DescribeHud(float dt);
	[[nodiscard]] HudPainters MakeHudPainters();
	[[nodiscard]] std::string DebugText(float dt) const;
	void DrawStackCount(sdl3::Canvas &c, const sdl3::FRect &r, const ItemStack &stack, float s) const;
	void DrawTooltip(sdl3::Canvas &c, float x, float y, ItemId item, float s);
	void DrawPaperDoll(sdl3::Canvas &c, const sdl3::FRect &r);
	/// Ingrédients d'une recette (objet ou « #étiquette » → quantité).
	[[nodiscard]] std::map<std::string, int> RecipeNeeds(const Recipe &rec) const;
	[[nodiscard]] int CountMatching(std::string_view ingredient) const;
	[[nodiscard]] bool CanCraft(const Recipe &rec) const;
	void Craft(const Recipe &rec);
	/// Recettes triées (réalisables d'abord), recalculées seulement quand l'inventaire change.
	[[nodiscard]] const std::vector<std::pair<const Recipe *, bool>> &SortedRecipes();
	/// Atlas des icônes (blocs en perspective isométrique, objets) pour le HUD.
	void EnsureIconAtlas(sdl3::Canvas &c);
	void UpdateAvatar(const PlayerInput &in, float dt);
	void UpdateSwimming(const PlayerInput &in, float dt, math::FVector3 &v, voxel::Body &b);
	void UpdateWeather(float dt);
	void UpdateSeasons(float dt);
	/// Neige, glace et feuilles mortes des colonnes chargées, quelques-unes par image (voir seasons.cpp).
	void UpdateGroundCover();
	struct CoverColumn {
		int x = 0, z = 0, low = 0, high = 0, chunks = 0; // rangs de chunks
		[[nodiscard]] uint64_t Key() const noexcept { return (uint64_t(uint32_t(x)) << 32) | uint32_t(z); }
	};
	void CoverGround(const CoverColumn &column, bool onlyLess);
	void UpdateFallingLeaves(float dt);
	void RefreshAvatarGear(AvatarView &v, const AvatarGear &gear, std::string_view skin);
	/// (Re)charge le rig édité de l'avatar (`<core>/models/player_avatar.json`) si modifié.
	void EnsureAvatarRig();
	/// Pose du rig de l'avatar : animation nommée selon l'état, sinon pose procédurale.
	[[nodiscard]] std::vector<voxel::PartOffset> AvatarRigPose(const voxel::AvatarPose &pose, voxel::AvatarState state, float time) const;
	/// Clic gauche/droit sur un bloc ou une entité : fonctions des plugins, puis action par défaut.
	bool ClickBlock(const voxel::RayHit &hit, bool right);
	[[nodiscard]] Value ClickPayload(bool right) const;
	bool ClickEntity(ecs::Entity e, bool right, std::string_view control = {});
	[[nodiscard]] std::optional<VehicleControl> AimedControl(const math::FVector3 &eye, const math::FVector3 &dir) const;
	[[nodiscard]] math::FVector3 RiderEye() const;
	/// Direction du repère du pilote (véhicule penché compris) dans le monde.
	[[nodiscard]] math::FVector3 RideDirection(const math::FVector3 &v) const;
	void DrawAimedControl(sdl3::Canvas &canvas, const sdl3::FRect &area) const;
	/// Serveur : envoie un panneau au joueur courant s'il a changé ; faux sans serveur.
	bool SendPanel(std::string_view kind, std::string_view id, const Value &spec);
	[[nodiscard]] bool SetCrouch(bool crouch);
	/// Pose le bloc et ses parties (portes, lits) ; faux si une cellule est occupée.
	bool PlaceBlock(const math::IVec3 &p, voxel::BlockId id);
	/// Casse le bloc et les autres cellules de son bloc multiple.
	voxel::BlockId BreakBlock(const math::IVec3 &p);
	/// Minage progressif : avance le cassage du bloc ciblé (dureté × outil tenu) et le casse
	/// quand l'avancement atteint 1. `dt` : durée de l'image.
	void MineBlock(const math::IVec3 &p, float dt);
	/// Interrompt le minage (cible perdue ou bouton relâché).
	void StopMining() noexcept;
	[[nodiscard]] math::IVec3 RootOf(const math::IVec3 &p, voxel::BlockId id) const;
	/// Cellule d'une partie du bloc `root` (haut de porte, tête de lit), selon son orientation.
	[[nodiscard]] math::IVec3 PartCell(const math::IVec3 &root, const voxel::BlockPart &part) const;

	Content &m_content;
	Settings &m_settings;
	const PluginSettingsStore &m_pluginSettings;
	jobs::ThreadPool &m_pool;
	voxel::Renderer *m_renderer; // nul : partie sans image (serveur)
	ui::Context &m_ui;
	ecs::World m_ecs;
	ecs::Schedule m_schedule;
	std::unique_ptr<voxel::World> m_world;
	std::unique_ptr<PluginHost> m_pluginHost;
	// Joueurs d'un serveur : l'état de chacun est échangé avec les champs du joueur courant.
	std::vector<std::shared_ptr<PlayerSlot>> m_players;
	void SwapPlayer(PlayerSlot &s);
	[[nodiscard]] PlayerSlot *FindPlayer(ecs::Entity e) const noexcept;
	[[nodiscard]] const std::vector<StatusEffect> *OtherEffects(ecs::Entity e) const noexcept;
	std::vector<math::FVector3> FocusPoints() const;
	void TouchBlocks(bool loaded);
	void TrackLanding(bool swimming, bool seated);
	void EndGroundTracking(bool swimming, bool seated);
	void UpdatePuppets(float dt);
	void DrawNameTags(sdl3::Canvas &c, const sdl3::FRect &area);
	std::unordered_map<uint64_t, Puppet> m_puppets;
	Permissions m_permissions;
	ServerControl *m_control = nullptr;
	std::shared_ptr<commands::Memory> m_commandMemory;
	int64_t m_effectsTick = -1;
	int m_playerMode = 1;
	bool m_god = false, m_frozen = false, m_mayFly = false;
	float m_speedScale = 1.f; // /speed
	Dimension m_dimension;
	struct TravelRequest {
		std::string id;
		std::optional<math::FVector3> at;
	};
	std::optional<TravelRequest> m_travel; // voyage demandé
	std::string m_arrivedFrom;			   // dimension quittée, jusqu'à « dimension_changed »
	[[nodiscard]] bool OpenDimension(const std::string &id);
	void DoTravel(const TravelRequest &request);
	GameOptions m_options;
	WorldSettings m_worldSettings;
	fs::path m_worldDir;
	ecs::Entity m_player;
	voxel::Camera m_camera;
	float m_yaw = 0, m_pitch = 0;
	bool m_flying = true;
	float m_flip = 0.f;			 // 0 : debout, 1 : tête en bas (gravité inversée), lissé
	math::FVector3 m_eye{};		 // œil du joueur (visée), quelle que soit la caméra
	float m_playerGravity = 1.f; // sens de la gravité du joueur (−1 : vers le haut)
	float m_timeOfDay = 0.3f;
	WeatherKind m_weather = WeatherKind::Clear;
	float m_weatherIntensity = 0.f;
	float m_weatherTimer = 120.f; // secondes avant le prochain changement automatique
	uint32_t m_weatherRevision = 0;
	float m_season = 0.4f, m_snowPack = 0.f;
	float m_snowNear = 0.f;		 // neige sur les plantes, lissée autour de la caméra
	float m_leafDebt = 0.f;		 // feuilles à faire tomber
	uint32_t m_leafCount = 0;
	struct {
		bool ready = false, growing = true;
		std::array<voxel::BlockId, 8> snow{};
		voxel::BlockId litter = voxel::kAir, frozen = voxel::kAir, water = voxel::kAir;
		uint32_t state = UINT32_MAX; // état à appliquer (paliers)
		float pack = 0.f, nextScan = 0.f;
		std::vector<CoverColumn> columns; // chargées, les plus proches d'abord
		size_t at = 0;
		core::RobinMap<uint64_t, uint64_t> done; // colonne → état appliqué
	} m_cover;
	float m_tickAccumulator = 0;
	bool m_paused = false;
	std::optional<voxel::Camera> m_cameraOverride;
	voxel::MechanicsStats m_mechanics;
	int m_stepRequests = 0;
	int64_t m_tickCount = 0;
	int64_t m_savedTick = 0;
	int m_hotbarIndex = 0;
	static constexpr size_t kHotbarSlots = 9, kInventorySlots = 36; // barre (0..8) + 3 rangées
	std::vector<ItemStack> m_slots;										 // barre d'outils puis inventaire principal
	std::array<ItemStack, size_t(ArmorSlot::Count)> m_armor{};
	ItemStack m_offhand; // main gauche
	ItemStack m_noItem;
	std::optional<voxel::RayHit> m_target;
	std::deque<std::string> m_console;
	uint64_t m_consoleRevision = 0;
	std::vector<voxel::MeshResult> m_meshScratch;
	std::vector<voxel::ChunkKey> m_unloadScratch;
	std::vector<voxel::BoxInstance> m_boxes;
	struct Board {
		std::string title, left, right; // colonnes : une ligne de texte par ligne du panneau
	};
	std::map<std::string, Board, std::less<>> m_boards;
	struct Gauge {
		std::string label, unit;
		float value = 0.f, max = 100.f, shown = 0.f; // `shown` rattrape `value` en douceur
	};
	std::map<std::string, Gauge, std::less<>> m_gauges;
	std::map<std::tuple<uint64_t, std::string, std::string>, std::string> m_sentPanels; // serveur : (joueur, sorte, id) → dernier contenu envoyé
	std::string m_title, m_subtitle;
	float m_titleTime = 0, m_titleLength = 0;
	std::map<std::string, float> m_postEffects; // effets de post-traitement définis par les scripts
	float m_hunger = 20.f;					   // faim (0..20)
	float m_air = 10.f;						   // air restant sous l'eau (0..10)
	struct SlotsWindow {
		std::string id, title;
		int columns = 9;
		std::vector<ItemStack> slots;
		std::vector<std::string> labels; // texte des cases vides, dans l'ordre
		std::string saved; // dernier contenu envoyé au plugin
		uint64_t revision = 0; // une reconstruction du coffre par ouverture
	};
	std::optional<SlotsWindow> m_slotsWindow;
	void DrawSlotsWindow(sdl3::Canvas &c, float dt);
	[[nodiscard]] ui::WidgetBuilder BuildSlotsWindow(float s, float width, float height);
	PlayerInput m_input;
	bool m_inventoryOpen = false;			   // menu d'inventaire / fabrication / four ouvert
	ItemStack m_cursor;						   // pile tenue par le curseur (clic d'inventaire)
	std::string m_creativeSearch;			   // recherche de l'inventaire créatif
	int m_creativeTab = 0;					   // catégorie de l'inventaire créatif
	ItemId m_hoverItem = 0;					   // objet survolé (info-bulle)
	// Caches de l'interface d'inventaire (évite de reconstruire listes et recettes chaque image).
	struct CreativeEntry {
		ItemId id = 0;
		int category = 0;
		std::string haystack; // nom + identifiant en minuscules
	};
	struct CreativeCache {
		uint64_t contentRevision = UINT64_MAX;
		size_t blocks = SIZE_MAX, items = SIZE_MAX;
		std::vector<CreativeEntry> entries;
		int tab = -1;
		std::string query;
		std::vector<ItemId> results;
	} m_creativeCache;
	uint64_t m_craftSignature = 0;
	size_t m_craftRecipeCount = SIZE_MAX;
	uint64_t m_craftContentRevision = UINT64_MAX;
	std::vector<std::pair<const Recipe *, bool>> m_craftCache;
	// Icônes du HUD : atlas de 32×32 par objet (blocs puis objets).
	std::optional<sdl3::Texture> m_iconAtlas;
	size_t m_iconAtlasBlocks = 0, m_iconAtlasItems = 0;
	static constexpr int kIconSize = 32, kIconColumns = 64;
	// Avatar et états du joueur.
	voxel::AvatarState m_avatarState = voxel::AvatarState::Stand;
	voxel::SwimStyle m_swimStyle = voxel::SwimStyle::Crawl;
	voxel::AvatarPose m_pose;
	voxel::AvatarGesture m_gesture = voxel::AvatarGesture::None;
	float m_gestureTime = 0, m_animTime = 0, m_walkPhase = 0, m_swing = 1.f, m_horizontalSpeed = 0;
	bool m_crouching = false;
	bool m_crouchLock = false;
	int m_pendingClick = 0;
	std::optional<math::IVec3> m_seat, m_bed; // bloc occupé (chaise, lit)
	std::optional<Riding> m_riding;			   // véhicule ou monture
	std::optional<VehicleControl> m_aimedControl; // commande du véhicule visée
	void FollowVehicle();
	void UpdateVehicles(float dt);
	/// Décalage du dessin d'un corps posé sur une pente (≤ 0) : ses pieds touchent le sol au milieu.
	[[nodiscard]] float SlopeSink(const math::FVector3 &position, const math::FVector3 &half) const;
	std::unordered_map<uint64_t, voxel::VehicleState> m_vehicles;
	std::map<std::string, std::optional<voxel::VehicleDef>, std::less<>> m_vehicleDefs;
	std::unordered_map<uint64_t, float> m_spins; // vitesse de rotation donnée par un plugin (rad/s)
	void TurnEntities(float dt);
	ecs::Entity m_damageSource;					 // auteur du coup en cours sur le joueur
	math::FVector3 m_bodyOrigin{};			   // centre du modèle (monde) ; cap du corps
	float m_bodyYaw = 0;
	math::FVector3 m_restAnchor{};			   // centre du corps assis / couché
	std::optional<std::pair<ecs::Entity, float>> m_targetEntity; // entité visée (distance)
	bool m_leftCancelled = false;			   // clic gauche pris en charge par un plugin (pas de casse)
	math::FVector3 m_lieDirection{0, 0, 1};	   // direction de la tête dans le lit
	float m_sleepTime = 0;
	float m_fallStartY = 0;
	bool m_wasOnGround = true;
	math::IVec3 m_touched[2] = {}; // cases du dernier contact (traversée, sous les pieds)
	// Escalade d'un mur (jusqu'à 3 blocs) : direction, sommet visé, horloge d'animation.
	bool m_climbing = false;
	math::FVector3 m_climbDir{};
	float m_climbTop = 0, m_climbTime = 0;
	float m_backstrokeBlend = 0; // caméra vers le ciel en dos crawlé
	CameraMode m_cameraMode = CameraMode::FirstPerson;
	AvatarView m_avatar; // personnage du joueur
	avatar::AvatarPreview m_doll; // inventaire
	std::pair<std::string, std::vector<uint8_t>> m_dollSkin;
	avatar::ThumbnailCache m_emoteFaces;
	bool m_emoteWheel = false;
	int m_queuedEmote = 0; // choisie dans la roue, jouée à la prochaine image
	avatar::AvatarCache m_avatarCache;
	struct AvatarTexture {
		std::weak_ptr<const avatar::AvatarModel> model;
		uint64_t handle = 0;
	};
	std::unordered_map<uint64_t, AvatarTexture> m_avatarTextures; // une image par apparence visible
	// Avatar édité (rig, forme + animations) rechargé depuis <core>/models/player_avatar.json.
	std::optional<voxel::Model> m_avatarRig;
	fs::path m_avatarRigPath;
	std::filesystem::file_time_type m_avatarRigMtime{};
	bool m_avatarRigEdited = false; // forme ou animations changées dans l'atelier du Studio
	// Entités : poignée de modèle par kind (rig téléversé une fois).
	struct EntityVisual { // modèle d'un genre de créature, ajusté à son image
		voxel::Model model;
		uint64_t handle = 0;
		std::vector<uint64_t> materials; // images des matières suivantes
		math::FVector3 offset{}, center{}; // déplacement ; pivot des rotations d'ensemble
		float scale = 1.f, yaw = 0.f;
		math::FVector4 shader{0.18f, 0.f, 1.f, 0.f};
	};
	std::map<std::string, EntityVisual, std::less<>> m_entityVisuals;
	struct EntityMotion {
		float phase = 0.f, amount = 0.f, last = 0.f;
	};
	std::unordered_map<uint64_t, EntityMotion> m_entityMotion; // allure de marche
	std::unordered_map<uint64_t, float> m_hurtTimes;		   // instant du dernier coup reçu
	/// Créature morte : son cadavre reste affiché le temps de l'animation de mort.
	struct CorpseAnim {
		std::string kind, skin;
		math::FVector3 center{}, half{};
		float yaw = 0.f, start = 0.f;
		uint64_t key = 0; // entité morte : son personnage tombe tel qu'il était
	};
	std::vector<CorpseAnim> m_corpseAnims;
	/// Créature au corps de personnage (game/npc_view.cpp).
	struct NpcOutfit {
		std::shared_ptr<const avatar::Appearance> look; // nulle : modèle d'origine
		AvatarGear gear;
		float scale = 1.f;
	};
	struct Npc {
		AvatarView view;
		voxel::AvatarPose pose;
		float animTime = 0.f, walkPhase = 0.f, speed = 0.f, swing = 1.f, turn = 0.f, lastSeen = -1.f;
		uint32_t clipSerial = 0;
		// Les sommets posés resservent une image sur deux de loin : le corps avance, seuls ses membres attendent.
		int builtLod = -1;
		uint32_t builtFrame = 0;
		uint64_t builtModel = 0;
	};
	struct NpcDraw {
		uint64_t key = 0;
		std::string_view kind, look;
		math::FVector3 feet{};
		float yaw = 0.f, speed = 0.f, grown = 1.f;
		voxel::MotionState state = voxel::MotionState::Idle;
		bool onGround = true, hurt = false;
		float deadFor = -1.f; // secondes depuis la mort (< 0 : vivant)
		const voxel::PlayedClip *played = nullptr;
		math::FVector4 tint{1.f, 1.f, 1.f, 1.f};
	};
	std::map<std::string, NpcOutfit, std::less<>> m_npcOutfits; // « genre|apparence »
	std::unordered_map<uint64_t, Npc> m_npcs;
	/// PNJ de l'image en cours, posés ensemble une fois tous connus (`FlushNpcs`).
	struct NpcQueued {
		Npc *npc = nullptr;
		const NpcOutfit *outfit = nullptr;
		voxel::AvatarPose pose;
		voxel::AvatarState state = voxel::AvatarState::Stand;
		math::FVector3 origin{};
		float yaw = 0.f, distance = 0.f;
		math::FMatrix4 body;
		math::FVector4 tint{1.f, 1.f, 1.f, 1.f};
	};
	std::vector<NpcQueued> m_npcQueue;
	std::optional<math::FFrustum> m_npcFrustum; // absent : caméra libre du studio, tout est dessiné
	math::FVector3 m_npcEye{};					// d'où la scène est vue
	uint32_t m_npcFrame = 0;
	std::vector<std::span<const voxel::ModelVertex>> m_npcVertices; // tampons des PNJ, lus tels quels par le rendu
	static constexpr uint32_t kNpcRange = 1u << 31;					// `ModelDraw::first` compté dans ces tampons
	float m_viewAspect = 16.f / 9.f; // de la dernière image rendue
	void FlushNpcs();
	struct DroppedItem {
		std::string props;
		ItemId item = 0;
		int count = 0;
	};
	std::unordered_map<uint64_t, DroppedItem> m_droppedItems;
	std::unordered_map<uint64_t, Assembly> m_assemblies;
	/// Porte, trappe ou volet en plein mouvement : l'ancien bloc est dessiné à part, en train de pivoter.
	struct SwingingBlock {
		struct Piece {
			math::IVec3 cell, offset; // cellule ; place dans le bloc, avant orientation
			voxel::BlockId from = voxel::kAir;
		};
		math::IVec3 root;
		uint8_t orient = 0;
		std::vector<voxel::BlockSwing> swing;
		std::vector<Piece> pieces;
		float time = 0.f, duration = 0.25f;
		bool shown = false; // le bloc d'arrivée est rendu à l'image
	};
	std::vector<SwingingBlock> m_swingingBlocks;
	void UpdateSwingingBlocks(float dt);
	void DrawSwingingBlocks();
	void UpdateAssemblies(float dt);
	void DrawAssemblies();
	uint64_t m_avatarAtlasRevision = 0;
	float m_invulnerableUntil = 0.f;
	std::vector<voxel::ModelVertex> m_sceneVertices; // modèles de l'image
	std::vector<voxel::ModelDraw> m_sceneDraws;		 // dessins des modèles de l'image
	std::vector<voxel::DetailVertex> m_sceneDetail;	 // objets au sol, particules, fissures
	voxel::ParticleSystem m_particles;
	// Volume de lumière autour de la caméra.
	static constexpr int kLightVolume = 48;
	/// Rang de la cellule du volume de lumière qui contient `p` (rien : hors du volume, ou volume pas encore calculé).
	[[nodiscard]] std::optional<size_t> LightCell(const math::FVector3 &p) const;
	math::IVec3 m_lightCenter{INT32_MIN, 0, 0};
	uint64_t m_blockRevision = 0, m_lightRevision = UINT64_MAX;
	size_t m_lightChunks = 0;
	float m_lightTime = 0.f;
	std::vector<uint8_t> m_lightOpacity, m_lightLevel, m_lightSky;
	/// Modèle d'un genre, avec l'image `skin` (vide : la première du genre).
	const EntityVisual &VisualOf(std::string_view kind, std::string_view skin = {});
	const NpcOutfit &NpcOutfitOf(std::string_view kind, std::string_view lookId);
	/// Dessine une créature avec un corps de personnage ; faux si elle garde son modèle d'origine.
	bool DrawNpc(const NpcDraw &d);
	/// Libère les personnages perdus de vue, ou tous.
	void ForgetNpcs(bool all);
	/// Animation demandée par un plugin, tant qu'elle dure (sinon vide).
	[[nodiscard]] const voxel::Animation *PlayedClipOf(ecs::Entity e, const voxel::Model &model, float now) const;
	const DroppedItem &DroppedOf(ecs::Entity e, std::string_view props);
	/// Un personnage à dessiner (joueur local ou distant), game/avatar_view.cpp.
	struct AvatarDraw {
		AvatarView &view;
		const AvatarGear &gear;
		std::string_view skin;
		const voxel::AvatarPose &pose;
		voxel::AvatarState state = voxel::AvatarState::Stand;
		float animTime = 0.f, walkPhase = 0.f;
		math::FVector3 origin{};
		float yaw = 0.f;
		math::FMatrix4 body;
		math::FVector4 tint{1.f, 1.f, 1.f, 1.f};
		float distance = 0.f;
		bool firstPerson = false, animate = true;
	};
	void DrawAvatar(const AvatarDraw &d);
	/// Tenue, matières et état d'animation avant la pose ; vide si rien n'est prêt.
	[[nodiscard]] std::optional<avatar::AvatarFrame> PrepareAvatar(const AvatarDraw &d, int lod);
	/// Dessins d'un corps déjà posé dans `m_sceneVertices`, avec les objets tenus.
	void EmitAvatar(const AvatarDraw &d, const avatar::AvatarRanges &r);
	/// Choisit le maillage de l'apparence portée ; faux tant qu'il n'y en a aucun à montrer.
	bool DressAvatar(AvatarView &v, std::string_view skin, std::span<const ItemStack> armor, bool wait);
	[[nodiscard]] uint64_t AvatarImage(const std::shared_ptr<const avatar::AvatarModel> &model);
	void SoilAvatar(AvatarView &v, const math::FVector3 &feet, bool swimming, bool walking, float dt);
	[[nodiscard]] std::vector<voxel::AvatarBox> GearBoxes(const AvatarGear &gear, const avatar::RigGeom *rig, bool firstPerson, bool hands) const;
	void AvatarLights(const AvatarView &v, std::vector<std::pair<float, voxel::PointLight>> &out, const math::FVector3 &eye) const;
	void ReleaseAvatar(AvatarView &v);
	/// Horloges et priorités communes au joueur local et aux autres.
	void UpdateExpression(AvatarView &v, avatar::ExpressionInputs in, const math::FVector3 &head, float yaw, float dt);
	void UpdateLightVolume();
	/// Emprise de la forme d'un bloc (unités bloc centrées) ; cube plein par défaut.
	void BlockExtent(voxel::BlockId id, math::FVector3 &lo, math::FVector3 &hi, uint8_t orient = 0) const;
	float m_entityAnimTime = 0;
	bool m_prevPrimary = false, m_prevSecondary = false, m_prevUse = false;
	struct OneShot {
		uint64_t key;
		std::string sound;
		math::FVector3 position;
		float volume, remaining;
		std::shared_ptr<const std::vector<uint8_t>> data{}; // son embarqué d'un personnage
	};
	std::vector<OneShot> m_oneShots;
	uint64_t m_nextSoundKey = 1;
	std::string m_actionHint; // indication sous le viseur (« Clic droit : ouvrir »)
	float m_itemNameTimer = 0;	 // affichage du nom de l'objet en main après un changement
	int m_lastShownSlot = -1;
	ItemId m_lastShownItem = 0;
	bool m_worldLoadEmitted = false;
	double m_lastUpdateMs = 0;
	float m_breakCooldown = 0;
	// Minage progressif : bloc ciblé et avancement (0..1), prochain son « hit ».
	math::IVec3 m_miningBlock{};
	float m_miningProgress = 0.f;
	float m_hitSoundTimer = 0.f;
	float m_stepDistance = 0.f; // distance parcourue depuis le dernier pas (son de marche)
	float m_swimSoundTimer = 0.f; // prochain son d'ambiance de nage
	bool m_reloadPending = false; // rechargement à chaud demandé (différé)

	// Survie (game/survival.cpp).
	void UpdateVitals(float dt);	   // 20 Hz : décompte des effets, mort et réapparition
	void Respawn();
	void DrawSurvivalOverlay(sdl3::Canvas &c, float s); // effets, expérience, écran de mort, surbrillances
	void SaveVitals();
	void LoadVitals();
	std::vector<StatusEffect> m_effects;									 // effets du joueur
	std::unordered_map<uint64_t, std::vector<StatusEffect>> m_entityEffects; // effets des autres entités
	int m_xp = 0;				 // expérience totale
	float m_saturation = 5.f;	 // réserve avant que la faim ne baisse (gérée par les scripts)
	float m_deathTimer = 0.f;	 // > 0 : écran de mort, réapparition à 0
	float m_hurtFlash = 0.f;	 // rougeur de l'écran après un coup
	std::string m_deathCause;
	std::optional<math::FVector3> m_spawnPoint; // dernier lit utilisé (sinon : origine du monde)
	std::optional<math::FVector3> m_generatorSpawn; // proposé par le générateur de plugin du monde
	// Créatures (game/creatures.cpp).
	void TickCreatures(float dt); // 20 Hz : comportements des définitions
	void TickItems();	  // objets au sol : ramassage, durée de vie
	void RandomBlockTicksAt(const math::FVector3 &center);
	void RandomBlockTicks();	  // 20 Hz : blocs tirés au hasard autour du joueur → voxel.block_tick
	void RunScheduledTicks();	  // 20 Hz : ticks programmés échus (world.schedule_tick)
	bool EnsureBlockTickTable();
	struct ScheduledTick {
		int64_t due;
		math::IVec3 pos;
		bool operator>(const ScheduledTick &o) const noexcept { return due > o.due; }
	};
	std::vector<ScheduledTick> m_scheduledTicks; // tas (le plus proche en tête)
	std::vector<std::vector<uint16_t>> m_blockTickTable; // bloc → gestionnaires concernés
	size_t m_blockTickHandlers = SIZE_MAX, m_blockTickBlocks = 0;
	uint64_t m_blockTickRng = 0x2545F4914F6CDD1DULL;
	struct BehaviorStep {
		std::string id; // qualifié pour les comportements de plugins (« vanilla:chase »), sinon natif
		Value params;
	};
	struct CreaturePlan {
		std::vector<BehaviorStep> steps;
		std::vector<std::string> tags;
		bool flies = false;
		bool swims = false;
		bool bird = false;
		float speed = 1.5f;
		float jumpSpeed = 7.f;
		bool known = false; // définition trouvée
	};
	const CreaturePlan &PlanOf(std::string_view kind) const;
	mutable std::map<std::string, CreaturePlan, std::less<>> m_creaturePlans;
	std::unordered_map<uint64_t, float> m_itemAges; // objets au sol : âge (durée de vie)
	// Ambiances par canal.
	struct Ambient {
		uint64_t key;
		std::string sound;
		float volume = 1.f, gain = 0.f, fadeIn = 1.f, fadeOut = 1.f, age = 0.f;
		bool loop = false, stopping = false, music = false;
		std::string channel;
	};
	std::vector<Ambient> m_ambients;
	std::map<std::string, Highlight, std::less<>> m_highlights;
	std::map<std::string, Clip, std::less<>> m_clips;
	struct FormField {
		std::string id, type, label, description, text;
		std::vector<std::string> options, labels;
		double min = 0, max = 100, step = 0;
		float number = 0;
		bool flag = false;
		int choice = 0;
		bool visible = true; // calculé à chaque image (`visibleField`)
		std::string visibleField;
		std::vector<std::string> visibleIn;
	};
	struct Form {
		std::string id, title, description, submit, cancel;
		float width = 620;
		std::vector<FormField> fields;
		std::vector<std::pair<std::string, std::string>> buttons; // id, libellé
	};
	std::optional<Form> m_form;
	std::vector<std::string> m_formBlocks; // suggestions des champs « block »
	std::unique_ptr<ui::Ui> m_formUi; // arbre du formulaire ouvert
	uint64_t m_formRevision = 0;	  // un arbre par ouverture
	std::function<void()> m_formAction; // bouton cliqué, exécuté après l'affichage
	void DrawForm(const sdl3::FRect &area, float s, float dt);
	[[nodiscard]] ui::WidgetBuilder BuildForm(Form &f, const sdl3::FRect &area, float s, std::function<void()> &action);
	void SubmitForm(std::string_view button);
	MovementScale m_movement;
	uint64_t m_featureRevision = UINT64_MAX; // dernière révision appliquée au moteur
	void ApplyEngineFeatures();				 // fonctionnalités natives → voxel::World, ECS
	void UpdateAmbients(float dt);
};

/// Joueur courant le temps d'une portée (rien si `e` n'est pas un autre joueur).
class PlayerScope {
public:
	PlayerScope(Game &game, ecs::Entity e) : m_game(game), m_state(game.EnterPlayer(e)) {}
	~PlayerScope() { m_game.LeavePlayer(m_state); }
	PlayerScope(const PlayerScope &) = delete;
	PlayerScope &operator=(const PlayerScope &) = delete;

private:
	Game &m_game;
	Game::PlayerSlot *m_state;
};

} // namespace voxelia
