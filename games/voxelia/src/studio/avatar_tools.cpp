// Voxelia Studio — outils de l'atelier du personnage (avatar_tools.hpp).
#include "voxelia/studio/avatar_tools.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <unordered_map>

#include <dataio/json.hpp>

#include "voxelia/avatar/bundle.hpp"
#include "voxelia/studio/parameters.hpp"

namespace voxelia::studio {

namespace fs = std::filesystem;
using avatar::Appearance;
using avatar::MeshPiece;
using avatar::PieceImage;
using dataio::Node;
using dataio::NodePtr;
using polymesh::Edge;
using polymesh::Index;
using polymesh::Mesh;

namespace {

using parameters::kDegrees;

template <typename T> void SortUnique(std::vector<T> &v) {
	std::ranges::sort(v);
	v.erase(std::ranges::unique(v).begin(), v.end());
}

std::vector<Edge> EdgesOfFace(const polymesh::Face &f) {
	std::vector<Edge> out;
	for (size_t i = 0; i < f.points.size(); ++i)
		out.push_back(polymesh::MakeEdge(f.points[i], f.points[(i + 1) % f.points.size()]));
	return out;
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════
// Sélection
// ══════════════════════════════════════════════════════════════════════════

bool MeshSelection::Empty() const noexcept { return pick == MeshPick::Points ? points.empty() : pick == MeshPick::Edges ? edges.empty() : faces.empty(); }
void MeshSelection::Clear() { points.clear(), edges.clear(), faces.clear(); }

std::vector<Index> MeshSelection::Points(const Mesh &mesh) const {
	if (pick == MeshPick::Points)
		return points;
	std::vector<Index> out;
	if (pick == MeshPick::Faces) {
		out = polymesh::PointsOfFaces(mesh, faces);
	} else {
		for (const Edge &e : edges)
			out.push_back(e.first), out.push_back(e.second);
	}
	SortUnique(out);
	return out;
}

std::vector<Index> MeshSelection::Faces(const Mesh &mesh) const {
	return pick == MeshPick::Faces ? faces : polymesh::FacesOfPoints(mesh, Points(mesh));
}

void MeshSelection::SelectPoints(const Mesh &mesh, std::vector<Index> chosen) {
	SortUnique(chosen);
	Clear();
	switch (pick) {
	case MeshPick::Points: points = std::move(chosen); break;
	case MeshPick::Edges:
		for (const Edge &e : mesh.Edges())
			if (std::ranges::binary_search(chosen, e.first) && std::ranges::binary_search(chosen, e.second))
				edges.push_back(e);
		break;
	default: faces = polymesh::FacesOfPoints(mesh, chosen); SortUnique(faces);
	}
}
void MeshSelection::SelectFaces(const Mesh &mesh, std::vector<Index> chosen) {
	SortUnique(chosen);
	if (pick == MeshPick::Faces) {
		Clear();
		faces = std::move(chosen);
	} else {
		SelectPoints(mesh, polymesh::PointsOfFaces(mesh, chosen));
	}
}

void MeshSelection::Switch(const Mesh &mesh, MeshPick to) {
	if (to == pick)
		return;
	std::vector<Index> kept = Points(mesh);
	pick = to;
	SelectPoints(mesh, std::move(kept));
}
void MeshSelection::SelectAll(const Mesh &mesh) {
	std::vector<Index> all(mesh.points.size());
	for (size_t i = 0; i < all.size(); ++i)
		all[i] = Index(i);
	SelectPoints(mesh, std::move(all));
}
void MeshSelection::Invert(const Mesh &mesh) {
	const auto others = [](size_t count, const std::vector<Index> &chosen) {
		std::vector<Index> out;
		for (Index i = 0; i < count; ++i)
			if (!std::ranges::binary_search(chosen, i))
				out.push_back(i);
		return out;
	};
	if (pick == MeshPick::Points)
		points = others(mesh.points.size(), points);
	else if (pick == MeshPick::Faces)
		faces = others(mesh.faces.size(), faces);
	else {
		std::vector<Edge> all = mesh.Edges();
		std::erase_if(all, [&](const Edge &e) { return std::ranges::binary_search(edges, e); });
		edges = std::move(all);
	}
}
void MeshSelection::Fit(const Mesh &mesh) {
	std::erase_if(points, [&](Index i) { return i >= mesh.points.size(); });
	std::erase_if(faces, [&](Index i) { return i >= mesh.faces.size(); });
	if (!edges.empty()) {
		const std::vector<Edge> all = mesh.Edges();
		std::erase_if(edges, [&](const Edge &e) { return !std::ranges::binary_search(all, e); });
	}
}

// ══════════════════════════════════════════════════════════════════════════
// Outils
// ══════════════════════════════════════════════════════════════════════════

const char *MeshToolId(MeshTool t) noexcept {
	static constexpr const char *kIds[] = {"extrude", "inset", "subdivide", "smooth", "loop_cut", "fill", "bridge", "merge", "weld", "flip", "mirror_x", "solidify", "duplicate", "delete"};
	return t < MeshTool::Count ? kIds[size_t(t)] : "";
}

bool ApplyMeshTool(Mesh &mesh, MeshSelection &sel, MeshTool tool, float amount) {
	sel.Fit(mesh);
	std::vector<Index> points = sel.Points(mesh), faces = sel.Faces(mesh);
	const auto choose = [&](std::vector<Index> made) {
		sel.pick = MeshPick::Faces;
		sel.SelectFaces(mesh, std::move(made));
		return true;
	};
	switch (tool) {
	case MeshTool::Extrude: return !faces.empty() && choose(polymesh::Extrude(mesh, faces, amount));
	case MeshTool::Inset: return !faces.empty() && choose(polymesh::Inset(mesh, faces, amount > 0.f ? amount : 0.25f));
	case MeshTool::Subdivide: {
		if (faces.empty())
			for (Index f = 0; f < mesh.faces.size(); ++f)
				faces.push_back(f);
		return !faces.empty() && choose(polymesh::Subdivide(mesh, faces));
	}
	case MeshTool::Smooth: // toute la forme : les rangs changent
		if (mesh.Empty())
			return false;
		polymesh::Smooth(mesh);
		sel.Clear();
		return true;
	case MeshTool::LoopCut: {
		Edge edge;
		if (sel.pick == MeshPick::Edges && !sel.edges.empty())
			edge = sel.edges.front();
		else if (points.size() >= 2)
			edge = polymesh::MakeEdge(points[0], points[1]);
		else
			return false;
		std::vector<Index> made = polymesh::LoopCut(mesh, edge, amount > 0.f ? amount : 0.5f);
		if (made.empty())
			return false;
		sel.pick = MeshPick::Points;
		sel.SelectPoints(mesh, std::move(made));
		return true;
	}
	case MeshTool::Fill: {
		std::vector<Index> made = polymesh::FillHoles(mesh, points);
		return !made.empty() && choose(std::move(made));
	}
	case MeshTool::Bridge:
		if (faces.size() != 2 || !polymesh::Bridge(mesh, faces[0], faces[1]))
			return false;
		sel.Clear();
		return true;
	case MeshTool::Merge: {
		const Index kept = polymesh::Merge(mesh, points);
		if (kept == UINT32_MAX)
			return false;
		sel.pick = MeshPick::Points;
		sel.SelectPoints(mesh, {kept});
		return true;
	}
	case MeshTool::Weld: {
		const size_t gone = polymesh::Weld(mesh, points, amount > 0.f ? amount : 2e-3f);
		sel.Clear();
		return gone > 0;
	}
	case MeshTool::Flip:
		if (faces.empty())
			for (Index f = 0; f < mesh.faces.size(); ++f)
				faces.push_back(f);
		polymesh::Flip(mesh, faces);
		return !faces.empty();
	case MeshTool::MirrorX:
		if (mesh.Empty())
			return false;
		polymesh::Mirror(mesh, 0, amount >= 0.f);
		sel.Clear();
		return true;
	case MeshTool::Solidify:
		if (mesh.OpenEdges().empty())
			return false; // déjà un volume
		polymesh::Solidify(mesh, amount > 0.f ? amount : 0.02f);
		sel.Clear();
		return true;
	case MeshTool::Duplicate: return !faces.empty() && choose(polymesh::Append(mesh, polymesh::Extract(mesh, faces)));
	case MeshTool::Delete:
		if (sel.Empty())
			return false;
		if (sel.pick == MeshPick::Points) {
			polymesh::DeletePoints(mesh, sel.points);
		} else {
			if (sel.pick == MeshPick::Edges) { // les faces qui s'appuient sur ces arêtes
				faces.clear();
				for (Index f = 0; f < mesh.faces.size(); ++f)
					if (std::ranges::any_of(EdgesOfFace(mesh.faces[f]), [&](const Edge &e) { return std::ranges::binary_search(sel.edges, e); }))
						faces.push_back(f);
			}
			polymesh::DeleteFaces(mesh, faces);
		}
		sel.Clear();
		return true;
	default: return false;
	}
}

std::vector<Index> MirrorTwins(const Mesh &mesh, float reach) {
	const auto cell = [reach](float v) { return int64_t(std::floor(v / reach)); };
	const auto key = [](int64_t x, int64_t y, int64_t z) { return uint64_t(x) * 73856093u ^ uint64_t(y) * 19349663u ^ uint64_t(z) * 83492791u; };
	std::unordered_multimap<uint64_t, Index> grid;
	for (Index i = 0; i < mesh.points.size(); ++i)
		grid.emplace(key(cell(mesh.points[i].x), cell(mesh.points[i].y), cell(mesh.points[i].z)), i);
	std::vector<Index> out(mesh.points.size(), UINT32_MAX);
	for (Index i = 0; i < mesh.points.size(); ++i) {
		const FVector3 want{-mesh.points[i].x, mesh.points[i].y, mesh.points[i].z};
		float best = reach * reach;
		for (int64_t dx = -1; dx <= 1; ++dx)
			for (int64_t dy = -1; dy <= 1; ++dy)
				for (int64_t dz = -1; dz <= 1; ++dz) {
					const auto [from, to] = grid.equal_range(key(cell(want.x) + dx, cell(want.y) + dy, cell(want.z) + dz));
					for (auto it = from; it != to; ++it)
						if (const float d = (mesh.points[it->second] - want).LengthSq(); d < best)
							best = d, out[i] = it->second;
				}
	}
	return out;
}

// ══════════════════════════════════════════════════════════════════════════
// Orientation
// ══════════════════════════════════════════════════════════════════════════

std::array<float, 3> AnglesOf(const std::array<FVector3, 3> &a) { // Rz · Ry · Rx, comme `math::RotateEulerXYZ`
	return {std::atan2(a[1].z, a[2].z) * kDegrees, std::asin(std::clamp(-a[0].z, -1.f, 1.f)) * kDegrees, std::atan2(a[0].y, a[0].x) * kDegrees};
}
std::array<FVector3, 3> AxesOf(const std::array<float, 3> &degrees) {
	const auto turned = [&](FVector3 v) {
		for (int k = 0; k < 3; ++k)
			v = Turn(v, FVector3{k == 0 ? 1.f : 0.f, k == 1 ? 1.f : 0.f, k == 2 ? 1.f : 0.f}, degrees[size_t(k)] / kDegrees);
		return v;
	};
	return {turned({1, 0, 0}), turned({0, 1, 0}), turned({0, 0, 1})};
}
FVector3 Turn(const FVector3 &v, const FVector3 &axis, float radians) {
	const float c = std::cos(radians), s = std::sin(radians);
	return v * c + axis.Cross(v) * s + axis * (axis.Dot(v) * (1.f - c));
}

// ══════════════════════════════════════════════════════════════════════════
// Peinture
// ══════════════════════════════════════════════════════════════════════════

UvMap::UvMap(const Mesh &mesh) { // même ordre que `Mesh::Triangles`
	for (Index f = 0; f < mesh.faces.size(); ++f)
		for (const std::array<uint16_t, 3> &t : polymesh::TriangulateFace(mesh, f)) {
			m_corners.push_back(t);
			m_owner.push_back(f);
		}
}

std::optional<FVector2> UvMap::At(const Mesh &mesh, uint32_t triangle, const std::array<float, 3> &w) const {
	const uint32_t face = FaceOf(triangle);
	if (face >= mesh.faces.size())
		return std::nullopt;
	const std::vector<FVector2> &uv = mesh.faces[face].uv;
	const std::array<uint16_t, 3> &c = m_corners[triangle];
	if (uv.size() <= std::max({c[0], c[1], c[2]}))
		return std::nullopt;
	return uv[c[0]] * w[0] + uv[c[1]] * w[1] + uv[c[2]] * w[2];
}

int MakePaintable(Appearance &look, size_t index, uint16_t material, int side) {
	if (index >= look.pieces.size() || material >= look.pieces[index].materials.size())
		return -1;
	MeshPiece &piece = look.pieces[index];
	avatar::PieceMaterial &m = piece.materials[material];
	const auto known = std::ranges::find(look.images, m.image, &PieceImage::name);
	if (!m.image.empty() && known != look.images.end())
		return int(known - look.images.begin());
	const avatar::PieceLimits limits;
	size_t texels = size_t(side) * size_t(side);
	for (const PieceImage &i : look.images)
		texels += size_t(i.width) * size_t(i.height);
	if (look.images.size() >= limits.images || texels > limits.imageTexels)
		return -1;
	PieceImage image;
	for (int i = 1;; ++i) {
		image.name = i == 1 ? piece.id : piece.id + "_" + std::to_string(i);
		if (std::ranges::none_of(look.images, [&](const PieceImage &o) { return o.name == image.name; }))
			break;
	}
	// L'image part de la couleur qu'on voyait ; la matière ne la teinte plus.
	const sdl3::Color base = m.role.empty() ? m.color : avatar::RoleColor(look, m.role);
	std::vector<uint8_t> rgba(size_t(side) * size_t(side) * 4);
	for (size_t i = 0; i < rgba.size(); i += 4)
		rgba[i] = base.r, rgba[i + 1] = base.g, rgba[i + 2] = base.b, rgba[i + 3] = 255;
	image.SetPixels(side, side, std::move(rgba));
	m.image = image.name;
	m.role.clear();
	m.color = {255, 255, 255, 255};
	m.pattern = avatar::PatternType::None;
	Mesh mesh = piece.Mesh();
	std::vector<Index> faces;
	for (Index f = 0; f < mesh.faces.size(); ++f)
		if (mesh.faces[f].material == material)
			faces.push_back(f);
	if (!faces.empty())
		polymesh::UnwrapFaces(mesh, polymesh::Unwrap::Box, faces);
	piece.SetMesh(std::move(mesh));
	look.images.push_back(std::move(image));
	return int(look.images.size()) - 1;
}

bool PaintImage(PieceImage &image, std::span<const PaintTouch> touches) {
	if (!image.Valid() || touches.empty())
		return false;
	std::vector<uint8_t> rgba = *image.pixels;
	bool changed = false;
	for (const PaintTouch &t : touches) {
		const float cx = t.uv.x * float(image.width), cy = t.uv.y * float(image.height), r = std::max(t.radius, 0.5f);
		const int x0 = std::max(0, int(std::floor(cx - r))), x1 = std::min(image.width - 1, int(std::floor(cx + r)));
		const int y0 = std::max(0, int(std::floor(cy - r))), y1 = std::min(image.height - 1, int(std::floor(cy + r)));
		for (int y = y0; y <= y1; ++y)
			for (int x = x0; x <= x1; ++x) {
				const float d = std::hypot(float(x) + 0.5f - cx, float(y) + 0.5f - cy);
				const bool center = x == int(std::floor(cx)) && y == int(std::floor(cy)); // un pinceau d'un texel en pose toujours un
				if (d > r && !center)
					continue;
				uint8_t *p = &rgba[(size_t(y) * size_t(image.width) + size_t(x)) * 4];
				const float k = std::clamp(t.strength * (t.soft && !center ? 1.f - d / r : 1.f), 0.f, 1.f);
				const uint8_t before[4] = {p[0], p[1], p[2], p[3]};
				if (t.erase) {
					p[3] = uint8_t(std::lround(float(p[3]) * (1.f - k)));
				} else {
					const uint8_t to[4] = {t.color.r, t.color.g, t.color.b, 255};
					for (int c = 0; c < 4; ++c)
						p[c] = uint8_t(std::lround(std::lerp(float(p[c]), float(to[c]), k)));
				}
				changed = changed || !std::equal(before, before + 4, p);
			}
	}
	if (changed)
		image.SetPixels(image.width, image.height, std::move(rgba));
	return changed;
}

bool FillFace(PieceImage &image, const polymesh::Face &face, sdl3::Color color) {
	if (!image.Valid() || face.uv.size() < 3)
		return false;
	std::vector<uint8_t> rgba = *image.pixels;
	const auto inside = [&](float x, float y) {
		bool in = false;
		for (size_t i = 0, j = face.uv.size() - 1; i < face.uv.size(); j = i++) {
			const FVector2 a = face.uv[i], b = face.uv[j];
			if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
				in = !in;
		}
		return in;
	};
	// Un demi-texel de débord : pas de liseré entre deux faces voisines.
	const float dx = 0.5f / float(image.width), dy = 0.5f / float(image.height);
	bool changed = false;
	for (int y = 0; y < image.height; ++y)
		for (int x = 0; x < image.width; ++x) {
			const float u = (float(x) + 0.5f) / float(image.width), v = (float(y) + 0.5f) / float(image.height);
			if (!inside(u, v) && !inside(u - dx, v) && !inside(u + dx, v) && !inside(u, v - dy) && !inside(u, v + dy))
				continue;
			uint8_t *p = &rgba[(size_t(y) * size_t(image.width) + size_t(x)) * 4];
			p[0] = color.r, p[1] = color.g, p[2] = color.b, p[3] = 255;
			changed = true;
		}
	if (changed)
		image.SetPixels(image.width, image.height, std::move(rgba));
	return changed;
}

sdl3::Color PickTexel(const PieceImage &image, const FVector2 &uv) {
	if (!image.Valid())
		return {255, 255, 255, 255};
	const int x = std::clamp(int(uv.x * float(image.width)), 0, image.width - 1), y = std::clamp(int(uv.y * float(image.height)), 0, image.height - 1);
	const uint8_t *p = &(*image.pixels)[(size_t(y) * size_t(image.width) + size_t(x)) * 4];
	return {p[0], p[1], p[2], p[3]};
}

// ══════════════════════════════════════════════════════════════════════════
// Modèles du joueur
// ══════════════════════════════════════════════════════════════════════════

namespace {

bool WriteTemplate(const fs::path &folder, const std::string &name, const NodePtr &root) {
	std::error_code ec;
	fs::create_directories(folder, ec);
	// Même nom : le modèle est remplacé par sa nouvelle version.
	const fs::path file = folder / (avatar::FreePieceId({}, name) + ".json"), part = file.string() + ".tmp";
	{
		std::ofstream out(part, std::ios::binary);
		out << dataio::WriteJson(root, 1).CStr();
		if (!out)
			return false;
	}
	fs::rename(part, file, ec);
	return !ec;
}

} // namespace

bool SaveTemplate(const fs::path &folder, const Appearance &look, const MeshPiece &piece) {
	NodePtr root = Node::MakeObject();
	root->Set("piece", avatar::PieceToNode(piece));
	NodePtr images = Node::MakeArray();
	for (const PieceImage &i : look.images)
		if (std::ranges::contains(piece.materials, i.name, &avatar::PieceMaterial::image))
			images->Push(avatar::ImageToNode(i));
	root->Set("images", images);
	return WriteTemplate(folder, piece.name.empty() ? piece.id : piece.name, root);
}
bool SaveTemplate(const fs::path &folder, const Appearance &look, const avatar::AvatarClip &clip) {
	NodePtr root = Node::MakeObject();
	root->Set("clip", avatar::ClipToNode(clip));
	NodePtr sounds = Node::MakeArray();
	for (const avatar::AvatarSound &s : look.sounds)
		if (std::ranges::contains(clip.cues, s.name, &avatar::ClipCue::sound))
			sounds->Push(avatar::SoundToNode(s));
	root->Set("sounds", sounds);
	return WriteTemplate(folder, "clip_" + (clip.name.empty() ? clip.id : clip.name), root);
}

std::vector<SavedTemplate> LoadTemplates(const fs::path &folder) {
	std::vector<SavedTemplate> out;
	std::error_code ec;
	for (const auto &entry : fs::directory_iterator(folder, ec)) {
		if (entry.path().extension() != ".json" || out.size() >= 500)
			continue;
		const std::vector<uint8_t> bytes = avatar::ReadBytes(entry.path(), avatar::BundleLimits{}.fileBytes);
		const auto parsed = dataio::ParseJson(StringView(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
		if (!parsed || !parsed.Value() || !parsed.Value()->IsObject())
			continue;
		const NodePtr root = parsed.Value();
		SavedTemplate t;
		t.file = entry.path();
		t.piece = avatar::PieceFromNode(root->Get("piece"));
		t.clip = avatar::ClipFromNode(root->Get("clip"));
		if (!t.piece && !t.clip)
			continue;
		const auto each = [&](const char *key, auto &&take) {
			if (const NodePtr list = root->Get(key); list && list->IsArray())
				for (size_t i = 0; i < std::min<size_t>(list->Size(), 16); ++i)
					take(list->At(i));
		};
		each("images", [&](const NodePtr &n) { if (auto i = avatar::ImageFromNode(n)) t.images.push_back(std::move(*i)); });
		each("sounds", [&](const NodePtr &n) { if (auto s = avatar::SoundFromNode(n)) t.sounds.push_back(std::move(*s)); });
		t.name = t.piece ? (t.piece->name.empty() ? t.piece->id : t.piece->name) : (t.clip->name.empty() ? t.clip->id : t.clip->name);
		out.push_back(std::move(t));
	}
	std::ranges::sort(out, {}, &SavedTemplate::name);
	return out;
}

std::string AddTemplate(Appearance &look, const SavedTemplate &saved) {
	const Appearance before = look;
	std::string id;
	// Une image ou un son du même nom mais différent prend un nom libre.
	const auto bring = [](auto &mine, auto item, auto &&rename) {
		const std::string base = item.name;
		for (int i = 2;; ++i) {
			const auto same = std::ranges::find_if(mine, [&](const auto &o) { return o.name == item.name; });
			if (same == mine.end())
				break;
			if (same->hash == item.hash)
				return;
			item.name = base + "_" + std::to_string(i);
			rename(base, item.name);
		}
		mine.push_back(std::move(item));
	};
	if (saved.piece) {
		MeshPiece p = *saved.piece;
		id = p.id = avatar::FreePieceId(look, p.id);
		for (const PieceImage &i : saved.images)
			bring(look.images, i, [&](const std::string &from, const std::string &to) {
				for (avatar::PieceMaterial &m : p.materials)
					if (m.image == from)
						m.image = to;
			});
		look.pieces.push_back(std::move(p));
		avatar::SanitizePieces(look);
		if (std::ranges::contains(look.pieces, id, &MeshPiece::id) && look.pieces.size() == before.pieces.size() + 1)
			return id;
	} else if (saved.clip) {
		avatar::AvatarClip c = *saved.clip;
		id = c.id = avatar::FreeClipId(look, c.id);
		for (const avatar::AvatarSound &s : saved.sounds)
			bring(look.sounds, s, [&](const std::string &from, const std::string &to) {
				for (avatar::ClipCue &q : c.cues)
					if (q.sound == from)
						q.sound = to;
			});
		look.clips.push_back(std::move(c));
		avatar::SanitizeClips(look);
		if (look.clips.size() == before.clips.size() + 1)
			return id;
	}
	look = before;
	return {};
}

} // namespace voxelia::studio
