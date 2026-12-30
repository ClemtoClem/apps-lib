// Voxelia Studio — atelier du personnage : bibliothèque, contenu, propriétés et animation (avatar_workshop.hpp).
#include <algorithm>
#include <cmath>

#include <core/hash.hpp>
#include <core/string.hpp>
#include <ui/i18n.hpp>
#include <ui/icons.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/studio/avatar_workshop.hpp"
#include "voxelia/studio/parameters.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

using avatar::Appearance;
using avatar::AvatarClip;
using avatar::BodyAnchor;
using avatar::ClipKey;
using avatar::ClipUse;
using avatar::FileTask;
using avatar::MeshPiece;
using avatar::PieceFit;
using avatar::PieceGroup;
using avatar::PieceKind;
using polymesh::Mesh;
using sdl3::Rgba;
using MI = ui::icons::MaterialIcons;

namespace {

constexpr int kWhole = int(avatar::ClipKey::kWholeTrack), kTracks = int(avatar::ClipKey::kTracks);
/// Pistes de haut en bas : chaque coude suit son bras, chaque genou sa jambe.
constexpr std::array<int, size_t(kTracks)> kTrackOrder{0, 1, 2, 7, 3, 8, 4, 9, 5, 10, 6};
constexpr BodyAnchor kLimbs[] = {BodyAnchor::Head, BodyAnchor::Torso, BodyAnchor::ArmRight, BodyAnchor::ArmLeft, BodyAnchor::LegRight, BodyAnchor::LegLeft};

std::string T(std::string_view key) { return std::string(ui::Tr(key)); }
std::string Name(std::string_view prefix, std::string_view id) { return T(std::string(prefix) + std::string(id)); }
char32_t Ico(MI i) { return ui::icons::Codepoint(i); }
std::string Lower(std::string_view s) { return std::string(String(std::string(s)).ToLower()); }

/// Liste d'une énumération, traduite.
template <typename E, typename F> bool PickEnum(ui::Form &f, std::string_view label, E &value, std::string_view prefix, F idOf) {
	std::vector<std::string> names;
	for (int i = 0; i < int(E::Count); ++i)
		names.push_back(Name(prefix, idOf(E(i))));
	const std::vector<std::string_view> views(names.begin(), names.end());
	int index = int(value);
	if (!f.Choice(label, index, views))
		return false;
	value = E(index);
	return true;
}

void Caption(sdl3::Canvas &c, const sdl3::FRect &r, const std::string &label) { c.TextCentered({r.x, r.Bottom() - 17.f, r.w, 15.f}, c.Ellipsize(label, r.w - 6.f, 11.f), Rgba(222, 228, 240), 11.f); }

MI KindIcon(PieceKind k) {
	switch (k) {
	case PieceKind::Body: return MI::ACCESSIBILITY_NEW;
	case PieceKind::Clothing: return MI::CHECKROOM;
	case PieceKind::Hair: return MI::FACE;
	default: return MI::CATEGORY;
	}
}

} // namespace

std::string PieceTemplateLabel(std::string_view id) {
	if (id.starts_with("body_"))
		return Name("ui.avatar.anchor.", id.substr(5));
	if (avatar::FindPieceTemplate(id))
		return Name("ui.avatar.piece.", id);
	if (avatar::FindPart(id))
		return Name("ui.avatar.part.", id);
	if (avatar::FindSocket(id))
		return Name("ui.avatar.socket.", id);
	if (id.starts_with("shape_"))
		return Name("studio.avatar.shape.", id.substr(6));
	return std::string(id);
}
std::string PieceLabel(const MeshPiece &p) { return p.name.empty() ? PieceTemplateLabel(p.source.empty() ? p.id : p.source) : p.name == p.source ? PieceTemplateLabel(p.source) : p.name; }
const char *PartKey(int part) noexcept {
	static constexpr const char *kKeys[] = {"ui.avatar.anchor.head", "ui.avatar.anchor.torso", "ui.avatar.anchor.arm_right", "ui.avatar.anchor.arm_left", "ui.avatar.anchor.leg_right", "ui.avatar.anchor.leg_left", "studio.avatar.track.whole", "ui.avatar.anchor.elbow_right", "ui.avatar.anchor.elbow_left", "ui.avatar.anchor.knee_right", "ui.avatar.anchor.knee_left"};
	return kKeys[size_t(std::clamp(part, 0, kTracks - 1))];
}

std::filesystem::path AvatarWorkshop::TemplateFolder() const { return m_app.opt.data / "avatar_templates"; }

// ══════════════════════════════════════════════════════════════════════════
// Bibliothèque
// ══════════════════════════════════════════════════════════════════════════

