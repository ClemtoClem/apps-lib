// Voxelia — modules Script `structure.*` (presse-papiers de blocs, formes, formules, fichiers)
// et `formula.*` (expressions mathématiques). Les opérations sont dans world/structures.cpp et
// scripting/formula.cpp (pures, testées) ; ce fichier les relie au monde et aux fichiers.
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>

#include <i18n/i18n.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/scripting/formula.hpp"

namespace voxelia {

using script::Value;
using Args = std::span<const Value>;
using R = Result<Value, std::string>;

namespace {

const Value &Arg(Args a, size_t i) {
	static const Value nil;
	return i < a.size() ? a[i] : nil;
}
int IntArg(Args a, size_t i, int def = 0) { return i < a.size() ? int(std::floor(a[i].AsNumber(def))) : def; }

Value Vec(const math::IVec3 &v) { return Value(script::Map{{"x", Value(v.x)}, {"y", Value(v.y)}, {"z", Value(v.z)}}); }

Value Info(const Clip &c) {
	return Value(script::Map{{"size", Vec(c.size)}, {"anchor", Vec(c.anchor)}, {"blocks", Value(double(c.Blocks()))}, {"containers", Value(0.0)}});
}

Value Failure(std::string message) { return Value(script::Map{{"ok", Value(false)}, {"error", Value(std::move(message))}}); }

/// Axe d'un argument : « x », « y », « z » (ou 0, 1, 2) ; −1 sinon.
int AxisArg(const Value &v) {
	if (v.IsNumber())
		return std::clamp(v.AsInt(), -1, 2);
	const std::string_view s = v.AsString();
	return s == "x" ? 0 : s == "y" ? 1 : s == "z" ? 2 : -1;
}

/// Nom de fichier sûr (relatif, sans « .. ») ; extension par défaut « .vxs.json ».
std::optional<std::string> SafeFile(std::string_view file) {
	if (file.empty() || file.find("..") != std::string_view::npos || file.front() == '/' || file.find('\\') != std::string_view::npos ||
		file.find(':') != std::string_view::npos)
		return std::nullopt;
	std::string f(file);
	if (StructureFormat(f).empty())
		f += ".vxs.json";
	return f;
}

} // namespace

void ScriptHost::BindStructures() {
	Game &g = m_game;
	auto clips = [&g]() -> std::map<std::string, Clip, std::less<>> & { return g.Clips(); };
	auto find = [clips](const Value &name) -> Clip * {
		auto &m = clips();
		const auto it = m.find(name.ToString());
		return it == m.end() ? nullptr : &it->second;
	};
	// Bloc par nom (« stone » → « core:stone ») ; vide si inconnu.
	auto resolve = [&g](std::string_view name) -> std::optional<voxel::BlockId> {
		if (name.empty())
			return std::nullopt;
		if (name == "air" || name == "core:air")
			return voxel::kAir;
		const std::string full = voxel::BlockRegistry::Qualify(std::string(name), "core");
		const voxel::BlockId id = g.GetContent().blocks.Find(full);
		return id == voxel::kAir ? std::nullopt : std::optional<voxel::BlockId>(id);
	};
	auto namer = [&g](voxel::BlockId id) { return g.GetContent().blocks.Get(id).name; };

	// ── Assemblages mobiles : un presse-papiers devient une entité (world.*) ──
	m_vm.RegisterModule("world", {
		// world.spawn_structure(presse-papiers, x, y, z [, emporte le joueur]) → entité (coin minimal), nil si vide.
		{"spawn_structure", [find, &g, this](script::Interpreter &, Args a) -> R {
			 const Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Value());
			 const ecs::Entity e = g.SpawnAssembly(*c, {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())},
												   Arg(a, 4).IsNil() || Arg(a, 4).Truthy());
			 return Ok(e ? EntityValue(e) : Value());
		 }},
		// world.structure_set(entité, x, y, z, bloc) : change un bloc de l'assemblage (cellule locale).
		{"structure_set", [resolve, &g, this](script::Interpreter &, Args a) -> R {
			 const auto id = resolve(Arg(a, 4).AsString());
			 if (!id)
				 return Ok(Value(false));
			 return Ok(Value(g.SetAssemblyBlock(ToEntity(Arg(a, 0)), {Arg(a, 1).AsInt(), Arg(a, 2).AsInt(), Arg(a, 3).AsInt()}, *id)));
		 }},
	});

	m_vm.RegisterModule("structure", {
		{"exists", [find](script::Interpreter &, Args a) -> R { return Ok(Value(find(Arg(a, 0)) != nullptr)); }},
		{"info", [find](script::Interpreter &, Args a) -> R {
			 const Clip *c = find(Arg(a, 0));
			 return Ok(c ? Info(*c) : Value());
		 }},
		{"forget", [clips](script::Interpreter &, Args a) -> R { return Ok(Value(clips().erase(Arg(a, 0).ToString()) > 0)); }},
		{"duplicate", [clips, find](script::Interpreter &, Args a) -> R {
			 const Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Value(false));
			 Clip copy = *c;
			 clips()[Arg(a, 1).ToString()] = std::move(copy);
			 return Ok(Value(true));
		 }},
		// structure.copy(nom, x0, y0, z0, x1, y1, z1 [, ax, ay, az]) : ancre = (ax, ay, az) du monde.
		{"copy", [&g, clips](script::Interpreter &, Args a) -> R {
			 const math::IVec3 p0{IntArg(a, 1), IntArg(a, 2), IntArg(a, 3)}, p1{IntArg(a, 4), IntArg(a, 5), IntArg(a, 6)};
			 Clip c = CopyBox(p0, p1, [&g](int x, int y, int z) {
				 return std::pair<voxel::BlockId, uint8_t>{g.World().GetBlock(x, y, z), g.World().GetOrient(x, y, z)};
			 });
			 if (c.Empty())
				 return Err(i18n::Msg("script.structure.error.copy_too_big"));
			 const math::IVec3 lo{std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::min(p0.z, p1.z)};
			 if (a.size() >= 10)
				 c.anchor = math::IVec3{IntArg(a, 7), IntArg(a, 8), IntArg(a, 9)} - lo;
			 Value info = Info(c);
			 clips()[Arg(a, 0).ToString()] = std::move(c);
			 return Ok(info);
		 }},
		// structure.paste(nom, x, y, z [, {keep_air}]) → blocs modifiés.
		{"paste", [&g, find](script::Interpreter &, Args a) -> R {
			 const Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Value(0.0));
			 const Value &opt = Arg(a, 4);
			 const bool keepAir = !opt.IsMap() || opt.Get("keep_air").IsNil() || opt.Get("keep_air").Truthy();
			 const size_t n = PasteClip(*c, {IntArg(a, 1), IntArg(a, 2), IntArg(a, 3)}, keepAir, [&g](int x, int y, int z, voxel::BlockId id, uint8_t o) {
				 return g.World().SetBlock(x, y, z, id, o);
			 });
			 return Ok(Value(double(n)));
		 }},
		// structure.bounds(nom, x, y, z) → {min, max} une fois collée en (x, y, z).
		{"bounds", [find](script::Interpreter &, Args a) -> R {
			 const Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Value());
			 const math::IVec3 lo = math::IVec3{IntArg(a, 1), IntArg(a, 2), IntArg(a, 3)} - c->anchor;
			 return Ok(Value(script::Map{{"min", Vec(lo)}, {"max", Vec(lo + c->size - math::IVec3{1, 1, 1})}}));
		 }},
		{"rotate", [find](script::Interpreter &, Args a) -> R {
			 Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Value());
			 c->RotateY(IntArg(a, 1, 1));
			 return Ok(Info(*c));
		 }},
		{"mirror", [find](script::Interpreter &, Args a) -> R {
			 Clip *c = find(Arg(a, 0));
			 if (!c || AxisArg(Arg(a, 1)) < 0)
				 return Ok(Value());
			 c->Mirror(AxisArg(Arg(a, 1)));
			 return Ok(Info(*c));
		 }},
		{"hollow", [find](script::Interpreter &, Args a) -> R {
			 Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Value());
			 c->Hollow(a.size() > 1 ? AxisArg(Arg(a, 1)) : -1);
			 return Ok(Info(*c));
		 }},
		{"set_anchor", [find](script::Interpreter &, Args a) -> R {
			 if (Clip *c = find(Arg(a, 0)))
				 c->anchor = {IntArg(a, 1), IntArg(a, 2), IntArg(a, 3)};
			 return Ok(Value());
		 }},
		// structure.box(nom, sx, sy, sz, bloc) : parallélépipède plein.
		{"box", [clips, resolve](script::Interpreter &, Args a) -> R {
			 const math::IVec3 size{std::max(1, IntArg(a, 1)), std::max(1, IntArg(a, 2)), std::max(1, IntArg(a, 3))};
			 if (size_t(size.x) * size_t(size.y) * size_t(size.z) > size_t(16) << 20)
				 return Err(i18n::Msg("script.structure.error.box_too_big"));
			 const auto id = resolve(Arg(a, 4).AsString());
			 if (!id)
				 return Err(i18n::Msg("script.error.unknown_block", Arg(a, 4).AsString()));
			 Clip c;
			 c.Resize(size, *id);
			 Value info = Info(c);
			 clips()[Arg(a, 0).ToString()] = std::move(c);
			 return Ok(info);
		 }},
		// structure.plot(nom, spec) → {ok, error, size, blocks} : formule à la mathplot.
		{"plot", [clips, resolve](script::Interpreter &, Args a) -> R {
			 const Value &s = Arg(a, 1);
			 if (!s.IsMap())
				 return Ok(Failure(i18n::Msg("script.usage.structure_plot")));
			 const auto block = resolve(s.Get("block").AsString());
			 if (!block)
				 return Ok(Failure(i18n::Msg("script.error.unknown_block", s.Get("block").AsString())));
			 PlotSpec spec;
			 spec.kind = s.Get("kind").IsString() ? std::string(s.Get("kind").AsString()) : std::string("implicit");
			 spec.expression = std::string(s.Get("expression").AsString());
			 spec.x = std::string(s.Get("x").AsString());
			 spec.y = std::string(s.Get("y").AsString());
			 spec.z = std::string(s.Get("z").AsString());
			 spec.hollow = s.Get("hollow").Truthy();
			 spec.zUp = s.Get("z_up").Truthy();
			 spec.scale = s.Get("scale").AsNumber(1);
			 spec.timeLimit = s.Get("time_limit").AsNumber(10);
			 if (const Value box = s.Get("box"); box.IsList() && box.AsList()->size() == 6)
				 for (size_t i = 0; i < 6; ++i)
					 spec.box[i] = int(std::floor((*box.AsList())[i].AsNumber()));
			 if (const Value m = s.Get("max_size"); m.IsList() && m.AsList()->size() == 3)
				 spec.maxSize = {(*m.AsList())[0].AsInt(256), (*m.AsList())[1].AsInt(256), (*m.AsList())[2].AsInt(256)};
			 // Intervalles des paramètres [début, fin, échantillons] ; une courbe accepte « t » ou « u ».
			 const char *names[3] = {"u", "v", "w"};
			 for (int d = 0; d < 3; ++d) {
				 Value r = s.Get(names[d]);
				 if (d == 0 && s.Get("t").IsList())
					 r = s.Get("t");
				 if (r.IsList() && r.AsList()->size() >= 2) {
					 spec.range[d][0] = (*r.AsList())[0].AsNumber();
					 spec.range[d][1] = (*r.AsList())[1].AsNumber();
					 if (r.AsList()->size() >= 3)
						 spec.range[d][2] = (*r.AsList())[2].AsNumber(32);
				 }
			 }
			 auto c = Plot(spec, *block);
			 if (!c)
				 return Ok(Failure(c.Error()));
			 const math::IVec3 size = c.Value().size;
			 const size_t blocks = c.Value().Blocks();
			 clips()[Arg(a, 0).ToString()] = std::move(c.Value());
			 return Ok(Value(script::Map{{"ok", Value(true)}, {"size", Vec(size)}, {"blocks", Value(double(blocks))}}));
		 }},
		// ── Fichiers : monde (structures/) ou dossier d'échange (shared = true) ──
		{"directory", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.StructuresDir(Arg(a, 0).Truthy()).string())); }},
		{"list", [&g](script::Interpreter &, Args a) -> R {
			 std::vector<std::string> files;
			 std::error_code ec;
			 for (const auto &e : fs::directory_iterator(g.StructuresDir(Arg(a, 0).Truthy()), ec))
				 if (e.is_regular_file() && !StructureFormat(e.path().filename().string()).empty())
					 files.push_back(e.path().filename().string());
			 std::ranges::sort(files);
			 script::List l;
			 for (std::string &f : files)
				 l.emplace_back(std::move(f));
			 return Ok(Value(std::move(l)));
		 }},
		// structure.delete(fichier [, échange]) → {ok, error}.
		{"delete", [&g](script::Interpreter &, Args a) -> R {
			 const auto file = SafeFile(Arg(a, 0).AsString());
			 if (!file)
				 return Ok(Failure(i18n::Msg("script.structure.error.bad_file_name", Arg(a, 0).AsString())));
			 std::error_code ec;
			 if (!fs::remove(g.StructuresDir(Arg(a, 1).Truthy()) / *file, ec))
				 return Ok(Failure(i18n::Msg("script.structure.error.not_found", *file)));
			 return Ok(Value(script::Map{{"ok", Value(true)}}));
		 }},
		// structure.save(nom, fichier [, échange]) → {ok, path, error} ; format d'après l'extension.
		{"save", [&g, find, namer](script::Interpreter &, Args a) -> R {
			 const Clip *c = find(Arg(a, 0));
			 if (!c)
				 return Ok(Failure(i18n::Msg("script.structure.error.empty_clipboard")));
			 const auto file = SafeFile(Arg(a, 1).AsString());
			 if (!file)
				 return Ok(Failure(i18n::Msg("script.structure.error.bad_file_name", Arg(a, 1).AsString())));
			 auto text = WriteStructure(*c, StructureFormat(*file), namer);
			 if (!text)
				 return Ok(Failure(text.Error()));
			 const fs::path dir = g.StructuresDir(Arg(a, 2).Truthy());
			 std::error_code ec;
			 fs::create_directories(dir, ec);
			 const fs::path path = dir / *file;
			 std::ofstream out(path, std::ios::binary);
			 out << text.Value();
			 if (!out)
				 return Ok(Failure(i18n::Msg("script.structure.error.write_failed", path.string())));
			 return Ok(Value(script::Map{{"ok", Value(true)}, {"path", Value(path.string())}}));
		 }},
		// structure.load(fichier | id de structure de mod, nom [, échange]) → {ok, error, size, blocks, unknown}.
		{"load", [&g, clips, resolve](script::Interpreter &, Args a) -> R {
			 const std::string request(Arg(a, 0).AsString());
			 std::vector<std::string> unknown;
			 Result<Clip, std::string> clip = Err(std::string());
			 if (const voxel::Structure *st = request.find(':') != std::string::npos ? g.GetContent().mods.FindStructure(request) : nullptr) {
				 // Structure déclarée par un mod (world/structures.json).
				 dataio::NodePtr root = dataio::Node::MakeObject(), palette = dataio::Node::MakeObject(), layers = dataio::Node::MakeArray();
				 for (const auto &[ch, name] : st->palette)
					 palette->Set(std::string(1, ch), dataio::Node::MakeString(name));
				 for (const auto &layer : st->layers) {
					 dataio::NodePtr rows = dataio::Node::MakeArray();
					 for (const std::string &row : layer)
						 rows->Push(dataio::Node::MakeString(row));
					 layers->Push(rows);
				 }
				 root->Set("palette", palette);
				 root->Set("layers", layers);
				 clip = ReadStructure(dataio::WriteJson(root, -1).CStr(), "json", resolve, unknown);
				 if (clip)
					 clip.Value().anchor = {st->anchor[0], st->anchor[1], st->anchor[2]};
			 } else {
				 const auto file = SafeFile(request);
				 if (!file)
					 return Ok(Failure(i18n::Msg("script.structure.error.bad_file_name", request)));
				 const fs::path path = g.StructuresDir(Arg(a, 2).Truthy()) / *file;
				 std::ifstream in(path, std::ios::binary);
				 if (!in)
					 return Ok(Failure(i18n::Msg("script.structure.error.file_not_found", path.string())));
				 const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
				 clip = ReadStructure(text, StructureFormat(*file), resolve, unknown);
			 }
			 if (!clip)
				 return Ok(Failure(clip.Error()));
			 const math::IVec3 size = clip.Value().size;
			 const size_t blocks = clip.Value().Blocks();
			 clips()[Arg(a, 1).ToString()] = std::move(clip.Value());
			 script::List names;
			 for (std::string &n : unknown)
				 names.emplace_back(std::move(n));
			 return Ok(Value(script::Map{{"ok", Value(true)}, {"size", Vec(size)}, {"blocks", Value(double(blocks))}, {"unknown", Value(std::move(names))}}));
		 }},
	});

	// ── formula.* : expressions mathématiques (mêmes règles que structure.plot) ──
	m_vm.RegisterModule("formula", {
		// formula.check(texte, [variables]) → nil si correcte, sinon le message d'erreur.
		{"check", [](script::Interpreter &, Args a) -> R {
			 std::vector<std::string> vars;
			 if (Arg(a, 1).IsList())
				 for (const Value &v : *Arg(a, 1).AsList())
					 vars.emplace_back(v.AsString());
			 std::string error = formula::Check(Arg(a, 0).ToString(), vars);
			 return Ok(error.empty() ? Value() : Value(std::move(error)));
		 }},
		// formula.eval(texte [, {x: 1, …}]) → nombre.
		{"eval", [](script::Interpreter &, Args a) -> R {
			 std::vector<std::string> vars;
			 std::vector<double> values;
			 if (Arg(a, 1).IsMap())
				 for (const auto &[k, v] : *Arg(a, 1).AsMap()) {
					 vars.push_back(k);
					 values.push_back(v.AsNumber());
				 }
			 auto p = formula::Program::Compile(Arg(a, 0).ToString(), vars);
			 if (!p)
				 return Err(i18n::Msg("script.formula.error.prefix", p.Error()));
			 return Ok(Value(p.Value().Eval(values)));
		 }},
	});
}

} // namespace voxelia
