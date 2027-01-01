// Définitions de mute/core/save.hpp
#include "mute/core/save.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <vector>

namespace mute {

namespace {

constexpr char kMagic[8] = {'M', 'U', 'T', 'E', 'S', 'A', 'V', 'E'};
constexpr uint32_t kSnapshotLimit = 32u * 1024u * 1024u;
constexpr uint16_t kCustomLimit = 255;

void PutU8(std::vector<uint8_t> &b, uint8_t v) { b.push_back(v); }
void PutU16(std::vector<uint8_t> &b, uint16_t v) {
	b.push_back(uint8_t(v & 0xffu));
	b.push_back(uint8_t((v >> 8) & 0xffu));
}
void PutU32(std::vector<uint8_t> &b, uint32_t v) {
	for (int i = 0; i < 4; ++i)
		b.push_back(uint8_t((v >> (8 * i)) & 0xffu));
}
void PutF32(std::vector<uint8_t> &b, float f) {
	uint32_t v = 0;
	std::memcpy(&v, &f, sizeof v);
	PutU32(b, v);
}

struct Reader {
	const std::vector<uint8_t> &data;
	size_t at = 0;
	[[nodiscard]] bool Has(size_t n) const noexcept { return at + n <= data.size(); }
	bool U8(uint8_t &v) {
		if (!Has(1))
			return false;
		v = data[at++];
		return true;
	}
	bool U16(uint16_t &v) {
		if (!Has(2))
			return false;
		v = uint16_t(data[at] | (uint16_t(data[at + 1]) << 8));
		at += 2;
		return true;
	}
	bool U32(uint32_t &v) {
		if (!Has(4))
			return false;
		v = 0;
		for (int i = 0; i < 4; ++i)
			v |= uint32_t(data[at + size_t(i)]) << (8 * i);
		at += 4;
		return true;
	}
	bool F32(float &f) {
		uint32_t v = 0;
		if (!U32(v))
			return false;
		std::memcpy(&f, &v, sizeof f);
		return true;
	}
	bool Bytes(size_t n, std::vector<uint8_t> &out) {
		if (!Has(n))
			return false;
		out.assign(data.begin() + std::ptrdiff_t(at), data.begin() + std::ptrdiff_t(at + n));
		at += n;
		return true;
	}
};

} // namespace

std::filesystem::path DefaultSavePath() { return Settings::Folder() / "savegame.mute"; }
bool SaveExists(const std::string &path) {
	std::error_code ec;
	return std::filesystem::exists(path, ec);
}

bool SaveMission(const MissionSimulation &sim, const std::string &path, bool serverSession) {
	const net::MissionState &m = sim.Mission();
	const MissionSetup setup = sim.Setup();
	const net::GameSnapshot snapshot = sim.MakeSnapshot(0, 0);
	const std::vector<uint8_t> snap = net::EncodeSnapshot(snapshot);
	if (snap.size() > kSnapshotLimit)
		return false;
	const std::vector<uint8_t> custom = PackMode(setup.custom);
	std::vector<uint8_t> bytes;
	bytes.insert(bytes.end(), kMagic, kMagic + 8);
	PutU32(bytes, kSaveVersion);
	PutU8(bytes, serverSession || sim.Mode() != GameMode::Solo ? 1 : 0);
	PutU8(bytes, uint8_t(setup.map));
	PutU8(bytes, uint8_t(setup.mapSize));
	PutU8(bytes, uint8_t(setup.difficulty));
	PutU32(bytes, setup.seed);
	PutU32(bytes, setup.quota);
	PutF32(bytes, setup.timeLimit);
	PutU8(bytes, setup.rounds);
	PutU8(bytes, setup.campaignLevel);
	PutU16(bytes, uint16_t(std::min<size_t>(custom.size(), kCustomLimit)));
	bytes.insert(bytes.end(), custom.begin(), custom.begin() + std::ptrdiff_t(std::min<size_t>(custom.size(), kCustomLimit)));
	PutU8(bytes, m.phase);
	PutU8(bytes, m.round);
	PutU8(bytes, m.rounds);
	PutU8(bytes, m.radar);
	PutU8(bytes, m.lunarPhase);
	PutU8(bytes, m.campaignLevel);
	PutU32(bytes, m.totalObjects);
	PutU32(bytes, m.requiredObjects);
	PutU32(bytes, m.roundTarget);
	PutU32(bytes, m.roundValueTarget);
	PutU32(bytes, m.quota);
	PutU32(bytes, m.collected);
	PutU32(bytes, m.extractedItems);
	PutF32(bytes, m.elapsedSeconds);
	PutF32(bytes, m.timeLimitSeconds);
	PutU16(bytes, uint16_t(std::min<size_t>(snapshot.players.size(), 0xffffu)));
	PutU32(bytes, uint32_t(snap.size()));
	bytes.insert(bytes.end(), snap.begin(), snap.end());
	const std::filesystem::path p(path);
	std::error_code ec;
	if (p.has_parent_path())
		std::filesystem::create_directories(p.parent_path(), ec);
	std::ofstream out(p, std::ios::binary | std::ios::trunc);
	if (!out)
		return false;
	out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
	return bool(out);
}

bool ReadSave(const std::string &path, SavedGameData &out) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return false;
	std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	if (bytes.size() < 12 || std::memcmp(bytes.data(), kMagic, 8) != 0)
		return false;
	Reader r{bytes, 8};
	uint32_t version = 0;
	if (!r.U32(version) || version != kSaveVersion)
		return false;
	uint8_t flags = 0, map = 0, size = 0, diff = 0, rounds = 0, campaign = 0;
	uint32_t seed = 0, quota = 0;
	float timeLimit = 0.f;
	if (!r.U8(flags) || !r.U8(map) || !r.U8(size) || !r.U8(diff) || !r.U32(seed) || !r.U32(quota) || !r.F32(timeLimit) || !r.U8(rounds) || !r.U8(campaign))
		return false;
	if (map >= uint8_t(MapId::Count) || size >= uint8_t(MapSize::Count) || diff >= uint8_t(Difficulty::Count))
		return false;
	uint16_t customLen = 0;
	if (!r.U16(customLen) || customLen > kCustomLimit)
		return false;
	std::vector<uint8_t> custom;
	if (!r.Bytes(customLen, custom))
		return false;
	out = {};
	SavedGameInfo &info = out.info;
	info.version = version;
	info.multiplayer = (flags & 1) != 0;
	info.setup.map = MapId(map);
	info.setup.mapSize = MapSize(size);
	info.setup.difficulty = Difficulty(diff);
	info.setup.seed = seed;
	info.setup.quota = quota;
	info.setup.timeLimit = timeLimit;
	info.setup.rounds = rounds;
	info.setup.campaignLevel = campaign;
	if (!custom.empty())
		info.setup.custom = UnpackMode(custom).value_or(CustomMode{});
	uint8_t phase = 0, round = 0, radar = 0, lunar = 0, missionCampaign = 0;
	uint32_t totalObjects = 0, requiredObjects = 0, roundTarget = 0, roundValueTarget = 0, collected = 0, extracted = 0;
	uint16_t players = 0;
	float elapsed = 0.f;
	uint32_t missionQuota = 0;
	if (!r.U8(phase) || !r.U8(round) || !r.U8(info.rounds) || !r.U8(radar) || !r.U8(lunar) || !r.U8(missionCampaign) || !r.U32(totalObjects) || !r.U32(requiredObjects) ||
		!r.U32(roundTarget) || !r.U32(roundValueTarget) || !r.U32(missionQuota) || !r.U32(collected) || !r.U32(extracted) || !r.F32(elapsed) || !r.F32(info.timeLimitSeconds) || !r.U16(players))
		return false;
	uint32_t snapLen = 0;
	if (!r.U32(snapLen) || snapLen > kSnapshotLimit || !r.Has(snapLen))
		return false;
	std::vector<uint8_t> snap;
	if (!r.Bytes(snapLen, snap))
		return false;
	auto decoded = net::DecodeSnapshot(snap);
	if (!decoded)
		return false;
	out.snapshot = std::move(*decoded);
	info.phase = phase;
	info.round = round;
	info.radar = radar;
	info.lunarPhase = lunar;
	info.totalObjects = totalObjects;
	info.requiredObjects = requiredObjects;
	info.roundTarget = roundTarget;
	info.roundValueTarget = roundValueTarget;
	info.quota = missionQuota;
	info.collected = collected;
	info.extractedItems = extracted;
	info.elapsedSeconds = elapsed;
	info.playerCount = players;
	// Les champs de l'instantané font foi pour la cohérence de la reprise.
	if (out.snapshot.mission.rounds != 0)
		info.setup.rounds = out.snapshot.mission.rounds;
	info.setup.campaignLevel = out.snapshot.mission.campaignLevel;
	return true;
}

bool LoadMission(MissionSimulation &sim, const std::string &path, GameMode mode, uint16_t localPlayer) {
	SavedGameData data;
	if (!ReadSave(path, data))
		return false;
	MissionSetup setup = data.info.setup;
	sim.Reset(setup, mode);
	for (const net::PlayerState &p : data.snapshot.players)
		if (!sim.HasPlayer(p.id))
			(void)sim.AddPlayer(p.id, p.name);
	if (data.snapshot.mission.phase == net::kPhaseDeployed || data.snapshot.mission.phase == net::kPhaseExtraction) {
		sim.BeginMission();
		sim.RestoreSnapshot(data.snapshot, localPlayer);
		return true;
	}
	int dummy = 0;
	(void)dummy;
	return true;
}

} // namespace mute