std::vector<AvatarWorkshop::Item> AvatarWorkshop::LibraryItems() {
	std::vector<Item> out;
	const Appearance &draft = Doc().draft;
	// Fond commun des vignettes : le corps du brouillon, nu, dans ses couleurs.
	auto bare = std::make_shared<Appearance>();
	bare->species = draft.species, bare->rig = draft.rig, bare->palette = draft.palette, bare->face = draft.face;
	const uint64_t key = avatar::AppearanceHash(*bare);
	const std::string query = Lower(m_search);
	const auto matches = [&](const std::string &label, std::string_view id) { return query.empty() || Lower(label).find(query) != std::string::npos || id.find(query) != std::string_view::npos; };
	const auto piece = [&](std::string id, std::string label, std::function<std::optional<MeshPiece>(const Appearance &)> make, float yaw) {
		if (!matches(label, id))
			return;
		Item i;
		i.id = id, i.label = std::move(label);
		i.thumb.id = "piece/" + id, i.thumb.key = key, i.thumb.onlyPiece = 0, i.thumb.yaw = yaw;
		i.thumb.look = [bare, make] {
			Appearance a = *bare;
			if (auto p = make(a))
				a.pieces.push_back(std::move(*p));
			return a;
		};
		i.use = [this, make] { Do([this, make] { AddTo(nullptr, make(Doc().draft)); }); };
		out.push_back(std::move(i));
	};
	switch (m_tab) {
	case LibraryTab::Pieces:
		for (const avatar::PieceTemplate &t : avatar::PieceTemplates())
			if (m_group < 0 || t.group == PieceGroup(m_group))
				piece(t.id, PieceTemplateLabel(t.id), [id = t.id](const Appearance &a) { return avatar::MakePiece(a, id); }, t.group == PieceGroup::Back ? 2.6f : 0.45f);
		break;
	case LibraryTab::Catalog:
		for (const avatar::PartDef &d : avatar::PartCatalog())
			piece(d.id, Name("ui.avatar.part.", d.id), [id = d.id](const Appearance &a) { return avatar::PieceFromCatalog(a, id); }, d.slot == avatar::Slot::Back ? 2.6f : 0.45f);
		for (const avatar::SocketDef &d : avatar::SocketCatalog())
			piece(d.id, Name("ui.avatar.socket.", d.id), [id = d.id](const Appearance &a) { return avatar::PieceFromCatalog(a, id); }, d.socket == "spine_upper" ? 2.6f : 0.45f);
		break;
	case LibraryTab::Shapes:
		for (const BodyAnchor a : kLimbs) // chaque partie du corps sert aussi de point de départ
			piece(std::string("body_") + avatar::BodyAnchorId(a), Name("ui.avatar.anchor.", avatar::BodyAnchorId(a)), [a](const Appearance &look) { return avatar::PieceFromBody(look, a); }, 0.45f);
		for (int i = 0; i < int(polymesh::Primitive::Count); ++i) {
			static constexpr const char *kIds[] = {"box", "plane", "cylinder", "cone", "sphere", "capsule", "torus"};
			const std::string id = kIds[i];
			piece("shape_" + id, Name("studio.avatar.shape.", id), [i, id](const Appearance &a) -> std::optional<MeshPiece> {
				MeshPiece p;
				p.id = id, p.name = p.source = "shape_" + id;
				p.anchor = BodyAnchor::Torso;
				p.offset = {0.f, 0.35f, -0.3f};
				p.scale = {0.18f, 0.18f, 0.18f};
				p.SetMesh(polymesh::MakePrimitive(polymesh::Primitive(i)));
				if (polymesh::Primitive(i) == polymesh::Primitive::Plane)
					p.rotation = {-90.f, 0.f, 0.f}; // debout, face à la vue
				avatar::ShapeFor(p, a);
				return p;
			}, 0.7f);
		}
		break;
	case LibraryTab::Clips:
		for (const avatar::ClipTemplate &t : avatar::ClipTemplates()) {
			const std::string label = Name("ui.avatar.clip.", t.id);
			if ((m_group >= 0 && t.use != ClipUse(m_group)) || !matches(label, t.id))
				continue;
			Item i;
			i.id = t.id, i.label = label;
			i.thumb.id = "clip/" + t.id, i.thumb.key = key, i.thumb.yaw = 0.6f;
			i.thumb.look = [bare] {
				Appearance a = *bare;
				for (const char *part : {"under_tshirt", "pants", "boots"})
					avatar::TogglePart(a, part);
				return a;
			};
			if (const auto clip = avatar::MakeClip(*bare, t.id)) // le geste, au milieu de l'animation
				i.thumb.pose = avatar::SampleClip(*clip, clip->duration * 0.4f, voxel::ComputeAvatarPose({}));
			i.use = [this, id = t.id] { Do([this, id] { AddClip(avatar::MakeClip(Doc().draft, id)); }); };
			out.push_back(std::move(i));
		}
		break;
	case LibraryTab::Bodies:
		for (int s = 0; s < int(avatar::Species::Count); ++s) {
			const avatar::Species species = avatar::Species(s);
			const std::string id = avatar::SpeciesId(species), label = Name("ui.avatar.species.", id);
			if (!matches(label, id))
				continue;
			Item i;
			i.id = "species_" + id, i.label = label;
			i.thumb.id = "body/" + id, i.thumb.key = key;
			i.thumb.look = [bare, species] {
				Appearance a = *bare;
				avatar::ApplySpecies(a, species, a.rig.gender);
				return a;
			};
			i.use = [this, species] { Do([this, species] { avatar::ApplySpecies(Doc().draft, species, Doc().draft.rig.gender); }); };
			out.push_back(std::move(i));
		}
		for (int t = 0; t < int(avatar::RigTemplate::Count); ++t) {
			const avatar::RigTemplate rig = avatar::RigTemplate(t);
			const std::string id = avatar::TemplateId(rig), label = Name("ui.avatar.template.", id);
			if (!matches(label, id))
				continue;
			Item i;
			i.id = "rig_" + id, i.label = label;
			i.thumb.id = "rig/" + id, i.thumb.key = key;
			i.thumb.look = [bare, rig] {
				Appearance a = *bare;
				avatar::ApplyTemplate(a, rig);
				return a;
			};
			i.use = [this, rig] { Do([this, rig] { avatar::ApplyTemplate(Doc().draft, rig); }); };
			out.push_back(std::move(i));
		}
		break;
	default:
		for (const SavedTemplate &saved : m_saved) {
			if (!matches(saved.name, ""))
				continue;
			Item i;
			i.id = saved.file.filename().string(), i.label = saved.piece ? PieceLabel(*saved.piece) : saved.name;
			i.thumb.id = "mine/" + i.id, i.thumb.key = core::HashCombine(key, m_savedVersion);
			i.thumb.look = [bare, saved] {
				Appearance a = *bare;
				if (saved.piece)
					(void)AddTemplate(a, saved);
				return a;
			};
			if (saved.piece)
				i.thumb.onlyPiece = 0;
			if (saved.clip)
				i.thumb.pose = avatar::SampleClip(*saved.clip, saved.clip->duration * 0.4f, voxel::ComputeAvatarPose({}));
			i.use = [this, saved] {
				Do([this, saved] {
					const std::string id = AddTemplate(Doc().draft, saved);
					if (id.empty())
						return Say("studio.avatar.full");
					if (saved.piece)
						Select(id), SetMode(AvatarMode::Object);
					else
						m_clip = id, m_playhead = 0.f, SetMode(AvatarMode::Pose);
				});
			};
			i.remove = [this, file = saved.file] {
				std::error_code ec;
				std::filesystem::remove(file, ec);
				m_savedStale = true;
			};
			out.push_back(std::move(i));
		}
	}
	return out;
}

void AvatarWorkshop::Library(ui::Form &f) {
	if (!m_open)
		return;
	static constexpr struct {
		MI icon;
		const char *key;
	} kTabs[] = {{MI::CHECKROOM, "studio.avatar.library.pieces"}, {MI::INVENTORY2, "studio.avatar.library.catalog"}, {MI::CATEGORY, "studio.avatar.library.shapes"},
				 {MI::ANIMATION, "studio.avatar.library.clips"},  {MI::ACCESSIBILITY_NEW, "studio.avatar.library.bodies"}, {MI::STYLE, "studio.avatar.library.mine"}};
	f.BeginBar();
	for (int i = 0; i < int(LibraryTab::Count); ++i)
		if (f.ToolButton(Ico(kTabs[i].icon), ui::Tr(kTabs[i].key), true, m_tab == LibraryTab(i)))
			m_tab = LibraryTab(i), m_group = -1;
	f.EndBar();
	f.Row({1.f});
	(void)f.TextInput("##library.search", m_search, nullptr, ui::Tr("studio.avatar.library.search"), Ico(MI::SEARCH));
	if (m_tab == LibraryTab::Pieces || m_tab == LibraryTab::Clips) {
		std::vector<std::string> names{T("studio.avatar.library.all")};
		if (m_tab == LibraryTab::Pieces)
			for (int i = 0; i < int(PieceGroup::Count); ++i)
				names.push_back(Name("ui.avatar.group.", avatar::PieceGroupId(PieceGroup(i))));
		else
			for (int i = 0; i < int(ClipUse::Count); ++i)
				names.push_back(Name("ui.avatar.use.", avatar::ClipUseId(ClipUse(i))));
		const std::vector<std::string_view> views(names.begin(), names.end());
		int index = m_group + 1;
		if (f.Choice("##library.group", index, views))
			m_group = index - 1;
	}
	Appearance bare;
	bare.species = Doc().draft.species, bare.rig = Doc().draft.rig, bare.palette = Doc().draft.palette, bare.face = Doc().draft.face;
	const uint64_t key = ui::Signature{}.Add(int(m_tab)).Add(m_group).Add(m_search).Add(avatar::AppearanceHash(bare)).Add(m_savedVersion).Add(ui::I18n().Version()).value;
	f.BeginScroll("library");
	if (m_tab == LibraryTab::Mine && m_saved.empty())
		f.Empty(Ico(MI::STYLE), ui::Tr("studio.avatar.library.mine"), ui::Tr("studio.avatar.library.mine_empty"));
	else
		f.Widget("library.grid", key, [this] {
			const auto items = std::make_shared<std::vector<Item>>(LibraryItems());
			if (items->empty())
				return ui::EmptyState(Ico(MI::SEARCH), ui::Tr("studio.avatar.library.nothing"));
			ui::CellGridOptions grid;
			grid.count = items->size();
			grid.columns = 3;
			grid.cellHeight = 104.f;
			grid.gap = 6.f;
			grid.tooltip = [items](size_t i) { return i < items->size() ? (*items)[i].label : std::string(); };
			grid.paint = [this, items](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
				c.FillRoundRect(r, 7.f, hovered ? style::kSelection : style::kSurfaceRaised);
				Doc().thumbnails.Draw(c, {r.x + 4.f, r.y + 3.f, r.w - 8.f, r.h - 22.f}, (*items)[i].thumb);
				Caption(c, r, (*items)[i].label);
			};
			grid.onClick = [items](size_t i, const ui::PointerEvent &e) {
				if (i >= items->size())
					return;
				if (e.button == sdl3::MouseButton::Right && (*items)[i].remove)
					(*items)[i].remove();
				else if (e.button == sdl3::MouseButton::Left)
					(*items)[i].use();
			};
			return ui::CellGrid(std::move(grid));
		});
	f.EndScroll();
}

