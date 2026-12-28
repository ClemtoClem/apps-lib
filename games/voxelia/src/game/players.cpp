// Joueurs d'une partie. En solo il n'y en a qu'un ; sur un serveur, l'état de chacun est rangé à part
// et échangé avec celui du « joueur courant » le temps d'agir pour lui (`WithPlayer`).
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <cmath>
#include <format>

#include <core/string.hpp>
#include <dataio/json.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>

#include "../commands/helpers.hpp"
#include "voxelia/game/game.hpp"

namespace voxelia {

struct Game::PlayerSlot {
	ecs::Entity entity; // joueur rangé ici (échangé avec m_player)
	std::string name;
	Role role = Role::Survival;
	ecs::Entity id; // entité du joueur, inchangée pendant un échange
	// Champs échangés.
	float speedScale = 1, yaw = 0, pitch = 0, flip = 0, gravity = 1, hunger = 20, air = 10, saturation = 5, deathTimer = 0, sleepTime = 0, fallStartY = 0, breakCooldown = 0,
		  miningProgress = 0, hitSoundTimer = 0, invulnerableUntil = 0, gestureTime = 0, swing = 1, hurtFlash = 0;
	bool flying = false, crouching = false, crouchLock = false, wasOnGround = true, prevPrimary = false, prevSecondary = false, prevUse = false, leftCancelled = false, god = false,
		 frozen = false, inventoryOpen = false;
	int hotbar = 0, xp = 0, mode = 0;
	math::FVector3 eye{}, restAnchor{}, lie{0, 0, 1};
	math::IVec3 mining{}, touched[2] = {};
	std::vector<ItemStack> slots;
	std::array<ItemStack, size_t(ArmorSlot::Count)> armor{};
	ItemStack offhand, cursor;
	std::optional<voxel::RayHit> target;
	std::optional<std::pair<ecs::Entity, float>> targetEntity;
	std::optional<VehicleControl> control;
	std::string deathCause, actionHint;
	std::optional<math::FVector3> spawnPoint;
	std::vector<StatusEffect> effects;
	MovementScale movement;
	std::optional<math::IVec3> seat, bed;
	std::optional<Riding> riding;
	PlayerInput input;
	std::optional<SlotsWindow> slotsWindow;
	std::optional<Form> form;
	voxel::AvatarState avatarState = voxel::AvatarState::Stand;
	voxel::SwimStyle swim = voxel::SwimStyle::Crawl;
	voxel::AvatarGesture gesture = voxel::AvatarGesture::None;
	voxel::Camera camera;
};

void Game::SwapPlayer(PlayerSlot &s) {
	std::swap(m_player, s.entity);
	std::swap(m_speedScale, s.speedScale);
	std::swap(m_yaw, s.yaw);
	std::swap(m_pitch, s.pitch);
	std::swap(m_flip, s.flip);
	std::swap(m_playerGravity, s.gravity);
	std::swap(m_hunger, s.hunger);
	std::swap(m_air, s.air);
	std::swap(m_saturation, s.saturation);
	std::swap(m_deathTimer, s.deathTimer);
	std::swap(m_sleepTime, s.sleepTime);
	std::swap(m_fallStartY, s.fallStartY);
	std::swap(m_breakCooldown, s.breakCooldown);
	std::swap(m_miningProgress, s.miningProgress);
	std::swap(m_hitSoundTimer, s.hitSoundTimer);
	std::swap(m_invulnerableUntil, s.invulnerableUntil);
	std::swap(m_gestureTime, s.gestureTime);
	std::swap(m_swing, s.swing);
	std::swap(m_hurtFlash, s.hurtFlash);
	std::swap(m_flying, s.flying);
	std::swap(m_crouching, s.crouching);
	std::swap(m_crouchLock, s.crouchLock);
	std::swap(m_wasOnGround, s.wasOnGround);
	std::swap(m_prevPrimary, s.prevPrimary);
	std::swap(m_prevSecondary, s.prevSecondary);
	std::swap(m_prevUse, s.prevUse);
	std::swap(m_leftCancelled, s.leftCancelled);
	std::swap(m_god, s.god);
	std::swap(m_frozen, s.frozen);
	std::swap(m_inventoryOpen, s.inventoryOpen);
	std::swap(m_hotbarIndex, s.hotbar);
	std::swap(m_xp, s.xp);
	std::swap(m_playerMode, s.mode);
	std::swap(m_eye, s.eye);
	std::swap(m_restAnchor, s.restAnchor);
	std::swap(m_lieDirection, s.lie);
	std::swap(m_miningBlock, s.mining);
	std::swap(m_touched, s.touched);
	std::swap(m_slots, s.slots);
	std::swap(m_armor, s.armor);
	std::swap(m_offhand, s.offhand);
	std::swap(m_cursor, s.cursor);
	std::swap(m_target, s.target);
	std::swap(m_targetEntity, s.targetEntity);
	std::swap(m_aimedControl, s.control);
	std::swap(m_deathCause, s.deathCause);
	std::swap(m_actionHint, s.actionHint);
	std::swap(m_spawnPoint, s.spawnPoint);
	std::swap(m_effects, s.effects);
	std::swap(m_movement, s.movement);
	std::swap(m_seat, s.seat);
	std::swap(m_bed, s.bed);
	std::swap(m_riding, s.riding);
	std::swap(m_input, s.input);
	std::swap(m_slotsWindow, s.slotsWindow);
	std::swap(m_form, s.form);
	std::swap(m_avatarState, s.avatarState);
	std::swap(m_swimStyle, s.swim);
	std::swap(m_gesture, s.gesture);
	std::swap(m_camera, s.camera);
}

Game::PlayerSlot *Game::FindPlayer(ecs::Entity e) const noexcept {
	for (const auto &p : m_players)
		if (p->id == e)
			return p.get();
	return nullptr;
}

const std::vector<Game::StatusEffect> *Game::OtherEffects(ecs::Entity e) const noexcept {
	for (const auto &p : m_players)
		if (p->entity == e)
			return &p->effects;
	return nullptr;
}

void Game::SetLook(float yaw, float pitch) {
	m_yaw = yaw;
	m_pitch = std::clamp(pitch, -1.55f, 1.55f);
	if (m_options.sink && m_player)
		m_options.sink->OpenUi(m_player, "look", Value(Map{{"yaw", Value(double(m_yaw))}, {"pitch", Value(double(m_pitch))}}));
}

bool Game::IsPlayer(ecs::Entity e) const noexcept { return e && (e == m_player || FindPlayer(e) != nullptr); }

std::vector<PlayerRef> Game::Players() const {
	std::vector<PlayerRef> out;
	if (m_players.empty()) {
		if (m_player)
			out.push_back({m_player, Remote() ? m_options.link->PlayerName() : m_settings.playerName.empty() ? std::string("Player") : m_settings.playerName, Remote() ? m_options.link->PlayerRole() : Role::Admin});
		return out;
	}
	for (const auto &p : m_players)
		out.push_back({p->id, p->name, p->role});
	return out;
}

std::vector<ecs::Entity> Game::PlayerEntities() const {
	std::vector<ecs::Entity> out;
	for (const PlayerRef &p : Players())
		out.push_back(p.entity);
	return out;
}

std::vector<std::string> Game::KnownPlayerNames() const {
	std::vector<std::string> out;
	for (const PlayerRef &p : Players())
		out.push_back(p.name);
	for (const auto &[id, p] : m_puppets)
		if (p.player)
			out.push_back(p.name);
	return out;
}

std::string Game::PlayerName(ecs::Entity e) const {
	for (const PlayerRef &p : Players())
		if (p.entity == e)
			return p.name;
	return {};
}

Role Game::PlayerRole(ecs::Entity e) const {
	for (const PlayerRef &p : Players())
		if (p.entity == e)
			return p.role;
	return Role::Visitor;
}

Game::PlayerSlot *Game::EnterPlayer(ecs::Entity e) {
	if (!e || e == m_player)
		return nullptr;
	// L'état cherché est soit à sa place, soit dans la case d'un joueur en cours d'échange.
	for (const auto &p : m_players)
		if (p->entity == e) {
			SwapPlayer(*p);
			return p.get();
		}
	return nullptr;
}

void Game::LeavePlayer(PlayerSlot *s) {
	if (s)
		SwapPlayer(*s);
}

bool Game::WithPlayer(ecs::Entity e, const std::function<void()> &fn) {
	if (!IsPlayer(e))
		return false;
	PlayerScope scope(*this, e);
	fn();
	return true;
}

bool Game::AllowedAction(std::string_view action) const {
	return m_permissions.Known(action) ? m_permissions.Allowed(action, PlayerRole(m_player)) : true;
}

bool Game::CanFly() const noexcept {
	if (m_playerMode != 0)
		return true;
	return m_players.empty() && !Remote() ? m_worldSettings.cheats : Remote() ? m_mayFly : AllowedAction("action.fly");
}

void Game::SetPlayerMode(int mode) {
	mode = std::clamp(mode, 0, 2);
	if (mode == m_playerMode)
		return;
	m_playerMode = mode;
	m_flying = mode != 0;
	if (m_players.empty() && !Remote() && mode < 2)
		m_worldSettings.gameMode = mode;
	if (auto *b = m_ecs.Get<voxel::Body>(m_player))
		b->collide = mode != 2;
}

void Game::SetPlayerRole(ecs::Entity e, Role role) {
	if (PlayerSlot *p = FindPlayer(e)) {
		p->role = role;
		WithPlayer(e, [&] { SetPlayerMode(RoleGameMode(role)); });
	}
}

std::vector<math::FVector3> Game::FocusPoints() const {
	std::vector<math::FVector3> out;
	if (m_players.empty()) {
		if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
			out.push_back(t->position);
		return out;
	}
	for (const auto &p : m_players)
		if (const auto *t = m_ecs.Get<voxel::Transform>(p->id))
			out.push_back(t->position);
	return out;
}

ecs::Entity Game::AddPlayer(std::string_view name, Role role, std::string_view skin, std::string_view saved) {
	auto state = std::make_shared<PlayerSlot>();
	PlayerSlot &s = *state;
	s.name = std::string(name);
	s.role = role;
	s.slots.assign(kInventorySlots, ItemStack{});
	const math::FVector3 at = SpawnPoint();
	s.id = s.entity = m_ecs.Spawn(voxel::Transform{at, 0.f}, voxel::Velocity{}, voxel::Body{{0.3f, 0.9f, 0.3f}}, voxel::Health{20, 20}, voxel::Kind{"vanilla:player"},
								  voxel::Skin{std::string(skin)}, voxel::Transient{}, voxel::GridCell{});
	s.mode = RoleGameMode(role);
	s.flying = s.mode != 0;
	m_players.push_back(std::move(state));
	WithPlayer(s.id, [&] {
		if (saved.empty()) {
			m_fallStartY = at.y;
			if (m_generatorSpawn)
				Teleport(*m_generatorSpawn);
		} else {
			LoadPlayerState(saved);
		}
		m_playerMode = RoleGameMode(role); // le rôle choisi à la connexion l'emporte
		m_flying = m_playerMode == 2 || (m_playerMode == 1 && m_flying);
		if (auto *b = m_ecs.Get<voxel::Body>(m_player))
			b->collide = m_playerMode != 2;
	});
	const ecs::Entity e = m_players.back()->id;
	WithPlayer(e, [&] { Emit("player_join", Value(Map{{"player", Value(double(e.Bits()))}, {"new", Value(saved.empty())}})); });
	return e;
}

std::string Game::RemovePlayer(ecs::Entity e) {
	const auto it = std::ranges::find_if(m_players, [&](const auto &p) { return p->id == e; });
	std::string state;
	if (it == m_players.end())
		return state;
	WithPlayer(e, [&] {
		CloseSlots();
		Dismount();
		Emit("player_leave", Value(Map{{"player", Value(double(e.Bits()))}}));
		state = SavePlayerState();
	});
	std::erase_if(m_sentPanels, [&](const auto &kv) { return std::get<0>(kv.first) == e.Bits(); });
	m_players.erase(std::ranges::find_if(m_players, [&](const auto &p) { return p->id == e; }));
	m_world->DespawnEntity(e);
	return state;
}

commands::Memory &Game::CommandMemory() {
	if (!m_commandMemory)
		m_commandMemory = std::make_shared<commands::Memory>();
	return *m_commandMemory;
}

void Game::SetWorldSpawn(const math::FVector3 &p) {
	m_generatorSpawn = p;
	m_world->Storage().SetMeta("worldspawn", std::format("{},{},{}", p.x, p.y, p.z));
}

std::string Game::RunCommand(ecs::Entity sender, std::string_view name, Role role, std::string_view line) {
	const std::string typed = i18n::StripControls(line); // un joueur ne fabrique pas de message `i18n::Msg`
	line = typed;
	while (line.starts_with('/') || line.starts_with(' '))
		line.remove_prefix(1);
	CommandContext c{*this, sender, std::string(name), role, {}, SplitWords(line), {}};
	if (c.args.empty())
		return {};
	c.label = c.args.front();
	c.args.erase(c.args.begin());
	const size_t space = line.find(' ');
	c.rest = space == std::string_view::npos ? std::string() : std::string(StringView(std::string(line.substr(space + 1))).Trim());
	const CommandDef *def = FindCommand(c.label);
	// Commande d'un plugin du même nom : celle du jeu l'emporte.
	const PluginHost::Command *plugin = nullptr;
	if (!def && m_pluginHost)
		for (const auto &m : m_pluginHost->Commands())
			if (m.id == c.label)
				plugin = &m;
	if (!def && !plugin)
		return UnknownCommand(c.label);
	const std::string_view id = def ? def->id : std::string_view(plugin->id);
	const std::string shown = def && c.label != def->id ? std::format("/{} (= /{})", c.label, def->id) : std::format("/{}", c.label);
	if (!m_permissions.Enabled(id))
		return i18n::Msg("command.denied.disabled", shown);
	if (m_permissions.BlockedByCheats(id))
		return i18n::Msg("command.denied.cheats", shown);
	if (!c.Console() && !(m_permissions.Roles(id) & MaskOf(role)))
		return i18n::Msg("command.denied.role", shown, MaskText(m_permissions.Roles(id)));
	if (def) {
		if (def->server && !m_control)
			return i18n::Msg("command.denied.server_only", shown);
		return def->run(c);
	}
	std::string out;
	auto run = [&] { out = m_pluginHost->RunPluginCommand(*plugin, c.args); };
	if (!WithPlayer(sender, run))
		run();
	return out;
}

std::string Game::UnknownCommand(std::string_view cmd) const {
	// Faute de frappe : commande la plus proche (nombre de lettres à changer).
	auto distance = [](std::string_view a, std::string_view b) {
		std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(b.size() + 1));
		for (size_t i = 0; i <= a.size(); ++i)
			for (size_t k = 0; k <= b.size(); ++k) {
				if (i == 0 || k == 0) {
					d[i][k] = i + k;
					continue;
				}
				d[i][k] = std::min({d[i - 1][k] + 1, d[i][k - 1] + 1, d[i - 1][k - 1] + (a[i - 1] == b[k - 1] ? 0 : 1)});
				if (i > 1 && k > 1 && a[i - 1] == b[k - 2] && a[i - 2] == b[k - 1]) // deux lettres inversées
					d[i][k] = std::min(d[i][k], d[i - 2][k - 2] + 1);
			}
		return d[a.size()][b.size()];
	};
	std::string_view near;
	size_t best = cmd.size() <= 3 ? 2 : 3; // au-delà : rien de ressemblant
	auto consider = [&](std::string_view id) {
		if (const size_t d = distance(cmd, id); d < best) {
			best = d;
			near = id;
		}
	};
	for (const CommandDef &c : AllCommands())
		consider(c.id);
	if (m_pluginHost)
		for (const auto &m : m_pluginHost->Commands())
			consider(m.id);
	if (!near.empty())
		return i18n::Msg("command.common.unknown_suggestion", cmd, near);
	return i18n::Msg("command.common.unknown", cmd);
}

