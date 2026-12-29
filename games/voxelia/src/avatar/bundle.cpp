// Dossier de travail et archive d'un personnage.
#include "voxelia/avatar/bundle.hpp"

#include <fstream>
#include <set>

#include <core/hash.hpp>
#include <dataio/dataio.hpp>
#include <polymesh/obj.hpp>
#include <sdl3/io/iostream.hpp>
#include <sdl3/render/image.hpp>

#include "data_io.hpp"
#include "voxelia/avatar/piece.hpp"

namespace voxelia::avatar {

using namespace data;
namespace fs = std::filesystem;

namespace {

constexpr std::string_view kLook = "avatar.json";
constexpr std::array<std::string_view, 4> kFolders{"models", "images", "sounds", "animations"};

std::vector<uint8_t> BytesOf(std::string_view s) { return {s.begin(), s.end()}; }
std::string_view TextOf(const std::vector<uint8_t> &b) { return {reinterpret_cast<const char *>(b.data()), b.size()}; }
std::vector<uint8_t> JsonBytes(const NodePtr &n) { return BytesOf(std::string(dataio::WriteJson(n, 2).CStr())); }

std::string Lower(std::string s) {
	std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return s;
}
/// Vrai pour les seuls fichiers qu'un personnage peut contenir.
bool Known(std::string_view path) {
	if (path == kLook)
		return true;
	const size_t slash = path.find('/');
	if (slash == std::string_view::npos || path.find('/', slash + 1) != std::string_view::npos || path.find('\\') != std::string_view::npos)
		return false;
	const std::string_view folder = path.substr(0, slash);
	const fs::path file(path.substr(slash + 1));
	const std::string e = Lower(file.extension().string()), stem = file.stem().string();
	if (stem.empty() || SafeName(stem) != stem)
		return false;
	return (folder == "models" && e == ".obj") || (folder == "images" && e == ".png") || (folder == "sounds" && (e == ".wav" || e == ".ogg")) || (folder == "animations" && e == ".json");
}
std::string StemOf(std::string_view path) { return fs::path(path).stem().string(); }

NodePtr Parsed(const std::vector<uint8_t> &b) {
	auto p = dataio::ParseJson(StringView(TextOf(b)));
	return p ? p.Value() : nullptr;
}
bool Listed(const NodePtr &array, const char *key, const std::string &id) {
	return array && array->IsArray() && std::ranges::any_of(array->AsArray(), [&](const NodePtr &n) { return n && n->IsObject() && Text(n, key) == id; });
}
bool WriteBytes(const fs::path &file, const std::vector<uint8_t> &bytes) {
	const fs::path part = file.string() + ".part";
	{
		std::ofstream out(part, std::ios::binary);
		out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
		if (!out)
			return false;
	}
	std::error_code ec;
	fs::rename(part, file, ec);
	return !ec;
}

} // namespace

std::vector<uint8_t> ReadBytes(const fs::path &file, size_t most) {
	std::error_code ec;
	const auto size = fs::file_size(file, ec);
	if (ec || size == 0 || size > most)
		return {};
	std::vector<uint8_t> out(size);
	std::ifstream in(file, std::ios::binary);
	in.read(reinterpret_cast<char *>(out.data()), std::streamsize(size));
	return in ? out : std::vector<uint8_t>{};
}

std::optional<PieceImage> LoadPieceImage(std::string_view name, const std::vector<uint8_t> &bytes, int most) {
	if (bytes.empty())
		return std::nullopt;
	// Un PNG annonce sa taille avant ses pixels : une image démesurée est refusée sans être décompressée.
	if (bytes.size() > 24 && bytes[0] == 0x89 && bytes[1] == 'P') {
		const auto side = [&](size_t at) { return uint32_t(bytes[at]) << 24 | uint32_t(bytes[at + 1]) << 16 | uint32_t(bytes[at + 2]) << 8 | uint32_t(bytes[at + 3]); };
		if (side(16) > uint32_t(most) || side(20) > uint32_t(most))
			return std::nullopt;
	}
	auto io = sdl3::IOStream::FromConstMemory(bytes.data(), bytes.size());
	if (!io)
		return std::nullopt;
	sdl3::IOStream stream = std::move(io).Unwrap();
	auto loaded = sdl3::ImgLoadIO(stream);
	if (!loaded)
		return std::nullopt;
	const sdl3::Surface image = std::move(loaded).Unwrap();
	const int w = image.GetWidth(), h = image.GetHeight();
	if (w <= 0 || h <= 0 || w > most || h > most)
		return std::nullopt;
	std::vector<uint8_t> px = image.ToRgba8();
	if (px.size() != size_t(w) * size_t(h) * 4)
		return std::nullopt;
	PieceImage out;
	out.name = SafeName(name);
	const int side = std::max(w, h);
	if (side <= PieceImage::kMaxSide) {
		out.SetPixels(w, h, std::move(px));
		return out;
	}
	const int nw = std::max(1, w * PieceImage::kMaxSide / side), nh = std::max(1, h * PieceImage::kMaxSide / side);
	std::vector<uint8_t> small(size_t(nw) * size_t(nh) * 4);
	for (int y = 0; y < nh; ++y)
		for (int x = 0; x < nw; ++x) { // moyenne pondérée par l'opacité
			const int x0 = x * w / nw, x1 = std::max(x0 + 1, (x + 1) * w / nw), y0 = y * h / nh, y1 = std::max(y0 + 1, (y + 1) * h / nh);
			uint64_t sum[4]{};
			for (int j = y0; j < y1; ++j)
				for (int i = x0; i < x1; ++i) {
					const uint8_t *p = &px[(size_t(j) * size_t(w) + size_t(i)) * 4];
					for (int k = 0; k < 3; ++k)
						sum[k] += uint64_t(p[k]) * p[3];
					sum[3] += p[3];
				}
			uint8_t *o = &small[(size_t(y) * size_t(nw) + size_t(x)) * 4];
			for (int k = 0; k < 3; ++k)
				o[k] = sum[3] ? uint8_t(sum[k] / sum[3]) : 0;
			o[3] = uint8_t(sum[3] / uint64_t((x1 - x0) * (y1 - y0)));
		}
	out.SetPixels(nw, nh, std::move(small));
	return out;
}

BundleFiles PackLook(const Appearance &look) {
	Appearance a = look;
	Sanitize(a); // identifiants sûrs et uniques : ils nomment les fichiers
	BundleFiles out;
	for (const MeshPiece &p : a.pieces)
		out["models/" + p.id + ".obj"] = BytesOf(polymesh::WriteObj(p.Mesh(), p.id));
	NodePtr pieces = Node::MakeArray(), images = Node::MakeArray(), clips = Node::MakeArray(), sounds = Node::MakeArray();
	const auto named = [](const char *key, const std::string &value) {
		NodePtr n = Node::MakeObject();
		n->Set(key, Node::MakeString(String(value)));
		return n;
	};
	for (const MeshPiece &p : a.pieces)
		pieces->Push(PieceToNode(p, false));
	for (const PieceImage &i : a.images)
		out["images/" + i.name + ".png"] = EncodePng(*i.pixels, i.width, i.height), images->Push(named("name", i.name));
	for (const AvatarSound &s : a.sounds)
		out["sounds/" + s.name + "." + s.Extension()] = *s.data, sounds->Push(named("name", s.name));
	for (const AvatarClip &c : a.clips)
		out["animations/" + c.id + ".json"] = JsonBytes(ClipToNode(c)), clips->Push(named("id", c.id));
	a.pieces.clear(), a.images.clear(), a.clips.clear(), a.sounds.clear();
	NodePtr root = ToNode(a);
	root->Set("pieces", pieces); // l'ordre des listes est gardé ici
	root->Set("images", images);
	root->Set("clips", clips);
	root->Set("sounds", sounds);
	out[std::string(kLook)] = JsonBytes(root);
	return out;
}

BundleResult UnpackLook(const BundleFiles &files, const BundleLimits &limits) {
	BundleResult r;
	const auto found = files.find(std::string(kLook));
	const NodePtr root = found == files.end() ? nullptr : Parsed(found->second);
	if (!root || !root->IsObject()) {
		r.error = "ui.avatar.bundle.no_look";
		return r;
	}
	const NodePtr pieces = root->Get("pieces"), images = root->Get("images"), clips = root->Get("clips"), sounds = root->Get("sounds");
	const NodePtr none = Node::MakeArray();
	NodePtr body = Node::MakeObject();
	for (const auto &[key, value] : root->AsObject())
		if (key != "pieces" && key != "images" && key != "clips" && key != "sounds")
			body->Set(key, value);
	auto look = FromNode(body);
	if (!look) {
		r.error = "ui.avatar.bundle.no_look";
		return r;
	}

	const auto file = [&](const std::string &path) -> const std::vector<uint8_t> * {
		const auto it = files.find(path);
		return it == files.end() ? nullptr : &it->second;
	};
	/// Éléments de la liste, puis fichiers que l'utilisateur a ajoutés lui-même au dossier.
	const auto each = [&](const NodePtr &list, const char *key, std::string_view folder, auto &&load) {
		std::set<std::string> done;
		if (list && list->IsArray())
			for (const NodePtr &n : list->AsArray())
				if (const std::string id = n && n->IsObject() ? SafeName(Text(n, key)) : std::string(); !id.empty() && done.insert(id).second)
					load(id, n);
		for (const auto &[path, bytes] : files)
			if (path.starts_with(std::string(folder) + "/") && done.insert(StemOf(path)).second)
				load(StemOf(path), nullptr);
	};
	each(images, "name", "images", [&](const std::string &id, const NodePtr &) {
		const std::string path = "images/" + id + ".png";
		auto image = file(path) ? LoadPieceImage(id, *file(path), limits.imageSide) : std::nullopt;
		if (image && look->images.size() < PieceLimits{}.images)
			look->images.push_back(std::move(*image));
		else
			r.skipped.push_back(path);
	});
	each(sounds, "name", "sounds", [&](const std::string &id, const NodePtr &) {
		for (const char *e : {".wav", ".ogg"})
			if (const auto *b = file("sounds/" + id + e)) {
				AvatarSound s;
				s.name = id;
				s.SetData(*b);
				if (s.Valid() && b->size() <= ClipLimits{}.soundBytes && look->sounds.size() < ClipLimits{}.sounds) {
					look->sounds.push_back(std::move(s));
					return;
				}
			}
		r.skipped.push_back("sounds/" + id);
	});
	each(clips, "id", "animations", [&](const std::string &id, const NodePtr &) {
		const std::string path = "animations/" + id + ".json";
		auto clip = file(path) ? ClipFromNode(Parsed(*file(path))) : std::nullopt;
		if (clip && look->clips.size() < ClipLimits{}.clips)
			clip->id = id, look->clips.push_back(std::move(*clip));
		else
			r.skipped.push_back(path);
	});
	each(pieces, "id", "models", [&](const std::string &id, const NodePtr &n) {
		const std::string path = "models/" + id + ".obj";
		const PieceLimits most;
		std::vector<std::string> names;
		for (size_t i = 0; n && n->Get("materials") && i < n->Get("materials")->Size() && i < most.materials; ++i)
			names.push_back("m" + std::to_string(i));
		const size_t known = names.size();
		const polymesh::ObjLimits size{.points = most.points, .faces = most.triangles};
		std::optional<polymesh::Mesh> mesh;
		if (const std::vector<uint8_t> *text = file(path))
			mesh = polymesh::ReadObj(TextOf(*text), &names, size);
		std::optional<MeshPiece> piece;
		if (n)
			piece = PieceFromNode(n);
		else
			piece.emplace();
		if (!mesh || !piece || mesh->TriangleCount() > most.triangles || look->pieces.size() >= most.pieces) {
			r.skipped.push_back(path);
			return;
		}
		piece->id = id;
		if (piece->name.empty())
			piece->name = id;
		if (!n)
			ShapeFor(*piece, *look);
		piece->materials.resize(std::clamp(std::max(names.size(), known), size_t(1), most.materials));
		for (polymesh::Face &f : mesh->faces)
			f.material = std::min<uint16_t>(f.material, uint16_t(piece->materials.size() - 1));
		piece->SetMesh(std::move(*mesh));
		look->pieces.push_back(std::move(*piece));
	});
	Sanitize(*look);
	r.look = std::move(look);
	return r;
}

// ── Dossier ──────────────────────────────────────────────────────────────────

BundleHashes HashFiles(const BundleFiles &files) {
	BundleHashes out;
	for (const auto &[path, bytes] : files)
		out[path] = core::HashBytes(bytes.data(), bytes.size());
	return out;
}

bool WriteFolder(const Appearance &look, const fs::path &folder, const std::vector<std::string> &keep, BundleHashes *written) {
	const BundleFiles files = PackLook(look);
	if (written)
		*written = HashFiles(files);
	std::error_code ec;
	for (const std::string_view f : kFolders)
		fs::create_directories(folder / f, ec);
	const NodePtr before = Parsed(ReadBytes(folder / kLook, BundleLimits{}.fileBytes));
	bool ok = true;
	for (const auto &[path, bytes] : files)
		if (!std::ranges::contains(keep, path) && ReadBytes(folder / path, bytes.size()) != bytes)
			ok = WriteBytes(folder / path, bytes) && ok;
	// Ne retire que ce que la version précédente du personnage avait elle-même écrit.
	if (ok && before && before->IsObject())
		for (const auto &[folderName, list, key] : std::array<std::array<const char *, 3>, 4>{{{"models", "pieces", "id"}, {"images", "images", "name"}, {"sounds", "sounds", "name"}, {"animations", "clips", "id"}}})
			for (const auto &e : fs::directory_iterator(folder / folderName, ec)) {
				const std::string path = std::string(folderName) + "/" + e.path().filename().string();
				if (e.is_regular_file(ec) && Known(path) && !files.contains(path) && !std::ranges::contains(keep, path) && Listed(before->Get(list), key, StemOf(path)))
					fs::remove(e.path(), ec);
			}
	return ok;
}

static BundleFiles FilesOf(const fs::path &folder, const BundleLimits &limits, std::vector<std::string> &skipped) {
	BundleFiles files;
	size_t total = 0;
	std::error_code ec;
	const auto add = [&](const std::string &path) {
		if (!Known(path) || files.size() >= limits.entries)
			return;
		std::vector<uint8_t> b = ReadBytes(folder / path, std::min(limits.fileBytes, limits.allBytes - total));
		if (b.empty())
			skipped.push_back(path);
		else
			total += b.size(), files.emplace(path, std::move(b));
	};
	add(std::string(kLook));
	for (const std::string_view f : kFolders)
		for (const auto &e : fs::directory_iterator(folder / f, ec))
			if (e.is_regular_file(ec))
				add(std::string(f) + "/" + e.path().filename().string());
	return files;
}
static void Gather(std::vector<std::string> &into, std::vector<std::string> more) {
	for (std::string &s : more)
		if (into.size() < 64 && !std::ranges::contains(into, s))
			into.push_back(std::move(s));
}

BundleResult ReadFolder(const fs::path &folder, const BundleLimits &limits) {
	std::vector<std::string> skipped;
	BundleResult r = UnpackLook(FilesOf(folder, limits, skipped), limits);
	Gather(r.skipped, std::move(skipped));
	r.folder = folder;
	return r;
}

BundleResult MergeFolder(const Appearance &look, const BundleHashes &base, const fs::path &folder) {
	std::vector<std::string> skipped;
	const BundleFiles disk = FilesOf(folder, {}, skipped);
	BundleFiles merged = PackLook(look);
	const BundleFiles mine = merged;
	for (const auto &[path, bytes] : disk)
		if (const auto it = base.find(path); it == base.end() || it->second != core::HashBytes(bytes.data(), bytes.size()))
			merged[path] = bytes;
	for (const auto &[path, hash] : base)
		if (!disk.contains(path) && !std::ranges::contains(skipped, path) && path != kLook)
			merged.erase(path); // effacé à la main
	BundleResult r = UnpackLook(merged);
	if (!r.look)
		merged[std::string(kLook)] = mine.at(std::string(kLook)), r = UnpackLook(merged), skipped.emplace_back(kLook);
	if (!r.skipped.empty()) { // illisible : la version du Studio reste en place
		std::vector<std::string> bad;
		for (const std::string &path : r.skipped)
			if (const auto it = mine.find(path); it != mine.end() && merged.contains(path))
				merged[path] = it->second, bad.push_back(path);
			else if (merged.erase(path))
				bad.push_back(path);
		r = UnpackLook(merged);
		Gather(r.skipped, std::move(bad));
	}
	Gather(r.skipped, std::move(skipped));
	r.folder = folder;
	return r;
}

uint64_t FolderStamp(const fs::path &folder) {
	std::error_code ec;
	std::map<std::string, std::pair<uint64_t, int64_t>> seen;
	const auto add = [&](const std::string &path) {
		const auto size = fs::file_size(folder / path, ec);
		if (!ec && Known(path))
			seen[path] = {size, fs::last_write_time(folder / path, ec).time_since_epoch().count()};
	};
	add(std::string(kLook));
	for (const std::string_view f : kFolders)
		for (const auto &e : fs::directory_iterator(folder / f, ec))
			add(std::string(f) + "/" + e.path().filename().string());
	uint64_t h = 0;
	for (const auto &[path, v] : seen)
		h = (h ^ core::HashString(path) ^ v.first * 0x9E3779B97F4A7C15ull ^ uint64_t(v.second)) * 0xD6E8FEB86659FD93ull;
	return h;
}

fs::path FreeFolder(const fs::path &parent, std::string_view name) {
	std::string base(name);
	std::ranges::replace(base, ' ', '_');
	base = SafeName(base);
	if (base.empty())
		base = "avatar";
	std::error_code ec;
	for (int i = 1;; ++i)
		if (const fs::path p = parent / (i == 1 ? base : base + "_" + std::to_string(i)); !fs::exists(p, ec))
			return p;
}

// ── Archive ──────────────────────────────────────────────────────────────────

std::string ExportBundle(const Appearance &look, const fs::path &file) {
	archive::VirtualFs content;
	for (auto &[path, bytes] : PackLook(look))
		if (!content.AddFile(String(path), bytes))
			return "ui.avatar.share.export_failed";
	std::error_code ec;
	if (file.has_parent_path())
		fs::create_directories(file.parent_path(), ec);
	return archive::WriteArchiveFile(String(file.string()), archive::Format::ZIP, content) ? "" : "ui.avatar.share.export_failed";
}

BundleResult ReadBundle(const fs::path &file, const BundleLimits &limits) {
	BundleResult r;
	std::error_code ec;
	if (const auto size = fs::file_size(file, ec); ec || size > limits.allBytes) {
		r.error = ec ? "ui.avatar.bundle.unreadable" : "ui.avatar.bundle.too_big";
		return r;
	}
	archive::ReadOptions options;
	options.maxEntrySize = limits.fileBytes;
	options.memoryCacheLimit = limits.allBytes;
	auto opened = archive::Archive::Open(String(file.string()), options);
	if (!opened) {
		r.error = "ui.avatar.bundle.unreadable";
		return r;
	}
	archive::Archive a = std::move(opened).Unwrap();
	if (a.Entries().size() > limits.entries * 4) {
		r.error = "ui.avatar.bundle.too_big";
		return r;
	}
	// Un dossier unique autour du personnage (archive refaite à la main) est ignoré.
	std::string prefix;
	std::vector<std::pair<std::string, archive::VirtualFs::NodeId>> all;
	for (const auto id : a.Fs().Flatten())
		if (a.Fs().Get(id).IsFile()) {
			all.emplace_back(std::string(a.Fs().PathOf(id).CStr()), id);
			const std::string &path = all.back().first;
			if (const size_t slash = path.find('/'); slash != std::string::npos && path.substr(slash + 1) == kLook)
				prefix = path.substr(0, slash + 1);
		}
	if (std::ranges::contains(all, std::string(kLook), &std::pair<std::string, archive::VirtualFs::NodeId>::first))
		prefix.clear();
	BundleFiles files;
	size_t total = 0;
	std::vector<std::string> skipped;
	for (const auto &[full, id] : all) {
		if (!full.starts_with(prefix))
			continue;
		const std::string path = full.substr(prefix.size());
		if (!Known(path) || files.size() >= limits.entries) {
			skipped.push_back(path);
			continue;
		}
		auto bytes = a.Fs().ReadContent(id, std::min(limits.fileBytes, limits.allBytes - total));
		if (!bytes) {
			skipped.push_back(path);
			continue;
		}
		total += bytes.Value().size();
		files.emplace(path, std::move(bytes).Unwrap());
	}
	r = UnpackLook(files, limits);
	Gather(r.skipped, std::move(skipped));
	return r;
}

BundleResult ImportBundle(const fs::path &file, const fs::path &parent, const BundleLimits &limits) {
	BundleResult r = ReadBundle(file, limits);
	if (!r.look)
		return r;
	r.folder = FreeFolder(parent, r.look->name.empty() ? file.stem().string() : r.look->name);
	if (!WriteFolder(*r.look, r.folder)) {
		r.error = "ui.avatar.bundle.not_extracted";
		r.folder.clear();
	}
	return r;
}

} // namespace voxelia::avatar