// ══════════════════════════════════════════════════════════════════════════
// Contenu du personnage
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::Parts(ui::Form &f) {
	if (!m_open)
		return;
	avatar::AvatarStudio &doc = Doc();
	const Baked *now = Now();
	const ui::Theme &th = f.Host().GetTheme();
	const auto wrong = [&](size_t i) { return now && now->look.pieces.size() == doc.draft.pieces.size() && std::ranges::any_of(now->overlaps, [&](const avatar::PieceOverlap &o) { return o.piece == i; }); };
	f.BeginScroll("parts");
	f.Section(Ico(MI::ACCESSIBILITY_NEW), ui::Tr("studio.avatar.parts.body"));
	for (const BodyAnchor a : kLimbs) {
		const auto shaped = std::ranges::find_if(doc.draft.pieces, [&](const MeshPiece &p) { return p.kind == PieceKind::Body && p.replace && p.anchor == a; });
		const bool made = shaped != doc.draft.pieces.end();
		const ui::Form::ItemEvent e = f.Item(Name("ui.avatar.anchor.", avatar::BodyAnchorId(a)) + "##body" + std::to_string(int(a)),
											 {.icon = Ico(made ? MI::POLYLINE : MI::ACCESSIBILITY_NEW), .iconColor = made ? th.success : th.textDim, .selected = made ? shaped->id == m_piece : m_piece.empty() && m_bodyPart == int(a),
											  .action = Ico(made ? MI::RESTORE : MI::EDIT), .actionTooltip = ui::Tr(made ? "studio.avatar.parts.restore" : "studio.avatar.parts.edit"), .tooltip = ui::Tr(made ? "studio.avatar.parts.shaped" : "studio.avatar.parts.original")});
		if (e.action && made)
			Remove(shaped->id);
		else if (e.action)
			MakeEditable(a), SetMode(AvatarMode::Mesh);
		else if (e.clicked && made)
			Select(shaped->id);
		else if (e.clicked)
			Select({}), m_bodyPart = int(a), Reveal();
	}
	f.Section(Ico(MI::CHECKROOM), std::format("{} ({})##pieces", T("studio.avatar.parts.pieces"), doc.draft.pieces.size()));
	int move = 0;
	for (size_t i = 0; i < doc.draft.pieces.size(); ++i) {
		MeshPiece &p = doc.draft.pieces[i];
		const bool bad = wrong(i);
		const ui::Form::ItemEvent e = f.Item(PieceLabel(p) + "##piece" + p.id, {.icon = Ico(bad ? MI::WARNING : KindIcon(p.kind)), .iconColor = bad ? th.danger : th.textDim, .selected = p.id == m_piece, .dim = !p.visible,
																				  .action = Ico(p.visible ? MI::VISIBILITY : MI::VISIBILITY_OFF), .actionTooltip = ui::Tr("studio.avatar.parts.visible"), .tooltip = bad ? ui::Tr("studio.avatar.parts.overlaps") : std::string_view{}});
		if (e.action)
			p.visible = !p.visible, doc.Touch();
		else if (e.clicked) {
			Select(p.id);
			if (m_mode == AvatarMode::View || m_mode == AvatarMode::Pose)
				SetMode(AvatarMode::Object);
		}
	}
	if (doc.draft.pieces.empty())
		f.Wrapped(ui::Tr("studio.avatar.parts.none"), th.textDim, 12.f);
	const int index = SelectedIndex();
	f.BeginBar();
	if (f.ToolButton(Ico(MI::ARROW_UPWARD), ui::Tr("studio.avatar.parts.under"), index > 0)) // l'ordre fait les couches : la première est contre la peau
		move = -1;
	if (f.ToolButton(Ico(MI::ARROW_DOWNWARD), ui::Tr("studio.avatar.parts.over"), index >= 0 && size_t(index) + 1 < doc.draft.pieces.size()))
		move = 1;
	if (f.ToolButton(Ico(MI::CONTENT_COPY), ui::Tr("studio.avatar.duplicate"), index >= 0))
		Duplicate();
	if (f.ToolButton(Ico(MI::DELETE_OUTLINE), ui::Tr("studio.avatar.remove"), index >= 0))
		Remove(m_piece);
	if (f.ToolButton(Ico(MI::FILE_DOWNLOAD), ui::Tr("studio.avatar.import_mesh")))
		doc.filePiece = -1, m_piece.clear(), doc.RunFile(FileTask::ImportMesh, {});
	f.EndBar();
	if (move && index >= 0)
		std::swap(doc.draft.pieces[size_t(index)], doc.draft.pieces[size_t(index + move)]), doc.Touch();

	f.Section(Ico(MI::IMAGE), std::format("{} ({})##images", T("studio.avatar.parts.images"), doc.draft.images.size()));
	for (const avatar::PieceImage &i : doc.draft.images) {
		const ui::Form::ItemEvent e = f.Item(std::format("{}  {} × {}##image{}", i.name, i.width, i.height, i.name), {.icon = Ico(MI::IMAGE), .action = Ico(MI::DELETE_OUTLINE), .actionTooltip = ui::Tr("studio.avatar.remove"), .tooltip = ui::Tr("studio.avatar.parts.paint")});
		if (e.action) {
			Do([this, name = i.name] {
				std::erase_if(Doc().draft.images, [&](const avatar::PieceImage &o) { return o.name == name; });
				for (MeshPiece &p : Doc().draft.pieces)
					for (avatar::PieceMaterial &m : p.materials)
						if (m.image == name)
							m.image.clear();
			});
		} else if (e.clicked && paintImage && doc.SyncFolder()) {
			paintImage(doc.Folder() / "images" / (i.name + ".png"), i.name);
		}
	}
	if (f.Button(ui::Tr("studio.avatar.import_image")))
		doc.RunFile(FileTask::ImportImage, {});

	f.Section(Ico(MI::MUSIC_NOTE), std::format("{} ({})##sounds", T("studio.avatar.parts.sounds"), doc.draft.sounds.size()));
	for (const avatar::AvatarSound &s : doc.draft.sounds) {
		const ui::Form::ItemEvent e = f.Item(s.name + "##sound" + s.name, {.icon = Ico(MI::VOLUME_UP), .action = Ico(MI::DELETE_OUTLINE), .actionTooltip = ui::Tr("studio.avatar.remove"), .tooltip = ui::Tr("studio.avatar.parts.listen")});
		if (e.action)
			Do([this, name = s.name] {
				std::erase_if(Doc().draft.sounds, [&](const avatar::AvatarSound &o) { return o.name == name; });
				for (AvatarClip &c : Doc().draft.clips)
					std::erase_if(c.cues, [&](const avatar::ClipCue &q) { return q.sound == name; });
			});
		else if (e.clicked)
			PlaySound(s.name);
	}
	if (f.Button(ui::Tr("studio.avatar.import_sound"), true, false, ui::Tr("studio.avatar.import_sound.tip")))
		doc.RunFile(FileTask::ImportSound, {});

	f.Section(Ico(MI::ANIMATION), std::format("{} ({})##clips", T("studio.avatar.parts.clips"), doc.draft.clips.size()));
	for (const AvatarClip &c : doc.draft.clips) {
		const ui::Form::ItemEvent e = f.Item((c.name.empty() || c.name == c.source ? Name("ui.avatar.clip.", c.source.empty() ? c.id : c.source) : c.name) + "##clip" + c.id,
											 {.icon = Ico(MI::ANIMATION), .selected = m_mode == AvatarMode::Pose && c.id == m_clip, .action = Ico(MI::DELETE_OUTLINE), .actionTooltip = ui::Tr("studio.avatar.remove"), .tooltip = Name("ui.avatar.use.", avatar::ClipUseId(c.use))});
		if (e.action)
			Do([this, id = c.id] { std::erase_if(Doc().draft.clips, [&](const AvatarClip &o) { return o.id == id; }); });
		else if (e.clicked)
			m_clip = c.id, m_playhead = 0.f, SetMode(AvatarMode::Pose);
	}
	f.Section(Ico(MI::FOLDER_OPEN), ui::Tr("studio.avatar.parts.folder"), false);
	f.Wrapped(ui::Tr("studio.avatar.parts.folder_note"), th.textDim, 12.f);
	f.Wrapped(doc.Folder().string(), th.text, 12.f);
	if (f.Button(ui::Tr("studio.avatar.open_folder")) && doc.SyncFolder())
		SDL_OpenURL(("file://" + std::filesystem::absolute(doc.Folder()).string()).c_str());
	f.EndScroll();
}

