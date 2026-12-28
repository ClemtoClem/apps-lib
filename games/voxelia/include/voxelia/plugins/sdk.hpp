#pragma once
/**
 * @file sdk.hpp
 * @brief SDK C++23 des plugins de Voxelia.
 *
 * Un plugin est une bibliothèque partagée construite par cpp-maker (`plugin.toml`) :
 *
 *     #include <voxelia/plugins/sdk.hpp>
 *     using namespace voxelia::sdk;
 *
 *     static void Init() {
 *         voxel::On("block_use", [](const Event &ev) {
 *             if (ev.Str("block") != "monplugin:cloche") return true;
 *             game::Say("Dong !");
 *             return false; // action par défaut annulée
 *         });
 *     }
 *     VOXELIA_PLUGIN(Init)
 *
 * L'état d'un plugin appartient à une partie : `State<MonEtat>()` plutôt qu'une variable globale.
 */
#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "voxelia/plugins/host.hpp"

namespace voxelia::sdk {

using voxelia::BlockId;
using voxelia::Fail;
using voxelia::GenChunk;
using voxelia::kChunkSize;
using voxelia::List;
using voxelia::Map;
using voxelia::NumberToString;
using voxelia::Value;

inline constexpr BlockId kAir = 0;

// ── Contexte du plugin ──────────────────────────────────────────────────────

/// Une instance du plugin dans une partie : table du jeu et états propres.
struct Context {
	const HostApi *api = nullptr;
	std::vector<std::shared_ptr<void>> states;
};

namespace detail {
inline Context *current = nullptr;
inline size_t stateCount = 0;

[[nodiscard]] inline const HostApi &Api() noexcept { return *current->api; }

template <size_t N> struct Name {
	char text[N]{};
	consteval Name(const char (&s)[N]) { std::copy_n(s, N, text); }
};
} // namespace detail

/// État du plugin de type `T`, créé au premier appel et détruit avec la partie (ou au rechargement).
template <typename T> [[nodiscard]] T &State() {
	static const size_t slot = detail::stateCount++;
	auto &states = detail::current->states;
	if (states.size() <= slot)
		states.resize(slot + 1);
	if (!states[slot])
		states[slot] = std::make_shared<T>();
	return *static_cast<T *>(states[slot].get());
}

/// Appelle une fonction du jeu par son nom : `Invoke<"world.fill">(x0, y0, z0, x1, y1, z1, "vanilla:stone")`.
template <detail::Name Key, typename... A> Value Invoke(A &&...args) {
	static const int id = detail::Api().resolve(detail::Api().host, Key.text);
	const std::array<Value, sizeof...(A)> values{Value(std::forward<A>(args))...};
	return detail::Api().call(detail::Api().host, id, values.data(), values.size());
}

// ── Types ───────────────────────────────────────────────────────────────────

/// Position ou direction ; `v.X()`, `v.Y()`, `v.Z()` : cellule (bloc) qui la contient.
struct Vec3 {
	double x = 0, y = 0, z = 0;
	[[nodiscard]] int X() const noexcept { return static_cast<int>(std::floor(x)); }
	[[nodiscard]] int Y() const noexcept { return static_cast<int>(std::floor(y)); }
	[[nodiscard]] int Z() const noexcept { return static_cast<int>(std::floor(z)); }
	[[nodiscard]] double LengthSq() const noexcept { return x * x + y * y + z * z; }
	friend Vec3 operator+(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
	friend Vec3 operator-(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
	friend Vec3 operator*(Vec3 a, double k) noexcept { return {a.x * k, a.y * k, a.z * k}; }
	operator Value() const { return Value(Map{{"x", x}, {"y", y}, {"z", z}}); }
	/// `{x, y, z}`, ou la liste `[x, y, z]` d'un fichier JSON.
	[[nodiscard]] static Vec3 From(const Value &v) noexcept {
		return v.IsList() ? Vec3{v[0].AsNumber(), v[1].AsNumber(), v[2].AsNumber()} : Vec3{v.Num("x"), v.Num("y"), v.Num("z")};
	}
};

/// Cellule du monde.
struct Cell {
	int x = 0, y = 0, z = 0;
	friend auto operator<=>(const Cell &, const Cell &) = default;
	friend Cell operator+(Cell a, Cell b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
	friend Cell operator-(Cell a, Cell b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
	[[nodiscard]] Vec3 Center() const noexcept { return {x + 0.5, y + 0.5, z + 0.5}; }
	operator Value() const { return Value(Map{{"x", x}, {"y", y}, {"z", z}}); }
	[[nodiscard]] static Cell From(const Value &v) noexcept { return {v.Int("x"), v.Int("y"), v.Int("z")}; }
};

/// Entité du jeu (créature, joueur, objet au sol) ; fausse si elle est nulle.
struct Entity {
	static constexpr uint64_t kNull = ~uint64_t{0};
	uint64_t bits = kNull;
	explicit operator bool() const noexcept { return bits != kNull; }
	friend bool operator==(const Entity &, const Entity &) = default;
	/// Une entité nulle est transmise comme `false` : le jeu ne la confond pas avec « le joueur courant ».
	operator Value() const { return *this ? Value(bits) : Value(false); }
	[[nodiscard]] static Entity From(const Value &v) noexcept { return v.IsNumber() ? Entity{static_cast<uint64_t>(v.AsNumber())} : Entity{}; }
};

/// Données d'un évènement : `ev.Int("x")`, `ev.Str("block")`, `ev.Ent("actor")`.
class Event {
public:
	explicit Event(const Value &payload) : m_payload(payload) {}
	[[nodiscard]] const Value &operator[](std::string_view key) const noexcept { return m_payload[key]; }
	[[nodiscard]] int Int(std::string_view key, int def = 0) const noexcept { return m_payload.Int(key, def); }
	[[nodiscard]] double Num(std::string_view key, double def = 0) const noexcept { return m_payload.Num(key, def); }
	[[nodiscard]] std::string Str(std::string_view key) const { return std::string(m_payload[key].AsString()); }
	[[nodiscard]] bool Flag(std::string_view key) const noexcept { return m_payload.Flag(key); }
	[[nodiscard]] Entity Ent(std::string_view key) const noexcept { return Entity::From(m_payload[key]); }
	/// Bloc de l'évènement (x, y, z).
	[[nodiscard]] Cell At() const noexcept { return Cell::From(m_payload); }
	/// Bloc principal d'un objet en plusieurs parties (root_x, root_y, root_z).
	[[nodiscard]] Cell Root() const noexcept { return m_payload["root_x"] ? Cell{Int("root_x"), Int("root_y"), Int("root_z")} : At(); }
	[[nodiscard]] const Value &Payload() const noexcept { return m_payload; }

private:
	Value m_payload;
};

using Args = std::vector<std::string>; ///< mots d'une commande

// ── Outils ──────────────────────────────────────────────────────────────────

/// Nombre au hasard dans [0, 1).
[[nodiscard]] inline double Random() {
	static std::mt19937_64 engine{std::random_device{}()};
	return std::uniform_real_distribution<double>(0.0, 1.0)(engine);
}
/// Entier au hasard dans [0, n).
[[nodiscard]] inline int RandomInt(int n) { return std::min(n - 1, static_cast<int>(Random() * n)); }
template <typename C> [[nodiscard]] const auto &RandomOf(const C &c) { return c[static_cast<size_t>(RandomInt(static_cast<int>(std::size(c))))]; }

[[nodiscard]] inline int Floor(double v) noexcept { return static_cast<int>(std::floor(v)); }
/// Reste toujours positif : Mod(-1, 4) == 3.
[[nodiscard]] inline int Mod(int a, int n) noexcept { return ((a % n) + n) % n; }

/// « stone » → « vanilla:stone » ; un identifiant complet (ou vide) est rendu tel quel.
[[nodiscard]] inline std::string Qualify(std::string_view name, std::string_view plugin) {
	return name.empty() || name.find(':') != std::string_view::npos ? std::string(name) : std::string(plugin) + ":" + std::string(name);
}
/// Plugin d'un identifiant complet (« vanilla:stone » → « vanilla »).
[[nodiscard]] inline std::string PluginOf(std::string_view id) { return std::string(id.substr(0, id.find(':'))); }

[[nodiscard]] inline std::string Join(std::span<const std::string> parts, std::string_view sep) {
	std::string out;
	for (size_t i = 0; i < parts.size(); ++i)
		out += (i ? std::string(sep) : std::string()) + parts[i];
	return out;
}
[[nodiscard]] inline Args Split(std::string_view s, char sep) {
	Args out;
	for (size_t from = 0;;) {
		const size_t to = s.find(sep, from);
		out.emplace_back(s.substr(from, to - from));
		if (to == std::string_view::npos)
			return out;
		from = to + 1;
	}
}
[[nodiscard]] inline std::string_view Trim(std::string_view s) noexcept {
	const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string_view::npos ? std::string_view() : s.substr(a, b - a + 1);
}
[[nodiscard]] inline std::optional<double> ToNumber(std::string_view s) noexcept {
	double v = 0;
	return ParseNumber(s, v) ? std::optional(v) : std::nullopt;
}
[[nodiscard]] inline std::vector<std::string> Strings(const Value &list) {
	std::vector<std::string> out;
	for (const Value &v : list.Items())
		out.push_back(v.ToString());
	return out;
}
[[nodiscard]] inline List ToList(std::span<const std::string> texts) { return List(texts.begin(), texts.end()); }
[[nodiscard]] inline std::vector<Entity> Entities(const Value &list) {
	std::vector<Entity> out;
	for (const Value &v : list.Items())
		out.push_back(Entity::From(v));
	return out;
}

// ── voxel : enregistrement auprès du jeu ────────────────────────────────────

namespace voxel {

namespace detail {
/// Résultat d'un gestionnaire : void → nul, sinon converti.
template <typename F, typename... A> Value Result(F &fn, A &&...args) {
	if constexpr (std::is_void_v<std::invoke_result_t<F &, A...>>) {
		fn(std::forward<A>(args)...);
		return {};
	} else {
		return Value(fn(std::forward<A>(args)...));
	}
}
template <typename F> Value EventHandler(F fn) {
	return Value(Function{"event", [fn = std::move(fn)](std::span<const Value> a) mutable { return Result(fn, Event(a.empty() ? Value() : a[0])); }});
}
} // namespace detail

/// Évènement du jeu ou d'un plugin ; `fn(const Event &)` : `return false` annule l'action par défaut.
template <typename F> void On(std::string_view event, F fn) { (void)Invoke<"voxel.on">(event, detail::EventHandler(std::move(fn))); }

/// Clic sur un bloc (« vanilla:lamp »), une étiquette (« #door »), un genre d'entité, « block », « entity » ou « * ».
template <typename F> void Interact(std::string_view target, F fn) { (void)Invoke<"voxel.interact">(target, detail::EventHandler(std::move(fn))); }

/// Fonction appelable par son nom depuis les définitions JSON (« onUse », « interact.call »).
template <typename F> void Function(std::string_view name, F fn) { (void)Invoke<"voxel.function">(name, detail::EventHandler(std::move(fn))); }

struct SystemOptions {
	bool perPlayer = false; ///< sur un serveur : appelé une fois par joueur, qui est alors le joueur courant
};
/// Appelé à chaque pas de jeu : `fn(double dt)`.
template <typename F> void System(std::string_view name, F fn, SystemOptions options = {}) {
	Value call(voxelia::Function{std::string(name), [fn = std::move(fn)](std::span<const Value> a) mutable { return detail::Result(fn, a[0].AsNumber()); }});
	(void)Invoke<"voxel.system">(name, std::move(call), options.perPlayer ? Value(Map{{"each", "player"}}) : Value());
}

struct CommandOptions {
	std::string roles; ///< rôle minimal (« survival », « creative », « admin »…) ; vide : tous les joueurs
	bool cheat = false;
};
/// Commande « /nom » : `fn(Entity sender, const Args &args)` rend le texte de la réponse.
template <typename F> void Command(std::string_view name, std::string_view usage, std::string_view description, CommandOptions options, F fn) {
	Value call(voxelia::Function{std::string(name), [fn = std::move(fn)](std::span<const Value> a) mutable { return detail::Result(fn, Entity::From(a[0]), Strings(a[1])); }});
	Map o{{"cheat", options.cheat}};
	if (!options.roles.empty())
		o.emplace("roles", options.roles);
	(void)Invoke<"voxel.command">(name, usage, description, std::move(o), std::move(call));
}

/// Comportement cité par « behaviors » d'une créature : `fn(Entity e, const Value &params, double dt)` ;
/// vrai : il prend la main, les comportements suivants attendent.
template <typename F> void Behavior(std::string_view name, F fn) {
	(void)Invoke<"voxel.behavior">(name, voxelia::Function{std::string(name), [fn = std::move(fn)](std::span<const Value> a) mutable { return detail::Result(fn, Entity::From(a[0]), a[1], a[2].AsNumber()); }});
}

/// Tick d'un bloc (« vanilla:fire » ou « #étiquette »), aléatoire ou programmé : `fn(Cell at)`.
template <typename F> void BlockTick(std::string_view target, F fn) {
	(void)Invoke<"voxel.block_tick">(target, voxelia::Function{std::string(target), [fn = std::move(fn)](std::span<const Value> a) mutable { return detail::Result(fn, Cell::From(a[0])); }});
}

struct GeneratorOptions {
	std::function<Cell()> spawn = {};									 ///< point d'arrivée des joueurs
	std::function<std::optional<std::string>(int x, int z)> biome = {}; ///< biome d'une colonne ; vide : celui du moteur
};
/// Générateur de terrain : `fn()` remplit le morceau courant avec le module `gen`.
template <typename F> void Generator(std::string_view id, F fn, GeneratorOptions options = {}) {
	Map o;
	if (options.spawn)
		o.emplace("spawn", voxelia::Function{"spawn", [f = std::move(options.spawn)](std::span<const Value>) {
												const Cell c = f();
												return Value(List{c.x, c.y, c.z});
											}});
	if (options.biome)
		o.emplace("biome", voxelia::Function{"biome", [f = std::move(options.biome)](std::span<const Value> a) {
												const auto b = f(a[0].AsInt(), a[1].AsInt());
												return b ? Value(*b) : Value();
											}});
	(void)Invoke<"voxel.generator">(id, voxelia::Function{std::string(id), [fn = std::move(fn)](std::span<const Value>) mutable { return detail::Result(fn); }}, std::move(o));
}

/// Point d'extension entre plugins : `fn(std::span<const Value>)` rend une valeur, nulle pour laisser répondre les suivants.
template <typename F> void Service(std::string_view name, F fn) { (void)Invoke<"voxel.service">(name, voxelia::Function{std::string(name), std::move(fn)}); }
/// Première réponse non nulle d'un service.
template <typename... A> Value CallService(std::string_view name, A &&...args) { return Invoke<"voxel.service_call">(name, std::forward<A>(args)...); }

/// Diffuse un évènement ; faux si un gestionnaire l'a refusé (`return false`).
inline bool Emit(std::string_view event, Map payload) { return Invoke<"voxel.emit">(event, std::move(payload)).Truthy(); }

namespace detail {
template <typename F> Value TimerCall(F fn) {
	return Value(voxelia::Function{"timer", [fn = std::move(fn)](std::span<const Value>) mutable { return Result(fn); }});
}
} // namespace detail
/// Minuterie en temps de jeu (arrêtée pendant une pause), oubliée au rechargement ; aucun joueur n'est courant sur un serveur.
struct Timer {
	uint64_t id = 0;
	explicit operator bool() const noexcept { return id != 0; }
};
template <typename F> Timer After(double seconds, F fn) { return {static_cast<uint64_t>(Invoke<"voxel.after">(seconds, detail::TimerCall(std::move(fn))).AsNumber())}; }
template <typename F> Timer Every(double seconds, F fn) { return {static_cast<uint64_t>(Invoke<"voxel.after">(seconds, detail::TimerCall(std::move(fn)), true).AsNumber())}; }
inline void Cancel(Timer &t) {
	if (t)
		(void)Invoke<"voxel.cancel">(std::exchange(t.id, 0));
}
/// Vrai si ce plugin est actif : à demander avant de se servir d'une dépendance facultative.
[[nodiscard]] inline bool HasPlugin(std::string_view id) { return !Invoke<"voxel.plugin">(id).IsNil(); }
/// Réglage du plugin (plugin.json, « settings »).
[[nodiscard]] inline Value Setting(std::string_view id) { return Invoke<"voxel.setting">(id); }
inline void Skin(std::string_view id, std::string_view texture) { (void)Invoke<"voxel.skin">(id, texture); }
inline void PostEffect(std::string_view name, double strength) { (void)Invoke<"voxel.post_effect">(name, strength); }

} // namespace voxel

// ── world ───────────────────────────────────────────────────────────────────

namespace world {

/// Numéro d'un bloc ; vide s'il est inconnu.
[[nodiscard]] inline std::optional<BlockId> Find(std::string_view name) {
	const int id = detail::Api().findBlock(detail::Api().host, name);
	return id < 0 ? std::nullopt : std::optional(static_cast<BlockId>(id));
}
[[nodiscard]] inline BlockId Id(std::string_view name) {
	const auto id = Find(name);
	if (!id)
		Fail("bloc inconnu : " + std::string(name));
	return *id;
}
[[nodiscard]] inline std::string Name(BlockId id) { return std::string(detail::Api().blockName(detail::Api().host, id)); }

[[nodiscard]] inline BlockId At(int x, int y, int z) noexcept { return detail::Api().blockAt(detail::Api().host, x, y, z); }
[[nodiscard]] inline std::string Get(int x, int y, int z) { return Name(At(x, y, z)); }
[[nodiscard]] inline std::string Get(Cell c) { return Get(c.x, c.y, c.z); }
/// Paramètre du bloc : orientation 0..3, âge d'un feu…
[[nodiscard]] inline int Param(int x, int y, int z) noexcept { return detail::Api().orientAt(detail::Api().host, x, y, z); }
[[nodiscard]] inline int Param(Cell c) noexcept { return Param(c.x, c.y, c.z); }
inline bool Set(int x, int y, int z, BlockId id, int param = 0) { return detail::Api().setBlock(detail::Api().host, x, y, z, id, static_cast<uint8_t>(param & 0xFF)); }
inline bool Set(int x, int y, int z, std::string_view block, int param = 0) { return Set(x, y, z, Id(block), param); }
inline bool Set(Cell c, std::string_view block, int param = 0) { return Set(c.x, c.y, c.z, block, param); }
[[nodiscard]] inline bool Loaded(int x, int y, int z) noexcept { return detail::Api().isLoaded(detail::Api().host, x, y, z); }
[[nodiscard]] inline bool Loaded(Cell c) noexcept { return Loaded(c.x, c.y, c.z); }
[[nodiscard]] inline bool Loaded(Cell a, Cell b) noexcept { return Loaded(a) && Loaded(b); }

inline bool Toggle(int x, int y, int z) { return Invoke<"world.toggle">(x, y, z).Truthy(); }
/// Remplit [a, b] ; `mode` : « all », « hollow », « walls », « outline » ou « keep ». Rend le nombre de blocs changés.
inline int Fill(Cell a, Cell b, std::string_view block, std::string_view mode = "all") { return Invoke<"world.fill">(a.x, a.y, a.z, b.x, b.y, b.z, block, mode).AsInt(); }
inline int Replace(Cell a, Cell b, std::string_view from, std::string_view to) { return Invoke<"world.replace">(a.x, a.y, a.z, b.x, b.y, b.z, from, to).AsInt(); }
/// Nombre de blocs de chaque sorte dans [a, b].
[[nodiscard]] inline Value Count(Cell a, Cell b) { return Invoke<"world.count">(a.x, a.y, a.z, b.x, b.y, b.z); }
/// Altitude du dernier bloc plein d'une colonne chargée.
[[nodiscard]] inline std::optional<int> Surface(int x, int z) {
	const Value v = Invoke<"world.surface">(x, z);
	return v.IsNumber() ? std::optional(v.AsInt()) : std::nullopt;
}
inline void Structure(std::string_view id, int x, int y, int z) { (void)Invoke<"world.structure">(id, x, y, z); }
[[nodiscard]] inline std::string Dimension() { return Invoke<"world.dimension">().ToString(); }
[[nodiscard]] inline std::string DefaultDimension() { return Invoke<"world.default_dimension">().ToString(); }
/// Générateur de plugin de ce monde (« vanilla:islands ») ; vide : terrain du jeu.
[[nodiscard]] inline std::string Generator() { return Invoke<"world.generator">().ToString(); }
inline void ScheduleTick(Cell c, double seconds) { (void)Invoke<"world.schedule_tick">(c.x, c.y, c.z, seconds); }
[[nodiscard]] inline std::string Biome(int x, int z) { return std::string(Invoke<"world.biome">(x, z).AsString()); }
/// {height, temperature, humidity, biome} du terrain du moteur.
[[nodiscard]] inline Value Climate(int x, int z) { return Invoke<"world.climate">(x, z); }
inline Entity Drop(std::string_view item, int count, Vec3 at) { return Entity::From(Invoke<"world.drop">(item, count, at.x, at.y, at.z)); }
[[nodiscard]] inline double SkyLight(Cell c) { return Invoke<"world.sky_light">(c.x, c.y, c.z).AsNumber(); }
[[nodiscard]] inline double Light(Cell c) { return Invoke<"world.light">(c.x, c.y, c.z).AsNumber(); }
struct ParticleOptions {
	int count = 24;
	double speed = 1.6, size = 0.11, life = 0.8;
};
inline void Particles(Cell c, std::string_view block, ParticleOptions o = {}) {
	(void)Invoke<"world.particles">(c.x, c.y, c.z, block, Map{{"count", o.count}, {"speed", o.speed}, {"size", o.size}, {"life", o.life}});
}
[[nodiscard]] inline std::string Weather() { return Invoke<"world.weather">().ToString(); }
[[nodiscard]] inline double WeatherIntensity() { return Invoke<"world.weather_intensity">().AsNumber(); }
inline void SetWeather(std::string_view kind, double seconds = 0) { (void)Invoke<"world.set_weather">(kind, seconds); }
[[nodiscard]] inline std::string Season() { return Invoke<"world.season">().ToString(); }
[[nodiscard]] inline double SnowDepth() { return Invoke<"world.snow_depth">().AsNumber(); }
struct BlockInfo {
	std::string name;
	bool solid = false, liquid = false;
	Value tags;
};
[[nodiscard]] inline BlockInfo Info(int x, int y, int z) {
	const Value v = Invoke<"world.block_info">(x, y, z);
	return {v.Str("name"), v.Flag("solid"), v.Flag("liquid"), v["tags"]};
}
[[nodiscard]] inline bool Opaque(int x, int y, int z) { return Invoke<"world.opaque">(x, y, z).Truthy(); }
[[nodiscard]] inline double TimeHere() { return Invoke<"world.time_here">().AsNumber(); }
/// Entités à moins de `radius` ; filtre : genre (« vanilla:pig »), « creature », « player », « item » ou « #étiquette ».
[[nodiscard]] inline std::vector<Entity> Near(Vec3 at, double radius, std::string_view filter = {}) { return Entities(Invoke<"world.entities">(at.x, at.y, at.z, radius, filter)); }
inline Entity Spawn(std::string_view kind, Vec3 at) { return Entity::From(Invoke<"world.spawn">(kind, at.x, at.y, at.z)); }
struct Hit {
	Cell block;	 ///< bloc touché
	Cell before; ///< cellule devant la face touchée
	std::string name;
	double distance = 0;
};
[[nodiscard]] inline std::optional<Hit> ToHit(const Value &v) {
	if (!v)
		return std::nullopt;
	return Hit{Cell::From(v), {v.Int("ax"), v.Int("ay"), v.Int("az")}, v.Str("block"), v.Num("distance")};
}
[[nodiscard]] inline std::optional<Hit> Raycast(Vec3 from, Vec3 dir, double reach) { return ToHit(Invoke<"world.raycast">(from.x, from.y, from.z, dir.x, dir.y, dir.z, reach)); }
/// Donnée enregistrée avec la dimension ; `SetData(clé, {})` l'efface.
[[nodiscard]] inline Value Data(std::string_view key) { return Invoke<"world.data">(key); }
inline void SetData(std::string_view key, Value v) { (void)Invoke<"world.set_data">(key, std::move(v)); }
/// Presse-papiers posé comme entité mobile (coin minimal en `at`), qui emporte ses passagers.
inline Entity SpawnStructure(std::string_view clip, Vec3 at) { return Entity::From(Invoke<"world.spawn_structure">(clip, at.x, at.y, at.z, true)); }
inline void StructureSet(Entity assembly, Cell local, std::string_view block) { (void)Invoke<"world.structure_set">(assembly, local.x, local.y, local.z, block); }

} // namespace world

// ── entity ──────────────────────────────────────────────────────────────────

namespace entity {

/// Position (centre du corps) ; vide si l'entité a disparu.
[[nodiscard]] inline std::optional<Vec3> FindPos(Entity e) {
	double p[3];
	if (!e || !detail::Api().entityPos(detail::Api().host, e.bits, p))
		return std::nullopt;
	return Vec3{p[0], p[1], p[2]};
}
[[nodiscard]] inline Vec3 Pos(Entity e) { return FindPos(e).value_or(Vec3{}); }
[[nodiscard]] inline Vec3 Velocity(Entity e) {
	double v[3]{};
	if (e)
		(void)detail::Api().entityVelocity(detail::Api().host, e.bits, v);
	return {v[0], v[1], v[2]};
}
inline void SetVelocity(Entity e, Vec3 v) {
	if (e)
		detail::Api().setVelocity(detail::Api().host, e.bits, v.x, v.y, v.z);
}
inline void SetPos(Entity e, Vec3 p) { (void)Invoke<"entity.set_pos">(e, p.x, p.y, p.z); }
[[nodiscard]] inline std::vector<Entity> Players() { return Entities(Invoke<"entity.players">()); }
[[nodiscard]] inline std::string PlayerName(Entity e) { return std::string(Invoke<"entity.player_name">(e).AsString()); }
[[nodiscard]] inline Entity NearestPlayer(Entity e, double range) { return Entity::From(Invoke<"entity.nearest_player">(e, range)); }
[[nodiscard]] inline bool Exists(Entity e) { return e && Invoke<"entity.exists">(e).Truthy(); }
[[nodiscard]] inline std::string Kind(Entity e) { return std::string(Invoke<"entity.kind">(e).AsString()); }
[[nodiscard]] inline bool HasTag(Entity e, std::string_view tag) { return Invoke<"entity.has_tag">(e, tag).Truthy(); }

inline int Give(Entity e, std::string_view item, int count = 1) { return Invoke<"entity.give">(e, item, count).AsInt(); }
inline int Take(Entity e, std::string_view item, int count = 1) { return Invoke<"entity.take">(e, item, count).AsInt(); }
[[nodiscard]] inline int CountOf(Entity e, std::string_view item) { return Invoke<"entity.count">(e, item).AsInt(); }
/// Objet en main (vide : rien).
[[nodiscard]] inline std::string Held(Entity e) { return std::string(Invoke<"entity.held">(e).AsString()); }
/// Pièce d'armure portée : « head », « chest », « legs » ou « feet » (vide : rien).
[[nodiscard]] inline std::string Armor(Entity e, std::string_view slot) { return std::string(Invoke<"entity.armor">(e, slot).AsString()); }
[[nodiscard]] inline bool Sneaking(Entity e) { return Invoke<"entity.sneaking">(e).Truthy(); }

[[nodiscard]] inline double Health(Entity e) { return Invoke<"entity.health">(e).AsNumber(); }
inline void SetHealth(Entity e, double v) { (void)Invoke<"entity.set_health">(e, v); }
inline void Heal(Entity e, double amount) { (void)Invoke<"entity.heal">(e, amount); }
inline void Kill(Entity e, Entity killer = {}) { (void)Invoke<"entity.kill">(e, killer); }
/// Rôle d'un joueur : « visitor », « survival », « creative », « developer » ou « admin ».
[[nodiscard]] inline std::string Role(Entity e) { return Invoke<"entity.role">(e).ToString(); }
/// Enfile une pièce d'armure de l'inventaire.
inline bool Equip(Entity e, std::string_view item) { return Invoke<"entity.equip">(e, item).Truthy(); }
/// Tout ce que porte un joueur : [[case, objet, nombre], …] (36 cases, armure 36 à 39, main gauche 40).
[[nodiscard]] inline Value Inventory(Entity e) { return Invoke<"entity.inventory">(e); }
/// Remplace l'inventaire d'un joueur (rendu par `Inventory`) ; une liste vide le vide.
inline void SetInventory(Entity e, Value items = List{}) { (void)Invoke<"entity.set_inventory">(e, std::move(items)); }
[[nodiscard]] inline double MaxHealth(Entity e) { return Invoke<"entity.max_health">(e).AsNumber(); }
inline void Damage(Entity e, double amount, Entity source = {}) { (void)Invoke<"entity.damage">(e, amount, source); }
inline void Remove(Entity e) { (void)Invoke<"entity.remove">(e); }
inline void Effect(Entity e, std::string_view id, double seconds, int level = 1) { (void)Invoke<"entity.effect">(e, id, seconds, level); }
/// Niveau d'un effet de statut (0 : absent).
[[nodiscard]] inline int EffectLevel(Entity e, std::string_view id) { return Invoke<"entity.has_effect">(e, id).AsInt(); }
inline void ClearEffect(Entity e, std::string_view id) { (void)Invoke<"entity.clear_effect">(e, id); }
inline void AddXp(Entity e, int amount) { (void)Invoke<"entity.add_xp">(e, amount); }

struct Body {
	Vec3 half;
	bool onGround = false, sneaking = false, jumping = false, flying = false, headInLiquid = false;
	double gravity = 1;
};
[[nodiscard]] inline std::optional<Body> GetBody(Entity e) {
	const Value v = Invoke<"entity.body">(e);
	if (!v)
		return std::nullopt;
	return Body{Vec3::From(v["half"]), v.Flag("on_ground"), v.Flag("sneaking"), v.Flag("jumping"), v.Flag("flying"), v.Flag("head_in_liquid"), v.Num("gravity")};
}
[[nodiscard]] inline Vec3 Forward(Entity e) { return Vec3::From(Invoke<"entity.forward">(e)); }
/// Tourne l'entité vers la direction horizontale (dx, dz).
inline void LookToward(Entity e, double dx, double dz) { (void)Invoke<"entity.look">(e, std::atan2(dx, dz)); }
inline void Impulse(Entity e, Vec3 v) { (void)Invoke<"entity.impulse">(e, v.x, v.y, v.z); }
/// Marche dans la direction (dx, dz) à `speed` ; `Stop` l'arrête.
inline void Move(Entity e, double dx, double dz, double speed) { (void)Invoke<"entity.move">(e, dx, dz, speed); }
inline void Stop(Entity e) { (void)Invoke<"entity.move">(e, 0, 0); }
/// Gravité : 1 normale, 0 aucune, −1 inversée.
[[nodiscard]] inline double Gravity(Entity e) { return Invoke<"entity.gravity">(e).AsNumber(); }
inline void SetGravity(Entity e, double g) { (void)Invoke<"entity.set_gravity">(e, g); }
/// Cap d'une entité : 0 vers −z, π/2 vers +x ; l'avant est (sin, 0, −cos).
[[nodiscard]] inline double Yaw(Entity e) { return Invoke<"entity.yaw">(e).AsNumber(); }
inline void SetYaw(Entity e, double yaw) { (void)Invoke<"entity.set_yaw">(e, yaw); }
/// Taille d'un individu par rapport à son genre (1 : normale) : dessin et boîte de collision.
[[nodiscard]] inline double Scale(Entity e) { return Invoke<"entity.scale">(e).AsNumber(1); }
inline void SetScale(Entity e, double scale) { (void)Invoke<"entity.set_scale">(e, scale); }
/// Joue une animation du modèle (rig ou `clips` d'un maillage) avant celle de l'allure : une fois, ou en
/// boucle jusqu'à la prochaine. Vide : revient à l'allure.
inline void Animate(Entity e, std::string_view clip, bool loop = false) { (void)Invoke<"entity.animate">(e, clip, loop); }
/// Rotation continue (rad/s), sans à-coup entre deux pas de jeu ; 0 l'arrête.
inline void Spin(Entity e, double radiansPerSecond) { (void)Invoke<"entity.spin">(e, radiansPerSecond); }
/// Commandes d'un véhicule à roues : son comportement (moteur, pneus, suspension) est la section
/// « vehicle » du JSON de l'entité. Gardées jusqu'au prochain appel.
struct Controls {
	double throttle = 0; ///< −1 : freine puis recule, 1 : avance
	double steer = 0;	 ///< −1 : gauche, 1 : droite
	bool brake = false;	 ///< freine, et tient l'arrêt en pente
	bool handbrake = false; ///< l'arrière glisse
	double power = 1;	 ///< multiplie vitesse de pointe et accélération
	double grip = 1;	 ///< adhérence du sol
};
/// Faux si l'entité n'a pas de section « vehicle ».
inline bool Drive(Entity e, Controls c) {
	return Invoke<"entity.drive">(e, Map{{"throttle", c.throttle}, {"steer", c.steer}, {"brake", c.brake}, {"handbrake", c.handbrake}, {"power", c.power}, {"grip", c.grip}}).Truthy();
}
struct Driving {
	double speed = 0, slide = 0; ///< m/s vers l'avant, vers la droite
	double impact = 0;			 ///< vitesse perdue contre un obstacle au dernier pas
	double pitch = 0, roll = 0;	 ///< radians ; > 0 : l'avant, la droite se lève
	int contacts = 0, wheels = 0; ///< roues au sol, roues en tout (0 : pas un véhicule)
	bool tipping = false;		 ///< centre de gravité au-dessus du vide
	double topSpeed = 0;
};
[[nodiscard]] inline Driving DrivingOf(Entity e) {
	const Value v = Invoke<"entity.driving">(e);
	return {v.Num("speed"), v.Num("slide"), v.Num("impact"), v.Num("pitch"), v.Num("roll"), int(v.Num("contacts")), int(v.Num("wheels")), v["tipping"].Truthy(), v.Num("top_speed")};
}
struct Physics {
	double step = 0;	 ///< hauteur franchie sans sauter (1,02 : un bloc)
	double friction = 0; ///< freinage au sol (1/s)
	double jump = 0;	 ///< saut automatique contre une marche (vitesse)
};
/// Réglages physiques d'une créature ou d'un véhicule ; perdus quand l'entité est déchargée.
inline void SetPhysics(Entity e, Physics p) { (void)Invoke<"entity.set_body">(e, Map{{"step", p.step}, {"friction", p.friction}, {"jump", p.jump}}); }

/// Assoit un joueur sur une entité ; `seat` est dans son repère (avant = −z). Le plugin conduit :
/// `player::GetInput(joueur)` puis `SetVelocity`/`SetYaw`. S'accroupir fait descendre (« player_dismounted »).
inline bool Mount(Entity rider, Entity vehicle, Vec3 seat = {}) { return Invoke<"entity.mount">(rider, vehicle, seat.x, seat.y, seat.z).Truthy(); }
inline void Dismount(Entity rider) { (void)Invoke<"entity.dismount">(rider); }
/// Entité qui porte ce joueur ; fausse s'il est à pied.
[[nodiscard]] inline Entity Vehicle(Entity rider) { return Entity::From(Invoke<"entity.vehicle">(rider)); }
[[nodiscard]] inline std::vector<Entity> Riders(Entity vehicle) { return Entities(Invoke<"entity.riders">(vehicle)); }
/// Propriété libre, enregistrée avec l'entité.
[[nodiscard]] inline Value Prop(Entity e, std::string_view key) { return Invoke<"entity.prop">(e, key); }
inline void SetProp(Entity e, std::string_view key, Value v) { (void)Invoke<"entity.set_prop">(e, key, std::move(v)); }
[[nodiscard]] inline std::string Skin(Entity e) { return std::string(Invoke<"entity.skin">(e).AsString()); }
inline bool SetSkin(Entity e, std::string_view id) { return Invoke<"entity.set_skin">(e, id).Truthy(); }
/// Bloc visé par le joueur.
[[nodiscard]] inline std::optional<world::Hit> Target(Entity e) { return world::ToHit(Invoke<"entity.target">(e)); }
inline bool Travel(Entity e, std::string_view dimension) { return Invoke<"entity.travel">(e, dimension).Truthy(); }
inline bool Travel(Entity e, std::string_view dimension, Vec3 at) { return Invoke<"entity.travel">(e, dimension, at.x, at.y, at.z).Truthy(); }

} // namespace entity

// ── player : le joueur courant ──────────────────────────────────────────────

namespace player {

[[nodiscard]] inline Vec3 Eye() { return Vec3::From(Invoke<"player.eye">()); }
[[nodiscard]] inline Vec3 Eye(Entity e) { return Vec3::From(Invoke<"player.eye">(e)); }
inline void Inventory() { (void)Invoke<"player.inventory">(); }
[[nodiscard]] inline double Hunger() { return Invoke<"player.hunger">().AsNumber(); }
inline void SetHunger(double v) { (void)Invoke<"player.set_hunger">(v); }
[[nodiscard]] inline double Saturation() { return Invoke<"player.saturation">().AsNumber(); }
inline void SetSaturation(double v) { (void)Invoke<"player.set_saturation">(v); }
[[nodiscard]] inline double Air() { return Invoke<"player.air">().AsNumber(); }
inline void SetAir(double v) { (void)Invoke<"player.set_air">(v); }
inline void AddXp(int amount) { (void)Invoke<"player.add_xp">(amount); }
[[nodiscard]] inline double Health() { return Invoke<"player.health">().AsNumber(); }
inline void Heal(double amount) { (void)Invoke<"player.heal">(amount); }
/// Cause : « fall », « lava », « drown », « starve », « magic »…
inline void Damage(double amount, std::string_view cause) { (void)Invoke<"player.damage">(amount, cause); }
[[nodiscard]] inline bool Dead() { return Invoke<"player.dead">().Truthy(); }
[[nodiscard]] inline bool Creative() { return Invoke<"player.creative">().Truthy(); }
struct Input {
	double forward = 0, right = 0;
	bool jump = false, sneak = false, sprint = false;
};
[[nodiscard]] inline Input ToInput(const Value &v) {
	return {v.Num("forward"), v.Num("right"), v.Flag("jump"), v.Flag("sneak"), v.Flag("sprint")};
}
[[nodiscard]] inline Input GetInput() { return ToInput(Invoke<"player.input">()); }
[[nodiscard]] inline Input GetInput(Entity e) { return ToInput(Invoke<"player.input">(e)); }
/// Mode du joueur courant (en solo : du monde) : « survival » ou « creative ».
inline void SetMode(std::string_view mode) { (void)Invoke<"player.gamemode">(mode); }
inline bool Travel(std::string_view dimension) { return Invoke<"player.travel">(dimension).Truthy(); }
inline bool Travel(std::string_view dimension, Vec3 at) { return Invoke<"player.travel">(dimension, at.x, at.y, at.z).Truthy(); }
inline void SetSpawn(Vec3 at) { (void)Invoke<"player.set_spawn">(at.x, at.y, at.z); }
[[nodiscard]] inline Vec3 Spawn() { return Vec3::From(Invoke<"player.spawn">()); }
struct Modifiers {
	double speed = 1, jump = 1, mining = 1, gravity = 1;
};
inline void SetModifiers(Modifiers m) { (void)Invoke<"player.set_modifiers">(Map{{"speed", m.speed}, {"jump", m.jump}, {"mining", m.mining}, {"gravity", m.gravity}}); }

} // namespace player

// ── game ────────────────────────────────────────────────────────────────────

namespace game {

inline void Sound(std::string_view id, Vec3 at, double volume = 1) { (void)Invoke<"game.sound">(id, at.x, at.y, at.z, volume); }
inline void Say(std::string_view text) { (void)Invoke<"game.say">(text); }
inline void Say(Entity to, std::string_view text) { (void)Invoke<"game.say">(to, text); }
inline void Log(std::string_view text) { (void)Invoke<"game.log">(text); }
/// Heure du jour, de 0 à 1 (0,5 : midi).
[[nodiscard]] inline double Time() { return Invoke<"game.time">().AsNumber(); }
inline void SetTime(double t) { (void)Invoke<"game.set_time">(t); }
[[nodiscard]] inline bool Night() {
	const double t = Time();
	return t > 0.78 || t < 0.22;
}
/// « peaceful », « normal » ou « hard ».
[[nodiscard]] inline std::string Difficulty() { return Invoke<"game.difficulty">().ToString(); }
/// Mode du joueur courant : « survival », « creative » ou « spectator ».
[[nodiscard]] inline std::string Mode() { return Invoke<"game.mode">().ToString(); }
[[nodiscard]] inline bool Creative() { return Mode() == "creative"; }
[[nodiscard]] inline Value Rule(std::string_view name) { return Invoke<"game.rule">(name); }
[[nodiscard]] inline int64_t Tick() { return static_cast<int64_t>(Invoke<"game.tick">().AsNumber()); }
/// Boîte filaire autour des cellules [a, b].
inline void Highlight(std::string_view id, Cell a, Cell b, std::array<int, 4> rgba) {
	(void)Invoke<"game.highlight">(id, a.x, a.y, a.z, b.x, b.y, b.z, List{rgba[0], rgba[1], rgba[2], rgba[3]});
}
inline void ClearHighlight(std::string_view id) { (void)Invoke<"game.clear_highlight">(id); }
struct AmbientOptions {
	std::string channel; ///< un canal ne joue qu'un son : le suivant le remplace en fondu
	bool loop = false;
	double fadeIn = 1, fadeOut = 1;
	bool music = false; ///< fait taire la musique du jeu
};
inline void Ambient(std::string_view sound, double volume, const AmbientOptions &o) {
	(void)Invoke<"game.ambient">(sound, volume, Map{{"channel", o.channel}, {"loop", o.loop}, {"fade_in", o.fadeIn}, {"fade_out", o.fadeOut}, {"music", o.music}});
}
inline void StopAmbient(std::string_view channel, double fade) { (void)Invoke<"game.stop_ambient">(channel, fade); }
/// Fenêtre du jeu : « form » ou « slots ».
inline void OpenUi(Entity p, std::string_view kind, Map spec) { (void)Invoke<"game.open_ui">(p, kind, std::move(spec)); }
inline void CloseUi(Entity p) { (void)Invoke<"game.close_ui">(p); }
/// Ligne d'un panneau : texte à gauche, valeur à droite.
struct BoardLine {
	std::string left, right = {};
};
/// Panneau au bord droit de l'écran d'un joueur (score, chrono, objectifs). Il peut être redonné à chaque pas :
/// seul un changement est envoyé.
inline void Board(Entity p, std::string_view id, std::string_view title, const std::vector<BoardLine> &lines) {
	List list;
	for (const BoardLine &l : lines)
		list.emplace_back(List{l.left, l.right});
	(void)Invoke<"game.board">(p, id, Map{{"title", title}, {"lines", std::move(list)}});
}
inline void ClearBoard(Entity p, std::string_view id) { (void)Invoke<"game.board">(p, id); }
struct GaugeOptions {
	double max = 100;		///< fin du cadran ; la valeur affichée peut la dépasser
	std::string_view unit = {}, label = {};
};
/// Cadran en bas à gauche de l'écran d'un joueur (vitesse, carburant…). Comme `Board`, il peut être redonné à
/// chaque pas ; donner une valeur arrondie évite des envois inutiles.
inline void Gauge(Entity p, std::string_view id, double value, const GaugeOptions &o) {
	(void)Invoke<"game.gauge">(p, id, Map{{"value", value}, {"max", o.max}, {"unit", o.unit}, {"label", o.label}});
}
inline void ClearGauge(Entity p, std::string_view id) { (void)Invoke<"game.gauge">(p, id); }
/// Grand titre au centre de l'écran d'un joueur.
inline void Title(Entity p, std::string_view text, std::string_view subtitle = {}, double seconds = 2) {
	(void)Invoke<"game.title">(p, Map{{"text", text}, {"subtitle", subtitle}, {"seconds", seconds}});
}
/// Explosion physique ; rend les TNT atteintes, à allumer à leur tour.
inline std::vector<Cell> Explode(Vec3 at, double radius, double damage, bool grief = true) {
	std::vector<Cell> chain;
	const Value v = Invoke<"game.explode">(at.x, at.y, at.z, radius, damage, grief);
	for (const Value &c : v.Items())
		chain.push_back(Cell::From(c));
	return chain;
}

} // namespace game

// ── server : modération (sans effet hors d'un serveur dédié) ─────────────────

namespace server {
[[nodiscard]] inline bool Dedicated() { return Invoke<"server.dedicated">().Truthy(); }
inline bool Kick(std::string_view player, std::string_view reason) { return Invoke<"server.kick">(player, reason).Truthy(); }
inline bool Mute(std::string_view player, double minutes) { return Invoke<"server.mute">(player, minutes).Truthy(); }
inline bool Unmute(std::string_view player) { return Invoke<"server.unmute">(player).Truthy(); }
} // namespace server

// ── content, features, i18n, sql ────────────────────────────────────────────

namespace content {
/// Définition JSON (« block », « item », « entity », « recipe », « biome »…), partagée : à lire seulement.
[[nodiscard]] inline Value Get(std::string_view category, std::string_view id) { return Invoke<"content.get">(category, id); }
[[nodiscard]] inline std::vector<std::string> Ids(std::string_view category, std::string_view tag = {}) { return Strings(Invoke<"content.list">(category, tag)); }
/// Configuration fusionnée des plugins, par chemin pointé (« ambience.interval »).
[[nodiscard]] inline Value Config(std::string_view path) { return Invoke<"content.config">(path); }
[[nodiscard]] inline bool BlockHasTag(std::string_view block, std::string_view tag) { return Get("block", block)["tags"].Contains(tag); }
} // namespace content

namespace features {
[[nodiscard]] inline bool Enabled(std::string_view id) { return Invoke<"features.enabled">(id).Truthy(); }
[[nodiscard]] inline Value Param(std::string_view id, std::string_view key) { return Invoke<"features.param">(id, key); }
[[nodiscard]] inline double Num(std::string_view id, std::string_view key, double def) { return Param(id, key).AsNumber(def); }
[[nodiscard]] inline bool Flag(std::string_view id, std::string_view key, bool def) {
	const Value v = Param(id, key);
	return v ? v.Truthy() : def;
}
} // namespace features

namespace i18n {
namespace detail {
inline std::string Text(const std::string &s) { return s; }
inline std::string Text(std::string_view s) { return std::string(s); }
inline std::string Text(const char *s) { return s; }
template <typename T>
	requires std::is_arithmetic_v<T>
std::string Text(T v) { return NumberToString(static_cast<double>(v)); }
} // namespace detail
/// Message traduit par chaque lecteur dans sa langue (discussion, formulaires), même sur un serveur.
template <typename... A> [[nodiscard]] std::string Msg(std::string_view key, const A &...args) {
	std::string out = "\x1E" + std::string(key);
	((out += '\x1F' + detail::Text(args)), ...);
	return out + '\x1D';
}
/// Texte dans la langue de cette machine.
[[nodiscard]] inline std::string Tr(std::string_view key) { return Invoke<"i18n.tr">(key).ToString(); }
[[nodiscard]] inline bool Has(std::string_view key) { return Invoke<"i18n.has">(key).Truthy(); }
/// Texte lu dans un JSON : une clé i18n est traduite par chaque lecteur, un texte écrit en clair reste tel quel.
[[nodiscard]] inline std::string Text(std::string_view keyOrText) { return Has(keyOrText) ? Msg(keyOrText) : std::string(keyOrText); }
} // namespace i18n

namespace content {
/// Texte d'une définition (« displayName », « description », « profession »), traduit par chaque lecteur :
/// la clé écrite dans le JSON, sinon `<catégorie>.<plugin>.<nom>.<champ>` du catalogue, sinon le texte écrit en clair.
[[nodiscard]] inline std::string Text(std::string_view category, std::string_view id, std::string_view field = "displayName") {
	std::string key = std::string(category) + "." + std::string(id) + "." + std::string(field == "displayName" ? "name" : field);
	std::ranges::replace(key, ':', '.');
	return i18n::Has(key) ? i18n::Msg(key) : Get(category, id).Str(field, field == "displayName" ? id : std::string_view());
}
} // namespace content

namespace sql {
/// Requête sur la base du monde : liste de lignes, ou nombre de lignes changées.
template <typename... A> Value Query(std::string_view query, A &&...params) { return Invoke<"sql.query">(query, std::forward<A>(params)...); }
} // namespace sql

// ── structure : presse-papiers de blocs ; formula : expressions ─────────────

namespace structure {
struct Info {
	bool ok = false;
	std::string error, path;
	Cell size;
	int blocks = 0, containers = 0;
	std::vector<std::string> unknown; ///< blocs inconnus d'un fichier, ignorés
	[[nodiscard]] static Info From(const Value &v) {
		return {v.Flag("ok", bool(v)), v.Str("error"), v.Str("path"), Cell::From(v["size"]), v.Int("blocks"), v.Int("containers"), Strings(v["unknown"])};
	}
};
struct Box {
	Cell min, max;
	[[nodiscard]] Cell Size() const noexcept { return max - min + Cell{1, 1, 1}; }
};
[[nodiscard]] inline bool Exists(std::string_view clip) { return Invoke<"structure.exists">(clip).Truthy(); }
[[nodiscard]] inline std::optional<Info> Find(std::string_view clip) {
	const Value v = Invoke<"structure.info">(clip);
	return v ? std::optional(Info::From(v)) : std::nullopt;
}
inline void Forget(std::string_view clip) { (void)Invoke<"structure.forget">(clip); }
inline void Duplicate(std::string_view from, std::string_view to) { (void)Invoke<"structure.duplicate">(from, to); }
inline Info Copy(std::string_view clip, Box b) { return Info::From(Invoke<"structure.copy">(clip, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z)); }
inline Info Copy(std::string_view clip, Box b, Cell anchor) {
	return Info::From(Invoke<"structure.copy">(clip, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z, anchor.x, anchor.y, anchor.z));
}
inline int Paste(std::string_view clip, Cell at, bool keepAir = true) { return Invoke<"structure.paste">(clip, at.x, at.y, at.z, Map{{"keep_air", keepAir}}).AsInt(); }
[[nodiscard]] inline Box Bounds(std::string_view clip, Cell at) {
	const Value v = Invoke<"structure.bounds">(clip, at.x, at.y, at.z);
	return {Cell::From(v["min"]), Cell::From(v["max"])};
}
inline Info Rotate(std::string_view clip, int quarters) { return Info::From(Invoke<"structure.rotate">(clip, quarters)); }
inline void Mirror(std::string_view clip, std::string_view axis) { (void)Invoke<"structure.mirror">(clip, axis); }
inline void Hollow(std::string_view clip) { (void)Invoke<"structure.hollow">(clip); }
inline void Hollow(std::string_view clip, std::string_view axis) { (void)Invoke<"structure.hollow">(clip, axis); }
inline void SetAnchor(std::string_view clip, Cell a) { (void)Invoke<"structure.set_anchor">(clip, a.x, a.y, a.z); }
inline void MakeBox(std::string_view clip, Cell size, std::string_view block) { (void)Invoke<"structure.box">(clip, size.x, size.y, size.z, block); }
inline Info Plot(std::string_view clip, Map spec) { return Info::From(Invoke<"structure.plot">(clip, std::move(spec))); }
/// Fichiers du monde, ou du dossier d'échange (`shared`).
[[nodiscard]] inline std::string Directory(bool shared = false) { return Invoke<"structure.directory">(shared).ToString(); }
[[nodiscard]] inline std::vector<std::string> Files(bool shared = false) { return Strings(Invoke<"structure.list">(shared)); }
inline Info Delete(std::string_view file) { return Info::From(Invoke<"structure.delete">(file)); }
inline Info Save(std::string_view clip, std::string_view file, bool shared = false) { return Info::From(Invoke<"structure.save">(clip, file, shared)); }
inline Info Load(std::string_view file, std::string_view clip, bool shared = false) { return Info::From(Invoke<"structure.load">(file, clip, shared)); }
} // namespace structure

namespace formula {
/// Message d'erreur d'une expression (vide : correcte).
[[nodiscard]] inline std::string Check(std::string_view text, const std::vector<std::string> &variables) {
	return std::string(Invoke<"formula.check">(text, ToList(variables)).AsString());
}
[[nodiscard]] inline double Eval(std::string_view text) { return Invoke<"formula.eval">(text).AsNumber(); }
} // namespace formula

} // namespace voxelia::sdk

// ── Points d'entrée ─────────────────────────────────────────────────────────

/// À écrire une fois par plugin : `init` (void()) enregistre ses évènements, systèmes et commandes.
#define VOXELIA_PLUGIN(init)                                                                                  \
	extern "C" {                                                                                              \
	__attribute__((visibility("default"))) uint32_t vx_plugin_abi() { return ::voxelia::kPluginAbi; }         \
	__attribute__((visibility("default"))) void *vx_plugin_create(const ::voxelia::HostApi *api) {            \
		return new ::voxelia::sdk::Context{api, {}};                                                          \
	}                                                                                                         \
	__attribute__((visibility("default"))) void vx_plugin_set_state(void *context) {                          \
		::voxelia::sdk::detail::current = static_cast<::voxelia::sdk::Context *>(context);                    \
	}                                                                                                         \
	__attribute__((visibility("default"))) void vx_plugin_init(void *) { init(); }                            \
	__attribute__((visibility("default"))) void vx_plugin_destroy(void *context) {                            \
		delete static_cast<::voxelia::sdk::Context *>(context);                                               \
	}                                                                                                         \
	}