// ── Inventaire ──────────────────────────────────────────────────────────────
std::array<ItemStack, 41> Game::InventorySnapshot() const {
	std::array<ItemStack, 41> out{};
	for (size_t i = 0; i < std::min<size_t>(m_slots.size(), 36); ++i)
		out[i] = m_slots[i];
	for (size_t i = 0; i < m_armor.size() && i < 4; ++i)
		out[36 + i] = m_armor[i];
	out[40] = m_offhand;
	return out;
}

void Game::SetInventory(std::span<const ItemStack> stacks) {
	if (m_slots.size() < kInventorySlots)
		m_slots.assign(kInventorySlots, ItemStack{});
	for (size_t i = 0; i < stacks.size() && i < 41; ++i) {
		const ItemStack s = stacks[i].id && stacks[i].count > 0 ? stacks[i] : ItemStack{};
		if (i < 36)
			m_slots[i] = s;
		else if (i < 40)
			m_armor[i - 36] = s;
		else
			m_offhand = s;
	}
}

bool Game::CraftRecipe(std::string_view id) {
	for (const Recipe &r : m_content.recipes)
		if (r.id == id && CanCraft(r)) {
			Craft(r);
			return true;
		}
	return false;
}

bool Game::SetSlotsItems(const Value &items) {
	if (!m_slotsWindow || !items.IsList())
		return false;
	std::vector<ItemStack> next(m_slotsWindow->slots.size());
	for (const Value &it : *items.AsList())
		if (const List *l = it.AsList(); l && l->size() >= 3) {
			const int at = int((*l)[0].AsNumber(-1)), count = int((*l)[2].AsNumber(0));
			const ItemId item = m_content.FindItem((*l)[1].AsString());
			if (at >= 0 && size_t(at) < next.size() && item && count > 0 && count <= 999)
				next[size_t(at)] = {item, count};
		}
	m_slotsWindow->slots = std::move(next);
	const Value value = SlotsValue();
	m_slotsWindow->saved = value.ToString();
	Emit("slots_changed", Value(Map{{"player", Value(double(m_player.Bits()))}, {"id", Value(m_slotsWindow->id)}, {"items", value}}));
	return true;
}