// ══════════════════════════════════════════════════════════════════════════
// Vue : barres d'outils
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::MeshBar(ui::Form &f) {
	const MeshPiece *p = Selected();
	const bool ready = p != nullptr, chosen = ready && !m_selection.Empty();
	static constexpr struct {
		MI icon;
		const char *key;
	} kPicks[] = {{MI::GRAIN, "studio.avatar.mesh.points"}, {MI::TIMELINE, "studio.avatar.mesh.edges"}, {MI::GRID_ON, "studio.avatar.mesh.faces"}};
	for (int i = 0; i < 3; ++i)
		if (f.ToolButton(Ico(kPicks[i].icon), ui::Tr(kPicks[i].key), ready, m_selection.pick == MeshPick(i)))
			m_selection.Switch(p->Mesh(), MeshPick(i));
	if (f.ToolButton(Ico(MI::SELECT_ALL), ui::Tr("studio.avatar.mesh.all"), ready))
		m_selection.SelectAll(p->Mesh());
	if (f.ToolButton(Ico(MI::LINK), ui::Tr("studio.avatar.mesh.linked"), chosen))
		m_selection.SelectPoints(p->Mesh(), polymesh::LinkedPoints(p->Mesh(), m_selection.Points(p->Mesh())));
	if (f.ToolButton(Ico(MI::SWAP_HORIZ), ui::Tr("studio.avatar.mesh.invert"), ready))
		m_selection.Invert(p->Mesh());
	if (f.ToolButton(Ico(MI::VISIBILITY), ui::Tr("studio.avatar.mesh.xray"), true, m_xray))
		m_xray = !m_xray;
	if (f.ToolButton(Ico(MI::EXPAND), ui::Tr("studio.avatar.mesh.extrude"), chosen))
		ExtrudeAndMove();
	static constexpr struct {
		MI icon;
		MeshTool tool;
		bool needs;
	} kTools[] = {{MI::FILTER_CENTER_FOCUS, MeshTool::Inset, true}, {MI::CALL_SPLIT, MeshTool::LoopCut, true}, {MI::GRID4X4, MeshTool::Subdivide, false}, {MI::MERGE, MeshTool::Merge, true}, {MI::FORMAT_COLOR_FILL, MeshTool::Fill, false}, {MI::DELETE_OUTLINE, MeshTool::Delete, true}};
	for (const auto &t : kTools)
		if (f.ToolButton(Ico(t.icon), T(std::string("studio.avatar.tool.") + MeshToolId(t.tool)), t.needs ? chosen : ready))
			Apply(t.tool);
	static constexpr MeshTool kMore[] = {MeshTool::Bridge, MeshTool::Weld, MeshTool::Flip, MeshTool::Duplicate, MeshTool::Smooth, MeshTool::MirrorX, MeshTool::Solidify};
	std::vector<std::string> names;
	for (const MeshTool t : kMore)
		names.push_back(T(std::string("studio.avatar.tool.") + MeshToolId(t)));
	std::vector<ui::Form::MenuEntry> entries;
	for (const std::string &n : names)
		entries.push_back({n, ready});
	if (const int i = f.Menu(Ico(MI::MORE_HORIZ), ui::Tr("studio.avatar.mesh.more"), entries); i >= 0)
		Apply(kMore[i]);
}

