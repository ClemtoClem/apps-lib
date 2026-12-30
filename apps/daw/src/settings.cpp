#include "daw/settings.hpp"

#include <algorithm>

#include <dataio/json.hpp>
#include <sdl3/io/filesystem.hpp>

namespace daw {

void Settings::AddRecent(const std::filesystem::path &path) {
	std::error_code ec;
	const std::string full = std::filesystem::absolute(path, ec).string();
	std::erase(recent, full);
	recent.insert(recent.begin(), full);
	if (recent.size() > kMaxRecent)
		recent.resize(kMaxRecent);
}

Settings Settings::Load(const std::filesystem::path &file) {
	Settings s;
	std::error_code ec;
	if (!std::filesystem::exists(file, ec))
		return s;
	const auto loaded = dataio::LoadJsonFile(file.string());
	if (!loaded || !*loaded)
		return s;
	const dataio::NodePtr &root = *loaded;
	dataio::ReadField(root, "language", s.language);
	dataio::ReadField(root, "theme", s.theme);
	dataio::ReadField(root, "outputDevice", s.outputDevice);
	dataio::ReadField(root, "inputDevice", s.inputDevice);
	dataio::ReadField(root, "sampleRate", s.sampleRate);
	dataio::ReadField(root, "bufferFrames", s.bufferFrames);
	dataio::ReadField(root, "metronome", s.metronome);
	dataio::ReadField(root, "safetyLimiter", s.safetyLimiter);
	dataio::ReadField(root, "follow", s.follow);
	dataio::ReadField(root, "keymap", s.keymap);
	dataio::ReadField(root, "folder", s.folder);
	dataio::ReadField(root, "watchPlugins", s.watchPlugins);
	if (const dataio::NodePtr off = root->Get("disabledPlugins"))
		for (const dataio::NodePtr &entry : off->AsArray())
			s.disabledPlugins.emplace(entry->AsString());
	if (const dataio::NodePtr banks = root->Get("soundFonts"))
		for (const dataio::NodePtr &entry : banks->AsArray())
			s.soundFonts.emplace_back(entry->AsString());
	if (const dataio::NodePtr folders = root->Get("soundFontFolders"))
		for (const dataio::NodePtr &entry : folders->AsArray())
			s.soundFontFolders.emplace_back(entry->AsString());
	if (s.sampleRate != 44100 && s.sampleRate != 48000 && s.sampleRate != 88200 && s.sampleRate != 96000)
		s.sampleRate = 48000;
	s.bufferFrames = std::clamp(s.bufferFrames, 32, 8192);
	if (const dataio::NodePtr recent = root->Get("recent"))
		for (const dataio::NodePtr &entry : recent->AsArray())
			if (const std::string path(entry->AsString()); !path.empty() && s.recent.size() < kMaxRecent)
				s.recent.push_back(path);
	return s;
}

bool Settings::Save(const std::filesystem::path &file) const {
	using dataio::Node;
	const dataio::NodePtr root = Node::MakeObject(), list = Node::MakeArray();
	const auto text = [&](const char *key, const std::string &value) { root->Set(key, Node::MakeString(String(value))); };
	text("language", language);
	text("theme", theme);
	text("outputDevice", outputDevice);
	text("inputDevice", inputDevice);
	text("keymap", keymap);
	text("folder", folder);
	root->Set("sampleRate", Node::MakeInt(sampleRate));
	root->Set("bufferFrames", Node::MakeInt(bufferFrames));
	root->Set("metronome", Node::MakeBool(metronome));
	root->Set("safetyLimiter", Node::MakeBool(safetyLimiter));
	root->Set("follow", Node::MakeBool(follow));
	root->Set("watchPlugins", Node::MakeBool(watchPlugins));
	const dataio::NodePtr off = Node::MakeArray();
	for (const std::string &id : disabledPlugins)
		off->Push(Node::MakeString(String(id)));
	root->Set("disabledPlugins", off);
	const dataio::NodePtr banks = Node::MakeArray();
	for (const std::string &path : soundFonts)
		banks->Push(Node::MakeString(String(path)));
	root->Set("soundFonts", banks);
	const dataio::NodePtr folders = Node::MakeArray();
	for (const std::string &path : soundFontFolders)
		folders->Push(Node::MakeString(String(path)));
	root->Set("soundFontFolders", folders);
	for (const std::string &path : recent)
		list->Push(Node::MakeString(String(path)));
	root->Set("recent", list);
	return dataio::SaveJsonFile(file.string(), root);
}

std::filesystem::path ConfigFile(std::string_view name) { return sdl3::filesystem::AppConfigFile("daw", StringView(name.data(), name.size())).CStr(); }
std::filesystem::path PresetDirectory() { return std::filesystem::path(sdl3::filesystem::AppDataDir("daw").CStr()) / "presets"; }

} // namespace daw
