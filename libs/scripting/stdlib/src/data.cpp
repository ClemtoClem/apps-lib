// Modules `json`, `csv` et `sql` (données structurées).
#include <cmath>

#include <sql/database.hpp>

#include "internal.hpp"

namespace stdlib {

// ── JSON ↔ valeurs ──────────────────────────────────────────────────────────
Value FromJson(const dataio::NodePtr &j) {
	if (!j || j->IsNone())
		return Value();
	switch (j->type) {
	case dataio::NodeType::BOOL: return Value(j->AsBool());
	case dataio::NodeType::INT: return Value(static_cast<double>(j->AsInt()));
	case dataio::NodeType::FLOAT: return Value(j->AsNumber());
	case dataio::NodeType::STRING: return Value(std::string(j->AsString()));
	case dataio::NodeType::ARRAY: {
		List l;
		for (const dataio::NodePtr &x : j->AsArray())
			l.push_back(FromJson(x));
		return Value(std::move(l));
	}
	case dataio::NodeType::OBJECT: {
		Map m;
		for (const auto &[k, x] : j->AsObject())
			m.insert_or_assign(std::string(k.CStr()), FromJson(x));
		return Value(std::move(m));
	}
	default: return Value();
	}
}

dataio::NodePtr ToJson(const Value &v) {
	switch (v.Type()) {
	case script::ValueType::Bool: return dataio::Node::MakeBool(v.AsBool());
	case script::ValueType::Number: {
		const double d = v.AsNumber();
		if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 9e15)
			return dataio::Node::MakeInt(static_cast<int64_t>(d));
		return dataio::Node::MakeFloat(d);
	}
	case script::ValueType::Text: return dataio::Node::MakeString(std::string(v.AsString()));
	case script::ValueType::Array: {
		dataio::NodePtr a = dataio::Node::MakeArray();
		for (const Value &x : *v.AsList())
			a->Push(ToJson(x));
		return a;
	}
	case script::ValueType::Table: {
		dataio::NodePtr o = dataio::Node::MakeObject();
		for (const auto &[k, x] : *v.AsMap())
			o->Set(k, ToJson(x));
		return o;
	}
	case script::ValueType::Object: { // instance : ses champs
		dataio::NodePtr o = dataio::Node::MakeObject();
		for (const auto &[k, x] : v.AsInstance()->fields)
			o->Set(k, ToJson(x));
		return o;
	}
	default: return dataio::Node::MakeNone();
	}
}

namespace {

// ── CSV (RFC 4180 : guillemets doublés, champs multilignes) ─────────────────
List ParseCsv(std::string_view text, char sep) {
	List rows;
	List row;
	std::string field;
	bool quoted = false, fieldStarted = false;
	auto endField = [&] {
		row.emplace_back(std::move(field));
		field.clear();
		fieldStarted = false;
	};
	auto endRow = [&] {
		endField();
		rows.emplace_back(std::move(row));
		row = List();
	};
	for (size_t i = 0; i < text.size(); ++i) {
		const char c = text[i];
		if (quoted) {
			if (c == '"') {
				if (i + 1 < text.size() && text[i + 1] == '"') {
					field.push_back('"');
					++i;
				} else
					quoted = false;
			} else
				field.push_back(c);
		} else if (c == '"' && !fieldStarted) {
			quoted = true;
			fieldStarted = true;
		} else if (c == sep) {
			endField();
		} else if (c == '\n') {
			endRow();
		} else if (c != '\r') {
			field.push_back(c);
			fieldStarted = true;
		}
	}
	if (fieldStarted || !field.empty() || !row.empty())
		endRow();
	return rows;
}

std::string CsvField(const std::string &s, char sep) {
	if (s.find_first_of(std::string("\"\n\r") + sep) == std::string::npos)
		return s;
	std::string out = "\"";
	for (char c : s)
		out += c == '"' ? std::string("\"\"") : std::string(1, c);
	return out + "\"";
}

char Separator(const std::optional<std::string> &sep) { return sep && !sep->empty() ? (*sep)[0] : ','; }

// ── SQL ─────────────────────────────────────────────────────────────────────
sql::Value ToSql(const Value &v) {
	switch (v.Type()) {
	case script::ValueType::Bool: return sql::Value(v.AsBool());
	case script::ValueType::Number: {
		const double d = v.AsNumber();
		return d == std::floor(d) && std::fabs(d) < 9e15 ? sql::Value(static_cast<int64_t>(d)) : sql::Value(d);
	}
	case script::ValueType::Text: return sql::Value(std::string(v.AsString()));
	case script::ValueType::Nil: return sql::Value();
	default: return sql::Value(std::string(dataio::WriteJson(ToJson(v), -1).CStr()));
	}
}

Value FromSql(const sql::Value &v) {
	switch (v.Type()) {
	case sql::ColumnType::Int: return Value(static_cast<double>(v.AsInt()));
	case sql::ColumnType::Real: return Value(v.AsReal());
	case sql::ColumnType::Text: return Value(std::string(v.AsText()));
	case sql::ColumnType::Blob: return Value(std::format("<blob {} o>", v.AsBlob().size()));
	default: return Value();
	}
}

struct Db {
	sql::Database db;
};

} // namespace