void Game::SubmitRemoteForm(std::string_view form, Value values) {
	if (!m_form || m_form->id != form)
		return; // formulaire qui n'est pas ouvert pour ce joueur
	m_form.reset();
	const Value p(double(m_player.Bits()));
	Emit("form_submit", Value(Map{{"p", p}, {"player", p}, {"form", Value(std::string(form))}, {"v", std::move(values)}}));
}

void Game::CloseRemoteForm(std::string_view form) {
	if (!m_form || m_form->id != form)
		return;
	m_form.reset();
	Emit("form_closed", Value(Map{{"p", Value(double(m_player.Bits()))}, {"form", Value(std::string(form))}}));
}

Game::SeatState Game::Seat() const noexcept { return {m_seat.has_value() || m_bed.has_value(), m_bed.has_value(), m_restAnchor, m_lieDirection}; }

void Game::SetSeat(const SeatState &s) {
	const bool was = m_seat || m_bed;
	m_restAnchor = s.anchor;
	m_lieDirection = s.lie;
	m_seat.reset();
	m_bed.reset();
	if (!s.seated)
		return;
	(s.bed ? m_bed : m_seat) = math::FloorToInt(s.anchor);
	if (!was)
		m_sleepTime = 0.f;
	if (auto *t = m_ecs.Get<voxel::Transform>(m_player))
		t->position = s.anchor;
}

