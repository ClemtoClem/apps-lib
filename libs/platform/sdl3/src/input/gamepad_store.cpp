// Définitions de sdl3/input/gamepad_store.hpp
#include "sdl3/input/gamepad_store.hpp"

#include <chrono>
#include <cstdint>
#include <system_error>

#include <core/paths.hpp>
#include <dataio/json.hpp>

namespace sdl3 {

namespace {

constexpr int64_t kVersion = 1;

int64_t NowSeconds() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

dataio::NodePtr LoadRoot(const std::filesystem::path &file) {
	if (auto loaded = dataio::LoadJsonFile(file.string()); loaded.IsOk()) {
		dataio::NodePtr root = loaded.Value();
		if (root && root->IsObject()) {
			if (!root->Get("gamepads") || !root->Get("gamepads")->IsObject())
				root->Set("gamepads", dataio::Node::MakeObject());
			return root;
		}
	}
	dataio::NodePtr root = dataio::Node::MakeObject();
	root->Set("version", dataio::Node::MakeInt(kVersion));
	root->Set("gamepads", dataio::Node::MakeObject());
	return root;
}

bool SaveRoot(const std::filesystem::path &file, const dataio::NodePtr &root) {
	std::error_code ec;
	if (file.has_parent_path())
		std::filesystem::create_directories(file.parent_path(), ec);
	return dataio::SaveJsonFile(file.string(), root, 2);
}

dataio::NodePtr FindRecord(const dataio::NodePtr &root, const std::string &key) {
	const dataio::NodePtr gamepads = root->Get("gamepads");
	if (!gamepads || !gamepads->IsObject())
		return nullptr;
	const dataio::NodePtr record = gamepads->Get(String(key));
	return record && record->IsObject() ? record : nullptr;
}

dataio::NodePtr EnsureRecord(dataio::NodePtr &root, const std::string &key) {
	dataio::NodePtr gamepads = root->Get("gamepads");
	if (!gamepads || !gamepads->IsObject()) {
		gamepads = dataio::Node::MakeObject();
		root->Set("gamepads", gamepads);
	}
	dataio::NodePtr record = gamepads->Get(String(key));
	if (!record || !record->IsObject()) {
		record = dataio::Node::MakeObject();
		record->Set("guid", dataio::Node::MakeString(String(key)));
		record->Set("profiles", dataio::Node::MakeObject());
		gamepads->Set(String(key), record);
	}
	if (!record->Get("profiles") || !record->Get("profiles")->IsObject())
		record->Set("profiles", dataio::Node::MakeObject());
	return record;
}

} // namespace

GamepadStore::GamepadStore(std::filesystem::path file) : m_file(std::move(file)) {}

std::filesystem::path GamepadStore::DefaultFile() { return core::UserDataRoot() / "gamepads.json"; }

std::string GamepadStore::Key(const Guid &guid) { return std::string(guid.ToString()); }

bool GamepadStore::Remember(const Gamepad &pad) {
	return Remember(pad.GetGuid(), pad.Name() ? std::string_view(pad.Name()) : std::string_view{}, int(pad.Type()), std::string_view(pad.Mapping()));
}

bool GamepadStore::Remember(const Guid &guid, std::string_view name, int type, std::string_view mapping) {
	const std::string key = Key(guid);
	if (key.empty())
		return false;
	dataio::NodePtr root = LoadRoot(m_file);
	dataio::NodePtr record = EnsureRecord(root, key);
	if (!name.empty())
		record->Set("name", dataio::Node::MakeString(String(name)));
	else if (!record->Get("name"))
		record->Set("name", dataio::Node::MakeString(String{}));
	record->Set("type_id", dataio::Node::MakeInt(type));
	const char *typeName = SDL_GetGamepadStringForType(static_cast<SDL_GamepadType>(type));
	record->Set("type", dataio::Node::MakeString(String(typeName && *typeName ? typeName : SDL_GetGamepadStringForType(SDL_GAMEPAD_TYPE_UNKNOWN))));
	record->Set("mapping", dataio::Node::MakeString(String(mapping)));
	record->Set("last_used", dataio::Node::MakeInt(NowSeconds()));
	return SaveRoot(m_file, root);
}

bool GamepadStore::Contains(const Guid &guid) const {
	const dataio::NodePtr root = LoadRoot(m_file);
	return FindRecord(root, Key(guid)) != nullptr;
}

bool GamepadStore::SetProfile(const Guid &guid, std::string_view app, std::string_view profileJson) {
	const std::string key = Key(guid);
	if (key.empty() || app.empty())
		return false;
	dataio::NodePtr root = LoadRoot(m_file);
	if (profileJson.empty()) {
		dataio::NodePtr record = FindRecord(root, key);
		if (!record)
			return true;
		if (dataio::NodePtr profiles = record->Get("profiles"); profiles && profiles->IsObject()) {
			profiles->Remove(String(app));
			return SaveRoot(m_file, root);
		}
		return true;
	}
	auto parsed = dataio::ParseJson(StringView(profileJson));
	if (parsed.IsError())
		return false;
	dataio::NodePtr record = EnsureRecord(root, key);
	dataio::NodePtr profiles = record->Get("profiles");
	profiles->Set(String(app), parsed.Value());
	return SaveRoot(m_file, root);
}

std::string GamepadStore::Profile(const Guid &guid, std::string_view app) const {
	const dataio::NodePtr root = LoadRoot(m_file);
	const dataio::NodePtr record = FindRecord(root, Key(guid));
	if (!record)
		return {};
	const dataio::NodePtr profiles = record->Get("profiles");
	if (!profiles || !profiles->IsObject())
		return {};
	const dataio::NodePtr profile = profiles->Get(String(app));
	if (!profile)
		return {};
	return std::string(dataio::WriteJson(profile, -1));
}

std::string GamepadStore::Record(const Guid &guid) const {
	const dataio::NodePtr root = LoadRoot(m_file);
	const dataio::NodePtr record = FindRecord(root, Key(guid));
	if (!record)
		return {};
	return std::string(dataio::WriteJson(record, 2));
}

std::string GamepadStore::Mapping(const Guid &guid) const {
	const dataio::NodePtr root = LoadRoot(m_file);
	const dataio::NodePtr record = FindRecord(root, Key(guid));
	if (!record)
		return {};
	const dataio::NodePtr mapping = record->Get("mapping");
	return mapping && mapping->IsString() ? std::string(mapping->AsString()) : std::string{};
}

std::vector<Guid> GamepadStore::References() const {
	std::vector<Guid> out;
	const dataio::NodePtr root = LoadRoot(m_file);
	const dataio::NodePtr gamepads = root->Get("gamepads");
	if (!gamepads || !gamepads->IsObject())
		return out;
	for (const String &key : gamepads->Keys())
		out.push_back(Guid::FromString(key));
	return out;
}

} // namespace sdl3
