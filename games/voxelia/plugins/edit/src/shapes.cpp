// Formes (« sphere », « cone »…) et formules, construites dans un presse-papiers puis posées.
#include "edit.hpp"

namespace edit {

namespace {

bool Flat(std::string_view kind) { return kind == "circle" || kind == "ellipse" || kind == "rectangle"; }
bool Boxy(std::string_view kind) { return kind == "parallelepiped" || kind == "rectangle"; }

/// Taille de la forme en blocs ; une forme plate a un bloc d'épaisseur selon son axe.
Cell SizeOf(const Shape &s) {
	const Cell n = s.size;
	if (s.kind == "line")
		return {std::abs(s.to.x) + 1, std::abs(s.to.y) + 1, std::abs(s.to.z) + 1};
	if (s.kind == "sphere")
		return {n.x, n.x, n.x};
	if (s.kind == "torus")
		return {n.x, n.y, n.x};
	const Cell full = s.kind == "circle" ? Cell{n.x, n.x, n.x} : n;
	if (!Flat(s.kind))
		return full;
	return s.axis == "x" ? Cell{1, full.y, full.z} : s.axis == "z" ? Cell{full.x, full.y, 1} : Cell{full.x, 1, full.z};
}

/// Coordonnée normalisée (−1..1) sur `n` cellules, centrée ; une taille paire a son centre entre deux cellules.
std::string Centred(std::string_view v, int n) { return std::format("(({}-{})/{})", v, n % 2 == 0 ? 0.5 : 0.0, n / 2.0); }
/// Même chose en hauteur : la forme est posée sur le sol (y de 0 à n − 1).
std::string FromBase(int n) { return std::format("((y-{})/{})", (n - 1) / 2.0, n / 2.0); }
int Low(int n) { return -((n - 1) / 2); }

/// Inéquation de la forme ; vide si elle est inconnue.
std::string Expression(const Shape &s, Cell n) {
	const std::string x = Centred("x", n.x), y = FromBase(n.y), z = Centred("z", n.z);
	const std::string up = std::format("(({}-y)/{})", n.y, n.y), base = std::format("((y+0.5)/{})", n.y); // 1 → 0 et 0 → 1 vers le haut
	if (s.kind == "sphere" || s.kind == "ellipsoid")
		return std::format("{}^2+{}^2+{}^2 <= 1", x, y, z);
	if (s.kind == "cylinder" || s.kind == "circle" || s.kind == "ellipse")
		return s.axis == "x" ? std::format("{}^2+{}^2 <= 1", y, z) : s.axis == "z" ? std::format("{}^2+{}^2 <= 1", x, y) : std::format("{}^2+{}^2 <= 1", x, z);
	if (s.kind == "cone")
		return std::format("{}^2+{}^2 <= {}^2", x, z, up);
	if (s.kind == "pyramid")
		return std::format("max(abs({}), abs({})) <= {}", x, z, up);
	if (s.kind == "dome")
		return std::format("{}^2+{}^2+{}^2 <= 1", x, z, base);
	if (s.kind == "torus") {
		const double half = n.x / 2.0, r = n.y / 2.0;
		return std::format("(sqrt(({}*{})^2+({}*{})^2)-{})^2+({}*{})^2 <= {}^2", x, half, z, half, half - r, y, r, r);
	}
	return {};
}

/// Construit la forme dans un presse-papiers ; rend un message d'erreur, ou rien.
std::string Build(const std::string &clip, const Shape &s) {
	if (!std::ranges::contains(kShapes, s.kind))
		return i18n::Msg("plugin.edit.msg.shape.unknown", s.kind, Names(kShapes));
	const std::string block = BlockName(s.block);
	if (block.empty())
		return UnknownBlock(s.block);
	const Cell n = SizeOf(s);
	if (n.x < 1 || n.y < 1 || n.z < 1)
		return i18n::Msg("plugin.edit.msg.shape.too_small");
	if (std::string error = TooBig(n, ShapeLimits(), i18n::Msg("plugin.edit.msg.area.shape")); !error.empty())
		return error;
	const bool hollowFlat = s.hollow && Flat(s.kind);
	if (Boxy(s.kind)) {
		structure::MakeBox(clip, n, block);
		structure::SetAnchor(clip, {(n.x - 1) / 2, 0, (n.z - 1) / 2});
		if (s.hollow && !hollowFlat)
			structure::Hollow(clip);
	} else {
		if (s.kind == "torus" && n.x <= n.y)
			return i18n::Msg("plugin.edit.msg.shape.torus_ratio");
		Map spec{{"block", block}, {"z_up", false}, {"max_size", List{n.x, n.y, n.z}}, {"time_limit", Setting("formula_time")}};
		if (s.kind == "line") {
			spec.insert({{"kind", "curve"},
						 {"x", std::format("{}*t", s.to.x)},
						 {"y", std::format("{}*t", s.to.y)},
						 {"z", std::format("{}*t", s.to.z)},
						 {"t", List{0, 1, std::max({n.x, n.y, n.z}) + 1}}});
		} else {
			// Une forme plate est posée dans le plan de son axe : une épaisseur de 1 en 0.
			spec.insert({{"kind", "implicit"},
						 {"expression", Expression(s, n)},
						 {"box", List{Low(n.x), 0, Low(n.z), Low(n.x) + n.x - 1, n.y - 1, Low(n.z) + n.z - 1}},
						 {"hollow", s.hollow && !hollowFlat}});
		}
		if (const auto r = structure::Plot(clip, std::move(spec)); !r.ok)
			return r.error;
	}
	if (hollowFlat)
		structure::Hollow(clip, s.axis);
	return {};
}

/// Pose un presse-papiers, qui devient celui du joueur.
void Place(Entity p, const std::string &clip, Cell at) {
	Remember(p, {structure::Bounds(clip, at)});
	structure::Paste(clip, at, false);
	structure::Duplicate(clip, Clipboard(p));
}

} // namespace

std::string PlaceShape(Entity p, Cell at, const Shape &shape) {
	const std::string clip = "edit:shape:" + PlayerKey(p);
	if (std::string error = Build(clip, shape); !error.empty())
		return error;
	const auto info = structure::Find(clip).value_or(structure::Info{});
	Place(p, clip, at);
	return i18n::Msg("plugin.edit.msg.shape.done", i18n::Msg(std::format("plugin.edit.msg.shape.{}", shape.kind)), SizeText(info.size), info.blocks);
}

std::optional<double> ReadNumber(const Value &raw, std::optional<double> fallback) {
	const std::string written = raw ? raw.ToString() : std::string();
	const std::string_view text = Trim(written);
	if (text.empty())
		return fallback;
	return formula::Check(text, {}).empty() ? std::optional(formula::Eval(text)) : std::nullopt;
}

std::string PlaceFormula(Entity p, Cell at, const Value &v) {
	const std::string block = BlockName(v.Str("block"));
	if (block.empty())
		return UnknownBlock(v.Str("block"));
	const auto scale = ReadNumber(v["scale"], 1);
	if (!scale || *scale <= 0)
		return i18n::Msg("plugin.edit.msg.formula.bad_scale");
	const Cell limit = ShapeLimits();
	Map spec{{"kind", v["kind"]}, {"block", block}, {"z_up", v["z_up"]}, {"hollow", v["hollow"]}, {"scale", *scale}, {"max_size", List{limit.x, limit.y, limit.z}}, {"time_limit", Setting("formula_time")}};
	if (v.Str("kind") == "implicit") {
		if (const std::string error = formula::Check(v.Str("expression"), {"x", "y", "z"}); !error.empty())
			return i18n::Msg("plugin.edit.msg.formula.error", error);
		List box;
		for (const char *bound : {"xmin", "ymin", "zmin", "xmax", "ymax", "zmax"}) {
			const auto n = ReadNumber(v[bound], std::nullopt);
			if (!n)
				return i18n::Msg("plugin.edit.msg.formula.bad_bound", bound);
			box.emplace_back(Floor(*n));
		}
		spec.insert({{"expression", v["expression"]}, {"box", std::move(box)}});
	} else {
		for (const char *axis : {"x", "y", "z"}) {
			if (const std::string error = formula::Check(v.Str(axis), {"u", "v", "w", "t"}); !error.empty())
				return i18n::Msg("plugin.edit.msg.formula.axis_error", axis, error);
			spec.emplace(axis, v[axis]);
		}
		for (const std::string param : {"u", "v", "w"}) {
			const auto a = ReadNumber(v[param + "min"], 0), b = ReadNumber(v[param + "max"], 1), n = ReadNumber(v[param + "n"], 32);
			if (!a || !b || !n)
				return i18n::Msg("plugin.edit.msg.formula.bad_range", param);
			spec.emplace(param, List{*a, *b, Floor(*n)});
		}
	}
	const std::string clip = "edit:plot:" + PlayerKey(p);
	const auto r = structure::Plot(clip, std::move(spec));
	if (!r.ok)
		return r.error;
	Place(p, clip, at);
	return i18n::Msg("plugin.edit.msg.formula.done", SizeText(r.size), r.blocks);
}

} // namespace edit
