// Joueur connecté à un serveur (voir client.hpp).
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include <core/log.hpp>
#include <core/string.hpp>
#include <dataio/json.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/commands/commands.hpp"
#include "voxelia/net/client.hpp"
#include "voxelia/net/server_files.hpp"

namespace voxelia::net {

namespace {
constexpr double kInputPeriod = 1.0 / 30.0;

sdl3::Color ReadColor(Reader &r) {
	const uint8_t red = r.U8(), green = r.U8(), blue = r.U8(), alpha = r.U8();
	return {red, green, blue, alpha};
}
bool SameStack(const ItemStack &a, const ItemStack &b) { return a.id == b.id && a.count == b.count; }
} // namespace

Client::Client(JoinRequest request) : m_request(std::move(request)) {
	if (auto net = sdl3::NetContext::Create())
		m_net = std::move(net.Value());
	if (auto a = sdl3::IpAddress::Resolve(String(m_request.host)))
		m_address = std::move(a.Value());
	else
		Fail(i18n::Msg("net.error.address_not_found"));
}

Client::~Client() { Leave(); }

void Client::Fail(std::string why) {
	if (m_stage == Stage::Closed)
		return;
	m_error = std::move(why);
	m_stage = Stage::Closed;
	if (m_link)
		m_link->Close();
}

void Client::Leave() {
	if (m_link && m_link->Alive() && m_stage != Stage::Closed) {
		m_link->Send(ToServer::Bye);
		m_link->Close();
	}
	m_stage = Stage::Closed;
	m_game = nullptr;
}

std::string Client::Status() const {
	switch (m_stage) {
	case Stage::Connecting: return i18n::Fmt("net.status.connecting", m_request.host);
	case Stage::Waiting: return std::string(i18n::Tr("net.status.checking"));
	case Stage::Accepted: return std::string(i18n::Tr("net.status.loading"));
	case Stage::Playing: return m_serverName;
	case Stage::Closed: return m_error.empty() ? std::string(i18n::Tr("net.disconnected")) : i18n::Localize(m_error);
	}
	return {};
}

void Client::Update(double now) {
	DIAG_ZONE("Client::Update");
	m_now = now;
	if (m_started < 0)
		m_started = m_lastHeard = now;
	if (m_stage == Stage::Connecting) {
		if (now - m_started > 10.0)
			return Fail(i18n::Msg("net.error.no_response"));
		if (!m_socket) {
			const NET_Status s = m_address.Status();
			if (s == NET_FAILURE)
				return Fail(i18n::Msg("net.error.address_not_found"));
			if (s != NET_SUCCESS)
				return;
			auto socket = sdl3::TcpSocket::Connect(m_address, m_request.port);
			if (!socket)
				return Fail(i18n::Msg("net.error.connect_failed"));
			m_socket.emplace(std::move(socket.Value()));
		}
		const NET_Status s = m_socket->Status();
		if (s == NET_FAILURE)
			return Fail(i18n::Msg("net.error.no_server"));
		if (s != NET_SUCCESS)
			return;
		m_link = std::make_unique<Connection>(std::move(*m_socket), kMaxToClient);
		m_socket.reset();
		Writer w;
		w.U16(kProtocol).Text(kVersion).Text(m_request.name).U8(uint8_t(m_request.role)).Text(m_request.skin);
		m_link->Send(ToServer::Hello, w);
		m_stage = Stage::Waiting;
		m_lastHeard = now;
	}
	if (m_stage == Stage::Closed || !m_link)
		return;
	const bool alive = m_link->Poll();
	// Tant que la partie n'est pas créée, les messages attendent.
	while (m_stage == Stage::Waiting || m_stage == Stage::Playing) {
		auto f = m_link->Next();
		if (!f)
			break;
		m_lastHeard = now;
		Handle(*f);
	}
	if (m_stage == Stage::Closed)
		return;
	if (!alive && m_stage != Stage::Accepted)
		return Fail(i18n::Msg("net.error.connection_lost"));
	if (m_stage != Stage::Accepted && now - m_lastHeard > 20.0)
		return Fail(i18n::Msg("net.error.stopped_responding"));
	if (m_stage == Stage::Playing && !m_pendingBlocks.empty())
		std::erase_if(m_pendingBlocks, [&](const PendingBlock &b) {
			if (m_game->World().IsLoaded(b.pos.x, b.pos.y, b.pos.z)) {
				m_game->World().SetBlock(b.pos.x, b.pos.y, b.pos.z, b.id, b.orient);
				return true;
			}
			return now > b.until;
		});
}

void Client::Attach(Game &game) {
	m_game = &game;
	m_stage = Stage::Playing;
	m_lastHeard = m_now;
	Content &content = game.GetContent();
	m_blocks.clear();
	for (const std::string &n : m_blockNames)
		m_blocks.push_back(content.blocks.Find(n));
	m_items.clear();
	for (const std::string &n : m_itemNames)
		m_items.push_back(content.FindItem(n));
	for (size_t i = 1; i < m_blocks.size(); ++i)
		if (m_blocks[i] != voxel::kAir)
			m_toServer.emplace(ItemId(m_blocks[i]), uint32_t(i));
	for (size_t i = 0; i < m_items.size(); ++i)
		if (m_items[i])
			m_toServer.emplace(m_items[i], uint32_t(kItemBase + i));
	// Plugins du serveur absents ici : on joue quand même, mais leurs blocs et objets manquent.
	// Un plugin sans contenu (bibliothèque, règles) ne change rien pour le joueur : rien à signaler.
	for (const auto &[id, name] : m_plugins) {
		const auto &plugins = content.plugins.Plugins();
		const auto it = std::ranges::find(plugins, id, &voxel::PluginInfo::id);
		const auto its = [prefix = id + ":"](const std::string &n) { return n.starts_with(prefix); };
		if ((it == plugins.end() || !it->enabled) && (std::ranges::any_of(m_blockNames, its) || std::ranges::any_of(m_itemNames, its)))
			m_missing.push_back(name.empty() ? id : name);
	}
	if (!m_missing.empty()) {
		std::string list;
		for (const std::string &m : m_missing)
			list += (list.empty() ? "" : ", ") + m;
		game.ReceiveSay(i18n::Msg("net.missing_plugins", list), sdl3::Color::FromName("orange").value_or(sdl3::Color{}));
	}
	game.World().onRequestChunk = [this](const math::IVec3 &c) { m_requests.push_back(c); };
	game.Teleport(m_position);
	game.SetLook(m_yaw, 0.f);
	game.SetHotbar(m_hotbar);
	m_inventory = game.InventorySnapshot();
	m_cursor = game.Cursor();
}

// ── Réception ───────────────────────────────────────────────────────────────
void Client::Handle(const Frame &f) {
	Reader r(f.data);
	const auto type = ToClient(f.type);
	if (type == ToClient::Refused || type == ToClient::Kick)
		return Fail(r.Text(2000));
	if (m_stage == Stage::Waiting) {
		if (type == ToClient::Welcome)
			return HandleWelcome(r);
		if (type == ToClient::Accepted)
			return HandleAccepted(r);
		return;
	}
	switch (type) {
	case ToClient::Say: {
		const std::string text = r.Text();
		m_game->ReceiveSay(text, ReadColor(r));
		break;
	}
	case ToClient::Reply: {
		m_game->Log(r.Text());
		break;
	}
	case ToClient::Chunk: {
		const math::IVec3 p = r.Cell();
		const auto blob = r.Bytes();
		if (!r.Ok())
			break;
		std::erase_if(m_pendingBlocks, [&](const PendingBlock &b) { return voxel::ChunkOfVoxel(b.pos.x, b.pos.y, b.pos.z) == p; }); // déjà dedans
		(void)m_game->World().DeliverChunk(p, blob, m_blocks);
		break;
	}
	case ToClient::ChunkDrop: {
		const uint32_t n = r.U32();
		for (uint32_t i = 0; i < n && r.Ok(); ++i)
			if (const math::IVec3 p = r.Cell(); r.Ok())
				m_game->World().ForgetChunk(p);
		break;
	}
	case ToClient::Blocks: HandleBlocks(r); break;
	case ToClient::Entities: HandleEntities(r); break;
	case ToClient::State: HandleState(r); break;
	case ToClient::Assembly: HandleAssembly(r); break;
	case ToClient::Inventory: {
		m_inventoryRevision = r.U32();
		std::array<ItemStack, 41> next{};
		for (ItemStack &s : next)
			s = ReadItem(r);
		const ItemStack cursor = ReadItem(r);
		if (!r.Ok())
			break;
		m_game->SetInventory(next);
		m_game->SetCursor(cursor);
		m_inventory = next;
		m_cursor = cursor;
		break;
	}
	case ToClient::Teleport: {
		m_teleport = r.U32();
		const math::FVector3 p = r.Vec();
		if (r.Ok())
			m_game->Teleport(p);
		break;
	}
	case ToClient::Velocity: {
		const math::FVector3 v = r.Vec();
		if (auto *mine = m_game->Ecs().Get<voxel::Velocity>(m_game->Player()); mine && r.Ok())
			mine->value = v;
		break;
	}
	case ToClient::Sound: {
		const std::string sound = r.Text(200);
		const math::FVector3 at = r.Vec();
		const float volume = r.F32();
		if (r.Ok())
			m_game->PlaySound(sound, at, volume);
		break;
	}
	case ToClient::Ambient: {
		const std::string sound = r.Text(200);
		const float volume = r.F32();
		const std::string channel = r.Text(100);
		const bool loop = r.Bool();
		const float in = r.F32(), out = r.F32();
		const bool music = r.Bool();
		if (r.Ok())
			m_game->PlayAmbient(sound, volume, channel, loop, in, out, music);
		break;
	}
	case ToClient::StopAmbient: {
		const std::string channel = r.Text(100);
		m_game->StopAmbient(channel, r.F32());
		break;
	}
	case ToClient::Particles: {
		const math::IVec3 at = r.Cell();
		const voxel::BlockId id = LocalBlock(r.U16());
		const int count = r.U16();
		const float speed = r.F32(), size = r.F32(), life = r.F32();
		if (r.Ok() && id != voxel::kAir)
			m_game->BlockParticles(at, id, std::min(count, 400), speed, size, life);
		break;
	}
	case ToClient::OpenUi: {
		const std::string kind = r.Text(40), json = r.Text();
		auto parsed = dataio::ParseJson(json);
		if (!r.Ok() || !parsed)
			break;
		const Value spec = ValueFromJson(parsed.Value());
		if (kind == "form")
			m_game->OpenForm(spec);
		else if (kind == "slots")
			m_game->OpenSlots(spec);
		else if (kind == "board")
			m_game->SetBoard(spec.Get("id").AsString(), spec.Get("spec"));
		else if (kind == "look")
			m_game->SetLook(float(spec.Get("yaw").AsNumber()), float(spec.Get("pitch").AsNumber()));
		else if (kind == "gauge")
			m_game->SetGauge(spec.Get("id").AsString(), spec.Get("spec"));
		else if (kind == "title")
			m_game->ShowTitle(spec);
		else if (kind == "inventory" && !m_game->InventoryOpen())
			m_game->ToggleInventory();
		break;
	}
	case ToClient::CloseUi:
		m_game->CloseForm(false);
		m_game->DismissSlots();
		break;
	case ToClient::Highlight: {
		const std::string id = r.Text(200);
		const math::FVector3 lo = r.Vec(), hi = r.Vec();
		const sdl3::Color color = ReadColor(r);
		if (!r.Ok())
			break;
		if (color.a == 0)
			m_game->ClearHighlight(id);
		else
			m_game->SetHighlight(id, lo, hi, color);
		break;
	}
	case ToClient::Swing: {
		const math::IVec3 root = r.Cell();
		const voxel::BlockId from = LocalBlock(r.U16());
		const uint8_t orient = r.U8();
		if (r.Ok() && from != voxel::kAir && m_game->World().IsLoaded(root.x, root.y, root.z))
			m_game->StartSwing(root, from, orient);
		break;
	}
	case ToClient::AvatarRef: {
		const uint64_t id = r.U64(), hash = r.U64();
		if (!r.Ok() || id == m_self)
			break;
		m_avatarOf[id] = hash;
		if (!m_avatars.contains(hash)) {
			m_avatars[hash] = nullptr;
			Writer w;
			w.U64(hash);
			m_link->Send(ToServer::AvatarNeed, w);
		}
		DressPuppet(id);
		break;
	}
	case ToClient::AvatarData: {
		const uint64_t hash = r.U64();
		const std::string code = r.Text(kMaxAppearance);
		if (const auto it = m_avatars.find(hash); r.Ok() && it != m_avatars.end())
			if (auto look = avatar::DecodeShareCode(code)) { // déjà contrôlée par le serveur, bornée ici aussi
				it->second = std::make_shared<const avatar::Appearance>(std::move(*look));
				for (const auto &[id, of] : m_avatarOf)
					if (of == hash)
						DressPuppet(id);
			}
		break;
	}
	case ToClient::Gesture: {
		const uint64_t id = r.U64();
		const int gesture = r.U8();
		if (gesture >= kEmoteExpression) {
			if (const auto it = m_game->Puppets().find(id); it != m_game->Puppets().end())
				Game::ApplyEmote(it->second.view, gesture);
			break;
		}
		if (const auto it = m_game->Puppets().find(id); it != m_game->Puppets().end() && gesture > 0 && gesture < int(voxel::AvatarGesture::Count)) {
			it->second.gesture = voxel::AvatarGesture(gesture);
			it->second.gestureTime = 0.f;
		} else if (it == m_game->Puppets().end() && id != m_self && gesture == 0) {
			break;
		}
		break;
	}
	case ToClient::PostEffect: {
		const std::string name = r.Text(60);
		m_game->SetPostEffect(name, r.F32());
		break;
	}
	case ToClient::Time: {
		const float t = r.F32();
		const bool cycle = r.Bool();
		const int length = r.I32();
		if (!r.Ok())
			break;
		m_game->SetTimeOfDay(t);
		m_game->WorldInfo().dayCycle = cycle;
		m_game->WorldInfo().dayLengthMinutes = parameters::world::kDayLength.Clamp(length);
		break;
	}
	case ToClient::Weather: {
		const uint8_t kind = r.U8();
		const float seconds = r.F32();
		if (!r.Ok())
			break;
		m_game->SetWeather(kind < uint8_t(WeatherKind::Count) ? WeatherKind(kind) : WeatherKind::Clear, seconds);
		if (!r.AtEnd()) { // absent des anciens serveurs
			const float date = r.F32(), pack = r.F32();
			if (r.Ok())
				m_game->SyncSeason(date, pack);
		}
		break;
	}
	case ToClient::Players: {
		m_players.clear();
		const uint32_t n = r.U32();
		for (uint32_t i = 0; i < n && r.Ok(); ++i) {
			std::string name = r.Text(60);
			const uint8_t role = r.U8();
			if (r.Ok() && role < kRoleCount) {
				if (name == m_request.name)
					m_request.role = Role(role);
				m_players.emplace_back(std::move(name), Role(role));
			}
		}
		break;
	}
	case ToClient::Ping:
		m_ping = r.F32();
		m_link->Send(ToServer::Pong);
		break;
	case ToClient::Commands: {
		m_commands.clear();
		const uint32_t n = r.U32();
		for (uint32_t i = 0; i < n && r.Ok(); ++i)
			m_commands.push_back(r.Text(100));
		break;
	}
	default: break;
	}
}

void Client::HandleWelcome(Reader &r) {
	m_serverName = r.Text(200);
	m_motd = r.Text(2000);
	const auto nonce = r.Bytes(64);
	const bool known = r.Bool();
	const auto accountSalt = r.Bytes(64);
	const bool roleLocked = r.Bool();
	const auto roleSalt = r.Bytes(64);
	const bool mustHave = r.Bool();
	if (!r.Ok())
		return Fail(i18n::Msg("net.error.unreadable_reply"));
	const std::string &password = m_request.accountPassword;
	const bool owner = !m_request.ownerToken.empty();
	if (known && password.empty() && !owner)
		return Fail(i18n::Msg("net.error.password_needed"));
	if (!known && mustHave && password.size() < 4 && !owner)
		return Fail(i18n::Msg("net.error.password_required"));
	if (roleLocked && m_request.rolePassword.empty() && !known && !owner)
		return Fail(i18n::Msg("net.error.role_password_needed", RoleText(m_request.role)));
	std::vector<uint8_t> proof, roleProof, salt, verifier;
	if (known && !password.empty())
		proof = PasswordProof(PasswordVerifier(password, accountSalt), nonce);
	else if (!known && !password.empty()) { // premier passage : le pseudo est protégé par ce mot de passe
		salt = RandomBytes(16);
		verifier = PasswordVerifier(password, salt);
	}
	if (owner) {
		const std::string &t = m_request.ownerToken;
		roleProof = PasswordProof(std::span(reinterpret_cast<const uint8_t *>(t.data()), t.size()), nonce);
	} else if (roleLocked && !m_request.rolePassword.empty())
		roleProof = PasswordProof(PasswordVerifier(m_request.rolePassword, roleSalt), nonce);
	Writer w;
	w.Bytes(proof).Bytes(roleProof).Bytes(salt).Bytes(verifier);
	m_link->Send(ToServer::Auth, w);
	m_request.accountPassword.clear(); // plus besoin : rien ne reste en mémoire
	m_request.rolePassword.clear();
	m_request.ownerToken.clear();
}

void Client::HandleAccepted(Reader &r) {
	m_self = r.U64();
	const uint8_t role = r.U8();
	m_position = r.Vec();
	m_yaw = r.F32();
	m_hotbar = r.U8();
	m_serverName = r.Text(200);
	m_world = {};
	m_world.name = m_serverName;
	m_world.seed = r.U64();
	m_world.generator = parameters::world::kGenerator.Clamp(r.I32());
	m_world.scriptGenerator = r.Text(200);
	m_world.relief = parameters::world::kRelief.Clamp(r.F32());
	m_world.terrain = r.Text();
	m_viewDistance = parameters::graphics::kViewDistance.Clamp(r.I32());
	m_world.startTime = parameters::world::kStartTime.Clamp(r.F32());
	m_world.dayCycle = r.Bool();
	m_world.dayLengthMinutes = parameters::world::kDayLength.Clamp(r.I32());
	m_world.difficulty = parameters::world::kDifficulty.Clamp(r.I32());
	m_world.cheats = r.Bool();
	m_world.creatures = false;
	m_world.gameMode = 0;
	auto names = [&](std::vector<std::string> &out, uint32_t max) {
		const uint32_t n = r.U32();
		for (uint32_t i = 0; i < n && i < max && r.Ok(); ++i)
			out.push_back(r.Text(200));
	};
	names(m_blockNames, 65536);
	names(m_itemNames, 65536);
	const uint32_t plugins = r.U32();
	for (uint32_t i = 0; i < plugins && i < 1000 && r.Ok(); ++i) {
		std::string id = r.Text(200);
		m_plugins.emplace_back(std::move(id), r.Text(200));
	}
	m_features = r.Text();
	if (!r.Ok() || role >= kRoleCount)
		return Fail(i18n::Msg("net.error.unreadable_reply"));
	m_request.role = Role(role);
	m_stage = Stage::Accepted;
}

void Client::HandleBlocks(Reader &r) {
	const uint32_t n = r.U32();
	for (uint32_t i = 0; i < n && r.Ok(); ++i) {
		const math::IVec3 p = r.Cell();
		const voxel::BlockId id = LocalBlock(r.U16());
		const uint8_t orient = r.U8();
		if (!r.Ok())
			return;
		if (m_game->World().IsLoaded(p.x, p.y, p.z)) {
			std::erase_if(m_pendingBlocks, [&](const PendingBlock &b) { return b.pos == p; });
			m_game->World().SetBlock(p.x, p.y, p.z, id, orient);
		} else if (m_pendingBlocks.size() < 20'000) {
			m_pendingBlocks.push_back({p, id, orient, m_now + 10.0});
		}
	}
}

void Client::HandleEntities(Reader &r) {
	const uint32_t n = r.U32();
	for (uint32_t i = 0; i < n && r.Ok(); ++i) {
		const uint64_t id = r.U64();
		const bool fresh = r.Bool(), player = r.Bool();
		std::string kind, skin, props, name, clip;
		uint8_t role = 0;
		bool appears = false, loop = false;
		float scale = 1.f;
		if (fresh) {
			appears = r.Bool();
			kind = r.Text(200);
			skin = r.Text(200);
			props = r.Text(1 << 16);
			clip = r.Text(100);
			loop = r.Bool();
			scale = r.F32();
			if (player) {
				name = r.Text(60);
				role = r.U8();
			}
		}
		const auto body = r.Bytes(1 << 16);
		if (!r.Ok())
			return;
		auto &puppets = m_game->Puppets();
		if (fresh)
		{
			const ecs::Entity e = m_game->EnsurePuppet(id, kind, skin, props, player, scale);
			m_game->PlayClip(e, clip, loop);
		}
		const auto it = puppets.find(id);
		if (it == puppets.end())
			continue;
		Game::Puppet &p = it->second;
		if (fresh && player) {
			p.name = name;
			p.role = role < kRoleCount ? Role(role) : Role::Visitor;
			DressPuppet(id);
		}
		Reader b(body);
		const math::FVector3 at = b.Vec();
		const float yaw = b.F32(), health = b.F32();
		auto *t = m_game->Ecs().Get<voxel::Transform>(p.entity);
		if (!t || !b.Ok())
			continue;
		if (appears || (at - t->position).LengthSq() > 64.f) { // apparition ou téléportation : sans glisser
			t->position = p.from = at;
			t->yaw = p.yawFrom = yaw;
		} else {
			p.from = t->position;
			p.yawFrom = t->yaw;
		}
		p.to = at;
		p.yawTo = yaw;
		p.time = 0.f;
		if (auto *h = m_game->Ecs().Get<voxel::Health>(p.entity)) {
			if (!fresh && health < h->current - 0.01f)
				m_game->MarkHurt(p.entity), p.view.hurtTime = 0.6f;
			h->max = std::max(h->max, health);
			h->current = health;
		}
		if (!player)
			continue;
		p.pitch = b.F32();
		p.state = voxel::AvatarState(std::min<int>(b.U8(), int(voxel::AvatarState::Count) - 1));
		p.swim = voxel::SwimStyle(std::min<int>(b.U8(), int(voxel::SwimStyle::Count) - 1));
		const uint8_t flags = b.U8();
		p.crouching = flags & 1;
		p.flipped = flags & 2;
		if ((flags & 4) && p.swing >= 1.f)
			p.swing = 0.f;
		p.held = LocalItem(b.U32());
		p.offhand = LocalItem(b.U32());
		for (ItemId &a : p.armor)
			a = LocalItem(b.U32());
	}
	const uint32_t gone = r.U32();
	for (uint32_t i = 0; i < gone && r.Ok(); ++i) {
		const uint64_t id = r.U64();
		if (const auto it = m_assemblies.find(id); it != m_assemblies.end()) {
			if (m_game->Ecs().IsAlive(it->second))
				m_game->World().DespawnEntity(it->second);
			m_assemblies.erase(it);
		} else {
			m_game->RemovePuppet(id);
		}
	}
	FollowRide();
}

/// Le véhicule peut arriver après l'état du joueur : retenté à chaque envoi.
void Client::FollowRide() {
	const auto it = m_vehicle ? m_game->Puppets().find(*m_vehicle) : m_game->Puppets().end();
	m_game->SetRiding(it == m_game->Puppets().end() ? std::nullopt : std::optional(Game::Riding{it->second.entity, m_vehicleSeat}));
}

void Client::HandleAssembly(Reader &r) {
	const uint64_t id = r.U64();
	const math::FVector3 at = r.Vec(), velocity = r.Vec();
	const bool full = r.Bool();
	if (full) {
		const bool carry = r.Bool();
		Clip clip;
		const math::IVec3 size = r.Cell();
		const uint32_t n = r.U32();
		if (!r.Ok() || size.x < 1 || size.y < 1 || size.z < 1 || size.x > 256 || size.y > 256 || size.z > 256 || uint64_t(size.x) * uint64_t(size.y) * uint64_t(size.z) != n || n > 16'384)
			return;
		clip.Resize(size);
		for (uint32_t i = 0; i < n; ++i) {
			const uint16_t cell = r.U16();
			clip.cells[i] = cell == kVoidBlock ? kVoidBlock : LocalBlock(cell);
			clip.orient[i] = r.U8();
		}
		if (!r.Ok())
			return;
		math::FVector3 from = at;
		if (const auto it = m_assemblies.find(id); it != m_assemblies.end()) {
			if (const auto *t = m_game->Ecs().Get<voxel::Transform>(it->second))
				from = t->position;
			m_game->World().DespawnEntity(it->second);
		}
		m_assemblies[id] = m_game->SpawnAssembly(clip, from, carry);
	}
	const auto it = m_assemblies.find(id);
	if (it == m_assemblies.end() || !r.Ok())
		return;
	auto *t = m_game->Ecs().Get<voxel::Transform>(it->second);
	auto *v = m_game->Ecs().Get<voxel::Velocity>(it->second);
	if (!t || !v)
		return;
	const math::FVector3 off = at - t->position;
	if (off.Length() > 1.5f || velocity.LengthSq() < 1e-6f)
		t->position = at;
	// En marche : la vitesse corrige l'écart en douceur, le passager suit sans à-coup.
	v->value = velocity.LengthSq() < 1e-6f ? math::FVector3{} : velocity + (off.Length() > 1.5f ? math::FVector3{} : off * 1.5f);
}

void Client::HandleState(Reader &r) {
	const int mode = r.U8();
	const uint8_t flags = r.U8();
	const float health = r.F32(), maxHealth = r.F32(), hunger = r.F32(), saturation = r.F32(), air = r.F32();
	const int xp = r.I32();
	const float death = r.F32();
	std::string cause = r.Text(500);
	const float gravity = r.F32();
	Game::MovementScale mv;
	mv.speed = r.F32();
	mv.jump = r.F32();
	mv.mining = r.F32();
	mv.gravity = r.F32();
	const float speed = r.F32();
	const math::IVec3 cell = r.Cell();
	const float progress = r.F32();
	Game::SeatState seat;
	seat.seated = r.Bool();
	seat.bed = r.Bool();
	seat.anchor = r.Vec();
	seat.lie = r.Vec();
	std::vector<Game::StatusEffect> fx(r.U8());
	for (Game::StatusEffect &e : fx) {
		e.id = r.Text(80);
		e.remaining = r.F32();
		e.level = r.U8();
	}
	if (!r.AtEnd()) { // absent des anciens serveurs
		m_vehicle = r.U64();
		if (!r.Bool())
			m_vehicle.reset();
		m_vehicleSeat = r.Vec();
	}
	if (!r.Ok())
		return;
	m_game->SetPlayerMode(mode);
	m_game->SetMayFly(flags & 1);
	m_game->SetGod(flags & 2);
	m_game->SetFrozen(flags & 4);
	m_game->SetVitals(health, maxHealth);
	m_game->SetHunger(hunger);
	m_game->SetSaturation(saturation);
	m_game->SetAir(air);
	m_game->SetXp(xp);
	m_game->SetDeath(death, std::move(cause));
	m_game->SetPlayerGravity(gravity);
	m_game->SetMovementScale(mv);
	m_game->SetSpeedScale(speed);
	m_game->SetMining(cell, progress);
	m_game->SetSeat(seat);
	FollowRide();
	m_game->SetEffects(std::move(fx));
}

// ── Objets ──────────────────────────────────────────────────────────────────
ItemId Client::LocalItem(uint32_t id) const {
	if (id == 0)
		return 0;
	if (id < kItemBase)
		return ItemId(LocalBlock(id));
	const size_t i = id - kItemBase;
	return i < m_items.size() ? m_items[i] : 0;
}

uint32_t Client::ServerItem(ItemId id) const {
	const auto it = m_toServer.find(id);
	return it == m_toServer.end() ? 0 : it->second;
}

ItemStack Client::ReadItem(Reader &r) const {
	ItemStack s;
	s.id = LocalItem(r.U32());
	s.count = r.U16();
	if (!s.id || s.count <= 0)
		s = {};
	return s;
}

void Client::WriteItem(Writer &w, const ItemStack &s) const {
	const uint32_t id = s.Empty() ? 0 : ServerItem(s.id);
	w.U32(id).U16(uint16_t(id ? std::clamp(s.count, 0, 65535) : 0));
}

void Client::SendInventory(const std::vector<ItemStack> *window) {
	if (!m_game || m_stage != Stage::Playing || m_inventoryRevision == 0)
		return;
	m_inventory = m_game->InventorySnapshot();
	m_cursor = m_game->Cursor();
	Writer w;
	w.U32(m_inventoryRevision);
	for (const ItemStack &s : m_inventory)
		WriteItem(w, s);
	WriteItem(w, m_cursor);
	w.Bool(window != nullptr);
	if (window) {
		w.U32(uint32_t(window->size()));
		for (const ItemStack &s : *window)
			WriteItem(w, s);
	}
	m_link->Send(ToServer::Inventory, w);
}

void Client::InventoryChanged() { SendInventory(nullptr); }

void Client::SlotsChanged(const Value &items) {
	std::vector<ItemStack> window;
	if (const List *list = items.AsList())
		for (const Value &it : *list)
			if (const List *l = it.AsList(); l && l->size() >= 3) {
				const size_t at = size_t(std::clamp((*l)[0].AsNumber(0), 0.0, 107.0));
				if (window.size() <= at)
					window.resize(at + 1);
				window[at] = {m_game->GetContent().FindItem((*l)[1].AsString()), int((*l)[2].AsNumber(0))};
			}
	SendInventory(&window);
}

void Client::SlotsClosed() {
	if (m_stage == Stage::Playing)
		m_link->Send(ToServer::SlotsClosed);
}

void Client::Craft(std::string_view recipe) {
	if (m_stage != Stage::Playing)
		return;
	Writer w;
	w.Text(recipe);
	m_link->Send(ToServer::Craft, w);
}

void Client::FormSubmit(std::string_view form, const Value &values) {
	if (m_stage != Stage::Playing)
		return;
	Writer w;
	w.Text(form).Text(dataio::WriteJson(ValueToJson(values), -1).CStr());
	m_link->Send(ToServer::FormSubmit, w);
}

void Client::FormClosed(std::string_view form) {
	if (m_stage != Stage::Playing)
		return;
	Writer w;
	w.Text(form);
	m_link->Send(ToServer::FormClose, w);
}

void Client::Command(std::string_view line) {
	if (m_stage != Stage::Playing)
		return;
	// Mots de passe : jamais envoyés en clair, seulement leur empreinte.
	std::string text(line.substr(0, 4000));
	if (const size_t at = PasswordAt(text); at != std::string::npos && at < text.size()) {
		const std::string password(StringView(std::string_view(text).substr(at)).Trim());
		if (password.size() < 4) {
			m_game->Log(i18n::Msg("net.error.password_short"));
			return;
		}
		const auto salt = RandomBytes(16);
		text = text.substr(0, at) + std::format("verifier:{}:{}", ToHex(salt), ToHex(PasswordVerifier(password, salt)));
	}
	Writer w;
	w.Text(text);
	m_link->Send(ToServer::Command, w);
}

void Client::SendAppearance(const avatar::Appearance &look) {
	if (m_stage != Stage::Playing)
		return;
	const std::string code = avatar::EncodeShareCode(look);
	if (code.size() > kMaxAppearance)
		return m_game->ReceiveSay(i18n::Msg("server.avatar.too_large"), sdl3::Color::FromName("orange").value_or(sdl3::Color{}));
	Writer w;
	w.Text(code);
	m_link->Send(ToServer::Appearance, w);
}

void Client::DressPuppet(uint64_t id) {
	const auto of = m_avatarOf.find(id);
	const auto it = m_game->Puppets().find(id);
	if (of == m_avatarOf.end() || it == m_game->Puppets().end())
		return;
	const auto look = m_avatars.find(of->second);
	if (look == m_avatars.end() || !look->second)
		return;
	it->second.view.look = look->second;
	m_game->Ecs().Add(it->second.entity, voxel::Skin{look->second->baseSkin});
}

void Client::DropItem(uint32_t item, int count) {
	if (m_stage != Stage::Playing)
		return;
	Writer w;
	w.U32(ServerItem(item)).U16(uint16_t(std::clamp(count, 0, 65535)));
	m_link->Send(ToServer::DropItem, w);
}

// ── Envoi ───────────────────────────────────────────────────────────────────
void Client::SendInput(double now) {
	if (m_stage != Stage::Playing || !m_game)
		return;
	const PlayerInput &in = m_game->Input();
	m_primary += in.primary && !m_prevPrimary;
	m_secondary += in.secondary && !m_prevSecondary;
	m_prevPrimary = in.primary;
	m_prevSecondary = in.secondary;
	if (in.gesture)
		m_gesture = in.gesture;
	m_swap = m_swap != in.swapHands;
	if (!m_requests.empty()) {
		const size_t n = std::min<size_t>(m_requests.size(), 512);
		Writer w;
		w.U32(uint32_t(n));
		for (size_t i = 0; i < n; ++i)
			w.Cell(m_requests[i]);
		m_requests.erase(m_requests.begin(), m_requests.begin() + ptrdiff_t(n));
		m_link->Send(ToServer::ChunkRequest, w);
	}
	if (now < m_nextInput)
		return;
	m_nextInput = now + kInputPeriod;
	const auto *t = m_game->Ecs().Get<voxel::Transform>(m_game->Player());
	const auto *v = m_game->Ecs().Get<voxel::Velocity>(m_game->Player());
	const auto *b = m_game->Ecs().Get<voxel::Body>(m_game->Player());
	if (!t || !v || !b)
		return;
	const auto inventory = m_game->InventorySnapshot();
	if (!m_swap && (!std::ranges::equal(inventory, m_inventory, SameStack) || !SameStack(m_game->Cursor(), m_cursor)))
		InventoryChanged();
	uint16_t flags = 0;
	const bool on[] = {b->onGround, m_game->Flying(), m_game->Crouching(), in.primary, in.secondary, in.use, in.jump, in.crouch, in.sprint, m_swap};
	for (size_t i = 0; i < std::size(on); ++i)
		flags = uint16_t(flags | (on[i] ? 1u << i : 0u));
	Writer w;
	w.U32(m_teleport).Vec(t->position).Vec(v->value).F32(std::remainder(m_game->Yaw(), math::TAU)).F32(m_game->Pitch()).U16(flags);
	w.U8(uint8_t(m_game->Hotbar())).U8(uint8_t(m_game->PlayerState())).U8(uint8_t(m_game->SwimStyle()));
	w.U8(uint8_t(std::min(m_primary, 3))).U8(uint8_t(std::min(m_secondary, 3))).F32(in.moveX).F32(in.moveZ).U8(uint8_t(m_gesture));
	m_link->Send(ToServer::Input, w);
	if (m_swap) { // l'échange des mains est refait par le serveur : pas un rangement
		m_inventory = m_game->InventorySnapshot();
		m_swap = false;
	}
	m_primary = m_secondary = m_gesture = 0;
}

// ── Réseau local ────────────────────────────────────────────────────────────
LanSearch::LanSearch() {
	if (auto net = sdl3::NetContext::Create())
		m_net = std::move(net.Value());
	if (auto s = sdl3::UdpSocket::Open(0, sdl3::UdpOptions{true, true}))
		m_socket.emplace(std::move(s.Value()));
}

void LanSearch::Update(double now) {
	if (!m_socket)
		return;
	if (now >= m_next) {
		m_next = now + 2.0;
		(void)m_socket->Broadcast(kDiscoveryPort, kBeaconQuery.data(), int(kBeaconQuery.size()));
	}
	for (int i = 0; i < 32; ++i) {
		auto d = m_socket->Receive();
		if (!d.IsSome())
			break;
		auto b = DecodeBeacon(d.Value().data);
		if (!b)
			continue;
		b->address = std::string(d.Value().senderAddr);
		if (const size_t dot = b->address.rfind(':'); b->address.starts_with("::ffff:") && dot != std::string::npos)
			b->address = b->address.substr(dot + 1); // IPv4 écrite façon IPv6
		const auto same = std::ranges::find_if(m_found, [&](const ServerBeacon &o) { return o.port == b->port && (o.address == b->address || o.name == b->name); });
		if (same == m_found.end()) {
			m_found.push_back(*b);
			m_seen.push_back(now);
			++m_revision;
			continue;
		}
		const size_t at = size_t(same - m_found.begin());
		m_seen[at] = now;
		if (same->players != b->players || same->name != b->name || same->motd != b->motd || same->maxPlayers != b->maxPlayers)
			++m_revision;
		b->address = same->address; // plusieurs cartes réseau : une seule ligne
		*same = *b;
	}
	for (size_t i = m_found.size(); i-- > 0;)
		if (now - m_seen[i] > 7.0) {
			m_found.erase(m_found.begin() + ptrdiff_t(i));
			m_seen.erase(m_seen.begin() + ptrdiff_t(i));
			++m_revision;
		}
}

// ── Liste des serveurs du joueur ────────────────────────────────────────────
std::vector<SavedServer> LoadServers(const std::filesystem::path &file) {
	std::vector<SavedServer> out;
	auto r = dataio::LoadJsonFile(file.string());
	if (!r)
		return out;
	for (const dataio::NodePtr &j : (*r.Value())["servers"]->AsArray()) {
		SavedServer s;
		s.label = std::string((*j)["label"]->AsString());
		s.host = std::string((*j)["host"]->AsString());
		s.name = std::string((*j)["name"]->AsString());
		s.port = uint16_t(std::clamp<int64_t>((*j)["port"]->AsInt(kDefaultPort), parameters::server::kPort.min, parameters::server::kPort.max));
		s.role = ParseRole((*j)["role"]->AsString("survival")).value_or(Role::Survival);
		if (!s.host.empty())
			out.push_back(std::move(s));
	}
	return out;
}

bool SaveServers(const std::filesystem::path &file, const std::vector<SavedServer> &list) {
	using N = dataio::Node;
	dataio::NodePtr o = N::MakeObject(), a = N::MakeArray();
	for (const SavedServer &s : list) {
		dataio::NodePtr j = N::MakeObject();
		j->Set("label", N::MakeString(s.label));
		j->Set("host", N::MakeString(s.host));
		j->Set("name", N::MakeString(s.name));
		j->Set("port", N::MakeInt(s.port));
		j->Set("role", N::MakeString(RoleId(s.role)));
		a->Push(std::move(j));
	}
	o->Set("servers", std::move(a));
	std::error_code ec;
	std::filesystem::create_directories(file.parent_path(), ec);
	return dataio::SaveJsonFile(file.string(), o);
}

bool ParseAddress(std::string_view text, std::string &host, uint16_t &port) {
	while (!text.empty() && text.front() == ' ')
		text.remove_prefix(1);
	while (!text.empty() && text.back() == ' ')
		text.remove_suffix(1);
	port = kDefaultPort;
	std::string_view number;
	if (text.starts_with('[')) { // [IPv6]:port
		const size_t end = text.find(']');
		if (end == std::string_view::npos)
			return false;
		host = std::string(text.substr(1, end - 1));
		if (text.size() > end + 1) {
			if (text[end + 1] != ':')
				return false;
			number = text.substr(end + 2);
		}
	} else if (const size_t colon = text.find(':'); colon != std::string_view::npos && text.find(':', colon + 1) == std::string_view::npos) {
		host = std::string(text.substr(0, colon));
		number = text.substr(colon + 1);
		if (number.empty())
			return false;
	} else {
		host = std::string(text);
	}
	if (!number.empty()) {
		unsigned v = 0;
		const auto [end, ec] = std::from_chars(number.data(), number.data() + number.size(), v);
		if (ec != std::errc{} || end != number.data() + number.size() || v == 0 || v > 65535)
			return false;
		port = uint16_t(v);
	}
	return !host.empty() && host.size() < 256 && host.find(' ') == std::string::npos;
}

} // namespace voxelia::net
