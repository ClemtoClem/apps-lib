// Voxelia — gestion des mondes enregistrés.
#include "voxelia/core/worlds.hpp"

#include <algorithm>
#include <chrono>
#include <format>

#include <core/string.hpp>

namespace voxelia {

namespace {

/// Un dossier de monde est un simple nom, jamais un chemin.
bool SafeFolder(std::string_view folder) {
	return !folder.empty() && folder != "." && folder != ".." && folder.find_first_of("/\\") == std::string_view::npos;
}

int64_t Stamp(const fs::path &p) {
	std::error_code ec;
	const auto t = fs::last_write_time(p, ec);
	return ec ? 0 : int64_t(std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count());
}

/// « 24/11/2026 15:17 » → « 202611241517 » (ordre chronologique).
std::string DateKey(std::string_view d) {
	if (d.size() < 16)
		return {};
	return std::format("{}{}{}{}{}", d.substr(6, 4), d.substr(3, 2), d.substr(0, 2), d.substr(11, 2), d.substr(14, 2));
}

} // namespace

std::vector<WorldEntry> ListWorlds(const fs::path &dir, WorldSort sort) {
	std::vector<WorldEntry> out;
	std::error_code ec;
	for (const auto &e : fs::directory_iterator(dir, ec)) {
		if (!e.is_directory())
			continue;
		WorldEntry w;
		w.folder = e.path().filename().string();
		w.settings = WorldSettings::Load(e.path()).value_or(WorldSettings{});
		if (!fs::exists(e.path() / "world.json"))
			w.settings.name = w.folder; // monde antérieur aux réglages de monde
		w.lastWrite = Stamp(e.path() / "world.json");
		std::error_code ec2;
		for (auto it = fs::recursive_directory_iterator(e.path(), ec2); !ec2 && it != fs::recursive_directory_iterator(); it.increment(ec2))
			if (it->is_regular_file(ec2))
				w.bytes += it->file_size(ec2);
		if (fs::exists(e.path() / "vignette.png"))
			w.thumbnail = e.path() / "vignette.png";
		out.push_back(std::move(w));
	}
	std::ranges::stable_sort(out, [&](const WorldEntry &a, const WorldEntry &b) {
		switch (sort) {
		case WorldSort::Name: return String(a.settings.name).ToLower() < String(b.settings.name).ToLower();
		case WorldSort::Created: return DateKey(a.settings.created) > DateKey(b.settings.created);
		case WorldSort::Size: return a.bytes > b.bytes;
		case WorldSort::LastPlayed: break;
		}
		const std::string ka = DateKey(a.settings.lastPlayed), kb = DateKey(b.settings.lastPlayed);
		return ka != kb ? ka > kb : a.lastWrite > b.lastWrite;
	});
	return out;
}

std::string FreeWorldFolder(const fs::path &dir, std::string_view name) {
	const std::string base = WorldFolderName(name);
	std::string folder = base;
	for (int n = 2; fs::exists(dir / folder); ++n)
		folder = std::format("{}-{}", base, n);
	return folder;
}

Result<bool, std::string> RenameWorld(const fs::path &dir, std::string_view folder, std::string_view name) {
	const std::string clean(StringView(name).Trim());
	if (!SafeFolder(folder) || !fs::is_directory(dir / std::string(folder)))
		return Err(std::string("monde introuvable"));
	if (clean.empty())
		return Err(std::string("le nom ne peut pas être vide"));
	WorldSettings w = WorldSettings::Load(dir / std::string(folder)).value_or(WorldSettings{});
	w.name = clean;
	if (!w.Save(dir / std::string(folder)))
		return Err(std::string("écriture impossible"));
	return Ok(true);
}

Result<std::string, std::string> DuplicateWorld(const fs::path &dir, std::string_view folder) {
	const fs::path from = dir / std::string(folder);
	if (!SafeFolder(folder) || !fs::is_directory(from))
		return Err(std::string("monde introuvable"));
	WorldSettings w = WorldSettings::Load(from).value_or(WorldSettings{});
	w.name = std::format("{} (copie)", w.name.empty() ? std::string(folder) : w.name);
	const std::string target = FreeWorldFolder(dir, w.name);
	std::error_code ec;
	fs::copy(from, dir / target, fs::copy_options::recursive, ec);
	if (ec) {
		std::error_code ignored;
		fs::remove_all(dir / target, ignored); // pas de copie à moitié faite
		return Err(std::format("copie impossible : {}", ec.message()));
	}
	w.created = NowText();
	if (!w.Save(dir / target))
		return Err(std::string("écriture impossible"));
	return Ok(target);
}

Result<fs::path, std::string> TrashWorld(const fs::path &dir, std::string_view folder) {
	const fs::path from = dir / std::string(folder);
	if (!SafeFolder(folder) || !fs::is_directory(from))
		return Err(std::string("monde introuvable"));
	const fs::path trash = dir.parent_path() / "trash";
	std::error_code ec;
	fs::create_directories(trash, ec);
	fs::path to = trash / std::string(folder);
	for (int n = 2; fs::exists(to); ++n)
		to = trash / std::format("{}-{}", folder, n);
	fs::rename(from, to, ec);
	if (ec)
		return Err(std::format("suppression impossible : {}", ec.message()));
	return Ok(std::move(to));
}

Result<bool, std::string> RestoreWorld(const fs::path &trashed, const fs::path &dir, std::string_view folder) {
	if (!SafeFolder(folder) || !fs::is_directory(trashed) || fs::exists(dir / std::string(folder)))
		return Err(std::string("restauration impossible"));
	std::error_code ec;
	fs::rename(trashed, dir / std::string(folder), ec);
	if (ec)
		return Err(ec.message());
	return Ok(true);
}

std::string SizeText(uint64_t bytes) {
	if (bytes < 1024 * 1024)
		return std::format("{} Ko", (bytes + 1023) / 1024);
	std::string s = std::format("{:.1f} Mo", double(bytes) / (1024.0 * 1024.0));
	std::ranges::replace(s, '.', ',');
	return s;
}

bool WorldMatches(const WorldSettings &w, std::string_view query) {
	const std::string q(String(StringView(query).Trim()).ToLower());
	if (q.empty())
		return true;
	const std::string text(String(std::format("{} {} {} {}", w.name, w.description, w.seed, kGameModes[size_t(std::clamp(w.gameMode, 0, 1))])).ToLower());
	return text.find(q) != std::string::npos;
}

} // namespace voxelia