// ── Enregistrement ──────────────────────────────────────────────────────────
std::string Game::SavePlayerState() const {
	using N = dataio::Node;
	dataio::NodePtr o = N::MakeObject();
	auto num = [](double v) { return N::MakeFloat(v); };
	auto vec = [&](const math::FVector3 &v) {
		dataio::NodePtr a = N::MakeArray();
		for (int i = 0; i < 3; ++i)
			a->Push(num(double(v[i])));
		return a;
	};
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
		o->Set("pos", vec(t->position));
	o->Set("yaw", num(double(m_yaw)));
	o->Set("pitch", num(double(m_pitch)));
	o->Set("flying", N::MakeBool(m_flying));
	if (const auto *h = m_ecs.Get<voxel::Health>(m_player))
		o->Set("health", num(double(h->current)));
	o->Set("hunger", num(double(m_hunger)));
	o->Set("saturation", num(double(m_saturation)));
	o->Set("air", num(double(m_air)));
	o->Set("xp", N::MakeInt(m_xp));
	o->Set("hotbar", N::MakeInt(m_hotbarIndex));
	if (m_spawnPoint)
		o->Set("spawn", vec(*m_spawnPoint));
	dataio::NodePtr inv = N::MakeArray();
	for (const ItemStack &s : InventorySnapshot()) {
		dataio::NodePtr e = N::MakeArray();
		e->Push(N::MakeString(s.Empty() ? std::string() : m_content.ItemName(s.id)));
		e->Push(N::MakeInt(s.Empty() ? 0 : s.count));
		inv->Push(std::move(e));
	}
	o->Set("inventory", std::move(inv));
	dataio::NodePtr fx = N::MakeArray();
	for (const StatusEffect &e : m_effects) {
		dataio::NodePtr one = N::MakeArray();
		one->Push(N::MakeString(e.id));
		one->Push(num(double(e.remaining)));
		one->Push(N::MakeInt(e.level));
		fx->Push(std::move(one));
	}
	o->Set("effects", std::move(fx));
	return dataio::WriteJson(o, -1).CStr();
}