void AvatarWorkshop::View(ui::Form &f) {
	if (!m_open)
		return;
	avatar::AvatarStudio &doc = Doc();
	static constexpr struct {
		MI icon;
		const char *key;
	} kModes[] = {{MI::VISIBILITY, "studio.avatar.mode.view"}, {MI::NEAR_ME, "studio.avatar.mode.object"}, {MI::POLYLINE, "studio.avatar.mode.mesh"},
				  {MI::GESTURE, "studio.avatar.mode.sculpt"},	{MI::BRUSH, "studio.avatar.mode.paint"},	 {MI::ANIMATION, "studio.avatar.mode.pose"}};
	f.BeginBar();
	for (int i = 0; i < int(AvatarMode::Count); ++i)
		if (f.Button(std::format("{}##mode{}", ui::Tr(kModes[i].key), i), true, m_mode == AvatarMode(i), T(std::string(kModes[i].key) + ".tip")))
			SetMode(AvatarMode(i));
	f.Fill();
	if (f.ToolButton(Ico(MI::CASINO), ui::Tr("ui.avatar.randomize.tooltip")))
		Do([this] { Doc().Randomize(sdl3::GetTicksMS() * 0x9E3779B97F4A7C15ull, avatar::kRandomThemes[size_t(Doc().randomTheme)]); });
	const std::string imports[] = {T("studio.avatar.menu.import_bundle"), T("ui.avatar.menu.import_file"), T("ui.avatar.menu.paste_code"), T("ui.avatar.menu.import_voxels")};
	const std::string exports[] = {T("studio.avatar.menu.export_bundle"), T("ui.avatar.menu.export_json"), T("ui.avatar.menu.export_png"), T("ui.avatar.menu.copy_code")};
	const std::string resets[] = {T("ui.avatar.menu.reset_applied"), T("ui.avatar.menu.reset_default"), T("ui.avatar.menu.reset_skin")};
	const auto menu = [&](MI icon, std::string_view key, std::span<const std::string> names) {
		std::vector<ui::Form::MenuEntry> entries;
		for (const std::string &n : names)
			entries.push_back({n});
		return f.Menu(Ico(icon), ui::Tr(key), entries, ui::Tr(key));
	};
	switch (menu(MI::UNARCHIVE, "ui.avatar.import", imports)) {
	case 0: doc.RunFile(FileTask::ImportBundle, {}); break;
	case 1: doc.RunFile(FileTask::ImportLook, {}); break;
	case 2:
		Do([this] {
			char *text = SDL_GetClipboardText();
			Doc().shareText = text ? text : "";
			SDL_free(text);
			(void)Doc().Import(avatar::DecodeShareCode(Doc().shareText));
		});
		break;
	case 3:
		Do([this] {
			Doc().Select(avatar::StudioCategory::Voxels, 2);
			Doc().RunFile(FileTask::ImportVoxels, {});
		});
		break;
	default: break;
	}
	switch (menu(MI::ARCHIVE, "ui.avatar.export", exports)) {
	case 0: doc.RunFile(FileTask::ExportBundle, {}); break;
	case 1: doc.RunFile(FileTask::ExportJson, {}); break;
	case 2: doc.RunFile(FileTask::ExportPng, {}); break;
	case 3:
		doc.shareText = avatar::EncodeShareCode(doc.draft);
		SDL_SetClipboardText(doc.shareText.c_str());
		Say("ui.avatar.share.copied");
		break;
	default: break;
	}
	if (const int r = menu(MI::RESTART_ALT, "ui.avatar.reset", resets); r >= 0)
		Do([this, r] {
			avatar::AvatarStudio &d = Doc();
			Appearance next = r == 0 ? d.applied : r == 1 ? avatar::DefaultAppearance() : avatar::SkinAppearance(d.draft.baseSkin);
			next.name = d.draft.name;
			if (next.baseSkin.empty())
				next.baseSkin = d.draft.baseSkin;
			d.draft = std::move(next);
			d.selectedLayerId.clear();
		});
	if (f.Button(ui::Tr("ui.avatar.apply"), true, true, ui::Tr("studio.avatar.apply.tip")))
		Do([this] { (void)Doc().Apply(m_app); });
	f.EndBar();

	f.BeginBar();
	const bool transforms = m_mode == AvatarMode::Object || m_mode == AvatarMode::Mesh || m_mode == AvatarMode::Pose;
	if (transforms) {
		static constexpr struct {
			MI icon;
			const char *key;
		} kKinds[] = {{MI::OPEN_WITH, "studio.avatar.move"}, {MI::ROTATE_RIGHT, "studio.avatar.rotate"}, {MI::OPEN_IN_FULL, "studio.avatar.scale"}};
		for (int i = 0; i < int(HandleKind::Count); ++i)
			if ((m_mode != AvatarMode::Pose || i == int(HandleKind::Rotate) || (i == int(HandleKind::Move) && m_part == kWhole)) && f.ToolButton(Ico(kKinds[i].icon), ui::Tr(kKinds[i].key), true, m_handle == HandleKind(i) || (m_mode == AvatarMode::Pose && m_part != kWhole)))
				m_handle = HandleKind(i);
	}
	if (m_mode == AvatarMode::Object || m_mode == AvatarMode::Mesh)
		if (f.ToolButton(Ico(MI::PUBLIC), ui::Tr("studio.avatar.local"), true, m_local))
			m_local = !m_local;
	if (m_mode == AvatarMode::Object) {
		if (f.ToolButton(Ico(MI::VERTICAL_ALIGN_BOTTOM), ui::Tr("studio.avatar.magnet"), true, m_magnet))
			m_magnet = !m_magnet;
		if (f.ToolButton(Ico(MI::CENTER_FOCUS_STRONG), ui::Tr("studio.avatar.snap"), Selected()))
			SnapSelected();
		if (f.ToolButton(Ico(MI::AUTO_FIX_HIGH), ui::Tr("studio.avatar.free"), Selected()))
			FreeSelected();
	}
	if (m_mode == AvatarMode::Mesh || m_mode == AvatarMode::Sculpt)
		if (f.ToolButton(Ico(MI::FLIP), ui::Tr("studio.avatar.symmetry"), true, m_symmetry))
			m_symmetry = !m_symmetry;
	if (m_mode == AvatarMode::Mesh)
		MeshBar(f);
	if (m_mode == AvatarMode::Sculpt) {
		static constexpr const char *kBrushes[] = {"grab", "draw", "inflate", "smooth", "flatten", "pinch"};
		for (int i = 0; i < int(polymesh::BrushKind::Count); ++i)
			if (f.Button(std::format("{}##brush{}", T(std::string("studio.avatar.brush.") + kBrushes[i]), i), true, m_brush == polymesh::BrushKind(i)))
				m_brush = polymesh::BrushKind(i);
		(void)f.Checkbox(ui::Tr("studio.avatar.brush.carve"), m_carve, ui::Tr("studio.avatar.brush.carve.tip"));
		f.Label(ui::Tr("studio.avatar.brush.radius"));
		(void)f.Number("##brush.radius", m_radius, parameters::brush::kSculptRadius);
		f.Label(ui::Tr("studio.avatar.brush.strength"));
		(void)f.Number("##brush.strength", m_strength, parameters::brush::kSculptStrength);
	}
	if (m_mode == AvatarMode::Paint) {
		static constexpr struct {
			MI icon;
			const char *key;
		} kPaints[] = {{MI::BRUSH, "studio.avatar.paint.brush"}, {MI::FORMAT_CLEAR, "studio.avatar.paint.eraser"}, {MI::FORMAT_COLOR_FILL, "studio.avatar.paint.fill"}, {MI::COLORIZE, "studio.avatar.paint.picker"}};
		for (int i = 0; i < int(PaintTool::Count); ++i)
			if (f.ToolButton(Ico(kPaints[i].icon), ui::Tr(kPaints[i].key), true, m_paint == PaintTool(i)))
				m_paint = PaintTool(i);
		(void)f.ColorEdit("##paint.color", m_color);
		f.Label(ui::Tr("studio.avatar.brush.radius"));
		(void)f.Number("##paint.radius", m_paintRadius, parameters::brush::kPaintRadius);
		(void)f.Checkbox(ui::Tr("studio.avatar.paint.soft"), m_soft);
	}
	if (m_mode == AvatarMode::View) {
		std::vector<std::string> poses, lights;
		for (const char *k : {"idle", "run", "attack", "sit", "wave", "fly"})
			poses.push_back(Name("ui.avatar.pose.", k));
		std::vector<std::string_view> views(poses.begin(), poses.end());
		int pose = int(doc.pose);
		if (f.Choice("##pose", pose, views))
			doc.pose = avatar::PreviewPose(pose);
		if (f.ToolButton(Ico(MI::SPORTS_ESPORTS), ui::Tr("ui.avatar.toggle.gameplay"), true, doc.gameplayPreview))
			doc.gameplayPreview = !doc.gameplayPreview;
	}
	f.Fill();
	std::vector<std::string> lights;
	for (const char *k : {"neutral", "night", "neon", "biome"})
		lights.push_back(Name("ui.avatar.light.", k));
	const std::vector<std::string_view> lightViews(lights.begin(), lights.end());
	int light = int(doc.light);
	if (f.Choice("##light", light, lightViews))
		doc.light = avatar::StudioLight(light);
	if (f.ToolButton(Ico(MI::WARNING), ui::Tr("studio.avatar.show_overlaps"), true, m_showOverlaps))
		m_showOverlaps = !m_showOverlaps;
	if (f.ToolButton(Ico(MI::STRAIGHTEN), ui::Tr("studio.avatar.show_limits"), true, m_showLimits))
		m_showLimits = !m_showLimits;
	if (f.ToolButton(Ico(MI::GRID_ON), ui::Tr("ui.avatar.toggle.grid"), true, doc.gridBackground))
		doc.gridBackground = !doc.gridBackground;
	if (f.ToolButton(Ico(MI::RESTORE), ui::Tr("ui.avatar.reset_camera")))
		doc.FocusCamera();
	f.EndBar();
	f.Canvas("avatar", 0.f, [this](ui::Context &u) { DrawView(u); });
}

