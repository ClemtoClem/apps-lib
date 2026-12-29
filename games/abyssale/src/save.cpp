#include "abyssale/save.hpp"

#include <algorithm>
#include <ranges>

#include <core/clock.hpp>
#include <core/text_break.hpp>
#include <dataio/json.hpp>
#include <i18n/i18n.hpp>

namespace abyssale {

namespace fs = std::filesystem;

using dataio::ReadField;

std::optional<WorldMeta> WorldMeta::Load(const fs::path &worldDir) {
	auto r = dataio::LoadJsonFile((worldDir / "world.json").string());
	if (!r)
		return std::nullopt;
	const dataio::NodePtr &j = r.Value();
	WorldMeta w;
	ReadField(j, "name", w.name);
	w.seed = static_cast<uint64_t>((*j)["seed"]->AsNumber(0));
	ReadField(j, "quality", w.quality);
	w.position.x = (*j)["px"]->AsFloat(0.f);
	w.position.y = (*j)["py"]->AsFloat(-30.f);
	w.position.z = (*j)["pz"]->AsFloat(0.f);
	ReadField(j, "yaw", w.yaw);
	ReadField(j, "pitch", w.pitch);
	ReadField(j, "created", w.created);
	ReadField(j, "lastPlayed", w.lastPlayed);
	ReadField(j, "playSeconds", w.playSeconds);
	if (w.name.empty() || w.name == "world.name")
		w.name = std::string(i18n::Tr("world.defaultName"));
	return w;
}

bool WorldMeta::Save(const fs::path &worldDir) const {
	dataio::NodePtr j = dataio::Node::MakeObject();
	j->Set("name", dataio::Node::MakeString(name));
	j->Set("seed", dataio::Node::MakeFloat(double(seed)));
	j->Set("quality", dataio::Node::MakeInt(int64_t(quality)));
	j->Set("px", dataio::Node::MakeFloat(position.x));
	j->Set("py", dataio::Node::MakeFloat(position.y));
	j->Set("pz", dataio::Node::MakeFloat(position.z));
	j->Set("yaw", dataio::Node::MakeFloat(yaw));
	j->Set("pitch", dataio::Node::MakeFloat(pitch));
	j->Set("created", dataio::Node::MakeString(created));
	j->Set("lastPlayed", dataio::Node::MakeString(lastPlayed));
	j->Set("playSeconds", dataio::Node::MakeFloat(playSeconds));
	std::error_code ec;
	fs::create_directories(worldDir, ec);
	return dataio::SaveJsonFile((worldDir / "world.json").string(), j);
}

std::vector<std::pair<std::string, WorldMeta>> ListWorlds(const fs::path &worldsDir) {
	std::vector<std::pair<std::string, WorldMeta>> out;
	std::error_code ec;
	if (!fs::exists(worldsDir, ec))
		return out;
	for (const auto &e : fs::directory_iterator(worldsDir, ec)) {
		if (!e.is_directory())
			continue;
		WorldMeta meta = WorldMeta::Load(e.path()).value_or(WorldMeta{});
		if (!fs::exists(e.path() / "world.json"))
			meta.name = e.path().filename().string();
		out.emplace_back(e.path().filename().string(), std::move(meta));
	}
	std::ranges::sort(out, [](const auto &a, const auto &b) { return a.second.lastPlayed > b.second.lastPlayed; });
	return out;
}

bool DeleteWorld(const fs::path &worldsDir, const std::string &folder) {
	std::error_code ec;
	fs::remove_all(worldsDir / folder, ec);
	return !ec;
}

std::string WorldFolderName(std::string_view name) { return unicode::FileSlug(name, "monde"); }

std::string NowText() { return core::LocalTimeText("%d/%m/%Y %H:%M"); }

} // namespace abyssale
