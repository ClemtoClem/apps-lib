// Voxelia Studio — atelier du personnage : vue 3D, poignées, pinceaux et raccourcis (avatar_workshop.hpp).
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

#include <core/hash.hpp>
#include <ui/i18n.hpp>
#include <ui/icons.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/studio/avatar_workshop.hpp"
#include "voxelia/studio/parameters.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

using avatar::MeshPiece;
using polymesh::Index;
using polymesh::Mesh;
using sdl3::Rgba;
using sdl3::WithAlpha;
using voxel::AvatarPart;

namespace {

using parameters::colors::kPicked, parameters::colors::kWrong;
constexpr auto &kAxis = parameters::colors::kAvatarAxes;
constexpr int kWhole = int(avatar::ClipKey::kWholeTrack), kHinge = int(avatar::ClipKey::kHingeTrack), kHinges = int(avatar::kHinges);

std::string T(std::string_view key) { return std::string(ui::Tr(key)); }

float ToSegment(float px, float py, const std::array<float, 2> &a, const std::array<float, 2> &b) {
	const float dx = b[0] - a[0], dy = b[1] - a[1], size = dx * dx + dy * dy;
	const float t = size > 1e-6f ? std::clamp(((px - a[0]) * dx + (py - a[1]) * dy) / size, 0.f, 1.f) : 0.f;
	return std::hypot(px - a[0] - dx * t, py - a[1] - dy * t);
}
std::array<FVector3, 2> Around(const FVector3 &axis) {
	const FVector3 u = axis.Cross(std::fabs(axis.y) < 0.9f ? FVector3{0, 1, 0} : FVector3{1, 0, 0}).Normalized();
	return {u, axis.Cross(u)};
}
void Pill(sdl3::Canvas &c, float x, float y, const std::string &text, sdl3::Color ink) { // lisible aussi sur le personnage
	c.FillRoundRect({x - 6.f, y - 3.f, c.MeasureText(text, 12.f) + 12.f, 21.f}, 6.f, Rgba(12, 15, 22, 170));
	c.Text(x, y, text, ink, 12.f);
}
void Ring(sdl3::Canvas &c, float x, float y, float radius, sdl3::Color color, float width) { c.StrokeRoundRect({x - radius, y - radius, radius * 2.f, radius * 2.f}, radius, color, width); }
template <typename T> void Toggle(std::vector<T> &list, const T &value) {
	const auto at = std::ranges::lower_bound(list, value);
	if (at != list.end() && *at == value)
		list.erase(at);
	else
		list.insert(at, value);
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════
// Vue
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::DrawView(ui::Context &u) {
	const sdl3::FRect area = u.Remaining();
	if (area.w < 16.f || area.h < 16.f)
		return;
	avatar::AvatarStudio &doc = Doc();
	const Baked *now = Now();
	sdl3::Canvas &c = u.Canvas();
	if (!now) {
		c.FillRect(area, style::kCanvas);
		c.TextCentered(area, T("studio.avatar.loading"), u.Style().textDim, 14.f);
		return;
	}
	const ui::Context::Interaction it = u.Interact(u.MakeId("##avatar_view"), area, sdl3::SystemCursor::DEFAULT);
	const float mx = u.MouseX(), my = u.MouseY();
	const bool over = area.Contains(mx, my);
	const bool voxels = m_mode == AvatarMode::View && doc.category == avatar::StudioCategory::Voxels && doc.Tab() == 0;
	const bool editing = m_mode != AvatarMode::View;

	m_hotHandle = m_gesture.on || m_navigating || !it.hovered ? -1 : HandleAt(mx, my);
	Navigate(u, it, area);
	if (!m_keyboardBusy && (over || m_gesture.on))
		Shortcuts(u, area);
	UpdateGesture(u);
	if (m_gesture.on) {
		if (u.MousePressed(sdl3::MouseButton::Right) || u.KeycodePressed(SDLK_ESCAPE))
			EndGesture(false);
		else if (m_gesture.modal ? u.MousePressed() || u.KeycodePressed(SDLK_RETURN) || u.KeycodePressed(SDLK_KP_ENTER) : !u.MouseDown())
			EndGesture(true);
	} else if (!m_navigating) {
		const bool hovered = it.hovered || (over && (m_stroke || m_boxing));
		switch (m_mode) {
		case AvatarMode::Object: ObjectInput(u, hovered); break;
		case AvatarMode::Mesh: MeshInput(u, hovered); break;
		case AvatarMode::Sculpt: SculptInput(u, hovered); break;
		case AvatarMode::Paint: PaintInput(u, hovered); break;
		case AvatarMode::Pose: PoseInput(u, hovered); break;
		default:
			if (voxels)
				avatar::SculptVoxels(doc, u, it.hovered || (doc.stroke.active && over));
		}
	}

	doc.lookX = over && !editing ? std::clamp((mx - area.Center().x) / (area.w * 0.5f), -1.f, 1.f) : 0.f;
	doc.lookY = over && !editing ? std::clamp((area.Center().y - my) / (area.h * 0.5f), -1.f, 1.f) : 0.f;
	static const voxel::AvatarPose kRest{};
	const voxel::AvatarPose posed = m_mode == AvatarMode::Pose ? PoseNow() : kRest;
	avatar::PreviewSettings ps;
	ps.model = now->model;
	ps.light = doc.light;
	ps.gridBackground = doc.gridBackground;
	ps.skin = doc.draft.wearSkin ? doc.SkinPixels(m_app) : std::span<const uint8_t>{};
	ps.time = m_time;
	ps.fast = m_navigating || m_gesture.on || m_stroke || m_playing;
	if (editing) { // le corps au repos, ou la pose de l'animation : rien d'autre ne bouge
		ps.custom = &posed;
		ps.still = ps.holdFrame = true;
		ps.expression.expression = doc.draft.face.defaultExpression;
	} else {
		ps.pose = voxels ? avatar::PreviewPose::Idle : doc.pose;
		ps.gameplayPreview = doc.gameplayPreview;
		ps.time = voxels ? 0.f : doc.animTime; // la sculpture vise un corps immobile
		ps.expression = doc.CurrentExpression();
		ps.deploy = doc.pose == avatar::PreviewPose::Fly ? 1.f : 0.25f;
		if (const avatar::CustomVoxelLayer *layer = voxels ? doc.ActiveVoxelLayer() : nullptr) {
			ps.gridBox = &layer->grid;
			ps.cursor = doc.cursor;
		}
	}
	doc.preview.Draw(c, now->look, area, doc.camera, ps);
	c.PushClip(area);
	DrawOverlays(u, area);
	c.PopClip();
}

void AvatarWorkshop::Navigate(ui::Context &u, const ui::Context::Interaction &it, const sdl3::FRect &) {
	using B = sdl3::MouseButton;
	avatar::AvatarStudio &doc = Doc();
	const bool voxels = m_mode == AvatarMode::View && doc.category == avatar::StudioCategory::Voxels && doc.Tab() == 0;
	const bool freeLeft = m_mode == AvatarMode::View && !voxels;
	const float mx = u.MouseX(), my = u.MouseY();
	if (it.hovered && !m_gesture.on && (u.MousePressed(B::Right) || (u.MousePressed(B::Middle) && !voxels) || (u.MousePressed(B::Left) && (freeLeft || u.Alt())))) {
		m_navigating = true;
		m_panning = u.Shift() || (freeLeft && u.MousePressed(B::Right));
		doc.spin = 0.f;
		m_lastX = mx, m_lastY = my;
	} else if (m_navigating && !u.MouseDown(B::Right) && !u.MouseDown(B::Middle) && !u.MouseDown(B::Left)) {
		m_navigating = false;
	}
	doc.dragging = m_navigating;
	if (m_navigating) {
		const float dx = mx - m_lastX, dy = my - m_lastY;
		m_lastX = mx, m_lastY = my;
		if (m_panning) {
			doc.camera.panX += dx, doc.camera.panY += dy;
		} else {
			doc.camera.yaw += dx * parameters::avatarCamera::kYawPerPixel;
			doc.camera.pitch = parameters::avatarCamera::kPitch.Clamp(doc.camera.pitch + dy * parameters::avatarCamera::kPitchPerPixel);
			doc.spin = freeLeft && u.Dt() > 0.f ? std::clamp(dx * parameters::avatarCamera::kYawPerPixel / u.Dt(), -parameters::avatarCamera::kMaxSpin, parameters::avatarCamera::kMaxSpin) : 0.f;
		}
	}
	if (m_mode == AvatarMode::View && it.doubleClicked && !voxels)
		doc.FocusCamera();
	if (it.hovered && u.WheelY() != 0.f && !voxels) {
		if (u.Ctrl() && (m_mode == AvatarMode::Sculpt || m_mode == AvatarMode::Paint)) { // taille du pinceau
			const float k = std::pow(parameters::brush::kGrowthPerNotch, u.WheelY());
			m_radius = parameters::brush::kSculptRadius.Clamp(m_radius * k), m_paintRadius = parameters::brush::kPaintRadius.Clamp(m_paintRadius * k);
		} else {
			const float before = doc.camera.zoom;
			doc.camera.zoom = parameters::avatarCamera::kZoom.Clamp(before * std::pow(parameters::avatarCamera::kZoomPerNotch, u.WheelY()));
			doc.camera.panX *= doc.camera.zoom / before, doc.camera.panY *= doc.camera.zoom / before;
		}
	}
}

void AvatarWorkshop::Shortcuts(ui::Context &u, const sdl3::FRect &) {
	const auto key = [&](SDL_Keycode k) { return u.KeycodePressed(k); };
	Gesture &g = m_gesture;
	if (g.on) { // axe et valeur du geste en cours
		for (int a = 0; a < 3; ++a)
			if (key(SDL_Keycode(SDLK_X + SDL_Keycode(a))))
				g.axis = g.axis == a && m_mode != AvatarMode::Pose ? -1 : a, g.handles.axes = m_mode == AvatarMode::Pose ? g.handles.axes : HandlesNow().axes;
		if (g.modal) {
			if (key(SDLK_BACKSPACE) && !g.typed.empty())
				g.typed.pop_back();
			for (const char ch : u.TextInput())
				if (((ch >= '0' && ch <= '9') || ch == '.' || (ch == '-' && g.typed.empty())) && g.typed.size() < 10)
					g.typed += ch;
		}
		return;
	}
	if (u.Ctrl()) {
		if (m_mode == AvatarMode::Mesh && key(SDLK_R))
			Apply(MeshTool::LoopCut);
		return;
	}
	avatar::PreviewCamera &cam = Doc().camera;
	constexpr float kQuarter = std::numbers::pi_v<float> * 0.5f;
	if (key(SDLK_KP_1))
		cam.yaw = 0.f, cam.pitch = 0.f;
	if (key(SDLK_KP_3))
		cam.yaw = kQuarter, cam.pitch = 0.f;
	if (key(SDLK_KP_7))
		cam.yaw = 0.f, cam.pitch = parameters::avatarCamera::kPitch.max;
	if (key(SDLK_KP_9))
		cam.yaw = kQuarter * 2.f, cam.pitch = 0.f;
	if (key(SDLK_F))
		if (m_mode != AvatarMode::Mesh)
			Doc().FocusCamera();
	if (key(SDLK_TAB) && !m_piece.empty())
		SetMode(m_mode == AvatarMode::Mesh ? AvatarMode::Object : AvatarMode::Mesh);

	const bool transforms = m_mode == AvatarMode::Object || m_mode == AvatarMode::Mesh || m_mode == AvatarMode::Pose;
	const auto start = [&](HandleKind kind) { StartGesture(kind, -1, u.MouseX(), u.MouseY(), true); };
	if (transforms) {
		if (key(SDLK_G))
			start(HandleKind::Move);
		else if (key(SDLK_R))
			start(HandleKind::Rotate);
		else if (key(SDLK_S))
			start(HandleKind::Scale);
	}
	if (m_mode == AvatarMode::Object && !m_piece.empty()) {
		if (key(SDLK_D) && u.Shift())
			Duplicate();
		if (key(SDLK_DELETE) || key(SDLK_X))
			Remove(m_piece);
		if (MeshPiece *p = Selected(); p && key(SDLK_H))
			p->visible = !p->visible, Doc().Touch();
	}
	MeshPiece *p = Selected();
	if (m_mode == AvatarMode::Mesh && p) {
		const Mesh &mesh = p->Mesh();
		for (int i = 0; i < 3; ++i)
			if (key(SDL_Keycode(SDLK_1 + SDL_Keycode(i))))
				m_selection.Switch(mesh, MeshPick(i));
		if (key(SDLK_A))
			m_selection.Empty() ? m_selection.SelectAll(mesh) : m_selection.Clear();
		if (key(SDLK_L))
			m_selection.SelectPoints(mesh, polymesh::LinkedPoints(mesh, m_selection.Points(mesh)));
		if (key(SDLK_PLUS) || key(SDLK_KP_PLUS))
			m_selection.SelectPoints(mesh, polymesh::GrowPoints(mesh, m_selection.Points(mesh)));
		if (key(SDLK_E))
			ExtrudeAndMove();
		if (key(SDLK_I))
			Apply(MeshTool::Inset);
		if (key(SDLK_F))
			Apply(MeshTool::Fill);
		if (key(SDLK_M))
			Apply(MeshTool::Merge);
		if (key(SDLK_N))
			Apply(MeshTool::Flip);
		if (key(SDLK_D) && u.Shift())
			Apply(MeshTool::Duplicate);
		if (key(SDLK_DELETE) || key(SDLK_X))
			Apply(MeshTool::Delete);
	}
	if (m_mode == AvatarMode::Pose && key(SDLK_SPACE))
		m_playing = !m_playing && Clip();
}

// ══════════════════════════════════════════════════════════════════════════
// Souris, mode par mode
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::ObjectInput(ui::Context &u, bool hovered) {
	if (!hovered || !u.MousePressed() || u.Alt())
		return;
	if (m_hotHandle >= 0)
		return StartGesture(m_handle, m_hotHandle == 3 ? -1 : m_hotHandle, u.MouseX(), u.MouseY(), false);
	const auto hit = Pick(RestRay(u.MouseX(), u.MouseY()));
	const Baked *now = Now();
	m_drop = hit;
	if (hit && hit->piece >= 0 && size_t(hit->piece) < now->look.pieces.size()) {
		const std::string id = now->look.pieces[size_t(hit->piece)].id;
		const bool again = id == m_piece;
		Select(id);
		if (again) // déjà choisie : on la glisse directement sur la surface
			StartGesture(HandleKind::Move, -1, u.MouseX(), u.MouseY(), false);
	} else {
		Select({});
		m_bodyPart = hit ? int(hit->anchor) : -1;
		if (hit)
			Reveal();
	}
}

void AvatarWorkshop::SelectAt(float mx, float my, bool add, bool loop) {
	MeshPiece *p = Selected();
	if (!p)
		return;
	const Mesh &mesh = p->Mesh();
	const EditShape &shape = Shape();
	const avatar::AvatarPreview &preview = Doc().preview;
	if (!add)
		m_selection.Clear();
	const auto screen = [&](Index i) { return preview.ToScreen(ToView(shape.points[i])); };
	const auto seen = [&](const FVector3 &v) { return m_xray || preview.Visible(ToView(v), 0.03f); };
	if (m_selection.pick == MeshPick::Faces) {
		if (const auto h = shape.surface.Raycast(RestRay(mx, my), 1e9f, m_xray))
			Toggle(m_selection.faces, Index(shape.owners[h->triangle]));
	} else if (m_selection.pick == MeshPick::Points) {
		float best = 12.f;
		Index chosen = UINT32_MAX;
		for (Index i = 0; i < shape.points.size(); ++i)
			if (const auto s = screen(i))
				if (const float d = std::hypot((*s)[0] - mx, (*s)[1] - my); d < best && seen(shape.points[i]))
					best = d, chosen = i;
		if (chosen != UINT32_MAX)
			Toggle(m_selection.points, chosen);
	} else {
		float best = 10.f;
		const polymesh::Edge *chosen = nullptr;
		for (const polymesh::Edge &e : shape.edges) {
			const auto a = screen(e.first), b = screen(e.second);
			if (a && b)
				if (const float d = ToSegment(mx, my, *a, *b); d < best && seen((shape.points[e.first] + shape.points[e.second]) * 0.5f))
					best = d, chosen = &e;
		}
		if (chosen && loop) {
			for (const polymesh::Edge &e : polymesh::EdgeRing(mesh, *chosen))
				if (!std::ranges::binary_search(m_selection.edges, e))
					Toggle(m_selection.edges, e);
		} else if (chosen) {
			Toggle(m_selection.edges, *chosen);
		}
	}
}

void AvatarWorkshop::SelectInBox(float x0, float y0, float x1, float y1, bool add) {
	MeshPiece *p = Selected();
	if (!p)
		return;
	if (x0 > x1)
		std::swap(x0, x1);
	if (y0 > y1)
		std::swap(y0, y1);
	const EditShape &shape = Shape();
	std::vector<Index> chosen;
	if (add)
		chosen = m_selection.Points(p->Mesh());
	for (Index i = 0; i < shape.points.size(); ++i) {
		const FVector3 v = ToView(shape.points[i]);
		const auto s = Doc().preview.ToScreen(v);
		if (s && (*s)[0] >= x0 && (*s)[0] <= x1 && (*s)[1] >= y0 && (*s)[1] <= y1 && (m_xray || Doc().preview.Visible(v, 0.03f)))
			chosen.push_back(i);
	}
	m_selection.SelectPoints(p->Mesh(), std::move(chosen));
}

void AvatarWorkshop::MeshInput(ui::Context &u, bool hovered) {
	const float mx = u.MouseX(), my = u.MouseY();
	if (m_boxing && !u.MouseDown()) {
		m_boxing = false;
		if (std::hypot(mx - m_boxX, my - m_boxY) > 6.f)
			SelectInBox(m_boxX, m_boxY, mx, my, u.Shift());
		else
			SelectAt(mx, my, u.Shift(), u.Ctrl());
	}
	if (!hovered || !u.MousePressed() || u.Alt())
		return;
	if (m_hotHandle >= 0)
		return StartGesture(m_handle, m_hotHandle == 3 ? -1 : m_hotHandle, mx, my, false);
	if (!Selected()) { // rien à modifier : la pièce ou la partie du corps visée le devient
		const auto hit = Pick(RestRay(mx, my));
		if (hit && hit->piece >= 0)
			Select(Now()->look.pieces[size_t(hit->piece)].id);
		else if (hit)
			MakeEditable(hit->anchor);
		return;
	}
	m_boxing = true;
	m_boxX = mx, m_boxY = my;
}

void AvatarWorkshop::SculptInput(ui::Context &u, bool hovered) {
	const float mx = u.MouseX(), my = u.MouseY();
	MeshPiece *p = Selected();
	if (!p) {
		m_brushAt.reset();
		return MeshInput(u, hovered); // choisir d'abord une forme
	}
	const bool grabbing = m_stroke && m_brush == polymesh::BrushKind::Grab;
	const math::FRay ray = RestRay(mx, my);
	if (!grabbing) {
		m_brushAt.reset();
		if (hovered)
			if (const auto h = Shape().surface.Raycast(ray, 1e9f, false))
				m_brushAt = Hit{.piece = SelectedIndex(), .body = false, .anchor = p->anchor, .at = h->point, .normal = h->normal, .distance = h->distance, .placed = 0, .triangle = h->triangle};
	}
	if (m_stroke && !u.MouseDown()) {
		m_stroke = false;
		Doc().Touch();
	}
	if (hovered && u.MousePressed() && !u.Alt() && m_brushAt && BeginEdit()) {
		m_stroke = true;
		m_grab = m_brushAt->at;
		m_lastX = mx, m_lastY = my;
	}
	if (!m_stroke || !m_brushAt)
		return;
	p = Selected();
	const avatar::PieceFrame frame = avatar::FrameOf(*p, Doc().draft, *Now()->body);
	const float size = (frame.axes[0].Length() + frame.axes[1].Length() + frame.axes[2].Length()) / 3.f;
	polymesh::Brush brush;
	brush.kind = m_brush;
	brush.radius = m_radius / std::max(size, 1e-3f);
	brush.strength = m_strength;
	brush.center = frame.ToMesh(m_brushAt->at);
	brush.normal = frame.ToMesh(m_brushAt->normal, true).Normalized();
	if (m_brush == polymesh::BrushKind::Grab) {
		const FVector3 facing = ray.dir;
		const float along = std::max(ray.dir.Dot(facing), 1e-3f);
		const FVector3 to = ray.At((m_grab - ray.origin).Dot(facing) / along);
		if ((to - m_brushAt->at).LengthSq() < 1e-10f)
			return;
		brush.delta = frame.ToMesh(to - m_brushAt->at, true);
		brush.strength = 1.f;
		m_brushAt->at = to;
	} else {
		// Même vitesse quelle que soit la cadence d'affichage.
		const bool inverted = m_carve != u.Ctrl();
		brush.strength = std::clamp(m_strength * u.Dt() * 14.f, 0.f, 1.f) * (inverted ? -1.f : 1.f);
	}
	Mesh mesh = p->Mesh();
	size_t moved = polymesh::Sculpt(mesh, brush);
	if (m_symmetry && std::fabs(brush.center.x) > 1e-4f) {
		brush.center.x = -brush.center.x, brush.normal.x = -brush.normal.x, brush.delta.x = -brush.delta.x;
		moved += polymesh::Sculpt(mesh, brush);
	}
	if (moved)
		FinishEdit(std::move(mesh));
}

void AvatarWorkshop::PaintInput(ui::Context &u, bool hovered) {
	const float mx = u.MouseX(), my = u.MouseY();
	const Baked *now = Now();
	MeshPiece *p = Selected();
	if (!p)
		return MeshInput(u, hovered);
	m_brushAt.reset();
	if (hovered)
		if (const auto hit = Pick(RestRay(mx, my)); hit && hit->piece == SelectedIndex())
			m_brushAt = hit;
	if (m_stroke && !u.MouseDown()) {
		m_stroke = false;
		Doc().Touch();
	}
	if (hovered && u.MousePressed() && !u.Alt() && m_brushAt) {
		// La face visée désigne la matière ; elle reçoit une image si elle n'en a pas.
		const uint32_t owner = now->model->Placed()[m_brushAt->placed].owners[m_brushAt->triangle];
		if (owner >= p->Mesh().faces.size())
			return;
		m_material = std::min<uint16_t>(p->Mesh().faces[owner].material, uint16_t(p->materials.size() - 1));
		if (MakePaintable(Doc().draft, size_t(SelectedIndex()), m_material) < 0)
			return Say("studio.avatar.no_image_room");
		m_placedHash = p->meshHash == m_placedHash ? p->meshHash : m_placedHash;
		m_stroke = true;
		m_lastX = mx, m_lastY = my;
	}
	if (!m_stroke)
		return;
	const Mesh &mesh = p->Mesh();
	if (m_uvKey != p->meshHash)
		m_uv = UvMap(mesh), m_uvKey = p->meshHash;
	const auto image = std::ranges::find(Doc().draft.images, p->materials[m_material].image, &avatar::PieceImage::name);
	if (image == Doc().draft.images.end())
		return;
	// Du dernier point au point actuel : un trait rapide reste continu.
	const float length = std::hypot(mx - m_lastX, my - m_lastY);
	const int steps = std::clamp(int(length / 3.f), 1, 40);
	std::vector<PaintTouch> touches;
	for (int i = 1; i <= steps; ++i) {
		const float k = float(i) / float(steps);
		const auto hit = Pick(RestRay(std::lerp(m_lastX, mx, k), std::lerp(m_lastY, my, k)));
		if (!hit || hit->piece != SelectedIndex())
			continue;
		const avatar::PlacedPiece &placed = now->model->Placed()[hit->placed];
		// Coordonnées barycentriques du point touché, dans le triangle placé.
		const FVector3 a = placed.rest[placed.triangles[hit->triangle * 3]], b = placed.rest[placed.triangles[hit->triangle * 3 + 1]], c = placed.rest[placed.triangles[hit->triangle * 3 + 2]];
		const FVector3 n = (b - a).Cross(c - a);
		const float area = std::max(n.LengthSq(), 1e-14f);
		std::array<float, 3> w{(c - b).Cross(hit->at - b).Dot(n) / area, (a - c).Cross(hit->at - c).Dot(n) / area, 0.f};
		w[2] = 1.f - w[0] - w[1];
		if (placed.mirrored) // la copie parcourt ses triangles dans l'autre sens
			std::swap(w[1], w[2]);
		const auto uv = m_uv.At(mesh, hit->triangle, w);
		if (!uv || mesh.faces[m_uv.FaceOf(hit->triangle)].material != m_material)
			continue;
		if (m_paint == PaintTool::Picker) {
			m_color = PickTexel(*image, *uv);
			m_color.a = 255;
			continue;
		}
		if (m_paint == PaintTool::Fill) {
			(void)FillFace(*image, mesh.faces[m_uv.FaceOf(hit->triangle)], m_color);
			continue;
		}
		touches.push_back({.uv = *uv, .radius = m_paintRadius, .color = m_color, .strength = m_soft ? 0.5f : 1.f, .erase = m_paint == PaintTool::Eraser, .soft = m_soft});
	}
	(void)PaintImage(*image, touches);
	m_lastX = mx, m_lastY = my;
}

void AvatarWorkshop::PoseInput(ui::Context &u, bool hovered) {
	if (!hovered || !u.MousePressed() || u.Alt())
		return;
	if (m_hotHandle >= 0)
		return StartGesture(m_handle, m_hotHandle == 3 ? -1 : m_hotHandle, u.MouseX(), u.MouseY(), false);
	// Le membre dont l'articulation est la plus proche du clic, sinon celui que touche le rayon.
	const Baked *now = Now();
	const std::vector<avatar::BoneMatrix> &bones = Doc().preview.Bones();
	const math::FRay ray = Doc().preview.RayAt(u.MouseX(), u.MouseY());
	const auto hinged = [&](int k) { return !now->model->Rig().Hinge(avatar::kFirstHinge + size_t(k)).Empty(); };
	for (int k = 0; k < kHinges; ++k) // le point du coude ou du genou
		if (const auto s = hinged(k) ? Doc().preview.ToScreen(HingeAt(avatar::kFirstHinge + size_t(k))) : std::nullopt; s && std::hypot((*s)[0] - u.MouseX(), (*s)[1] - u.MouseY()) < 9.f) {
			m_part = kHinge + k;
			return;
		}
	const voxel::AvatarPose pose = PoseNow();
	float best = 1e9f;
	for (int b = 0; b < kWhole && size_t(b) < bones.size(); ++b) {
		const avatar::BoneMatrix &m = bones[size_t(b)];
		const auto inverse = [&](const FVector3 &d) { return FVector3{d.Dot(m.x) / std::max(m.x.LengthSq(), 1e-8f), d.Dot(m.y) / std::max(m.y.LengthSq(), 1e-8f), d.Dot(m.z) / std::max(m.z.LengthSq(), 1e-8f)}; };
		const math::FRay local{inverse(ray.origin - m.t) + now->body->Pivot(uint8_t(b)), inverse(ray.dir).Normalized()};
		const avatar::HingeJoint knee = now->model->Rig().Hinge(size_t(b));
		if (const float bend = avatar::BendOf(pose, size_t(b)); bend > 0.f && !knee.Empty()) {
			// Les deux moitiés du membre : deux morceaux droits, chacun touché dans son repère au repos.
			const FVector3 pivot = now->body->Pivot(uint8_t(b));
			const float c = std::cos(bend), s = std::sin(bend) * knee.side;
			const FVector3 foot = knee.Bend({0.f, knee.y - knee.half, 0.f}, bend);
			const auto back = [&](const FVector3 &d) { return FVector3{d.x, d.y * c - d.z * s, d.y * s + d.z * c}; };
			const math::FRay shin{back(local.origin - pivot - foot) + FVector3{0.f, knee.y - knee.half, 0.f} + pivot, back(local.dir)};
			for (const bool low : {false, true})
				if (const auto h = now->body->Limb(uint8_t(b)).Raycast(low ? shin : local, best); h && (h->point.y - pivot.y < knee.y) == low)
					best = h->distance, m_part = low ? kHinge + b - int(avatar::kFirstHinge) : b;
			continue;
		}
		if (const auto h = now->body->Limb(uint8_t(b)).Raycast(local, best); h)
			best = h->distance, m_part = b;
	}
	if (best > 1e8f)
		m_part = kWhole;
}

// ══════════════════════════════════════════════════════════════════════════
// Poignées
// ══════════════════════════════════════════════════════════════════════════

float AvatarWorkshop::HandleSize(const Handles &h) const {
	const avatar::AvatarPreview &preview = Doc().preview;
	const math::FRay ray = preview.RayAt(0.f, 0.f);
	const FVector3 facing = (h.center - ray.origin).Normalized(), side = Around(facing)[0];
	const auto a = preview.ToScreen(h.center), b = preview.ToScreen(h.center + side * 0.1f);
	const float pixels = a && b ? std::hypot((*a)[0] - (*b)[0], (*a)[1] - (*b)[1]) * 10.f : 0.f;
	return pixels > 1.f ? parameters::layout::kGizmo / pixels : 0.2f;
}

int AvatarWorkshop::HandleAt(float mx, float my) {
	const Handles h = HandlesNow();
	if (!h.on)
		return -1;
	const avatar::AvatarPreview &preview = Doc().preview;
	const auto center = preview.ToScreen(h.center);
	if (!center)
		return -1;
	const float size = HandleSize(h);
	const bool rotate = m_handle == HandleKind::Rotate || (m_mode == AvatarMode::Pose && !(m_handle == HandleKind::Move && m_part == kWhole));
	if (!rotate && std::hypot(mx - (*center)[0], my - (*center)[1]) < 11.f)
		return 3;
	int best = -1;
	float reach = 8.f;
	for (int k = 0; k < 3; ++k) {
		if (h.axes[size_t(k)].LengthSq() < 0.5f)
			continue;
		if (rotate) {
			const auto [x, y] = Around(h.axes[size_t(k)]);
			std::optional<std::array<float, 2>> last;
			for (int i = 0; i <= 40; ++i) {
				const float a = float(i) / 40.f * 2.f * std::numbers::pi_v<float>;
				const auto p = preview.ToScreen(h.center + (x * std::cos(a) + y * std::sin(a)) * size);
				if (p && last)
					if (const float d = ToSegment(mx, my, *last, *p); d < reach)
						reach = d, best = k;
				last = p;
			}
		} else if (const auto tip = preview.ToScreen(h.center + h.axes[size_t(k)] * size)) {
			if (const float d = ToSegment(mx, my, *center, *tip); d < reach)
				reach = d, best = k;
		}
	}
	return best;
}

void AvatarWorkshop::DrawHandles(ui::Context &u) {
	const Handles h = HandlesNow();
	if (!h.on)
		return;
	const avatar::AvatarPreview &preview = Doc().preview;
	const auto center = preview.ToScreen(h.center);
	if (!center)
		return;
	sdl3::Canvas &c = u.Canvas();
	const float size = HandleSize(h);
	const bool rotate = m_handle == HandleKind::Rotate || (m_mode == AvatarMode::Pose && !(m_handle == HandleKind::Move && m_part == kWhole));
	for (int k = 0; k < 3; ++k) {
		const FVector3 axis = m_gesture.on ? m_gesture.handles.axes[size_t(k)] : h.axes[size_t(k)];
		if (axis.LengthSq() < 0.5f || (m_gesture.on && m_gesture.axis >= 0 && m_gesture.axis != k))
			continue;
		const bool hot = m_gesture.on ? m_gesture.axis == k : m_hotHandle == k;
		const sdl3::Color color = hot ? Rgba(255, 236, 120) : kAxis[size_t(k)];
		const float width = hot ? 3.4f : 2.2f;
		if (rotate) {
			const auto [x, y] = Around(axis);
			std::vector<float> xy;
			for (int i = 0; i <= 48; ++i) {
				const float a = float(i) / 48.f * 2.f * std::numbers::pi_v<float>;
				if (const auto p = preview.ToScreen(h.center + (x * std::cos(a) + y * std::sin(a)) * size))
					xy.push_back((*p)[0]), xy.push_back((*p)[1]);
			}
			c.Polyline(xy.data(), xy.size() / 2, color, width);
		} else if (const auto tip = preview.ToScreen(h.center + axis * size)) {
			c.Line((*center)[0], (*center)[1], (*tip)[0], (*tip)[1], color, width);
			if (m_handle == HandleKind::Scale)
				c.FillRect({(*tip)[0] - 5.f, (*tip)[1] - 5.f, 10.f, 10.f}, color);
			else
				c.FillCircle((*tip)[0], (*tip)[1], hot ? 7.f : 5.5f, color);
		}
	}
	if (!rotate)
		c.FillCircle((*center)[0], (*center)[1], m_hotHandle == 3 ? 8.f : 6.f, m_hotHandle == 3 ? Rgba(255, 236, 120) : Rgba(236, 240, 248));
}

// ══════════════════════════════════════════════════════════════════════════
// Repères dessinés sur la vue
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::DrawMesh(ui::Context &u) {
	MeshPiece *p = Selected();
	if (!p || !p->visible)
		return;
	sdl3::Canvas &c = u.Canvas();
	const EditShape &shape = Shape();
	const Mesh &mesh = p->Mesh();
	if (shape.points.size() != mesh.points.size())
		return;
	const avatar::AvatarPreview &preview = Doc().preview;
	std::vector<std::array<float, 2>> at(shape.points.size());
	std::vector<uint8_t> state(shape.points.size()); // 0 : hors champ, 1 : caché, 2 : visible
	for (size_t i = 0; i < at.size(); ++i) {
		const FVector3 v = ToView(shape.points[i]);
		if (const auto s = preview.ToScreen(v))
			at[i] = *s, state[i] = m_xray || m_gesture.on || preview.Visible(v, 0.03f) ? 2 : 1;
	}
	const auto line = [&](const polymesh::Edge &e, sdl3::Color color, float width) {
		if (state[e.first] && state[e.second])
			c.Line(at[e.first][0], at[e.first][1], at[e.second][0], at[e.second][1], color, width);
	};
	if (m_mode != AvatarMode::Mesh) { // contour : arêtes entre une face vue et une face cachée
		const FVector3 eye = RestRay(0.f, 0.f).origin;
		const Baked *now = Now();
		const bool wrong = now && m_showOverlaps && std::ranges::contains(now->overlaps, size_t(SelectedIndex()), &avatar::PieceOverlap::piece);
		std::vector<uint8_t> front(mesh.faces.size());
		for (Index f = 0; f < mesh.faces.size(); ++f) {
			const auto &q = mesh.faces[f].points;
			FVector3 n{};
			for (size_t i = 1; i + 1 < q.size(); ++i)
				n = n + (shape.points[q[i]] - shape.points[q[0]]).Cross(shape.points[q[i + 1]] - shape.points[q[0]]);
			front[f] = q.empty() ? 0 : n.Dot(eye - shape.points[q[0]]) > 0.f;
		}
		for (size_t i = 0; i < shape.edges.size(); ++i) {
			const auto [a, b] = shape.sides[i];
			if ((b == UINT32_MAX && a != UINT32_MAX) || (b != UINT32_MAX && front[a] != front[b]))
				line(shape.edges[i], wrong ? kWrong : kPicked, wrong ? 2.4f : 1.8f);
		}
		return;
	}
	for (const polymesh::Edge &e : shape.edges)
		if (state[e.first] == 2 && state[e.second] == 2)
			line(e, Rgba(18, 22, 30, 150), 1.f);
	std::vector<float> xy;
	for (const Index f : m_selection.pick == MeshPick::Faces ? m_selection.faces : std::vector<Index>{})
		for (const auto &t : f < mesh.faces.size() ? polymesh::TriangulateFace(mesh, f) : std::vector<std::array<uint16_t, 3>>{}) {
			xy.clear();
			for (const uint16_t k : t)
				if (const Index i = mesh.faces[f].points[k]; state[i])
					xy.push_back(at[i][0]), xy.push_back(at[i][1]);
			if (xy.size() == 6)
				c.FillPolygon(xy.data(), 3, WithAlpha(kPicked, 90));
		}
	if (m_selection.pick == MeshPick::Edges)
		for (const polymesh::Edge &e : m_selection.edges)
			if (e.second < state.size())
				line(e, kPicked, 2.6f);
	if (m_selection.pick == MeshPick::Points)
		for (Index i = 0; i < state.size(); ++i) {
			const bool chosen = std::ranges::binary_search(m_selection.points, i);
			if (state[i] == 2 || (chosen && state[i]))
				c.FillCircle(at[i][0], at[i][1], chosen ? 4.f : 2.4f, chosen ? kPicked : Rgba(16, 20, 28, 210));
		}
}

void AvatarWorkshop::DrawOverlaps(ui::Context &u) {
	const Baked *now = Now();
	if (!now)
		return;
	sdl3::Canvas &c = u.Canvas();
	const avatar::AvatarPreview &preview = Doc().preview;
	const FVector3 eye = RestRay(0.f, 0.f).origin;
	const float pulse = 0.5f + 0.5f * std::sin(m_time * 5.f);
	// Toute la pièce rougit ; les faces prises dans l'autre objet restent visibles à travers lui.
	const uint8_t whole = uint8_t(45.f + 25.f * pulse), caught = uint8_t(110.f + 70.f * pulse);
	std::set<std::pair<size_t, bool>> tinted;
	for (const avatar::PieceOverlap &o : now->overlaps)
		for (const avatar::PlacedPiece &q : now->model->Placed()) {
			if (q.piece != o.piece || q.mirrored != o.mirrored)
				continue;
			const bool first = tinted.insert({q.piece, q.mirrored}).second;
			for (size_t t = 0; t + 2 < q.triangles.size(); t += 3) {
				const bool caughtFace = std::ranges::binary_search(o.faces, q.owners[t / 3]);
				if (!caughtFace && !first)
					continue;
				const FVector3 p[3] = {q.rest[q.triangles[t]], q.rest[q.triangles[t + 1]], q.rest[q.triangles[t + 2]]};
				if (!caughtFace && (p[1] - p[0]).Cross(p[2] - p[0]).Dot(eye - p[0]) <= 0.f)
					continue;
				float xy[6];
				bool in = true;
				for (size_t k = 0; k < 3 && in; ++k) {
					const auto s = preview.ToScreen(ToView(p[k]));
					in = s.has_value();
					if (s)
						xy[k * 2] = (*s)[0], xy[k * 2 + 1] = (*s)[1];
				}
				if (in)
					c.FillPolygon(xy, 3, WithAlpha(kWrong, caughtFace ? caught : whole));
			}
			if (const auto s = preview.ToScreen(ToView(o.at)))
				Ring(c, (*s)[0], (*s)[1], 9.f + 4.f * pulse, WithAlpha(kWrong, 230), 2.f);
		}
}

void AvatarWorkshop::DrawLimits(ui::Context &u) {
	const Baked *now = Now();
	const bool fits = !now || avatar::FitsWorld(now->bounds);
	if (!now || (fits && !m_showLimits))
		return;
	const FVector3 middle = now->bounds.Center(), half = avatar::kMaxAvatarSize * 0.5f;
	const FVector3 lo{middle.x - half.x, now->bounds.min.y, middle.z - half.z}, hi{middle.x + half.x, now->bounds.min.y + avatar::kMaxAvatarSize.y, middle.z + half.z};
	const sdl3::Color color = fits ? Rgba(120, 220, 255, 110) : WithAlpha(kWrong, 220);
	for (int i = 0; i < 8; ++i)
		for (int axis = 0; axis < 3; ++axis)
			if (!(i >> axis & 1)) {
				const auto corner = [&](int k) { return Doc().preview.ToScreen({k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z}); };
				if (const auto a = corner(i), b = corner(i | 1 << axis); a && b)
					u.Canvas().Line((*a)[0], (*a)[1], (*b)[0], (*b)[1], color, 1.4f);
			}
}

void AvatarWorkshop::DrawBrush(ui::Context &u) {
	if (!m_brushAt)
		return;
	const avatar::AvatarPreview &preview = Doc().preview;
	sdl3::Canvas &c = u.Canvas();
	if (m_mode == AvatarMode::Paint) {
		if (const auto s = preview.ToScreen(ToView(m_brushAt->at)))
			Ring(c, (*s)[0], (*s)[1], 7.f + m_paintRadius, m_paint == PaintTool::Eraser ? Rgba(255, 255, 255, 200) : m_color, 2.f);
		return;
	}
	const auto [x, y] = Around(m_brushAt->normal);
	std::vector<float> xy;
	for (int i = 0; i <= 40; ++i) {
		const float a = float(i) / 40.f * 2.f * std::numbers::pi_v<float>;
		if (const auto s = preview.ToScreen(ToView(m_brushAt->at + (x * std::cos(a) + y * std::sin(a)) * m_radius)))
			xy.push_back((*s)[0]), xy.push_back((*s)[1]);
	}
	c.Polyline(xy.data(), xy.size() / 2, m_carve != u.Ctrl() ? Rgba(120, 190, 255, 230) : Rgba(255, 200, 110, 230), 2.f);
}

void AvatarWorkshop::DrawJoints(ui::Context &u) {
	const std::vector<avatar::BoneMatrix> &bones = Doc().preview.Bones();
	const Baked *now = Now();
	for (int b = 0; b < (now ? kHinge + kHinges : kWhole) && size_t(std::min(b, kWhole)) < bones.size(); ++b)
		if (const auto s = b == kWhole || (b > kWhole && now->model->Rig().Hinge(avatar::kFirstHinge + size_t(b - kHinge)).Empty()) ? std::nullopt
						 : Doc().preview.ToScreen(b < kWhole ? bones[size_t(b)].t : HingeAt(avatar::kFirstHinge + size_t(b - kHinge)))) {
			const bool chosen = b == m_part;
			u.Canvas().FillCircle((*s)[0], (*s)[1], chosen ? 7.f : 5.f, chosen ? kPicked : Rgba(232, 238, 248, 200));
			Ring(u.Canvas(), (*s)[0], (*s)[1], chosen ? 7.f : 5.f, Rgba(12, 15, 22, 220), 1.5f);
		}
}

void AvatarWorkshop::DrawOverlays(ui::Context &u, const sdl3::FRect &area) {
	sdl3::Canvas &c = u.Canvas();
	avatar::AvatarStudio &doc = Doc();
	const Baked *now = Now();
	if (m_mode != AvatarMode::View && m_mode != AvatarMode::Pose) {
		if (m_mode != AvatarMode::Paint)
			DrawMesh(u);
		if (m_showOverlaps)
			DrawOverlaps(u);
		DrawBrush(u);
	}
	if (m_mode == AvatarMode::Pose)
		DrawJoints(u);
	if (!doc.gameplayPreview || m_mode != AvatarMode::View)
		DrawLimits(u);
	if (m_mode != AvatarMode::View)
		DrawHandles(u);
	if (m_boxing && std::hypot(u.MouseX() - m_boxX, u.MouseY() - m_boxY) > 6.f) {
		const sdl3::FRect box{std::min(m_boxX, u.MouseX()), std::min(m_boxY, u.MouseY()), std::fabs(u.MouseX() - m_boxX), std::fabs(u.MouseY() - m_boxY)};
		c.FillRect(box, WithAlpha(style::kAccent, 40));
		c.StrokeRect(box, style::kAccent, 1.f);
	}

	// Textes : état en haut, aide en bas.
	float y = area.y + 12.f;
	const auto say = [&](const std::string &text, sdl3::Color ink) { Pill(c, area.x + 14.f, y, text, ink), y += 26.f; };
	if (m_mode == AvatarMode::View)
		say(ui::TrArg(T("ui.avatar.expression.current"), T(std::string("ui.avatar.expression.") + avatar::ExpressionId(doc.CurrentExpression().expression))), Rgba(228, 234, 245, 220));
	else if (const MeshPiece *p = Selected())
		say(PieceLabel(*p), Rgba(255, 206, 140));
	else if (m_mode == AvatarMode::Pose)
		say(m_part == kWhole ? T("studio.avatar.track.whole") : T(PartKey(m_part)), Rgba(255, 206, 140));
	else if (m_bodyPart >= 0)
		say(T(std::string("ui.avatar.anchor.") + avatar::BodyAnchorId(avatar::BodyAnchor(m_bodyPart))), Rgba(228, 234, 245, 220));
	if (m_mode == AvatarMode::View && doc.gameplayPreview)
		say(T("ui.avatar.gameplay_label"), Rgba(255, 202, 130));
	if (!now->overlaps.empty() && m_mode != AvatarMode::View && m_mode != AvatarMode::Pose) {
		const avatar::PieceOverlap &o = now->overlaps.front();
		const std::string other = o.other < now->look.pieces.size() ? PieceLabel(now->look.pieces[o.other]) : T(o.other == avatar::PieceOverlap::kBody ? "studio.avatar.the_body" : "studio.avatar.the_fixtures");
		say(i18n::Fmt("studio.avatar.overlap", PieceLabel(now->look.pieces[o.piece]), other), Rgba(255, 128, 120));
	}
	if (!avatar::FitsWorld(now->bounds))
		say(i18n::Fmt("studio.avatar.too_big", avatar::kMaxAvatarSize.x, avatar::kMaxAvatarSize.z, avatar::kMaxAvatarSize.y), Rgba(255, 128, 120));
	if (m_gesture.on) {
		const char axis = m_gesture.axis >= 0 ? char('X' + m_gesture.axis) : ' ';
		const std::string value = m_gesture.typed.empty() ? std::format("{:.2f}", m_gesture.amount) : m_gesture.typed + "_";
		say(std::format("{} {} {}{}", T(m_gesture.kind == HandleKind::Move ? "studio.avatar.move" : m_gesture.kind == HandleKind::Rotate ? "studio.avatar.rotate" : "studio.avatar.scale"), axis, value,
						m_gesture.kind == HandleKind::Move ? " m" : m_gesture.kind == HandleKind::Rotate ? "°" : "×"), Rgba(255, 236, 120));
	}
	static constexpr const char *kHints[] = {"ui.avatar.viewport.hint", "studio.avatar.hint.object", "studio.avatar.hint.mesh", "studio.avatar.hint.sculpt", "studio.avatar.hint.paint", "studio.avatar.hint.pose"};
	const bool voxels = m_mode == AvatarMode::View && doc.category == avatar::StudioCategory::Voxels && doc.Tab() == 0;
	const std::string hint = T(voxels ? "ui.avatar.viewport.sculpt_hint" : m_gesture.on ? "studio.avatar.hint.gesture" : (m_mode == AvatarMode::Mesh || m_mode == AvatarMode::Sculpt || m_mode == AvatarMode::Paint) && m_piece.empty() ? "studio.avatar.hint.choose" : kHints[size_t(m_mode)]);
	Pill(c, area.x + 14.f, area.Bottom() - 26.f, c.Ellipsize(hint, area.w - 40.f, 12.f), Rgba(210, 218, 232, 190));
	if (m_bake.Loading())
		c.FillCircle(area.Right() - 16.f, area.y + 18.f, 4.f + std::sin(m_time * 8.f), WithAlpha(style::kAccent, 210));
}

} // namespace voxelia::studio
