// Définitions de modeling/features/topology.hpp
#include "sandbox/modeling/features/topology.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <unordered_map>

#include <sandbox/modeling/bevel.hpp>

namespace modeling::features {

namespace {

constexpr std::array<std::string_view, 6> kRoleKeys = {"none", "start", "end", "side", "blend", "corner"};

struct EdgeNameHash {
	size_t operator()(const EdgeName &n) const noexcept {
		return std::hash<uint64_t>{}(n.a) * 31u ^ std::hash<uint64_t>{}(n.b);
	}
};

} // namespace

uint64_t PackFaceName(const FaceName &name) noexcept {
	if (name.feature == 0)
		return 0;
	return (uint64_t(name.feature & 0x7FFFu) << 48) | (uint64_t(name.role) << 40) | (uint64_t(name.source & 0xFFFFFFu) << 16) |
		   uint64_t(name.ordinal & 0xFFFFu);
}

FaceName UnpackFaceName(uint64_t tag) noexcept {
	const auto role = uint8_t((tag >> 40) & 0xFFu);
	return {uint32_t(tag >> 48) & 0x7FFFu, role < kRoleKeys.size() ? FaceRole(role) : FaceRole::None,
			uint32_t(tag >> 16) & 0xFFFFFFu, uint32_t(tag) & 0xFFFFu};
}

String FormatFaceName(uint64_t tag) {
	const FaceName n = UnpackFaceName(tag);
	return String::Format("{}.{}.{}.{}", n.feature, kRoleKeys[size_t(n.role)], n.source, n.ordinal);
}

Option<uint64_t> ParseFaceName(std::string_view text) {
	std::array<std::string_view, 4> parts;
	for (size_t i = 0; i < parts.size(); ++i) {
		const size_t dot = i + 1 < parts.size() ? text.find('.') : text.size();
		if (dot == std::string_view::npos)
			return NONE;
		parts[i] = text.substr(0, dot);
		text.remove_prefix(std::min(text.size(), dot + 1));
	}
	const auto number = [](std::string_view s, uint32_t &out) {
		const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), out);
		return error == std::errc{} && end == s.data() + s.size();
	};
	FaceName n;
	const auto role = std::ranges::find(kRoleKeys, parts[1]);
	if (role == kRoleKeys.end() || !number(parts[0], n.feature) || !number(parts[2], n.source) || !number(parts[3], n.ordinal))
		return NONE;
	n.role = FaceRole(role - kRoleKeys.begin());
	const uint64_t tag = PackFaceName(n);
	return tag != 0 ? Some(tag) : Option<uint64_t>(NONE);
}

String FormatEdgeName(const EdgeName &name) { return FormatFaceName(name.a) + "|" + FormatFaceName(name.b); }

Option<EdgeName> ParseEdgeName(std::string_view text) {
	const size_t bar = text.find('|');
	if (bar == std::string_view::npos)
		return NONE;
	const Option<uint64_t> a = ParseFaceName(text.substr(0, bar)), b = ParseFaceName(text.substr(bar + 1));
	if (!a || !b)
		return NONE;
	return Some(EdgeName{std::min(*a, *b), std::max(*a, *b)});
}

Option<EdgeName> NameOfEdge(const Model &model, EdgeId edge) {
	if (!model.IsEdgeAlive(edge))
		return NONE;
	const std::vector<FaceId> faces = model.FacesOfEdge(edge);
	if (faces.size() != 2)
		return NONE;
	const uint64_t a = model.Faces()[faces[0]].tag, b = model.Faces()[faces[1]].tag;
	if (a == 0 || b == 0)
		return NONE;
	return Some(EdgeName{std::min(a, b), std::max(a, b)});
}

