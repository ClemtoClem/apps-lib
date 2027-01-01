// Définitions de net/snapshot.cpp
#include "net/snapshot.hpp"

#include <algorithm>
#include <cmath>

#include "protocol_bytes.hpp"

namespace net {

namespace {

void WriteVec3(WriteBytes &w, const math::FVector3 &v) { w.F32(v.x).F32(v.y).F32(v.z); }

bool ReadVec3(ReadBytes &r, math::FVector3 &v) {
	const auto x = r.F32();
	const auto y = r.F32();
	const auto z = r.F32();
	if (!x || !y || !z)
		return false;
	if (!std::isfinite(*x) || !std::isfinite(*y) || !std::isfinite(*z))
		return false;
	v = {*x, *y, *z};
	return true;
}

void WritePlayerState(WriteBytes &w, const PlayerState &p) {
	w.U16(p.id).Text(p.name).U32(p.lastInputSequence);
	WriteVec3(w, p.position);
	w.F32(p.yaw).F32(p.pitch).F32(p.health).F32(p.stamina).U16(p.heldItem).U32(p.carriedValue).U32(p.collectedValue).U8(p.flags).F32(p.voiceDb).U8(p.slot);
	for (const uint16_t item : p.pockets)
		w.U16(item);
	w.U16(p.hand);
}

bool ReadPlayerState(ReadBytes &r, PlayerState &p) {
	auto id = r.U16();
	auto name = r.Text();
	auto seq = r.U32();
	if (!id || !name || !seq)
		return false;
	if (name->size() > kMaxNameLength)
		return false;
	p = {};
	p.id = *id;
	p.name = *name;
	p.lastInputSequence = *seq;
	if (!ReadVec3(r, p.position))
		return false;
	auto yaw = r.F32();
	auto pitch = r.F32();
	auto health = r.F32();
	auto stamina = r.F32();
	auto held = r.U16();
	auto carried = r.U32();
	auto collected = r.U32();
	auto flags = r.U8();
	auto voice = r.F32();
	auto slot = r.U8();
	if (!yaw || !pitch || !health || !stamina || !held || !carried || !collected || !flags || !voice || !slot || *slot >= kPockets)
		return false;
	for (uint16_t &item : p.pockets) {
		const auto id_ = r.U16();
		if (!id_)
			return false;
		item = *id_;
	}
	auto hand = r.U16();
	if (!hand)
		return false;
	p.hand = *hand;
	p.slot = *slot;
	p.yaw = *yaw;
	p.pitch = *pitch;
	p.health = *health;
	p.stamina = *stamina;
	p.heldItem = *held;
	p.carriedValue = *carried;
	p.collectedValue = *collected;
	p.flags = *flags;
	p.voiceDb = *voice;
	return true;
}

void WriteItemState(WriteBytes &w, const ItemState &i) {
	w.U16(i.id).U8(i.kind);
	WriteVec3(w, i.position);
	WriteVec3(w, i.velocity);
	w.F32(i.yaw).U16(i.integrity).U32(i.value).U8(i.state).U16(i.heldBy).U16(i.weightGrams);
	w.F32(i.rotation.x).F32(i.rotation.y).F32(i.rotation.z).F32(i.rotation.w).U8(i.flags).U16(uint16_t(i.socketProp + 1)).U8(i.chestOpen);
}

bool ReadItemState(ReadBytes &r, ItemState &i) {
	auto id = r.U16();
	auto kind = r.U8();
	if (!id || !kind)
		return false;
	i = {};
	i.id = *id;
	i.kind = *kind;
	if (!ReadVec3(r, i.position) || !ReadVec3(r, i.velocity))
		return false;
	auto yaw = r.F32();
	auto integrity = r.U16();
	auto value = r.U32();
	auto state = r.U8();
	auto heldBy = r.U16();
	auto weight = r.U16();
	auto qx = r.F32(), qy = r.F32(), qz = r.F32(), qw = r.F32();
	auto flags = r.U8();
	auto socket = r.U16();
	auto chest = r.U8();
	if (!yaw || !integrity || !value || !state || !heldBy || !weight || !qx || !qy || !qz || !qw || !flags || !socket || !chest)
		return false;
	if (!std::isfinite(*qx) || !std::isfinite(*qy) || !std::isfinite(*qz) || !std::isfinite(*qw))
		return false;
	i.yaw = *yaw;
	i.integrity = *integrity;
	i.value = *value;
	i.state = *state;
	i.heldBy = *heldBy;
	i.weightGrams = *weight;
	i.rotation = math::FQuaternion{*qx, *qy, *qz, *qw}.Normalized();
	i.flags = *flags;
	i.socketProp = int16_t(int(*socket) - 1);
	i.chestOpen = *chest;
	return true;
}

void WriteEnemyState(WriteBytes &w, const EnemyState &e) {
	w.U16(e.id).U8(e.kind);
	WriteVec3(w, e.position);
	WriteVec3(w, e.investigateTarget);
	w.F32(e.yaw).U8(e.state).U8(e.targetPlayer).F32(e.health).F32(e.alert).F32(e.lastHeardDb);
}

bool ReadEnemyState(ReadBytes &r, EnemyState &e) {
	auto id = r.U16();
	auto kind = r.U8();
	if (!id || !kind)
		return false;
	e = {};
	e.id = *id;
	e.kind = *kind;
	if (!ReadVec3(r, e.position) || !ReadVec3(r, e.investigateTarget))
		return false;
	auto yaw = r.F32();
	auto state = r.U8();
	auto target = r.U8();
	auto health = r.F32();
	auto alert = r.F32();
	auto heard = r.F32();
	if (!yaw || !state || !target || !health || !alert || !heard)
		return false;
	e.yaw = *yaw;
	e.state = *state;
	e.targetPlayer = *target;
	e.health = *health;
	e.alert = *alert;
	e.lastHeardDb = *heard;
	return true;
}

void WriteObjectState(WriteBytes &w, const ObjectState &o) { w.U16(o.id).U8(o.state).U8(o.progress); }

bool ReadObjectState(ReadBytes &r, ObjectState &o) {
	auto id = r.U16();
	auto state = r.U8();
	auto progress = r.U8();
	if (!id || !state || !progress)
		return false;
	o = {*id, *state, *progress};
	return true;
}

void WriteFixtureState(WriteBytes &w, const FixtureState &f) {
	w.U16(f.id);
	WriteVec3(w, f.position);
	w.U8(f.turn).U8(f.state).U16(f.holder);
}

bool ReadFixtureState(ReadBytes &r, FixtureState &f) {
	auto id = r.U16();
	f = {};
	if (!id || !ReadVec3(r, f.position))
		return false;
	auto turn = r.U8();
	auto state = r.U8();
	auto holder = r.U16();
	if (!turn || !state || !holder)
		return false;
	f.id = *id;
	f.turn = *turn;
	f.state = *state;
	f.holder = *holder;
	return true;
}

void WriteEvent(WriteBytes &w, const WorldEvent &e) {
	w.U32(e.serial).U8(e.type).U8(e.kind).U8(e.detail).U8(e.surface).U16(e.player).U16(e.subject);
	WriteVec3(w, e.position);
	w.F32(e.intensity).F32(e.value);
}

bool ReadEvent(ReadBytes &r, WorldEvent &e) {
	auto serial = r.U32();
	auto type = r.U8();
	auto kind = r.U8();
	auto detail = r.U8();
	auto surface = r.U8();
	auto player = r.U16();
	auto subject = r.U16();
	e = {};
	if (!serial || !type || !kind || !detail || !surface || !player || !subject || !ReadVec3(r, e.position))
		return false;
	auto intensity = r.F32();
	auto value = r.F32();
	if (!intensity || !value || !std::isfinite(*intensity) || !std::isfinite(*value))
		return false;
	e.serial = *serial;
	e.type = *type;
	e.kind = *kind;
	e.detail = *detail;
	e.surface = *surface;
	e.player = *player;
	e.subject = *subject;
	e.intensity = *intensity;
	e.value = *value;
	return true;
}

void WriteTally(WriteBytes &w, const PlayerTally &p) {
	w.U16(p.id).Text(p.name).U32(p.collectedValue).U32(p.brokenValue).U16(p.items).U16(p.noises).U16(p.downs).U16(p.revives).F32(p.distance).U8(p.alive ? 1 : 0);
}

bool ReadTally(ReadBytes &r, PlayerTally &p) {
	auto id = r.U16();
	auto name = r.Text();
	auto collected = r.U32();
	auto broken = r.U32();
	auto items = r.U16();
	auto noises = r.U16();
	auto downs = r.U16();
	auto revives = r.U16();
	auto distance = r.F32();
	auto alive = r.U8();
	if (!id || !name || name->size() > kMaxNameLength || !collected || !broken || !items || !noises || !downs || !revives || !distance || !alive)
		return false;
	p = {*id, *name, *collected, *broken, *items, *noises, *downs, *revives, *distance, *alive != 0};
	return true;
}

/// Liste précédée de sa longueur, bornée à l'écriture comme à la lecture.
template <typename T, typename Fn> void WriteList(WriteBytes &w, const std::vector<T> &list, size_t limit, Fn write) {
	const size_t n = std::min(list.size(), limit);
	w.U16(uint16_t(n));
	for (size_t i = 0; i < n; ++i)
		write(w, list[i]);
}

template <typename T, typename Fn> bool ReadList(ReadBytes &r, std::vector<T> &list, size_t limit, Fn read) {
	const auto n = r.U16();
	if (!n || *n > limit)
		return false;
	list.resize(*n);
	return std::all_of(list.begin(), list.end(), [&](T &v) { return read(r, v); });
}

void WriteMission(WriteBytes &w, const MissionState &m) {
	w.U8(m.phase).U8(m.map).U8(m.mapSize).U8(m.difficulty).U32(m.seed).U32(m.quota).U32(m.collected).U32(m.extractedItems).U32(m.brokenItems).U32(m.brokenValue).U32(m.noiseEvents).F32(m.elapsedSeconds).F32(m.timeLimitSeconds).F32(m.extractionDistance).U32(m.cartValue).F32(m.evacuation).F32(m.tension);
	w.U8(m.rounds).U8(m.round).U8(m.campaignLevel).U8(m.lunarPhase).U8(m.radar).U8(m.explored).U32(m.totalObjects).U32(m.requiredObjects).U32(m.roundTarget).U32(m.roundValueTarget);
	const size_t custom = std::min<size_t>(m.custom.size(), 255);
	w.U8(uint8_t(custom));
	for (size_t i = 0; i < custom; ++i)
		w.U8(m.custom[i]);
}

bool ReadMission(ReadBytes &r, MissionState &m) {
	auto phase = r.U8();
	auto map = r.U8();
	auto mapSize = r.U8();
	auto difficulty = r.U8();
	auto seed = r.U32();
	auto quota = r.U32();
	auto collected = r.U32();
	auto extracted = r.U32();
	auto broken = r.U32();
	auto brokenValue = r.U32();
	auto noise = r.U32();
	auto elapsed = r.F32();
	auto limit = r.F32();
	auto extraction = r.F32();
	auto cart = r.U32();
	auto evacuation = r.F32();
	auto tension = r.F32();
	auto rounds = r.U8();
	auto round = r.U8();
	auto campaign = r.U8();
	auto lunar = r.U8();
	auto radar = r.U8();
	auto explored = r.U8();
	auto totalObjects = r.U32();
	auto requiredObjects = r.U32();
	auto roundTarget = r.U32();
	auto roundValueTarget = r.U32();
	if (!map || !mapSize || *mapSize >= 3 || !difficulty || !evacuation || !tension || !phase || !seed || !quota || !collected || !extracted || !broken || !brokenValue || !noise || !elapsed || !limit || !extraction || !cart ||
		!rounds || !round || !campaign || !lunar || !radar || !explored || !totalObjects || !requiredObjects || !roundTarget || !roundValueTarget)
		return false;
	m = {};
	m.phase = *phase;
	m.map = *map;
	m.mapSize = *mapSize;
	m.difficulty = *difficulty;
	m.evacuation = *evacuation;
	m.tension = *tension;
	const auto custom = r.U8();
	if (!custom)
		return false;
	m.custom.reserve(*custom);
	for (size_t i = 0; i < *custom; ++i) {
		const auto byte = r.U8();
		if (!byte)
			return false;
		m.custom.push_back(*byte);
	}
	m.seed = *seed;
	m.quota = *quota;
	m.collected = *collected;
	m.extractedItems = *extracted;
	m.brokenItems = *broken;
	m.brokenValue = *brokenValue;
	m.noiseEvents = *noise;
	m.elapsedSeconds = *elapsed;
	m.timeLimitSeconds = *limit;
	m.extractionDistance = *extraction;
	m.cartValue = *cart;
	m.rounds = *rounds;
	m.round = *round;
	m.campaignLevel = *campaign;
	m.lunarPhase = *lunar;
	m.radar = *radar;
	m.explored = *explored;
	m.totalObjects = *totalObjects;
	m.requiredObjects = *requiredObjects;
	m.roundTarget = *roundTarget;
	m.roundValueTarget = *roundValueTarget;
	return true;
}

} // namespace

std::vector<uint8_t> EncodePlayerInput(const PlayerInput &input) {
	WriteBytes w;
	w.U16(input.playerId).U32(input.sequence).F32(input.moveRight).F32(input.moveForward).F32(input.yaw).F32(input.pitch).U16(input.flags).U8(input.slot);
	return std::move(w.Data());
}

Option<PlayerInput> DecodePlayerInput(std::span<const uint8_t> bytes) {
	ReadBytes r(bytes);
	PlayerInput in;
	auto id = r.U16();
	auto seq = r.U32();
	auto mx = r.F32();
	auto mz = r.F32();
	auto yaw = r.F32();
	auto pitch = r.F32();
	auto flags = r.U16();
	auto slot = r.U8();
	if (!id || !seq || !mx || !mz || !yaw || !pitch || !flags || !slot || *slot >= kPockets)
		return NONE;
	if (!std::isfinite(*mx) || !std::isfinite(*mz) || !std::isfinite(*yaw) || !std::isfinite(*pitch))
		return NONE;
	in.playerId = *id;
	in.sequence = *seq;
	in.moveRight = std::clamp(*mx, -1.f, 1.f);
	in.moveForward = std::clamp(*mz, -1.f, 1.f);
	in.yaw = *yaw;
	in.pitch = std::clamp(*pitch, -1.5f, 1.5f);
	in.flags = *flags;
	in.slot = *slot;
	return Some(in);
}

std::vector<uint8_t> EncodeMissionState(const MissionState &mission) {
	WriteBytes w;
	WriteMission(w, mission);
	return std::move(w.Data());
}

Option<MissionState> DecodeMissionState(std::span<const uint8_t> bytes) {
	ReadBytes r(bytes);
	MissionState m;
	if (!ReadMission(r, m))
		return NONE;
	return Some(m);
}

std::vector<uint8_t> EncodeSnapshot(const GameSnapshot &snapshot) {
	WriteBytes w;
	w.U32(snapshot.sequence).U64(snapshot.timeMs);
	WriteMission(w, snapshot.mission);
	WriteList(w, snapshot.players, kMaxPlayersInSnapshot, WritePlayerState);
	WriteList(w, snapshot.items, kMaxItemsInSnapshot, WriteItemState);
	WriteList(w, snapshot.enemies, kMaxEnemiesInSnapshot, WriteEnemyState);
	WriteList(w, snapshot.objects, kMaxObjectsInSnapshot, WriteObjectState);
	WriteList(w, snapshot.fixtures, kMaxFixturesInSnapshot, WriteFixtureState);
	WriteList(w, snapshot.events, kMaxEventsInSnapshot, WriteEvent);
	return std::move(w.Data());
}

Option<GameSnapshot> DecodeSnapshot(std::span<const uint8_t> bytes) {
	ReadBytes r(bytes);
	auto sequence = r.U32();
	auto time = r.U64();
	if (!sequence || !time)
		return NONE;
	GameSnapshot snap;
	snap.sequence = *sequence;
	snap.timeMs = *time;
	if (!ReadMission(r, snap.mission))
		return NONE;
	if (!ReadList(r, snap.players, kMaxPlayersInSnapshot, ReadPlayerState) || !ReadList(r, snap.items, kMaxItemsInSnapshot, ReadItemState) ||
		!ReadList(r, snap.enemies, kMaxEnemiesInSnapshot, ReadEnemyState) || !ReadList(r, snap.objects, kMaxObjectsInSnapshot, ReadObjectState) ||
		!ReadList(r, snap.fixtures, kMaxFixturesInSnapshot, ReadFixtureState) || !ReadList(r, snap.events, kMaxEventsInSnapshot, ReadEvent))
		return NONE;
	return Some(std::move(snap));
}

std::vector<uint8_t> EncodeMissionResult(const MissionResult &result) {
	WriteBytes w;
	w.U8(result.success).U32(result.quota).U32(result.collected).U32(result.extractedItems).U32(result.brokenItems).U32(result.noiseEvents).F32(result.elapsedSeconds);
	WriteList(w, result.players, kMaxPlayersInSnapshot, WriteTally);
	return std::move(w.Data());
}

Option<MissionResult> DecodeMissionResult(std::span<const uint8_t> bytes) {
	ReadBytes r(bytes);
	MissionResult out;
	auto success = r.U8();
	auto quota = r.U32();
	auto collected = r.U32();
	auto extracted = r.U32();
	auto broken = r.U32();
	auto noise = r.U32();
	auto elapsed = r.F32();
	if (!success || !quota || !collected || !extracted || !broken || !noise || !elapsed)
		return NONE;
	out.success = *success;
	out.quota = *quota;
	out.collected = *collected;
	out.extractedItems = *extracted;
	out.brokenItems = *broken;
	out.noiseEvents = *noise;
	out.elapsedSeconds = *elapsed;
	if (!ReadList(r, out.players, kMaxPlayersInSnapshot, ReadTally))
		return NONE;
	return Some(std::move(out));
}

} // namespace net
