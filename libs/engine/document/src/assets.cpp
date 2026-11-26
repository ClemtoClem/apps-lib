// Assets : liens `@asset:`, paquets `.packdb` (import / export).
#include "document/assets.hpp"

#include <charconv>
#include <format>
#include <map>

#include <sql/database.hpp>
#include <sql/table.hpp>

namespace doc {

namespace {

inline constexpr std::string_view kPackageFormat = "apps-lib.packdb";
inline constexpr int kPackageVersion = 1;

sql::Schema MakeSchema(std::initializer_list<sql::ColumnDef> columns) { return sql::Schema{std::vector<sql::ColumnDef>(columns)}; }

std::string_view KindName(AssetKind kind) noexcept { return kind == AssetKind::Font ? "font" : "image"; }
std::optional<AssetKind> ParseKind(std::string_view name) noexcept {
	if (name == "font")
		return AssetKind::Font;
	if (name == "image")
		return AssetKind::Image;
	return std::nullopt;
}

} // namespace

// ── Liens `@asset:` ──

AssetRef ParseAssetLink(std::string_view link) noexcept {
	AssetRef ref;
	if (!link.starts_with(kAssetScheme))
		return ref;
	const std::string_view rest = link.substr(kAssetScheme.size());
	const size_t sep = rest.find(':');
	if (sep == std::string_view::npos) { // @asset:chemin_dans_la_base
		ref.path = std::string(rest);
	} else { // @asset:chemin_package_os:chemin_dans_la_base
		ref.package = std::string(rest.substr(0, sep));
		ref.path = std::string(rest.substr(sep + 1));
	}
	ref.valid = !ref.path.empty();
	return ref;
}

std::string MakeAssetLink(const AssetRef &ref) {
	std::string link(kAssetScheme);
	if (!ref.package.empty()) {
		link += ref.package;
		link += ':';
	}
	link += ref.path;
	return link;
}

// ── Paquets `.packdb` ──

Status SavePackage(const std::vector<Asset> &assets, const std::filesystem::path &path) {
	sql::Database db;
	const bool created = db.CreateTable("meta", MakeSchema({{"key", sql::ColumnType::Text, true}, {"value", sql::ColumnType::Text}})) &&
						 db.CreateTable("assets", MakeSchema({{"id", sql::ColumnType::Int, true},
															   {"path", sql::ColumnType::Text},
															   {"kind", sql::ColumnType::Text},
															   {"mime", sql::ColumnType::Text},
															   {"width", sql::ColumnType::Int},
															   {"height", sql::ColumnType::Int},
															   {"data", sql::ColumnType::Blob}}));
	if (!created)
		return Failure(ErrorCode::Io, "création des tables du paquet impossible");
	sql::Table &meta = *db.GetTable("meta");
	sql::Table &table = *db.GetTable("assets");
	const auto put = [&](std::string_view k, std::string v) { meta.Upsert(sql::Row{sql::Value(k), sql::Value(std::move(v))}); };
	put("format", std::string(kPackageFormat));
	put("version", std::to_string(kPackageVersion));
	std::string error;
	bool ok = true;
	int64_t row = 1;
	for (const Asset &a : assets)
		ok = ok && table.Insert(sql::Row{sql::Value(row++), sql::Value(a.path), sql::Value(std::string(KindName(a.kind))), sql::Value(a.mime),
										sql::Value(a.width), sql::Value(a.height), sql::Value(sql::Blob(a.data))},
							   &error);
	if (!ok)
		return Failure(ErrorCode::Io, std::format("écriture du paquet : {}", error));
	if (!db.SaveSnapshot(path.string()))
		return Failure(ErrorCode::Io, std::format("écriture de {} impossible", path.string()));
	return Success();
}

DocResult<std::vector<Asset>> LoadPackage(const std::filesystem::path &path) {
	sql::Database db;
	if (auto loaded = db.LoadSnapshot(path.string()); !loaded)
		return Failure(ErrorCode::Corrupt, loaded.Error());
	// Meta : format.
	std::string format, version;
	if (const sql::Table *meta = db.GetTable("meta")) {
		const int key = meta->GetSchema().Find("key"), value = meta->GetSchema().Find("value");
		if (key >= 0 && value >= 0)
			meta->Scan([&](sql::RowId r) {
				const std::string_view k = meta->GetText(r, key);
				if (k == "format")
					format = std::string(meta->GetText(r, value));
				else if (k == "version")
					version = std::string(meta->GetText(r, value));
				return true;
			});
	}
	if (format != kPackageFormat)
		return Failure(ErrorCode::Corrupt, "ce fichier n'est pas un paquet .packdb");
	const sql::Table *table = db.GetTable("assets");
	if (!table)
		return Failure(ErrorCode::Corrupt, "table « assets » absente");
	const int id = table->GetSchema().Find("id"), pathCol = table->GetSchema().Find("path"), kindCol = table->GetSchema().Find("kind"),
			  mimeCol = table->GetSchema().Find("mime"), widthCol = table->GetSchema().Find("width"), heightCol = table->GetSchema().Find("height"),
			  dataCol = table->GetSchema().Find("data");
	if (pathCol < 0 || kindCol < 0 || dataCol < 0)
		return Failure(ErrorCode::Corrupt, "table « assets » incomplète");
	std::vector<Asset> assets;
	std::string error;
	table->Scan([&](sql::RowId r) {
		const auto kind = ParseKind(table->GetText(r, kindCol));
		if (!kind) {
			error = "asset de type inconnu";
			return false;
		}
		Asset a;
		a.path = std::string(table->GetText(r, pathCol));
		a.kind = *kind;
		if (mimeCol >= 0)
			a.mime = std::string(table->GetText(r, mimeCol));
		if (widthCol >= 0)
			a.width = uint32_t(table->Get(r, widthCol).AsInt());
		if (heightCol >= 0)
			a.height = uint32_t(table->Get(r, heightCol).AsInt());
		const sql::Value dataValue = table->Get(r, dataCol); // copie : le span doit survivre au temporaire
		const auto blob = dataValue.AsBlob();
		a.data.assign(blob.begin(), blob.end());
		assets.push_back(std::move(a));
		return true;
	});
	if (!error.empty())
		return Failure(ErrorCode::Corrupt, error);
	return Ok(std::move(assets));
}

} // namespace doc