void RegisterData(Registrar &vm) {
	vm.RegisterNativeModule("json", [](script::Interpreter &) {
		return Table("json")
			.Fn("parse", [](std::string text) -> Result<Value, std::string> {
				auto j = dataio::ParseJson(text);
				if (!j)
					return Err(std::format("JSON invalide : {}", j.Error().Format().CStr()));
				return Ok(FromJson(j.Value()));
			})
			// json.stringify(valeur [, indentation]) — indentation < 0 : compact.
			.Fn("stringify", [](Value v, std::optional<double> indent) {
				return std::string(dataio::WriteJson(ToJson(v), static_cast<int>(indent.value_or(-1))).CStr());
			})
			.Build();
	});

	vm.RegisterNativeModule("csv", [](script::Interpreter &) {
		return Table("csv")
			// csv.parse(texte [, séparateur]) → lignes (listes de champs texte).
			.Fn("parse", [](std::string text, std::optional<std::string> sep) { return Value(ParseCsv(text, Separator(sep))); })
			// csv.records(texte [, séparateur]) → tables dont les clés sont la première ligne.
			.Fn("records", [](std::string text, std::optional<std::string> sep) {
				List rows = ParseCsv(text, Separator(sep));
				List out;
				if (rows.empty())
					return Value(std::move(out));
				const List &head = *rows[0].AsList();
				for (size_t r = 1; r < rows.size(); ++r) {
					Map m;
					const List &row = *rows[r].AsList();
					for (size_t c = 0; c < head.size(); ++c)
						m.insert_or_assign(head[c].ToString(), c < row.size() ? row[c] : Value(""));
					out.emplace_back(std::move(m));
				}
				return Value(std::move(out));
			})
			// csv.format(lignes [, séparateur]) : listes de valeurs, ou tables (en-tête déduit).
			.Fn("format", [](Value rows, std::optional<std::string> sep) {
				const char s = Separator(sep);
				std::string out;
				const List *l = rows.AsList();
				if (!l)
					return out;
				std::vector<std::string> header;
				if (!l->empty() && (*l)[0].IsMap()) {
					for (const auto &[k, v] : *(*l)[0].AsMap())
						header.push_back(k);
					for (size_t c = 0; c < header.size(); ++c)
						out += (c ? std::string(1, s) : "") + CsvField(header[c], s);
					out += "\n";
				}
				for (const Value &row : *l) {
					if (const Map *m = row.AsMap()) {
						for (size_t c = 0; c < header.size(); ++c) {
							const auto it = m->find(header[c]);
							out += (c ? std::string(1, s) : "") + CsvField(it == m->end() ? std::string() : it->second.ToString(), s);
						}
					} else if (const List *cells = row.AsList()) {
						for (size_t c = 0; c < cells->size(); ++c)
							out += (c ? std::string(1, s) : "") + CsvField((*cells)[c].ToString(), s);
					}
					out += "\n";
				}
				return out;
			})
			.Build();
	});

	vm.RegisterNativeModule("sql", [](script::Interpreter &) {
		auto dbClass = std::make_shared<NativeClass<Db>>("Database");
		dbClass
			// db.exec(requête, paramètres…) → lignes (tables) pour SELECT, sinon nombre de lignes touchées.
			->RawMethod("exec", [](Db &d, Args a, script::Interpreter &) -> R {
				std::vector<sql::Value> params;
				for (size_t i = 1; i < a.size(); ++i)
					params.push_back(ToSql(a[i]));
				auto r = d.db.Execute(Arg(a, 0).AsString(), params);
				if (!r)
					return Err(r.Error());
				const sql::ResultSet &rs = r.Value();
				if (rs.columns.empty())
					return Ok(Value(static_cast<double>(rs.affected)));
				List rows;
				rows.reserve(rs.rows.size());
				for (const sql::Row &row : rs.rows) {
					Map m;
					for (size_t c = 0; c < row.size() && c < rs.columns.size(); ++c)
						m.emplace(rs.columns[c], FromSql(row[c]));
					rows.emplace_back(std::move(m));
				}
				return Ok(Value(std::move(rows)));
			})
			.Method("script", [](Db &d, std::string text) -> Result<Value, std::string> {
				auto r = d.db.ExecuteScript(text);
				if (!r)
					return Err(r.Error());
				return Ok(Value(static_cast<double>(r.Value())));
			})
			.Method("tables", [](Db &d) {
				List l;
				for (const std::string &t : d.db.TableNames())
					l.emplace_back(t);
				return Value(std::move(l));
			})
			.Method("save", [](Db &d, std::string path) { return d.db.SaveSnapshot(path); })
			.Method("load", [](Db &d, std::string path) -> Result<Value, std::string> {
				auto r = d.db.LoadSnapshot(path);
				if (!r)
					return Err(r.Error());
				return Ok(Value(true));
			});
		return Table("sql")
			// sql.open([fichier]) : base en mémoire, rechargée depuis `fichier` s'il existe.
			.Fn("open", [dbClass](std::optional<std::string> path) -> Result<Value, std::string> {
				auto d = std::make_shared<Db>();
				std::error_code ec;
				if (path && std::filesystem::exists(*path, ec))
					if (auto r = d->db.LoadSnapshot(*path); !r)
						return Err(r.Error());
				return Ok(dbClass->Wrap(std::move(d)));
			})
			.Set("Database", Value(dbClass->Class()))
			.Build();
	});
}

} // namespace stdlib