// ══════════════════════════════════════════════════════════════════════════
// Propriétés de la pièce choisie
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::Materials(ui::Form &f, MeshPiece &p) {
	avatar::AvatarStudio &doc = Doc();
	f.Section(Ico(MI::PALETTE), ui::Tr("studio.avatar.piece.materials"));
	m_material = std::min<uint16_t>(m_material, uint16_t(p.materials.size() - 1));
	f.BeginBar();
	for (size_t i = 0; i < p.materials.size(); ++i) {
		const avatar::PieceMaterial &m = p.materials[i];
		if (f.Swatch("material" + std::to_string(i), m.role.empty() ? m.color : avatar::RoleColor(doc.draft, m.role), i == m_material, i18n::Fmt("studio.avatar.piece.material_n", i + 1)))
			m_material = uint16_t(i);
	}
	if (f.ToolButton(Ico(MI::ADD), ui::Tr("studio.avatar.piece.material_add"), p.materials.size() < avatar::PieceLimits{}.materials))
		p.materials.push_back(p.materials[m_material]), m_material = uint16_t(p.materials.size() - 1);
	if (f.ToolButton(Ico(MI::DELETE_OUTLINE), ui::Tr("studio.avatar.piece.material_remove"), p.materials.size() > 1)) {
		Mesh mesh = p.Mesh();
		for (polymesh::Face &face : mesh.faces)
			face.material = face.material > m_material ? uint16_t(face.material - 1) : face.material == m_material ? uint16_t(0) : face.material;
		const bool placed = p.meshHash == m_placedHash;
		p.SetMesh(std::move(mesh));
		m_placedHash = placed ? p.meshHash : m_placedHash;
		p.materials.erase(p.materials.begin() + m_material);
		m_material = 0;
	}
	const std::vector<polymesh::Index> faces = m_mode == AvatarMode::Mesh ? m_selection.Faces(p.Mesh()) : std::vector<polymesh::Index>{};
	if (f.Button(ui::Tr("studio.avatar.piece.assign"), !faces.empty(), false, ui::Tr("studio.avatar.piece.assign.tip"))) {
		Mesh mesh = p.Mesh();
		for (const polymesh::Index i : faces)
			mesh.faces[i].material = m_material;
		const bool placed = p.meshHash == m_placedHash;
		p.SetMesh(std::move(mesh));
		m_placedHash = placed ? p.meshHash : m_placedHash;
	}
	f.EndBar();
	avatar::PieceMaterial &m = p.materials[m_material];
	f.PushId(m_material);
	std::vector<std::string> roles{T("studio.avatar.piece.own_color")};
	int role = 0;
	for (int i = 0; i < int(avatar::kPaletteRoles); ++i) {
		roles.push_back(Name("ui.avatar.role.", avatar::PaletteRoleId(avatar::PaletteRole(i))));
		if (m.role == avatar::PaletteRoleId(avatar::PaletteRole(i)))
			role = i + 1;
	}
	const std::vector<std::string_view> roleViews(roles.begin(), roles.end());
	if (f.Choice(ui::Tr("studio.avatar.piece.color_from"), role, roleViews)) {
		if (role == 0)
			m.color = avatar::RoleColor(doc.draft, m.role);
		m.role = role == 0 ? "" : avatar::PaletteRoleId(avatar::PaletteRole(role - 1));
	}
	if (m.role.empty())
		(void)f.ColorEdit(ui::Tr("studio.avatar.piece.color"), m.color);
	(void)PickEnum(f, ui::Tr("studio.avatar.piece.surface"), m.surface, "ui.avatar.mat.", avatar::MaterialId);
	(void)PickEnum(f, ui::Tr("studio.avatar.piece.pattern"), m.pattern, "ui.avatar.pat.", avatar::PatternId);
	if (m.pattern != avatar::PatternType::None) {
		bool own = m.alt.a > 0;
		if (f.Checkbox(ui::Tr("studio.avatar.piece.second_color"), own))
			m.alt = own ? sdl3::Color{240, 240, 240, 255} : sdl3::Color{0, 0, 0, 0};
		if (own)
			(void)f.ColorEdit(ui::Tr("studio.avatar.piece.pattern_color"), m.alt);
	}
	(void)f.Slider(ui::Tr("studio.avatar.piece.roughness"), m.roughness, parameters::piece::kRoughness);
	(void)f.Slider(ui::Tr("studio.avatar.piece.emission"), m.emission, parameters::piece::kEmission);
	std::vector<std::string> images{T("studio.avatar.piece.no_image")};
	int image = 0;
	for (const avatar::PieceImage &i : doc.draft.images) {
		images.push_back(i.name);
		if (i.name == m.image)
			image = int(images.size()) - 1;
	}
	const std::vector<std::string_view> imageViews(images.begin(), images.end());
	if (f.Choice(ui::Tr("studio.avatar.piece.image"), image, imageViews))
		m.image = image ? images[size_t(image)] : "";
	f.Row({1.f, 1.f});
	if (f.Button(ui::Tr("studio.avatar.piece.new_image"), m.image.empty(), false, ui::Tr("studio.avatar.piece.new_image.tip"))) {
		const bool placed = p.meshHash == m_placedHash;
		if (MakePaintable(doc.draft, size_t(SelectedIndex()), m_material) < 0)
			Say("studio.avatar.no_image_room");
		m_placedHash = placed ? p.meshHash : m_placedHash;
	}
	if (f.Button(ui::Tr("studio.avatar.piece.paint_2d"), !m.image.empty() && paintImage) && doc.SyncFolder())
		paintImage(doc.Folder() / "images" / (m.image + ".png"), m.image);
	static constexpr const char *kUnwraps[] = {"box", "planar", "cylinder", "sphere"};
	std::vector<std::string> names;
	for (const char *k : kUnwraps)
		names.push_back(Name("studio.avatar.unwrap.", k));
	std::vector<ui::Form::MenuEntry> entries;
	for (const std::string &n : names)
		entries.push_back({n});
	if (const int kind = f.Menu(Ico(MI::TEXTURE), ui::Tr("studio.avatar.piece.unwrap"), entries, ui::Tr("studio.avatar.piece.unwrap")); kind >= 0) {
		Mesh mesh = p.Mesh();
		std::vector<polymesh::Index> chosen = faces;
		if (chosen.empty())
			for (polymesh::Index i = 0; i < mesh.faces.size(); ++i)
				if (mesh.faces[i].material == m_material)
					chosen.push_back(i);
		polymesh::UnwrapFaces(mesh, polymesh::Unwrap(kind), chosen);
		const bool placed = p.meshHash == m_placedHash;
		p.SetMesh(std::move(mesh));
		m_placedHash = placed ? p.meshHash : m_placedHash;
	}
	f.PopId();
}