Result<std::vector<EdgeName>, String> NameEdges(const Model &model, std::span<const EdgeId> edges) {
	std::vector<EdgeName> names;
	std::vector<bool> done(model.Edges().size(), false);
	for (const EdgeId e : edges) {
		if (e >= done.size() || done[e])
			continue;
		// La chaîne entière est retrouvée à la résolution : une référence suffit, la plus petite.
		Option<EdgeName> best = NONE;
		for (const EdgeId link : TangentChain(model, std::span(&e, 1))) {
			done[link] = true;
			const Option<EdgeName> name = NameOfEdge(model, link);
			if (name && (!best || *name < *best))
				best = name;
		}
		if (!best)
			return Err(sandbox::Phrase("sandbox.msg.a.selected.edge.does.not.separate.two.faces.of"));
		names.push_back(*best);
	}
	std::ranges::sort(names);
	names.erase(std::unique(names.begin(), names.end()), names.end());
	return Ok(std::move(names));
}

Result<std::vector<EdgeId>, String> ResolveEdges(const Model &model, std::span<const EdgeName> names) {
	std::unordered_map<EdgeName, std::vector<EdgeId>, EdgeNameHash> byName;
	for (size_t e = 0; e < model.Edges().size(); ++e)
		if (const Option<EdgeName> name = NameOfEdge(model, EdgeId(e)))
			byName[*name].push_back(EdgeId(e));
	std::vector<EdgeId> out;
	for (const EdgeName &name : names) {
		const auto found = byName.find(name);
		if (found == byName.end())
			return Err(sandbox::Phrase("sandbox.msg.lost.edge.faces.and.no.longer.touch.restore.the",
									  FormatFaceName(name.a), FormatFaceName(name.b)));
		// Deux faces planes ne se coupent que sur une droite : des morceaux non alignés trahissent
		// un nom porté par deux faces différentes.
		const Edge &first = model.Edges()[found->second.front()];
		const Vec3 origin = model.Position(first.a), axis = (model.Position(first.b) - origin).Normalized();
		for (const EdgeId e : found->second)
			for (const VertexId v : {model.Edges()[e].a, model.Edges()[e].b}) {
				const Vec3 d = model.Position(v) - origin;
				if ((d - axis * d.Dot(axis)).Length() > 1e-3f)
					return Err(sandbox::Phrase("sandbox.msg.ambiguous.edge.several.edges.separate.faces.and",
											  FormatFaceName(name.a), FormatFaceName(name.b)));
			}
		out.insert(out.end(), found->second.begin(), found->second.end());
	}
	return Ok(std::move(out));
}

void SoftenCurvedFaces(Model &model) {
	constexpr float kSameSurface = 0.82f; // ~35° entre deux facettes d'un même flanc
	constexpr float kTangent = 0.94f;	  // ~20° entre un congé et la face qu'il prolonge
	for (size_t e = 0; e < model.Edges().size(); ++e) {
		if (!model.IsEdgeAlive(EdgeId(e)))
			continue;
		const std::vector<FaceId> faces = model.FacesOfEdge(EdgeId(e));
		if (faces.size() != 2)
			continue;
		const Face &fa = std::as_const(model).Faces()[faces[0]], &fb = std::as_const(model).Faces()[faces[1]];
		if (fa.tag == 0 || fb.tag == 0)
			continue;
		const FaceName a = UnpackFaceName(fa.tag), b = UnpackFaceName(fb.tag);
		const float cosine = fa.normal.Dot(fb.normal);
		const auto blend = [](const FaceName &n) { return n.role == FaceRole::Blend || n.role == FaceRole::Corner; };
		if (a.role == FaceRole::Side && b.role == FaceRole::Side && a.feature == b.feature && a.source == b.source) {
			if (cosine > kSameSurface)
				model.SetEdgeSmoothing(EdgeId(e), true, true);
		} else if (blend(a) && blend(b) && a.feature == b.feature) {
			if (cosine > kSameSurface)
				model.SetEdgeSmoothing(EdgeId(e), true, true);
		} else if ((blend(a) || blend(b)) && cosine > kTangent) {
			model.SetEdgeSmoothing(EdgeId(e), true, false); // la face plane garde sa normale
		}
	}
}

} // namespace modeling::features
