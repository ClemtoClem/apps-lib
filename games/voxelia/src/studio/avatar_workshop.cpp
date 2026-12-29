// Voxelia Studio — atelier du personnage : état, cuisson en arrière-plan, gestes et opérations (avatar_workshop.hpp).
#include "voxelia/studio/avatar_workshop.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

#include <core/hash.hpp>
#include <ui/i18n.hpp>

#include "voxelia/app/app.hpp"

namespace voxelia::studio {

using avatar::AvatarClip;
using avatar::BodyAnchor;
using avatar::BoneMatrix;
using avatar::ClipKey;
using avatar::MeshPiece;
using avatar::PieceFit;
using avatar::PieceKind;
using polymesh::Index;
using polymesh::Mesh;
using voxel::AvatarPart;

namespace {

using parameters::kRadians;
constexpr int kWhole = int(ClipKey::kWholeTrack); // la piste du corps entier

std::string T(std::string_view key) { return std::string(ui::Tr(key)); }

/// Droite et plan : où le rayon coupe le plan de `center` face à la caméra.
FVector3 OnPlane(const math::FRay &ray, const FVector3 &center, const FVector3 &normal) {
	const float along = ray.dir.Dot(normal);
	return std::fabs(along) < 1e-5f ? center : ray.At((center - ray.origin).Dot(normal) / along);
}

} // namespace

AvatarWorkshop::AvatarWorkshop(App &app, ui::Context &view) : m_app(app), m_view(view) {}
AvatarWorkshop::~AvatarWorkshop() {
	if (m_open)
		Doc().Detach();
}

avatar::AvatarStudio &AvatarWorkshop::Doc() const noexcept { return *m_app.avatarStudio; }

void AvatarWorkshop::Do(std::function<void()> action) { Doc().Do(std::move(action)); }
void AvatarWorkshop::Say(std::string_view key) { m_status = T(key); }

void AvatarWorkshop::Update(float dt, bool visible, bool keyboardBusy) {
	if (!m_open) {
		if (!visible)
			return;
		m_open = true;
		Doc().Attach(m_app, m_view);
		Doc().editPiece = [this](const std::string &id) { Select(id), SetMode(AvatarMode::Object); };
	}
	avatar::AvatarStudio &doc = Doc();
	if (visible && std::exchange(m_savedStale, false))
		LoadSaved();
	m_keyboardBusy = keyboardBusy;
	m_time += dt;
	if (!visible)
		EndGesture(true);
	doc.hold = m_gesture.on || m_stroke;
	doc.Update(m_app, dt);
	if (!doc.statusMessage.empty())
		m_status = std::exchange(doc.statusMessage, {});
	if (m_piece.size() && !Selected())
		m_piece.clear(), m_selection.Clear();
	if (doc.filePiece >= 0 && size_t(doc.filePiece) < doc.draft.pieces.size() && m_piece.empty()) // maillage qui vient d'arriver
		Select(doc.draft.pieces[size_t(std::exchange(doc.filePiece, -1))].id), SetMode(AvatarMode::Object);
	if (visible || m_bake.Loading())
		Bake(dt);
	Play(dt);
}

// ══════════════════════════════════════════════════════════════════════════
// Cuisson
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::Bake(float) {
	(void)m_bake.Poll();
	if (m_bake.Loading())
		return;
	avatar::AvatarStudio &doc = Doc();
	const bool hideBody = m_mode == AvatarMode::View && doc.category == avatar::StudioCategory::Voxels && doc.voxelHideBody;
	const std::span<const uint8_t> skin = doc.draft.wearSkin ? doc.SkinPixels(m_app) : std::span<const uint8_t>{};
	const uint64_t key = core::HashCombine(avatar::AppearanceHash(doc.draft), core::HashCombine(hideBody, core::HashString(doc.draft.wearSkin ? doc.draft.baseSkin : "")));
	if (key == m_asked)
		return;
	m_asked = key;
	// Pendant un geste, seule la pièce déplacée est comparée aux autres ; le reste ne change pas.
	const int moving = m_gesture.on || m_stroke ? SelectedIndex() : -1;
	std::vector<avatar::PieceOverlap> kept;
	if (const Baked *now = Now(); now && moving >= 0 && now->look.pieces.size() == doc.draft.pieces.size())
		std::ranges::copy_if(now->overlaps, std::back_inserter(kept), [&](const avatar::PieceOverlap &o) { return o.piece != size_t(moving) && o.other != size_t(moving); });
	m_bake.Request(jobs::ThreadPool::Global(), [key, look = doc.draft, pixels = std::vector<uint8_t>(skin.begin(), skin.end()), hideBody, moving, kept = std::move(kept)](std::stop_token) mutable {
		auto out = std::make_shared<Baked>();
		out->key = key;
		out->look = std::move(look);
		out->model = std::make_shared<const avatar::AvatarModel>(out->look, pixels, key, avatar::ModelScope{.hideBody = hideBody, .onlyPart = {}, .onlySocket = {}, .lods = 1});
		out->body = std::make_shared<const avatar::BodyShape>(out->look);
		const std::vector<avatar::PlacedPiece> &placed = out->model->Placed();
		out->surfaces.resize(placed.size());
		jobs::ParallelFor(jobs::ThreadPool::Global(), 0, placed.size(), 1, [&](size_t i) { out->surfaces[i] = placed[i].Surface(); });
		if (moving >= 0) {
			out->overlaps = avatar::FindOverlaps(out->look, *out->body, placed, size_t(moving));
			out->overlaps.insert(out->overlaps.end(), std::make_move_iterator(kept.begin()), std::make_move_iterator(kept.end()));
		} else {
			out->overlaps = avatar::FindOverlaps(out->look, *out->body, placed);
		}
		out->bounds = avatar::AvatarBounds(out->look);
		return std::shared_ptr<const Baked>(std::move(out));
	});
}

const AvatarWorkshop::Baked *AvatarWorkshop::Now() const noexcept {
	const auto *value = m_bake.Get();
	return value ? value->get() : nullptr;
}

// ── Repères ──

FVector3 AvatarWorkshop::HingeAt(size_t bone) const {
	const Baked *now = Now();
	return now ? Doc().preview.At(bone, {0.f, now->model->Rig().Hinge(bone).y, 0.f}) : FVector3{};
}

FVector3 AvatarWorkshop::ToView(const FVector3 &rest) const {
	const Baked *now = Now();
	const std::vector<BoneMatrix> &bones = Doc().preview.Bones();
	if (!now || bones.size() <= size_t(AvatarPart::Body))
		return rest;
	return bones[size_t(AvatarPart::Body)].Point(rest - now->body->Pivot(uint8_t(AvatarPart::Body)));
}
FVector3 AvatarWorkshop::ToRest(const FVector3 &view, bool direction) const {
	const Baked *now = Now();
	const std::vector<BoneMatrix> &bones = Doc().preview.Bones();
	if (!now || bones.size() <= size_t(AvatarPart::Body))
		return view;
	const BoneMatrix &m = bones[size_t(AvatarPart::Body)];
	const FVector3 d = direction ? view : view - m.t;
	const auto along = [&](const FVector3 &a) { return d.Dot(a) / std::max(a.LengthSq(), 1e-8f); };
	const FVector3 local{along(m.x), along(m.y), along(m.z)};
	return direction ? local : local + now->body->Pivot(uint8_t(AvatarPart::Body));
}
math::FRay AvatarWorkshop::RestRay(float mx, float my) const {
	const math::FRay ray = Doc().preview.RayAt(mx, my);
	return {ToRest(ray.origin), ToRest(ray.dir, true).Normalized()};
}

std::optional<AvatarWorkshop::Hit> AvatarWorkshop::Pick(const math::FRay &ray, int except) const {
	const Baked *now = Now();
	if (!now)
		return std::nullopt;
	std::optional<Hit> best;
	const std::vector<avatar::PlacedPiece> &placed = now->model->Placed();
	for (size_t i = 0; i < placed.size(); ++i) {
		if (int(placed[i].piece) == except)
			continue;
		if (const auto h = now->surfaces[i].Raycast(ray, best ? best->distance : 1e9f, false))
			best = Hit{.piece = int(placed[i].piece), .body = false, .anchor = now->look.pieces[placed[i].piece].anchor, .at = h->point, .normal = h->normal, .distance = h->distance, .placed = i, .triangle = h->triangle};
	}
	if (const auto h = now->body->Skin().Raycast(ray, best ? best->distance - 1e-3f : 1e9f, false))
		best = Hit{.piece = -1, .body = true, .anchor = now->body->AnchorOf(h->triangle), .at = h->point, .normal = h->normal, .distance = h->distance, .placed = 0, .triangle = h->triangle};
	// Une partie du corps remodelée est une pièce : c'est elle qu'on vise.
	if (best && best->body)
		for (size_t i = 0; i < placed.size(); ++i)
			if (const MeshPiece &p = now->look.pieces[placed[i].piece]; p.kind == PieceKind::Body && p.replace && int(placed[i].piece) != except)
				if (const auto h = now->surfaces[i].Raycast(ray, best->distance + 2e-3f, false)) {
					best->piece = int(placed[i].piece), best->body = false, best->placed = i, best->triangle = h->triangle;
					break;
				}
	return best;
}

// ══════════════════════════════════════════════════════════════════════════
// Sélection et pièces
// ══════════════════════════════════════════════════════════════════════════

int AvatarWorkshop::SelectedIndex() const {
	const auto &pieces = Doc().draft.pieces;
	const auto it = std::ranges::find(pieces, m_piece, &MeshPiece::id);
	return m_piece.empty() || it == pieces.end() ? -1 : int(it - pieces.begin());
}
MeshPiece *AvatarWorkshop::Selected() {
	const int i = SelectedIndex();
	return i < 0 ? nullptr : &Doc().draft.pieces[size_t(i)];
}

void AvatarWorkshop::Select(const std::string &id) {
	if (id == m_piece)
		return;
	EndGesture(true);
	m_piece = id;
	if (!id.empty())
		m_bodyPart = -1, Reveal();
	m_selection.Clear();
	m_shape = {};
	m_material = 0;
	m_stroke = false;
}

void AvatarWorkshop::SetMode(AvatarMode mode) {
	if (mode == m_mode)
		return;
	EndGesture(true);
	m_mode = mode;
	m_stroke = m_boxing = false;
	m_brushAt.reset();
	if (mode != AvatarMode::Pose)
		m_playing = false;
	if (mode == AvatarMode::Pose)
		m_handle = HandleKind::Rotate; // une articulation tourne ; seul le corps entier se déplace
	if (mode == AvatarMode::Pose && !Clip() && !Doc().draft.clips.empty())
		m_clip = Doc().draft.clips.front().id;
	Doc().spin = 0.f;
	Doc().Touch();
}

bool AvatarWorkshop::Add(std::optional<MeshPiece> piece) {
	avatar::Appearance &look = Doc().draft;
	if (!piece || look.pieces.size() >= avatar::PieceLimits{}.pieces) {
		Say(piece ? "studio.avatar.full" : "studio.avatar.no_shape");
		return false;
	}
	piece->id = avatar::FreePieceId(look, piece->id);
	const std::string id = piece->id;
	look.pieces.push_back(std::move(*piece));
	Doc().Touch();
	Select(id);
	return true;
}

void AvatarWorkshop::AddTo(const Hit *where, std::optional<MeshPiece> piece) {
	const Baked *now = Now();
	if (piece && where && now && piece->fit == PieceFit::Rigid)
		if (const auto frame = physics::SnapTo(where->piece >= 0 && where->placed < now->surfaces.size() ? now->surfaces[where->placed] : now->body->Skin(), where->at, 0.1f))
			avatar::PlaceOn(*piece, *now->body, where->anchor, *frame);
	if (Add(std::move(piece)) && (m_mode == AvatarMode::View || m_mode == AvatarMode::Pose))
		SetMode(AvatarMode::Object);
}

void AvatarWorkshop::MakeEditable(BodyAnchor part) {
	Do([this, part] {
		for (const MeshPiece &p : Doc().draft.pieces) // déjà modelée
			if (p.kind == PieceKind::Body && p.replace && p.anchor == part)
				return Select(p.id);
		(void)Add(avatar::PieceFromBody(Doc().draft, part));
	});
}

void AvatarWorkshop::Duplicate() {
	if (const MeshPiece *p = Selected())
		Do([this, copy = *p]() mutable {
			if (copy.kind == PieceKind::Body)
				copy.replace = false; // une seule prend la place du corps
			(void)Add(std::move(copy));
		});
}

void AvatarWorkshop::Remove(const std::string &id) {
	Do([this, id] {
		std::erase_if(Doc().draft.pieces, [&](const MeshPiece &p) { return p.id == id; });
		if (m_piece == id)
			Select({});
	});
}

void AvatarWorkshop::FreeSelected() {
	Do([this] {
		const int i = SelectedIndex();
		if (i < 0)
			return;
		const bool ok = avatar::FreePiece(Doc().draft, size_t(i), avatar::BodyShape(Doc().draft));
		Say(ok ? "studio.avatar.freed" : "studio.avatar.not_freed");
	});
}

void AvatarWorkshop::SnapSelected() {
	Do([this] {
		MeshPiece *p = Selected();
		if (!p)
			return;
		const avatar::BodyShape body(Doc().draft);
		if (!avatar::SnapPiece(*p, body, avatar::FrameOf(*p, Doc().draft, body).origin, 0.6f))
			Say("studio.avatar.too_far");
	});
}

/// « Mes modèles » : la bibliothèque et les menus du corps les proposent.
void AvatarWorkshop::LoadSaved() {
	m_saved = LoadTemplates(TemplateFolder());
	++m_savedVersion;
	std::vector<avatar::OwnPiece> &own = Doc().ownPieces;
	own.clear();
	for (const SavedTemplate &saved : m_saved)
		if (saved.piece)
			own.push_back({.id = saved.file.filename().string(), .label = PieceLabel(*saved.piece), .group = avatar::GroupOf(*saved.piece), .meshHash = saved.piece->meshHash, .source = saved.piece->source,
						   .add = [saved](avatar::Appearance &look) { return AddTemplate(look, saved); }});
	Doc().Touch();
}

std::string AvatarWorkshop::Where() const {
	const Baked *now = Now();
	if (!m_open || !now)
		return {};
	const FVector3 size = now->bounds.max - now->bounds.min;
	return i18n::Fmt("studio.avatar.where", std::format("{:.2f} × {:.2f} × {:.2f}", size.x, size.z, size.y), now->model->Mesh(0).triangles, now->overlaps.size());
}

void AvatarWorkshop::SaveSelectedTemplate() {
	const MeshPiece *p = Selected();
	Say(p && SaveTemplate(TemplateFolder(), Doc().draft, *p) ? "studio.avatar.template_saved" : "studio.avatar.template_failed");
	m_savedStale = true;
}

// ══════════════════════════════════════════════════════════════════════════
// Maillage
// ══════════════════════════════════════════════════════════════════════════

const AvatarWorkshop::EditShape &AvatarWorkshop::Shape() {
	MeshPiece *p = Selected();
	const Baked *now = Now();
	if (!p || !now) {
		m_shape = {};
		return m_shape;
	}
	const bool settled = p->meshHash == m_placedHash;
	const avatar::PieceFrame frame = avatar::FrameOf(*p, Doc().draft, *now->body);
	uint64_t key = core::HashCombine(p->meshHash, settled);
	const FVector3 seen[4] = {frame.origin, frame.axes[0], frame.axes[1], frame.axes[2]};
	key = core::HashBytes(seen, sizeof seen, core::HashCombine(key, settled ? 0 : now->key));
	if (key == m_shape.key)
		return m_shape;
	const Mesh &mesh = p->Mesh();
	EditShape s;
	s.key = key;
	if (!settled) // pas encore modifiée : là où elle est portée
		for (const avatar::PlacedPiece &q : now->model->Placed())
			if (!q.mirrored && q.rest.size() == mesh.points.size() && now->look.pieces[q.piece].id == p->id)
				s.points = q.rest;
	if (s.points.empty())
		for (const FVector3 &v : mesh.points)
			s.points.push_back(frame.ToBody(v));
	s.surface = physics::Surface(s.points, mesh.Triangles(&s.owners));
	std::map<polymesh::Edge, std::array<uint32_t, 2>> sides;
	for (Index f = 0; f < mesh.faces.size(); ++f)
		for (size_t i = 0; i < mesh.faces[f].points.size(); ++i) {
			auto &both = sides.try_emplace(polymesh::MakeEdge(mesh.faces[f].points[i], mesh.faces[f].points[(i + 1) % mesh.faces[f].points.size()]), std::array{UINT32_MAX, UINT32_MAX}).first->second;
			(both[0] == UINT32_MAX ? both[0] : both[1]) = f;
		}
	for (const auto &[edge, both] : sides)
		s.edges.push_back(edge), s.sides.push_back(both);
	m_shape = std::move(s);
	return m_shape;
}

bool AvatarWorkshop::BeginEdit() {
	const int index = SelectedIndex();
	const Baked *now = Now();
	if (index < 0 || !now)
		return false;
	MeshPiece &p = Doc().draft.pieces[size_t(index)];
	if (p.meshHash != m_placedHash) {
		avatar::FreezePiece(Doc().draft, size_t(index), avatar::BodyShape(Doc().draft));
		m_placedHash = Doc().draft.pieces[size_t(index)].meshHash;
	}
	return true;
}

void AvatarWorkshop::FinishEdit(Mesh mesh) {
	MeshPiece *p = Selected();
	if (!p)
		return;
	const avatar::PieceLimits limits;
	if (mesh.points.size() > limits.points || mesh.TriangleCount() > limits.triangles) {
		Say("studio.avatar.too_dense");
		return;
	}
	p->SetMesh(std::move(mesh));
	m_placedHash = p->meshHash;
	m_selection.Fit(p->Mesh());
}

void AvatarWorkshop::Apply(MeshTool tool, float amount) {
	if (!BeginEdit())
		return;
	Mesh mesh = Selected()->Mesh();
	MeshSelection chosen = m_selection;
	if (!ApplyMeshTool(mesh, chosen, tool, amount)) {
		Say(tool == MeshTool::Solidify ? "studio.avatar.already_solid" : "studio.avatar.select_first");
		return;
	}
	m_selection = std::move(chosen);
	FinishEdit(std::move(mesh));
	Doc().Touch();
}

void AvatarWorkshop::ExtrudeAndMove() {
	if (!BeginEdit())
		return;
	const MeshPiece before = *Selected();
	Apply(MeshTool::Extrude);
	if (m_selection.Empty())
		return;
	// La face extrudée suit la souris le long de sa normale.
	StartGesture(HandleKind::Move, 1, m_view.MouseX(), m_view.MouseY(), true);
	m_gesture.cancel = before;
	FVector3 normal{};
	const Mesh &mesh = Selected()->Mesh();
	for (const Index f : m_selection.faces)
		normal = normal + mesh.FaceNormal(f);
	const auto &axes = m_gesture.frame.axes;
	normal = axes[0] * normal.x + axes[1] * normal.y + axes[2] * normal.z;
	if (normal.LengthSq() > 1e-8f)
		m_gesture.handles.axes[1] = normal.Normalized();
	else
		m_gesture.axis = -1;
}

// ══════════════════════════════════════════════════════════════════════════
// Déplacer, tourner, mettre à l'échelle
// ══════════════════════════════════════════════════════════════════════════

AvatarWorkshop::Handles AvatarWorkshop::HandlesNow() {
	Handles h;
	const Baked *now = Now();
	if (!now)
		return h;
	if (m_mode == AvatarMode::Pose) {
		const std::vector<BoneMatrix> &bones = Doc().preview.Bones();
		if (!Clip() || bones.size() < voxel::kAvatarParts)
			return h;
		h.on = true;
		if (m_part > kWhole) { // un coude ou un genou ne tourne que dans un sens
			const size_t bone = avatar::kFirstHinge + size_t(m_part) - ClipKey::kHingeTrack;
			h.center = HingeAt(bone);
			h.axes = {bones[bone].x.Normalized() * -now->model->Rig().Hinge(bone).side, FVector3{}, FVector3{}};
			return h;
		}
		h.center = bones[size_t(m_part == kWhole ? int(AvatarPart::Body) : m_part)].t;
		if (m_handle == HandleKind::Move && m_part == kWhole)
			return h;
		// Axe réel de chaque angle d'Euler : dérivée numérique de la posture, quel que soit l'ordre des rotations.
		const voxel::AvatarPose pose = PoseNow();
		const AvatarPart part = m_part == kWhole ? AvatarPart::Body : AvatarPart(m_part);
		const auto tips = [&](const voxel::AvatarPose &q) {
			const FVector3 o = voxel::AvatarTransform(q, part, {});
			return std::array{voxel::AvatarTransform(q, part, {1, 0, 0}) - o, voxel::AvatarTransform(q, part, {0, 1, 0}) - o, voxel::AvatarTransform(q, part, {0, 0, 1}) - o};
		};
		constexpr float kStep = 1e-3f;
		const auto base = tips(pose);
		for (int k = 0; k < 3; ++k) {
			voxel::AvatarPose q = pose;
			FVector3 &r = m_part == kWhole ? q.rootRotation : q.rotation[size_t(m_part)];
			(k == 0 ? r.x : k == 1 ? r.y : r.z) += kStep;
			const auto moved = tips(q);
			FVector3 axis{};
			for (size_t i = 0; i < 3; ++i)
				axis = axis + base[i].Cross(moved[i] - base[i]);
			h.axes[size_t(k)] = axis.LengthSq() > 1e-12f ? axis.Normalized() : FVector3{};
		}
		return h;
	}
	MeshPiece *p = Selected();
	if (!p || !p->visible)
		return h;
	const avatar::PieceFrame frame = avatar::FrameOf(*p, Doc().draft, *now->body);
	FVector3 center = frame.origin;
	if (m_mode == AvatarMode::Mesh) {
		const std::vector<Index> chosen = m_selection.Points(p->Mesh());
		const EditShape &shape = Shape();
		if (chosen.empty() || shape.points.size() != p->Mesh().points.size())
			return h;
		center = {};
		for (const Index i : chosen)
			center = center + shape.points[i];
		center = center * (1.f / float(chosen.size()));
	} else if (m_mode != AvatarMode::Object) {
		return h;
	}
	h.on = true;
	h.center = ToView(center);
	if (m_local || (m_handle == HandleKind::Scale && m_mode == AvatarMode::Object))
		for (size_t k = 0; k < 3; ++k)
			h.axes[k] = frame.axes[k].Normalized();
	return h;
}

void AvatarWorkshop::StartGesture(HandleKind kind, int axis, float mx, float my, bool modal) {
	EndGesture(true);
	const HandleKind before = std::exchange(m_handle, kind);
	const bool pose = m_mode == AvatarMode::Pose;
	if (pose && kind == HandleKind::Scale)
		m_handle = kind = HandleKind::Rotate;
	if (pose && kind == HandleKind::Move && m_part != kWhole)
		m_handle = kind = HandleKind::Rotate;
	if (m_mode == AvatarMode::Mesh && !BeginEdit()) {
		m_handle = before;
		return;
	}
	Gesture g;
	g.handles = HandlesNow();
	if (!g.handles.on) {
		m_handle = before;
		return;
	}
	g.on = true, g.modal = modal, g.kind = kind, g.axis = axis, g.mx = mx, g.my = my;
	if (pose) {
		const voxel::AvatarPose now = PoseNow();
		g.angles = avatar::KeyFromPose(now, 0.f).Angles(size_t(m_part));
		g.shift = {now.rootOffset.x, now.rootOffset.y, now.rootOffset.z};
		if (kind == HandleKind::Rotate && axis < 0)
			g.axis = 0; // les angles d'une articulation se règlent un par un
		m_playing = false;
	} else {
		MeshPiece *p = Selected();
		g.start = g.cancel = *p;
		g.frame = avatar::FrameOf(*p, Doc().draft, *Now()->body);
		g.magnet = m_magnet && m_mode == AvatarMode::Object && p->fit == PieceFit::Rigid;
		if (m_mode == AvatarMode::Mesh) {
			g.points = m_selection.Points(p->Mesh());
			if (m_symmetry)
				g.twins = MirrorTwins(p->Mesh());
		}
	}
	m_gesture = std::move(g);
}

void AvatarWorkshop::UpdateGesture(ui::Context &u) {
	Gesture &g = m_gesture;
	if (!g.on)
		return;
	avatar::AvatarPreview &preview = Doc().preview;
	const auto center = preview.ToScreen(g.handles.center);
	if (!center)
		return;
	const auto [cx, cy] = *center;
	const float mx = u.MouseX(), my = u.MouseY();
	const math::FRay from = preview.RayAt(g.mx, g.my), to = preview.RayAt(mx, my);
	const FVector3 facing = (g.handles.center - from.origin).Normalized();
	const FVector3 axis = g.axis >= 0 ? g.handles.axes[size_t(g.axis)] : facing * -1.f;
	float typed = 0.f;
	const bool exact = !g.typed.empty() && g.typed != "-" && std::sscanf(g.typed.c_str(), "%f", &typed) == 1;
	const bool step = u.Ctrl();
	switch (g.kind) {
	case HandleKind::Move: {
		FVector3 move = OnPlane(to, g.handles.center, facing) - OnPlane(from, g.handles.center, facing);
		std::optional<Hit> surface;
		if (g.axis >= 0) { // seulement le long de l'axe, mesuré à l'écran
			const auto tip = preview.ToScreen(g.handles.center + axis * 0.1f);
			const float ax = tip ? ((*tip)[0] - cx) * 10.f : 0.f, ay = tip ? ((*tip)[1] - cy) * 10.f : 0.f, size = ax * ax + ay * ay;
			float amount = size > 25.f ? ((mx - g.mx) * ax + (my - g.my) * ay) / size : 0.f;
			amount = exact ? typed : step ? std::round(amount * 100.f) / 100.f : amount;
			move = axis * amount;
			g.amount = amount;
		} else {
			if (g.magnet && !u.Alt())
				surface = Pick(RestRay(mx, my), SelectedIndex());
			g.amount = move.Length();
		}
		ApplyGesture(move, 0.f, {1.f, 1.f, 1.f}, surface ? &*surface : nullptr);
		break;
	}
	case HandleKind::Rotate: {
		// Sens de la rotation à l'écran : celui d'un petit angle autour de l'axe.
		const FVector3 side = std::fabs(axis.Dot(facing)) > 0.15f ? axis.Cross(std::fabs(axis.y) < 0.9f ? FVector3{0, 1, 0} : FVector3{1, 0, 0}).Normalized() : FVector3{};
		float angle = 0.f;
		if (side.LengthSq() > 0.5f) {
			const auto a = preview.ToScreen(g.handles.center + side * 0.1f), b = preview.ToScreen(g.handles.center + Turn(side, axis, 0.2f) * 0.1f);
			const float sign = a && b && ((*a)[0] - cx) * ((*b)[1] - cy) - ((*a)[1] - cy) * ((*b)[0] - cx) < 0.f ? -1.f : 1.f;
			angle = std::remainder(std::atan2(my - cy, mx - cx) - std::atan2(g.my - cy, g.mx - cx), 2.f * std::numbers::pi_v<float>) * sign;
		} else { // axe dans le plan de l'écran : on fait rouler la pièce sous la souris
			const auto tip = preview.ToScreen(g.handles.center + axis * 0.1f);
			const float ax = tip ? (*tip)[0] - cx : 1.f, ay = tip ? (*tip)[1] - cy : 0.f, size = std::max(std::hypot(ax, ay), 1e-3f);
			angle = ((mx - g.mx) * -ay + (my - g.my) * ax) / size * 0.012f;
		}
		angle = exact ? typed * kRadians : step ? std::round(angle / (parameters::piece::kAngleSnap * kRadians)) * parameters::piece::kAngleSnap * kRadians : angle;
		g.amount = angle / kRadians;
		ApplyGesture({}, angle, {1.f, 1.f, 1.f}, nullptr);
		break;
	}
	default: {
		float ratio = std::hypot(mx - cx, my - cy) / std::max(std::hypot(g.mx - cx, g.my - cy), 8.f);
		ratio = exact ? typed : step ? std::max(0.1f, std::round(ratio * 10.f) / 10.f) : std::max(ratio, 0.01f);
		g.amount = ratio;
		ApplyGesture({}, 0.f, {g.axis < 0 || g.axis == 0 ? ratio : 1.f, g.axis < 0 || g.axis == 1 ? ratio : 1.f, g.axis < 0 || g.axis == 2 ? ratio : 1.f}, nullptr);
	}
	}
}

void AvatarWorkshop::ApplyGesture(const FVector3 &move, float angle, const FVector3 &scale, const Hit *surface) {
	Gesture &g = m_gesture;
	const FVector3 facing = (g.handles.center - Doc().preview.RayAt(g.mx, g.my).origin).Normalized();
	const FVector3 axis = g.axis >= 0 ? g.handles.axes[size_t(g.axis)] : facing * -1.f;
	if (m_mode == AvatarMode::Pose) {
		if (g.kind == HandleKind::Move) {
			std::array<float, 3> shift{g.shift[0] + move.x, g.shift[1] + move.y, g.shift[2] + move.z};
			SetPart(kWhole, nullptr, &shift);
		} else {
			std::array<float, 3> angles = g.angles;
			angles[size_t(std::max(g.axis, 0))] += angle / kRadians;
			if (m_part > kWhole)
				angles[0] = std::clamp(angles[0], 0.f, voxel::kMaxBend / kRadians);
			SetPart(m_part, &angles, nullptr);
		}
		return;
	}
	MeshPiece *p = Selected();
	const Baked *now = Now();
	if (!p || !now)
		return;
	const FVector3 shift = ToRest(move, true);
	if (m_mode == AvatarMode::Object) {
		*p = g.start;
		if (g.kind == HandleKind::Move) {
			const auto frame = surface ? physics::SnapTo(surface->piece >= 0 && surface->placed < now->surfaces.size() ? now->surfaces[surface->placed] : now->body->Skin(), surface->at, 0.1f) : std::nullopt;
			if (frame)
				avatar::PlaceOn(*p, *now->body, surface->anchor, *frame);
			else
				p->offset = {g.start.offset[0] + shift.x, g.start.offset[1] + shift.y, g.start.offset[2] + shift.z};
		} else if (g.kind == HandleKind::Rotate) {
			std::array<FVector3, 3> axes = AxesOf(g.start.rotation);
			for (FVector3 &a : axes)
				a = Turn(a, axis, angle);
			p->rotation = AnglesOf(axes);
		} else {
			for (size_t k = 0; k < 3; ++k)
				p->scale[k] = std::clamp(g.start.scale[k] * (k == 0 ? scale.x : k == 1 ? scale.y : scale.z), parameters::piece::kScale.min, parameters::piece::kScale.max);
		}
		return;
	}
	Mesh mesh = g.start.Mesh();
	const FVector3 center = ToRest(g.handles.center);
	const auto placed = [&](const FVector3 &point) {
		FVector3 d = g.frame.ToBody(point) - center;
		if (g.kind == HandleKind::Rotate)
			d = Turn(d, axis, angle);
		else if (g.kind == HandleKind::Scale)
			for (size_t k = 0; k < 3; ++k)
				d = d + g.handles.axes[k] * (d.Dot(g.handles.axes[k]) * ((k == 0 ? scale.x : k == 1 ? scale.y : scale.z) - 1.f));
		return g.frame.ToMesh(center + d + shift);
	};
	for (const Index i : g.points) {
		if (i >= mesh.points.size())
			continue;
		const Index twin = i < g.twins.size() ? g.twins[i] : UINT32_MAX;
		FVector3 to = placed(g.start.Mesh().points[i]);
		if (twin == i)
			to.x = 0.f; // reste dans le plan de symétrie
		mesh.points[i] = to;
		if (twin != i && twin < mesh.points.size() && !std::ranges::binary_search(g.points, twin))
			mesh.points[twin] = {-to.x, to.y, to.z};
	}
	FinishEdit(std::move(mesh));
}

void AvatarWorkshop::EndGesture(bool keep) {
	if (!std::exchange(m_gesture.on, false))
		return;
	if (!keep) {
		if (m_mode == AvatarMode::Pose) {
			SetPart(m_part, &m_gesture.angles, &m_gesture.shift);
		} else if (MeshPiece *p = Selected()) {
			*p = m_gesture.cancel;
			if (m_mode == AvatarMode::Mesh)
				m_placedHash = p->meshHash, m_selection.Fit(p->Mesh());
		}
	}
	Doc().Touch();
}

// ══════════════════════════════════════════════════════════════════════════
// Animation
// ══════════════════════════════════════════════════════════════════════════

AvatarClip *AvatarWorkshop::Clip() {
	auto &clips = Doc().draft.clips;
	const auto it = std::ranges::find(clips, m_clip, &AvatarClip::id);
	return m_clip.empty() || it == clips.end() ? nullptr : &*it;
}

voxel::AvatarPose AvatarWorkshop::BasePose() const {
	voxel::AvatarInput in;
	in.time = m_playhead;
	const auto &clips = Doc().draft.clips;
	if (const auto it = std::ranges::find(clips, m_clip, &AvatarClip::id); it != clips.end())
		switch (it->use) { // la posture que l'animation complète en jeu
		case avatar::ClipUse::Walk: in.state = voxel::AvatarState::Walk, in.speed = 4.f, in.walkPhase = m_playhead * 7.2f; break;
		case avatar::ClipUse::Crouch: in.state = voxel::AvatarState::Crouch; break;
		case avatar::ClipUse::Sit: in.state = voxel::AvatarState::Sit; break;
		case avatar::ClipUse::Sleep: in.state = voxel::AvatarState::Sleep; break;
		case avatar::ClipUse::Swim: in.state = voxel::AvatarState::Swim; break;
		case avatar::ClipUse::FreeFall: in.state = voxel::AvatarState::FreeFall; break;
		case avatar::ClipUse::Fly: in.state = voxel::AvatarState::Fly; break;
		case avatar::ClipUse::Climb: in.state = voxel::AvatarState::Climb; break;
		case avatar::ClipUse::Ride: in.state = voxel::AvatarState::Ride; break;
		default: break;
		}
	return voxel::ComputeAvatarPose(in);
}

voxel::AvatarPose AvatarWorkshop::PoseNow() {
	const AvatarClip *clip = Clip();
	return clip ? avatar::SampleClip(*clip, m_playhead, BasePose()) : BasePose();
}

void AvatarWorkshop::SetPart(int part, const std::array<float, 3> *angles, const std::array<float, 3> *shift) {
	AvatarClip *clip = Clip();
	if (!clip)
		return;
	const float time = std::round(m_playhead * 100.f) / 100.f;
	auto key = std::ranges::find_if(clip->keys, [&](const ClipKey &k) { return std::fabs(k.time - time) < 0.012f; });
	if (key == clip->keys.end()) {
		if (clip->keys.size() >= avatar::ClipLimits{}.keys)
			return Say("studio.avatar.full");
		ClipKey fresh = avatar::KeyFromPose(PoseNow(), time);
		fresh.parts = 0;
		clip->keys.push_back(fresh);
		clip->Sort();
		key = std::ranges::find_if(clip->keys, [&](const ClipKey &k) { return std::fabs(k.time - time) < 0.012f; });
	}
	const size_t track = size_t(part);
	const uint16_t bit = ClipKey::Bit(track);
	if (!(key->parts & bit)) { // la partie rejoint la clé telle qu'elle est à cet instant
		const ClipKey seen = avatar::KeyFromPose(PoseNow(), time);
		key->SetAngles(track, seen.Angles(track));
		if (part == kWhole)
			key->shift = seen.shift;
		key->parts |= bit;
	}
	if (angles)
		key->SetAngles(track, *angles);
	if (shift && part == kWhole)
		key->shift = *shift;
	m_key = int(key - clip->keys.begin());
	m_playhead = key->time;
}

void AvatarWorkshop::AddClip(std::optional<AvatarClip> clip) {
	avatar::Appearance &look = Doc().draft;
	if (!clip || look.clips.size() >= avatar::ClipLimits{}.clips)
		return Say("studio.avatar.full");
	clip->id = avatar::FreeClipId(look, clip->id.empty() ? "clip" : clip->id);
	m_clip = clip->id;
	look.clips.push_back(std::move(*clip));
	m_playhead = 0.f, m_key = -1;
	SetMode(AvatarMode::Pose);
	Doc().Touch();
}

void AvatarWorkshop::PlaySound(const std::string &name) {
	const auto &own = Doc().draft.sounds;
	if (const auto it = std::ranges::find(own, name, &avatar::AvatarSound::name); it != own.end())
		m_app.audio.Audition(std::format("avatar_{:016x}", it->hash), it->data);
	else
		m_app.audio.Audition(name);
}

void AvatarWorkshop::Play(float dt) {
	const AvatarClip *clip = Clip();
	if (!m_playing || !clip || m_gesture.on)
		return;
	const float before = m_playhead;
	m_playhead += dt;
	const auto cues = [&](float from, float to) {
		for (const avatar::ClipCue &c : clip->cues)
			if (c.time >= from && c.time < to)
				PlaySound(c.sound);
	};
	cues(before, std::min(m_playhead, clip->duration + 1e-3f));
	if (m_playhead < clip->duration)
		return;
	if (clip->loop) {
		m_playhead = std::fmod(m_playhead, std::max(clip->duration, 0.05f));
		cues(0.f, m_playhead);
	} else {
		m_playhead = clip->duration, m_playing = false;
	}
}

} // namespace voxelia::studio
