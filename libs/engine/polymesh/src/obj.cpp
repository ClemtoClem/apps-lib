#include "polymesh/obj.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>

namespace polymesh {

namespace {

std::string_view Word(std::string_view &line) {
	const size_t from = std::min(line.find_first_not_of(" \t\r"), line.size());
	line.remove_prefix(from);
	const size_t to = std::min(line.find_first_of(" \t\r"), line.size());
	const std::string_view word = line.substr(0, to);
	line.remove_prefix(to);
	return word;
}
float Number(std::string_view &line) {
	std::string_view w = Word(line);
	if (w.starts_with('+'))
		w.remove_prefix(1);
	float v = 0.f;
	std::from_chars(w.data(), w.data() + w.size(), v);
	return std::isfinite(v) ? v : 0.f;
}
/// Rang à partir de 1, ou compté depuis la fin s'il est négatif ; −1 s'il ne désigne rien.
int64_t Rank(std::string_view w, size_t size) {
	int64_t v = 0;
	const auto r = std::from_chars(w.data(), w.data() + w.size(), v);
	if (r.ec != std::errc{} || v == 0)
		return -1;
	v = v > 0 ? v - 1 : int64_t(size) + v;
	return v >= 0 && v < int64_t(size) ? v : -1;
}

} // namespace

std::string WriteObj(const Mesh &mesh, std::string_view name, std::span<const std::string> materials) {
	std::string out = std::format("o {}\n", name);
	for (const FVector3 &p : mesh.points)
		out += std::format("v {:.6g} {:.6g} {:.6g}\n", p.x, p.y, p.z);
	std::map<std::pair<float, float>, size_t> known;
	std::vector<std::pair<float, float>> list;
	for (const Face &f : mesh.faces)
		for (const FVector2 &t : f.uv)
			if (known.try_emplace({t.x, t.y}, list.size() + 1).second)
				list.emplace_back(t.x, t.y);
	for (const auto &[u, v] : list) // l'origine d'un .obj est en bas
		out += std::format("vt {:.6g} {:.6g}\n", u, 1.f - v);
	int material = -1, smooth = -1;
	for (const Face &f : mesh.faces) {
		if (int(f.material) != material) {
			material = f.material;
			out += "usemtl " + (f.material < materials.size() ? materials[f.material] : std::format("m{}", f.material)) + "\n";
		}
		if (int(f.smooth) != smooth) {
			smooth = f.smooth;
			out += f.smooth ? "s 1\n" : "s off\n";
		}
		out += 'f';
		for (size_t i = 0; i < f.points.size(); ++i) {
			out += std::format(" {}", f.points[i] + 1);
			if (f.uv.size() == f.points.size())
				out += std::format("/{}", known[{f.uv[i].x, f.uv[i].y}]);
		}
		out += '\n';
	}
	return out;
}

std::optional<Mesh> ReadObj(std::string_view text, std::vector<std::string> *materials, const ObjLimits &limits) {
	std::vector<std::string> own;
	std::vector<std::string> &names = materials ? *materials : own;
	Mesh m;
	std::vector<FVector2> uv;
	uint16_t material = 0;
	bool smooth = false;
	while (!text.empty()) {
		const size_t end = std::min(text.find('\n'), text.size());
		std::string_view line = text.substr(0, end);
		text.remove_prefix(std::min(end + 1, text.size()));
		const std::string_view kind = Word(line);
		if (kind == "v") {
			if (m.points.size() >= limits.points)
				return std::nullopt;
			const float x = Number(line), y = Number(line), z = Number(line);
			m.points.push_back({x, y, z});
		} else if (kind == "vt") {
			if (uv.size() >= limits.points * 4)
				return std::nullopt;
			const float u = Number(line), v = Number(line);
			uv.push_back({u, 1.f - v});
		} else if (kind == "s") {
			const std::string_view w = Word(line);
			smooth = !w.empty() && w != "off" && w != "0";
		} else if (kind == "usemtl") {
			const std::string name(Word(line));
			const auto it = std::ranges::find(names, name);
			material = uint16_t(std::min<size_t>(size_t(it - names.begin()), 255));
			if (it == names.end() && names.size() < 256)
				names.push_back(name);
		} else if (kind == "f") {
			if (m.faces.size() >= limits.faces)
				return std::nullopt;
			Face f;
			f.material = material, f.smooth = smooth;
			for (std::string_view w = Word(line); !w.empty(); w = Word(line)) {
				const size_t slash = std::min(w.find('/'), w.size());
				const int64_t p = Rank(w.substr(0, slash), m.points.size());
				if (p < 0 || f.points.size() >= limits.corners)
					return std::nullopt;
				f.points.push_back(Index(p));
				std::string_view rest = w.substr(std::min(slash + 1, w.size()));
				rest = rest.substr(0, std::min(rest.find('/'), rest.size()));
				const int64_t t = rest.empty() ? -1 : Rank(rest, uv.size());
				f.uv.push_back(t < 0 ? FVector2{} : uv[size_t(t)]);
			}
			m.faces.push_back(std::move(f));
		}
	}
	Clean(m);
	return m.faces.empty() ? std::nullopt : std::optional(std::move(m));
}

} // namespace polymesh
