// Modules `fs` (fichiers et dossiers) et `path` (chemins).
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <glob.h>

#include "internal.hpp"

namespace stdlib {

namespace fsys = std::filesystem;

namespace {

Result<std::string, std::string> ReadAll(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return Err(std::format("lecture impossible : {}", path));
	return Ok(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
}

Result<Value, std::string> WriteAll(const std::string &path, std::string_view data, bool append) {
	std::error_code ec;
	if (const fsys::path parent = fsys::path(path).parent_path(); !parent.empty())
		fsys::create_directories(parent, ec);
	std::ofstream out(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
	out.write(data.data(), static_cast<std::streamsize>(data.size()));
	if (!out)
		return Err(std::format("écriture impossible : {}", path));
	return Ok(Value(static_cast<double>(data.size())));
}

List Lines(std::string_view text) {
	List lines;
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string_view::npos)
			end = text.size();
		std::string_view line = text.substr(start, end - start);
		if (!line.empty() && line.back() == '\r')
			line.remove_suffix(1);
		lines.emplace_back(line);
		start = end + 1;
	}
	return lines;
}

double MTime(const fsys::path &p) {
	std::error_code ec;
	const auto t = fsys::last_write_time(p, ec);
	if (ec)
		return 0;
	const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
	return std::chrono::duration<double>(sys.time_since_epoch()).count();
}

} // namespace

void RegisterFiles(Registrar &vm) {
	vm.RegisterNativeModule("fs", [](script::Interpreter &) {
		return Table("fs")
			.Fn("read", [](std::string path) { return ReadAll(path); })
			.Fn("write", [](std::string path, Value data) { return WriteAll(path, data.ToString(), false); })
			.Fn("append", [](std::string path, Value data) { return WriteAll(path, data.ToString(), true); })
			.Fn("read_lines", [](std::string path) -> Result<Value, std::string> {
				auto text = ReadAll(path);
				if (!text)
					return Err(text.Error());
				return Ok(Value(Lines(text.Value())));
			})
			.Fn("write_lines", [](std::string path, Value lines) {
				std::string text;
				if (const List *l = lines.AsList())
					for (const Value &v : *l)
						text += v.ToString() + "\n";
				return WriteAll(path, text, false);
			})
			.Fn("read_bytes", [](std::string path) -> Result<Value, std::string> {
				auto data = ReadAll(path);
				if (!data)
					return Err(data.Error());
				List bytes;
				bytes.reserve(data.Value().size());
				for (const char c : data.Value())
					bytes.emplace_back(static_cast<double>(static_cast<unsigned char>(c)));
				return Ok(Value(std::move(bytes)));
			})
			.Fn("write_bytes", [](std::string path, Value bytes) {
				std::string data;
				if (const List *l = bytes.AsList())
					for (const Value &v : *l)
						data.push_back(static_cast<char>(static_cast<uint8_t>(v.AsInt())));
				return WriteAll(path, data, false);
			})
			.Fn("exists", [](std::string path) {
				std::error_code ec;
				return fsys::exists(path, ec);
			})
			.Fn("is_file", [](std::string path) {
				std::error_code ec;
				return fsys::is_regular_file(path, ec);
			})
			.Fn("is_dir", [](std::string path) {
				std::error_code ec;
				return fsys::is_directory(path, ec);
			})
			.Fn("size", [](std::string path) {
				std::error_code ec;
				const auto n = fsys::file_size(path, ec);
				return ec ? -1.0 : static_cast<double>(n);
			})
			.Fn("mtime", [](std::string path) { return MTime(path); })
			.Fn("list", [](std::optional<std::string> dir) -> Result<Value, std::string> {
				std::error_code ec;
				std::vector<std::string> names;
				for (const auto &e : fsys::directory_iterator(dir.value_or("."), ec))
					names.push_back(e.path().filename().string());
				if (ec)
					return Err(std::format("dossier illisible : {}", dir.value_or(".")));
				std::ranges::sort(names);
				List l;
				for (std::string &n : names)
					l.emplace_back(std::move(n));
				return Ok(Value(std::move(l)));
			})
			// fs.walk(dossier) → chemins relatifs de tous les fichiers (récursif, triés).
			.Fn("walk", [](std::optional<std::string> dir) -> Result<Value, std::string> {
				const fsys::path root = dir.value_or(".");
				std::error_code ec;
				std::vector<std::string> files;
				for (auto it = fsys::recursive_directory_iterator(root, fsys::directory_options::skip_permission_denied, ec);
					 !ec && it != fsys::recursive_directory_iterator(); it.increment(ec))
					if (it->is_regular_file())
						files.push_back(fsys::relative(it->path(), root).string());
				if (ec)
					return Err(std::format("parcours impossible : {}", root.string()));
				std::ranges::sort(files);
				List l;
				for (std::string &f : files)
					l.emplace_back(std::move(f));
				return Ok(Value(std::move(l)));
			})
			// fs.glob("src/*.cpp") → chemins correspondant au motif (triés).
			.Fn("glob", [](std::string pattern) {
				glob_t g{};
				List l;
				if (glob(pattern.c_str(), 0, nullptr, &g) == 0)
					for (size_t i = 0; i < g.gl_pathc; ++i)
						l.emplace_back(std::string(g.gl_pathv[i]));
				globfree(&g);
				return Value(std::move(l));
			})
			.Fn("mkdir", [](std::string path) {
				std::error_code ec;
				fsys::create_directories(path, ec);
				return fsys::is_directory(path, ec);
			})
			// fs.remove(chemin) : fichier ou dossier (récursif) ; rend le nombre d'éléments supprimés.
			.Fn("remove", [](std::string path) {
				std::error_code ec;
				const auto n = fsys::remove_all(path, ec);
				return ec ? 0.0 : static_cast<double>(n);
			})
			.Fn("rename", [](std::string from, std::string to) {
				std::error_code ec;
				fsys::rename(from, to, ec);
				return !ec;
			})
			.Fn("copy", [](std::string from, std::string to) {
				std::error_code ec;
				fsys::copy(from, to, fsys::copy_options::recursive | fsys::copy_options::overwrite_existing, ec);
				return !ec;
			})
			.Fn("temp_dir", [] { return fsys::temp_directory_path().string(); })
			.Fn("cwd", [] { return fsys::current_path().string(); })
			.Build();
	});

	vm.RegisterNativeModule("path", [](script::Interpreter &) {
		return Table("path")
			.Raw("join", [](script::Interpreter &, Args a) -> R {
				fsys::path p;
				for (const Value &v : a)
					p /= std::string(v.ToString());
				return Ok(Value(p.string()));
			})
			.Fn("dirname", [](std::string p) { return fsys::path(p).parent_path().string(); })
			.Fn("basename", [](std::string p) { return fsys::path(p).filename().string(); })
			.Fn("stem", [](std::string p) { return fsys::path(p).stem().string(); })
			.Fn("ext", [](std::string p) { return fsys::path(p).extension().string(); })
			.Fn("with_ext", [](std::string p, std::string ext) { return fsys::path(p).replace_extension(ext).string(); })
			.Fn("abs", [](std::string p) {
				std::error_code ec;
				return fsys::absolute(p, ec).lexically_normal().string();
			})
			.Fn("normalize", [](std::string p) { return fsys::path(p).lexically_normal().string(); })
			.Fn("relative", [](std::string p, std::string base) { return fsys::path(p).lexically_relative(base).string(); })
			.Fn("is_abs", [](std::string p) { return fsys::path(p).is_absolute(); })
			.Fn("split", [](std::string p) {
				List parts;
				for (const fsys::path &part : fsys::path(p))
					parts.emplace_back(part.string());
				return Value(std::move(parts));
			})
			.Build();
	});
}

} // namespace stdlib