void Game::LoadPlayerState(std::string_view json) {
	auto parsed = dataio::ParseJson(json);
	if (!parsed)
		return;
	const dataio::Node &j = *parsed.Value();
	auto vec = [](const dataio::NodePtr &n) -> std::optional<math::FVector3> {
		if (!n || !n->IsArray() || n->Size() < 3)
			return std::nullopt;
		return math::FVector3{(*n)[size_t(0)]->AsFloat(), (*n)[size_t(1)]->AsFloat(), (*n)[size_t(2)]->AsFloat()};
	};
	if (const auto p = vec(j["pos"]))
		Teleport(*p);
	m_yaw = j["yaw"]->AsFloat(0.f);
	m_pitch = std::clamp(j["pitch"]->AsFloat(0.f), -1.55f, 1.55f);
	m_flying = j["flying"]->AsBool(false);
	if (auto *h = m_ecs.Get<voxel::Health>(m_player))
		h->current = std::clamp(j["health"]->AsFloat(h->max), 1.f, h->max);
	m_hunger = std::clamp(j["hunger"]->AsFloat(20.f), 0.f, 20.f);
	m_saturation = std::clamp(j["saturation"]->AsFloat(5.f), 0.f, 20.f);
	m_air = std::clamp(j["air"]->AsFloat(10.f), 0.f, 10.f);
	m_xp = std::max(0, int(j["xp"]->AsInt(0)));
	SetHotbar(int(j["hotbar"]->AsInt(0)));
	m_spawnPoint = vec(j["spawn"]);
	std::vector<ItemStack> stacks;
	for (const dataio::NodePtr &e : j["inventory"]->AsArray()) {
		const ItemId id = m_content.FindItem((*e)[size_t(0)]->AsString());
		stacks.push_back({id, id ? int((*e)[size_t(1)]->AsInt(0)) : 0});
	}
	if (!stacks.empty())
		SetInventory(stacks);
	m_effects.clear();
	for (const dataio::NodePtr &e : j["effects"]->AsArray())
		m_effects.push_back({std::string((*e)[size_t(0)]->AsString()), (*e)[size_t(1)]->AsFloat(), std::max(1, int((*e)[size_t(2)]->AsInt(1)))});
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
		m_fallStartY = t->position.y;
}