void AvatarWorkshop::Properties(ui::Form &f) {
	if (!m_open)
		return;
	avatar::AvatarStudio &doc = Doc();
	const ui::Theme &th = f.Host().GetTheme();
	MeshPiece *p = Selected();
	if (!p) {
		if (m_bodyPart < 0)
			return f.Empty(Ico(MI::NEAR_ME), ui::Tr("studio.avatar.piece.none"), ui::Tr("studio.avatar.piece.none_text"));
		f.BeginScroll("piece");
		f.Section(Ico(MI::ACCESSIBILITY_NEW), Name("ui.avatar.anchor.", avatar::BodyAnchorId(BodyAnchor(m_bodyPart))));
		f.Wrapped(ui::Tr("studio.avatar.piece.body_text"), th.textDim, 12.f);
		if (f.Button(ui::Tr("studio.avatar.parts.edit"), true, true))
			MakeEditable(BodyAnchor(m_bodyPart)), SetMode(AvatarMode::Mesh);
		f.EndScroll();
		return;
	}
	f.PushId(p->id);
	f.BeginScroll("piece");
	f.Section(Ico(KindIcon(p->kind)), ui::Tr("studio.avatar.piece.title"));
	std::string name = PieceLabel(*p);
	if (f.TextInput("##piece.name", name, nullptr, ui::Tr("studio.avatar.piece.name")) && name != PieceLabel(*p))
		p->name = name;
	(void)PickEnum(f, ui::Tr("studio.avatar.piece.kind"), p->kind, "studio.avatar.kind.", avatar::PieceKindId);
	if (PickEnum(f, ui::Tr("studio.avatar.piece.fit"), p->fit, "studio.avatar.fit.", avatar::PieceFitId))
		m_placedHash = 0;
	(void)PickEnum(f, ui::Tr("studio.avatar.piece.anchor"), p->anchor, "ui.avatar.anchor.", avatar::BodyAnchorId);
	f.Row({1.f, 1.f});
	(void)f.Checkbox(ui::Tr("studio.avatar.piece.visible"), p->visible);
	(void)f.Checkbox(ui::Tr("studio.avatar.piece.mirror"), p->mirror, ui::Tr("studio.avatar.piece.mirror.tip"));
	if (p->kind == PieceKind::Body)
		(void)f.Checkbox(ui::Tr("studio.avatar.piece.replace"), p->replace, ui::Tr("studio.avatar.piece.replace.tip"));

	f.Section(Ico(MI::OPEN_WITH), ui::Tr("studio.avatar.piece.place"));
	(void)f.DragFloats(ui::Tr("studio.avatar.piece.position"), p->offset, parameters::piece::kOffset);
	(void)f.DragFloats(ui::Tr("studio.avatar.piece.rotation"), p->rotation, parameters::piece::kRotation);
	(void)f.DragFloats(ui::Tr("studio.avatar.piece.scale"), p->scale, parameters::piece::kScale);
	f.Row({1.f, 1.f});
	if (f.Button(ui::Tr("studio.avatar.snap")))
		SnapSelected();
	if (f.Button(ui::Tr("studio.avatar.free"), true, false, ui::Tr("studio.avatar.free.tip")))
		FreeSelected();

	f.Section(Ico(MI::CHECKROOM), ui::Tr("studio.avatar.piece.cloth"), p->fit == PieceFit::Fitted);
	(void)f.Slider(ui::Tr("studio.avatar.piece.margin"), p->margin, parameters::piece::kMargin);
	(void)f.Slider(ui::Tr("studio.avatar.piece.softness"), p->softness, parameters::piece::kSoftness);
	f.Label(ui::Tr("studio.avatar.piece.limbs"), th.textDim, 12.f, ui::Tr("studio.avatar.piece.limbs.tip"));
	for (size_t i = 0; i < std::size(kLimbs); i += 2) {
		f.Row({1.f, 1.f});
		for (size_t k = i; k < i + 2; ++k) {
			const uint8_t bit = uint8_t(1u << int(kLimbs[k]));
			bool on = p->limbs & bit;
			if (f.Checkbox(std::format("{}##limb{}", Name("ui.avatar.anchor.", avatar::BodyAnchorId(kLimbs[k])), k), on))
				p->limbs = uint8_t(on ? p->limbs | bit : p->limbs & ~bit);
		}
	}
	Materials(f, *p);

	f.Section(Ico(MI::POLYLINE), ui::Tr("studio.avatar.piece.shape"), false);
	f.Label(i18n::Fmt("studio.avatar.piece.counts", p->Mesh().points.size(), p->Mesh().faces.size(), p->Mesh().TriangleCount()), th.textDim, 12.f);
	f.Row({1.f, 1.f});
	if (f.Button(ui::Tr("studio.avatar.save_template"), true, false, ui::Tr("studio.avatar.save_template.tip")))
		SaveSelectedTemplate();
	if (f.Button(ui::Tr("studio.avatar.duplicate")))
		Duplicate();
	f.Row({1.f, 1.f});
	if (f.Button(ui::Tr("studio.avatar.replace_mesh"), true, false, ui::Tr("studio.avatar.replace_mesh.tip")))
		doc.filePiece = SelectedIndex(), doc.RunFile(FileTask::ImportMesh, {});
	if (f.Button(ui::Tr("studio.avatar.export_mesh")))
		doc.filePiece = SelectedIndex(), doc.RunFile(FileTask::ExportMesh, {});
	f.EndScroll();
	f.PopId();
}

// ══════════════════════════════════════════════════════════════════════════
// Animation
// ══════════════════════════════════════════════════════════════════════════

void AvatarWorkshop::Timeline(ui::Form &f) {
	if (!m_open)
		return;
	avatar::AvatarStudio &doc = Doc();
	const ui::Theme &th = f.Host().GetTheme();
	f.BeginBar();
	std::vector<std::string> names;
	int index = -1;
	const auto label = [](const AvatarClip &c) { return c.name.empty() || c.name == c.source ? Name("ui.avatar.clip.", c.source.empty() ? c.id : c.source) : c.name; };
	for (const AvatarClip &c : doc.draft.clips) {
		if (c.id == m_clip)
			index = int(names.size());
		names.push_back(label(c));
	}
	if (names.empty())
		names.push_back(T("studio.avatar.clip.none"));
	const std::vector<std::string_view> views(names.begin(), names.end());
	index = std::max(index, 0);
	if (f.Choice("##clip", index, views) && size_t(index) < doc.draft.clips.size())
		m_clip = doc.draft.clips[size_t(index)].id, m_playhead = 0.f, m_key = -1, SetMode(AvatarMode::Pose);
	if (f.ToolButton(Ico(MI::ADD), ui::Tr("studio.avatar.clip.new")))
		Do([this] {
			AvatarClip c;
			c.id = "clip", c.name = T("studio.avatar.clip.new_name");
			c.duration = 1.f;
			c.keys.push_back(avatar::KeyFromPose(voxel::ComputeAvatarPose({}), 0.f));
			AddClip(std::move(c));
		});
	AvatarClip *clip = Clip();
	if (f.ToolButton(Ico(MI::CONTENT_COPY), ui::Tr("studio.avatar.duplicate"), clip))
		Do([this, copy = *clip] { AddClip(copy); });
	if (f.ToolButton(Ico(MI::STYLE), ui::Tr("studio.avatar.save_template"), clip))
		Say(SaveTemplate(TemplateFolder(), doc.draft, *clip) ? "studio.avatar.template_saved" : "studio.avatar.template_failed"), m_savedStale = true;
	if (f.ToolButton(Ico(MI::DELETE_OUTLINE), ui::Tr("studio.avatar.remove"), clip)) {
		Do([this, id = m_clip] { std::erase_if(Doc().draft.clips, [&](const AvatarClip &o) { return o.id == id; }); });
	}
	if (f.ToolButton(Ico(m_playing ? MI::PAUSE : MI::PLAY_ARROW), ui::Tr(m_playing ? "ui.pause" : "studio.model.play"), clip)) {
		SetMode(AvatarMode::Pose);
		m_playing = !m_playing;
		if (m_playing && m_playhead >= clip->duration - 1e-3f)
			m_playhead = 0.f;
	}
	if (f.ToolButton(Ico(MI::REPLAY), ui::Tr("studio.model.anim.rewind"), clip))
		m_playhead = 0.f;
	if (clip) {
		std::string name = label(*clip);
		if (f.TextInput("##clip.name", name) && name != label(*clip))
			clip->name = name;
		(void)PickEnum(f, "##clip.use", clip->use, "ui.avatar.use.", avatar::ClipUseId);
		f.Label(ui::Tr("studio.model.anim.length"), th.textDim, 12.f);
		(void)f.Number("##clip.length", clip->duration, parameters::clip::kDuration);
		if (f.ToolButton(Ico(MI::REPEAT), ui::Tr("studio.model.anim.loop"), true, clip->loop))
			clip->loop = !clip->loop;
		if (f.ToolButton(Ico(MI::KEY), ui::Tr("studio.avatar.clip.key"))) // clé de toutes les parties, telles qu'on les voit
			for (int part = 0; part < kTracks; ++part)
				SetPart(part, nullptr, nullptr);
		if (m_key >= 0 && size_t(m_key) < clip->keys.size()) {
			(void)PickEnum(f, "##clip.ease", clip->keys[size_t(m_key)].ease, "ui.avatar.ease.", avatar::KeyEaseId);
			if (f.ToolButton(Ico(MI::CLOSE), ui::Tr("studio.avatar.clip.key_remove"), clip->keys.size() > 1))
				clip->keys.erase(clip->keys.begin() + m_key), m_key = -1;
		}
		std::vector<std::string> sounds;
		for (const avatar::AvatarSound &s : doc.draft.sounds)
			sounds.push_back(s.name);
		const size_t own = sounds.size();
		for (const std::string &id : m_app.audio.SoundIds())
			if (sounds.size() < own + 60)
				sounds.push_back(id);
		std::vector<ui::Form::MenuEntry> entries;
		for (const std::string &s : sounds)
			entries.push_back({s});
		if (const int i = f.Menu(Ico(MI::MUSIC_NOTE), ui::Tr("studio.avatar.clip.add_sound"), entries); i >= 0 && clip->cues.size() < avatar::ClipLimits{}.cues)
			clip->cues.push_back({m_playhead, sounds[size_t(i)]}), clip->Sort(), PlaySound(sounds[size_t(i)]);
		f.Fill();
		f.Label(std::format("{:.2f} / {:.2f} s", m_playhead, clip->duration));
	}
	f.EndBar();
	if (!clip)
		return f.Empty(Ico(MI::ANIMATION), ui::Tr("studio.avatar.clip.none"), ui::Tr("studio.avatar.clip.none_text"));
	f.Canvas("tracks", 0.f, [this](ui::Context &u) { DrawTracks(u); });
}

