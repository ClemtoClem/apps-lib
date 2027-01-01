// Définitions de mute/core/types.cpp
#include "mute/core/types.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>

#include <dataio/json.hpp>
#include <i18n/i18n.hpp>

namespace mute {

namespace fs = std::filesystem;

namespace {

constexpr std::array<const char *, size_t(MapId::Count)> kMaps = {"facility", "mall", "apartments", "offices", "museum", "power_plant", "research", "water_works", "haunted_house", "castle", "farm", "university", "crypt", "asylum"};
constexpr std::array<const char *, size_t(MapSize::Count)> kSizes = {"small", "medium", "large"};
constexpr std::array<const char *, size_t(Difficulty::Count)> kDifficulties = {"calm", "standard", "hard", "nightmare", "custom"};

template <typename E, size_t N> E FromName(const std::array<const char *, N> &names, std::string_view name, E fallback) noexcept {
	for (size_t i = 0; i < N; ++i)
		if (name == names[i])
			return E(i);
	return fallback;
}

} // namespace

const char *MapName(MapId map) noexcept { return kMaps[std::min(size_t(map), kMaps.size() - 1)]; }
MapId MapFromName(std::string_view name, MapId fallback) noexcept { return FromName(kMaps, name, fallback); }
const char *MapSizeName(MapSize size) noexcept { return kSizes[std::min(size_t(size), kSizes.size() - 1)]; }
MapSize MapSizeFromName(std::string_view name, MapSize fallback) noexcept { return FromName(kSizes, name, fallback); }
const char *DifficultyName(Difficulty difficulty) noexcept { return kDifficulties[std::min(size_t(difficulty), kDifficulties.size() - 1)]; }
Difficulty DifficultyFromName(std::string_view name, Difficulty fallback) noexcept { return FromName(kDifficulties, name, fallback); }

fs::path Settings::Folder() {
	const char *xdg = std::getenv("XDG_DATA_HOME");
	if (xdg && *xdg)
		return fs::path(xdg) / "apps-lib" / "mute";
	const char *home = std::getenv("HOME");
	return fs::path(home && *home ? home : ".") / ".local" / "share" / "apps-lib" / "mute";
}

fs::path Settings::FilePath() { return Folder() / "settings.json"; }

Settings Settings::Load() {
	Settings s;
	const auto loaded = dataio::LoadJsonFile(FilePath().string());
	if (!loaded)
		return s;
	const dataio::NodePtr &root = loaded.Value();
	if (!root || !root->IsObject())
		return s;
	auto readString = [&](const char *key, std::string &out) {
		const dataio::NodePtr n = root->Get(key);
		if (n && n->IsString())
			out = std::string(n->AsString());
	};
	auto readFloat = [&](const char *key, float &out, float lo, float hi) {
		const dataio::NodePtr n = root->Get(key);
		if (n && n->IsNumber())
			out = std::clamp(float(n->AsNumber(double(out))), lo, hi);
	};
	auto readInt = [&](const char *key, int &out, int lo, int hi) {
		const dataio::NodePtr n = root->Get(key);
		if (n && n->IsNumber())
			out = std::clamp(int(n->AsInt(int64_t(out))), lo, hi);
	};
	auto readBool = [&](const char *key, bool &out) {
		const dataio::NodePtr n = root->Get(key);
		if (n && n->IsBool())
			out = n->AsBool(out);
	};
	readString("nickname", s.nickname);
	readString("language", s.language);
	readFloat("master_volume", s.masterVolume, 0.f, 1.f);
	readFloat("sfx_volume", s.sfxVolume, 0.f, 1.f);
	readFloat("voice_volume", s.voiceVolume, 0.f, 1.5f);
	readFloat("music_volume", s.musicVolume, 0.f, 1.f);
	readBool("mic_enabled", s.micEnabled);
	readFloat("mic_gain", s.micGain, 0.f, 4.f);
	readFloat("mic_gate_db", s.micGateDb, -80.f, 0.f);
	readInt("microphone_device", s.microphoneDevice, -1, 64);
	readBool("mic_loopback", s.micLoopback);
	readBool("spatial_audio", s.spatialAudio);
	int voiceMode = int(s.voiceMode);
	readInt("voice_mode", voiceMode, 0, 1);
	s.voiceMode = voiceMode == 1 ? VoiceMode::Continuous : VoiceMode::PushToTalk;
	readString("server_address", s.serverAddress);
	int tcpPort = s.tcpPort, udpPort = s.udpPort;
	readInt("tcp_port", tcpPort, 1024, 65535);
	readInt("udp_port", udpPort, 1024, 65535);
	s.tcpPort = uint16_t(tcpPort);
	s.udpPort = uint16_t(udpPort);
	readInt("max_players", s.maxPlayers, 2, 8);
	readInt("voice_bitrate_kbps", s.voiceBitrateKbps, 16, 256);
	readInt("jitter_packets", s.jitterPackets, 1, 12);
	readFloat("mouse_sensitivity", s.mouseSensitivity, 0.02f, 1.f);
	readFloat("fov", s.fov, 55.f, 110.f);
	readBool("subtitles", s.subtitles);
	readBool("accessibility_noise", s.accessibilityNoise);
	readBool("fullscreen", s.fullscreen);
	readFloat("brightness", s.brightness, 0.6f, 1.8f);
	readInt("quality", s.quality, 0, 2);
	{
		std::string layoutId = KeyboardLayoutId(s.controls.layout);
		readString("keyboard_layout", layoutId);
		s.controls.layout = KeyboardLayoutFromId(layoutId, s.controls.layout);
		readBool("gamepad_enabled", s.controls.gamepadEnabled);
		readFloat("gamepad_deadzone", s.controls.gamepadDeadzone, 0.f, 0.85f);
		readFloat("gamepad_look_speed", s.controls.gamepadLookSpeed, 0.5f, 8.f);
		readBool("invert_look_y", s.controls.invertLookY);
		if (const dataio::NodePtr bindings = root->Get("bindings"); bindings && bindings->IsObject()) {
			for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
				const dataio::NodePtr entry = bindings->Get(ActionId(GameAction(a)));
				if (!entry || !entry->IsObject())
					continue;
				const dataio::NodePtr keys = entry->Get("keys");
				if (keys && keys->IsArray())
					for (size_t g = 0; g < kControlGestureCount && g < keys->GetSize(); ++g)
						if (const dataio::NodePtr v = keys->At(g); v && v->IsString())
							s.controls.actions[a].keys[g] = KeyChordFromString(std::string_view(v->AsString()));
				const dataio::NodePtr pads = entry->Get("pad");
				if (pads && pads->IsArray())
					for (size_t g = 0; g < kControlGestureCount && g < pads->GetSize(); ++g)
						if (const dataio::NodePtr v = pads->At(g); v && v->IsNumber()) {
							const int code = int(v->AsInt(-1));
							s.controls.actions[a].pad[g] = ToPadElement(code);
						}
			}
		}
	}
	if (s.nickname.empty())
		s.nickname = "Unite-07";
	return s;
}

