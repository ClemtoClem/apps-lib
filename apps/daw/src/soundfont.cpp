#include "daw/soundfont.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <format>
#include <fstream>
#include <mutex>
#include <set>

#include <sdl3/io/filesystem.hpp>

namespace daw {

namespace {

std::string Extension(const std::filesystem::path &path) {
	std::string ext = path.extension().string();
	std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return ext;
}

/// Fichier gardé ouvert, lu à la demande par plusieurs threads.
struct SharedFile {
	std::ifstream stream;
	std::mutex mutex;
};

} // namespace

bool IsSoundFont(const std::filesystem::path &path) {
	const std::string ext = Extension(path);
	return ext == ".sf2" || ext == ".sf3";
}

SoundFontFile OpenSoundFont(const std::filesystem::path &path) {
	SoundFontFile out{.path = path, .font = {}, .error = {}};
	std::error_code ec;
	const auto size = std::filesystem::file_size(path, ec);
	if (ec) {
		out.error = ec.message();
		return out;
	}
	const auto file = std::make_shared<SharedFile>();
	file->stream.open(path, std::ios::binary);
	auto opened = audio::SoundFont::Open(
		[file](uint64_t offset, std::span<std::byte> bytes) {
			std::scoped_lock lock(file->mutex);
			file->stream.clear();
			file->stream.seekg(std::streamoff(offset));
			file->stream.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size()));
			return bool(file->stream);
		},
		size, path.stem().string());
	if (opened)
		out.font = std::make_shared<const audio::SoundFont>(std::move(*opened));
	else
		out.error = opened.Error();
	return out;
}

std::vector<std::filesystem::path> FindSoundFonts(std::span<const std::filesystem::path> folders) {
	std::vector<std::filesystem::path> out;
	std::set<std::filesystem::path> seen;
	for (const std::filesystem::path &folder : folders) {
		const size_t first = out.size();
		std::error_code ec;
		constexpr int kDepth = 3; // un dossier donné par erreur (le dossier personnel) ne se parcourt pas en entier
		for (auto it = std::filesystem::recursive_directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
			if (it.depth() >= kDepth)
				it.disable_recursion_pending();
			std::error_code missing;
			const std::filesystem::path real = std::filesystem::canonical(it->path(), missing);
			// Les banques compressées sont ignorées ici : elles ne sont refusées à voix haute que sur demande.
			if (Extension(it->path()) == ".sf2" && !missing && std::filesystem::is_regular_file(real, missing) && seen.insert(real).second)
				out.push_back(it->path());
		}
		std::ranges::sort(out.begin() + std::ptrdiff_t(first), out.end());
	}
	return out;
}

std::vector<std::filesystem::path> SoundFontFolders() {
	std::vector<std::filesystem::path> out = {std::filesystem::path(sdl3::filesystem::AppDataDir("daw").CStr()) / "soundfonts"};
	for (const sdl3::Folder place : {sdl3::Folder::HOME, sdl3::Folder::DOCUMENTS, sdl3::Folder::MUSIC})
		if (const char *base = sdl3::filesystem::UserFolder(place))
			out.push_back(std::filesystem::path(base) / "lmms" / "samples" / "soundfonts");
	const char *listed = std::getenv("XDG_DATA_DIRS");
	const std::string roots = listed && *listed ? listed : "/usr/local/share:/usr/share";
	for (size_t at = 0; at <= roots.size();) {
		const size_t end = std::min(roots.find(':', at), roots.size());
		if (end > at)
			for (const char *folder : {"soundfonts", "sounds/sf2"})
				out.push_back(std::filesystem::path(roots.substr(at, end - at)) / folder);
		at = end + 1;
	}
	return out;
}

Result<Sample, std::string> LoadProgram(const audio::SoundFont &font, size_t preset) {
	auto program = font.Load(preset);
	if (!program)
		return Err(program.Error());
	audio::SampleBuffer sound;
	sound.program = std::move(*program);
	std::string name = sound.program->name.empty() ? sound.program->font : sound.program->name;
	return Ok(MakeSample(std::move(name), std::move(sound)));
}

InstrumentState ProgramState(Id program) {
	InstrumentState state = MakeInstrumentState(audio::InstrumentKind::SoundFont);
	state.samples.Set(0, program);
	return state;
}

std::string ProgramLabel(const audio::SoundFontPreset &preset) { return std::format("{:03}:{:03}  {}", preset.bank, preset.program, preset.name); }

} // namespace daw