void AvatarWorkshop::DrawTracks(ui::Context &u) {
	AvatarClip *clip = Clip();
	if (!clip)
		return;
	const sdl3::FRect r = u.Remaining();
	sdl3::Canvas &c = u.Canvas();
	const ui::Theme &th = u.Style();
	constexpr float kNames = parameters::layout::kTrackNames, kRuler = parameters::layout::kTrackRuler;
	constexpr int kRows = kTracks + 1; // les articulations, le corps entier, les sons
	const float row = std::clamp((r.h - kRuler) / float(kRows), parameters::layout::kMinTrackRow, parameters::layout::kMaxTrackRow);
	const sdl3::FRect lane{r.x + kNames, r.y, std::max(r.w - kNames - 12.f, 40.f), r.h};
	const float length = std::max(clip->duration, 0.05f);
	const auto x = [&](float t) { return lane.x + 10.f + (lane.w - 20.f) * t / length; };
	const auto time = [&](float px) { return std::clamp(std::round((px - lane.x - 10.f) / (lane.w - 20.f) * length * 100.f) / 100.f, 0.f, length); };
	u.PushId("avatar.tracks");
	c.PushClip(r);
	c.FillRect(r, style::kCanvas);
	c.FillRect({lane.x, lane.y, lane.w, kRuler}, style::kSurface);
	const float step = length <= 1.5f ? 0.1f : length <= 4.f ? 0.25f : length <= 10.f ? 0.5f : 1.f;
	for (int k = 0; float(k) * step <= length + 1e-4f; ++k) {
		const bool major = k % 2 == 0;
		c.Line(x(float(k) * step), lane.y + (major ? 6.f : 13.f), x(float(k) * step), lane.Bottom(), Rgba(255, 255, 255, major ? 26 : 12));
		if (major)
			c.Text(x(float(k) * step) + 3.f, lane.y + 3.f, std::format("{:g}", std::round(float(k) * step * 100.f) / 100.f), th.textDim, 11.f);
	}
	// Règle et pistes : tête de lecture. Les clés, déclarées après, reçoivent la souris d'abord.
	if (u.Interact(u.MakeId("ruler"), {lane.x, lane.y, lane.w, kRuler}).held) {
		SetMode(AvatarMode::Pose);
		m_playhead = time(u.MouseX()), m_playing = false;
	}
	for (int i = 0; i < kRows; ++i) {
		const int t = i < kTracks ? kTrackOrder[size_t(i)] : kTracks;
		const sdl3::FRect line{r.x, r.y + kRuler + float(i) * row, r.w, row};
		if (t == m_part)
			c.FillRect(line, sdl3::WithAlpha(style::kSelection, 70));
		else if (i % 2)
			c.FillRect(line, Rgba(255, 255, 255, 6));
		u.PushId(uint64_t(t) + 1);
		if (u.Interact(u.MakeId("name"), {line.x, line.y, kNames, line.h}).leftClicked && t < kTracks)
			m_part = t, SetMode(AvatarMode::Pose);
		if (const auto it = u.Interact(u.MakeId("lane"), {lane.x, line.y, lane.w, line.h}, sdl3::SystemCursor::DEFAULT); it.doubleClicked && t < kTracks) {
			m_part = t, m_playhead = time(u.MouseX());
			SetMode(AvatarMode::Pose);
			SetPart(t, nullptr, nullptr);
		} else if (it.leftClicked) {
			SetMode(AvatarMode::Pose);
			m_playhead = time(u.MouseX()), m_playing = false;
		}
		u.PopId();
		u.TextIn({line.x + 8.f, line.y, kNames - 12.f, line.h}, t < kTracks ? T(PartKey(t)) : T("studio.avatar.track.sounds"), {t == m_part ? th.text : th.textDim, 12.f});
	}
	int removeKey = -1, removeCue = -1;
	uint16_t removePart = 0;
	for (size_t k = 0; k < clip->keys.size(); ++k)
		for (int i = 0; i < kTracks; ++i) {
			const int t = kTrackOrder[size_t(i)];
			if (!(clip->keys[k].parts & avatar::ClipKey::Bit(size_t(t))))
				continue;
			const float kx = x(clip->keys[k].time), ky = r.y + kRuler + (float(i) + 0.5f) * row;
			u.PushId(uint64_t(k) * 16 + uint64_t(t) + 1000);
			const auto it = u.Interact(u.MakeId("key"), {kx - 6.f, ky - 6.f, 12.f, 12.f}, sdl3::SystemCursor::SIZE_EW);
			const float s = it.hovered || int(k) == m_key ? 6.5f : 5.f;
			const float xy[8] = {kx, ky - s, kx + s, ky, kx, ky + s, kx - s, ky};
			c.FillPolygon(xy, 4, int(k) == m_key ? Rgba(255, 214, 110) : t == kWhole ? Rgba(120, 200, 235) : Rgba(236, 160, 60));
			if (it.hovered) {
				u.Tooltip(ui::Tr("studio.avatar.clip.key_tip"));
				if (u.MousePressed())
					m_key = m_dragKey = int(k), m_part = t, m_playhead = clip->keys[k].time, m_playing = false, SetMode(AvatarMode::Pose);
				if (it.rightClicked)
					removeKey = int(k), removePart = avatar::ClipKey::Bit(size_t(t));
			}
			u.PopId();
		}
	for (size_t k = 0; k < clip->cues.size(); ++k) {
		const float kx = x(clip->cues[k].time), ky = r.y + kRuler + (float(kTracks) + 0.5f) * row;
		u.PushId(uint64_t(k) + 9000);
		const auto it = u.Interact(u.MakeId("cue"), {kx - 7.f, ky - 7.f, 14.f, 14.f}, sdl3::SystemCursor::SIZE_EW);
		c.FillCircle(kx, ky, it.hovered ? 6.5f : 5.f, Rgba(150, 220, 130));
		c.Text(kx + 9.f, ky - 7.f, clip->cues[k].sound, th.textDim, 11.f);
		if (it.hovered && u.MousePressed())
			m_dragCue = int(k), PlaySound(clip->cues[k].sound);
		if (it.rightClicked)
			removeCue = int(k);
		u.PopId();
	}
	if (!u.MouseDown())
		m_dragKey = m_dragCue = -1;
	if (m_dragKey >= 0 && size_t(m_dragKey) < clip->keys.size()) { // entre ses voisines
		const size_t k = size_t(m_dragKey);
		const float lo = k > 0 ? clip->keys[k - 1].time + 0.02f : 0.f, hi = k + 1 < clip->keys.size() ? clip->keys[k + 1].time - 0.02f : length;
		clip->keys[k].time = std::clamp(time(u.MouseX()), lo, std::max(lo, hi));
		m_playhead = clip->keys[k].time;
	}
	if (m_dragCue >= 0 && size_t(m_dragCue) < clip->cues.size())
		clip->cues[size_t(m_dragCue)].time = time(u.MouseX());
	if (removeKey >= 0) {
		clip->keys[size_t(removeKey)].parts &= uint16_t(~removePart);
		if (!clip->keys[size_t(removeKey)].parts && clip->keys.size() > 1)
			clip->keys.erase(clip->keys.begin() + removeKey);
		m_key = -1;
	}
	if (removeCue >= 0)
		clip->cues.erase(clip->cues.begin() + removeCue);
	c.Line(x(m_playhead), lane.y, x(m_playhead), lane.Bottom(), th.accent, 2.f);
	c.FillRect({x(m_playhead) - 5.f, lane.y, 10.f, 6.f}, th.accent);
	c.PopClip();
	u.PopId();
}

} // namespace voxelia::studio