bool Settings::Save() const {
	std::error_code ec;
	fs::create_directories(Folder(), ec);
	dataio::NodePtr root = dataio::Node::MakeObject();
	auto setStr = [&](const char *key, const std::string &v) { root->Set(key, dataio::Node::MakeString(v)); };
	auto setNum = [&](const char *key, double v) { root->Set(key, dataio::Node::MakeFloat(v)); };
	auto setInt = [&](const char *key, int64_t v) { root->Set(key, dataio::Node::MakeInt(v)); };
	auto setBool = [&](const char *key, bool v) { root->Set(key, dataio::Node::MakeBool(v)); };
	setStr("nickname", nickname);
	setStr("language", language);
	setNum("master_volume", masterVolume);
	setNum("sfx_volume", sfxVolume);
	setNum("voice_volume", voiceVolume);
	setNum("music_volume", musicVolume);
	setBool("mic_enabled", micEnabled);
	setNum("mic_gain", micGain);
	setNum("mic_gate_db", micGateDb);
	setInt("microphone_device", microphoneDevice);
	setBool("mic_loopback", micLoopback);
	setBool("spatial_audio", spatialAudio);
	setInt("voice_mode", voiceMode == VoiceMode::Continuous ? 1 : 0);
	setStr("server_address", serverAddress);
	setInt("tcp_port", tcpPort);
	setInt("udp_port", udpPort);
	setInt("max_players", maxPlayers);
	setInt("voice_bitrate_kbps", voiceBitrateKbps);
	setInt("jitter_packets", jitterPackets);
	setNum("mouse_sensitivity", mouseSensitivity);
	setNum("fov", fov);
	setBool("subtitles", subtitles);
	setBool("accessibility_noise", accessibilityNoise);
	setBool("fullscreen", fullscreen);
	setNum("brightness", brightness);
	setInt("quality", quality);
	setStr("keyboard_layout", KeyboardLayoutId(controls.layout));
	setBool("gamepad_enabled", controls.gamepadEnabled);
	setNum("gamepad_deadzone", controls.gamepadDeadzone);
	setNum("gamepad_look_speed", controls.gamepadLookSpeed);
	setBool("invert_look_y", controls.invertLookY);
	{
		dataio::NodePtr bindings = dataio::Node::MakeObject();
		for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
			dataio::NodePtr entry = dataio::Node::MakeObject(), keys = dataio::Node::MakeArray(), pads = dataio::Node::MakeArray();
			for (size_t g = 0; g < kControlGestureCount; ++g) {
				keys->Push(dataio::Node::MakeString(KeyChordToString(controls.actions[a].keys[g])));
				pads->Push(dataio::Node::MakeInt(int(controls.actions[a].pad[g])));
			}
			entry->Set("keys", keys);
			entry->Set("pad", pads);
			bindings->Set(ActionId(GameAction(a)), entry);
		}
		root->Set("bindings", bindings);
	}
	return dataio::SaveJsonFile(FilePath().string(), root, 1);
}

fs::path ResolveAsset(std::string_view relative) {
	std::error_code ec;
	const fs::path rel(relative);
	if (rel.is_absolute() || fs::exists(rel, ec))
		return rel;
	std::vector<fs::path> roots;
	roots.push_back(fs::current_path(ec));
	if (const fs::path exe = i18n::ExecutableDirectory(); !exe.empty())
		roots.push_back(exe);
	for (const fs::path &root : roots) {
		fs::path p = root;
		for (int i = 0; i < 8; ++i) {
			for (const fs::path &base : {p / "games" / "mute" / "assets", p / "assets", p}) {
				if (fs::exists(base / rel, ec))
					return base / rel;
			}
			if (!p.has_parent_path() || p.parent_path() == p)
				break;
			p = p.parent_path();
		}
	}
	return fs::path("games") / "mute" / "assets" / rel;
}

} // namespace mute
