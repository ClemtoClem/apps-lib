// Module `storage` : fichiers d'un seul dossier (Options::storage), pour du code tiers.
//
//   const storage = import "storage"
//   let scores = storage.load("scores.json", {})      # JSON, défaut si absent
//   scores[joueur] = 12
//   storage.save("scores.json", scores)
//   storage.write("journal/2026-12-01.txt", "…")      # sous-dossiers permis
//
// Les noms sont relatifs au dossier, faits de lettres, chiffres, « _ », « - », « . » et « / » ;
// « .. », un chemin absolu ou un composant vide sont refusés. La taille totale du dossier est
// plafonnée (Options::storageQuota).
#include <fstream>
#include <iterator>
#include <system_error>

#include "internal.hpp"

namespace stdlib {

namespace {

namespace fs = std::filesystem;

constexpr size_t kMaxName = 160;

/// Chemin confiné de `name`, ou l'erreur expliquant le refus.
Result<fs::path, std::string> Resolve(const Session &s, std::string_view name) {
	if (name.empty() || name.size() > kMaxName)
		return Err(std::format("storage : nom invalide « {} » (1 à {} caractères)", name, kMaxName));
	if (name.front() == '/' || name.back() == '/')
		return Err(std::format("storage : nom invalide « {} »", name));
	size_t start = 0;
	while (start <= name.size()) {
		const size_t slash = name.find('/', start);
		const std::string_view part = name.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
		if (part.empty() || part == "." || part == "..")
			return Err(std::format("storage : nom invalide « {} »", name));
		for (const char c : part)
			if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'))
				return Err(std::format("storage : caractère interdit '{}' dans « {} »", c, name));
		if (slash == std::string_view::npos)
			break;
		start = slash + 1;
	}
	return Ok(s.options.storage / fs::path(std::string(name)));
}

uint64_t UsedBytes(const fs::path &root) {
	uint64_t total = 0;
	std::error_code ec;
	for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
		if (it->is_regular_file(ec))
			total += it->file_size(ec);
	return total;
}

Result<Value, std::string> Store(const Session &s, std::string_view name, std::string_view data, bool append) {
	auto p = Resolve(s, name);
	if (!p)
		return Err(p.Error());
	std::error_code ec;
	const uint64_t previous = !append && fs::is_regular_file(p.Value(), ec) ? fs::file_size(p.Value(), ec) : 0;
	if (UsedBytes(s.options.storage) - previous + data.size() > s.options.storageQuota)
		return Err(std::format("storage : quota dépassé ({} Mo)", s.options.storageQuota >> 20));
	fs::create_directories(p.Value().parent_path(), ec);
	std::ofstream f(p.Value(), std::ios::binary | (append ? std::ios::app : std::ios::trunc));
	f.write(data.data(), static_cast<std::streamsize>(data.size()));
	if (!f)
		return Err(std::format("storage : écriture impossible de « {} »", name));
	return Ok(Value(true));
}

std::optional<std::string> Load(const fs::path &p) {
	std::ifstream f(p, std::ios::binary);
	if (!f)
		return std::nullopt;
	return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

} // namespace

void RegisterStorage(Registrar &vm, const std::shared_ptr<Session> &session) {
	vm.RegisterNativeModule("storage", [session](script::Interpreter &) {
		return Table("storage")
			// storage.read(nom [, défaut]) → texte, ou `défaut` (nil) si absent.
			.Fn("read", [session](std::string name, Value fallback) -> Result<Value, std::string> {
				auto p = Resolve(*session, name);
				if (!p)
					return Err(p.Error());
				auto text = Load(p.Value());
				return Ok(text ? Value(std::move(*text)) : fallback);
			})
			.Fn("write", [session](std::string name, Value text) { return Store(*session, name, text.ToString(), false); })
			.Fn("append", [session](std::string name, Value text) { return Store(*session, name, text.ToString(), true); })
			// storage.load(nom [, défaut]) / storage.save(nom, valeur) : valeurs en JSON.
			.Fn("load", [session](std::string name, Value fallback) -> Result<Value, std::string> {
				auto p = Resolve(*session, name);
				if (!p)
					return Err(p.Error());
				auto text = Load(p.Value());
				if (!text)
					return Ok(fallback);
				auto j = dataio::ParseJson(*text);
				if (!j)
					return Err(std::format("storage : « {} » n'est pas du JSON valide", name));
				return Ok(FromJson(j.Value()));
			})
			.Fn("save", [session](std::string name, Value v) { return Store(*session, name, dataio::WriteJson(ToJson(v), 2).CStr(), false); })
			.Fn("exists", [session](std::string name) -> Result<Value, std::string> {
				auto p = Resolve(*session, name);
				if (!p)
					return Err(p.Error());
				std::error_code ec;
				return Ok(Value(fs::is_regular_file(p.Value(), ec)));
			})
			.Fn("remove", [session](std::string name) -> Result<Value, std::string> {
				auto p = Resolve(*session, name);
				if (!p)
					return Err(p.Error());
				std::error_code ec;
				return Ok(Value(fs::remove(p.Value(), ec)));
			})
			// storage.list() → noms relatifs des fichiers, triés.
			.Fn("list", [session] {
				std::vector<std::string> names;
				std::error_code ec;
				for (auto it = fs::recursive_directory_iterator(session->options.storage, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
					if (it->is_regular_file(ec))
						names.push_back(it->path().lexically_relative(session->options.storage).generic_string());
				std::ranges::sort(names);
				List out(names.begin(), names.end());
				return Value(std::move(out));
			})
			.Fn("used", [session] { return static_cast<double>(UsedBytes(session->options.storage)); })
			.Fn("quota", [session] { return static_cast<double>(session->options.storageQuota); })
			.Build();
	});
}

} // namespace stdlib