// ── Entrées d'un client ─────────────────────────────────────────────────────
void Game::UpdateRemotePlayer(ecs::Entity e, const RemoteInput &in, float dt) {
	WithPlayer(e, [&] {
		auto *t = m_ecs.Get<voxel::Transform>(m_player);
		auto *b = m_ecs.Get<voxel::Body>(m_player);
		auto *v = m_ecs.Get<voxel::Velocity>(m_player);
		if (!t || !b || !v)
			return;
		const bool seated = m_seat || m_bed || m_riding;
		m_yaw = in.yaw;
		m_pitch = std::clamp(in.pitch, -1.55f, 1.55f);
		t->yaw = m_yaw;
		if (!Dead() && !seated)
			t->position = in.position;
		v->value = in.velocity;
		b->onGround = in.onGround;
		b->gravity = m_playerGravity;
		m_flying = in.flying && CanFly();
		if (in.crouching != m_crouching) {
			m_crouching = in.crouching;
			b->halfExtents.y = m_crouching ? 0.75f : 0.9f;
		}
		m_hotbarIndex = std::clamp(in.hotbar, 0, int(kHotbarSlots) - 1);
		m_avatarState = voxel::AvatarState(std::clamp(in.avatarState, 0, int(voxel::AvatarState::Count) - 1));
		m_swimStyle = voxel::SwimStyle(std::clamp(in.swimStyle, 0, int(voxel::SwimStyle::Count) - 1));
		m_animTime += 0.f;
		m_swing = std::min(1.f, m_swing + dt * 3.2f);
		// Œil : comme à l'écran du client, dans la boîte de collision.
		const float side = m_playerGravity < 0.f ? -1.f : 1.f;
		m_eye = t->position + math::FVector3{0.f, (m_crouching ? 0.5f : 0.72f) * side, 0.f};
		m_camera.position = m_eye;
		m_camera.yaw = m_yaw;
		m_camera.pitch = m_pitch;
		const bool swimming = m_avatarState == voxel::AvatarState::Swim;
		m_input = in.keys;
		if (m_riding && !Dead()) {
			if (in.keys.crouch)
				Dismount();
			else
				FollowVehicle();
			if (m_riding) // assis, l'œil suit la tête : même visée que sur l'écran du client
				m_camera.position = m_eye = RiderEye();
		} else if (seated && !Dead()) {
			t->position = m_restAnchor;
			if (in.keys.jump || in.keys.crouch || in.keys.moveX != 0.f || in.keys.moveZ != 0.f)
				StandUp();
			if (m_bed) {
				m_sleepTime += dt;
				const bool night = m_timeOfDay < 0.23f || m_timeOfDay > 0.77f;
				// La nuit passe quand tout le monde dort.
				const bool all = std::ranges::all_of(m_players, [&](const auto &p) { return p->entity == ecs::Entity{} || p->id == m_player || p->bed || p->mode == 2; });
				if (night && all && m_sleepTime > 4.f) {
					m_timeOfDay = 0.26f;
					Tell({}, i18n::Msg("game.sleep.good_morning"));
					Emit("player_wake", Value());
					StandUp();
				}
			}
		}
		const bool loaded = m_world->IsLoaded(math::FastFloor(t->position.x), math::FastFloor(t->position.y - 1.f), math::FastFloor(t->position.z));
		if (!Dead() && !Visitor()) {
			TrackLanding(swimming, seated);
			TouchBlocks(loaded);
		}
		EndGroundTracking(swimming, seated);
		PlayerInput keys = Dead() || m_frozen ? PlayerInput{} : in.keys;
		// Clic plus court que l'intervalle entre deux envois : il compte quand même.
		if (in.primaryPresses > 0 && !m_frozen) {
			m_prevPrimary = false;
			keys.primary = true;
		}
		if (in.secondaryPresses > 0 && !m_frozen) {
			m_prevSecondary = false;
			keys.secondary = true;
		}
		if (keys.swapHands)
			std::swap(m_slots[size_t(m_hotbarIndex) % kHotbarSlots], m_offhand);
		if (keys.gesture > 0 && keys.gesture < int(voxel::AvatarGesture::Count))
			PlayGesture(voxel::AvatarGesture(keys.gesture));
		if (loaded)
			Interact(keys, dt);
	});
}

} // namespace voxelia
