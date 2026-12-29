// Studio du personnage : état, historique, fichiers et persistance (interface : studio_panels.cpp).
#include "voxelia/avatar/studio.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <core/hash.hpp>
#include <polymesh/obj.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/sdl3.hpp>
#include <ui/i18n.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/avatar/piece.hpp"
#include "voxelia/avatar/voxel_io.hpp"

namespace voxelia::avatar {

namespace {

std::string L(std::string_view key) { return std::string(ui::Tr(key)); }
std::string LibraryPath(App &app) { return (app.opt.data / "avatar.json").string(); }

} // namespace

std::string OutfitLabel(const std::string &name) {
	for (const char *id : {"exploration", "combat", "city", "party"})
		if (name == id)
			return L("ui.avatar.outfit." + name);
	return name;
}

AvatarStudio::AvatarStudio(App &app) {
	if (!LoadLibrary(LibraryPath(app), library)) // premier lancement : un skin déjà choisi est gardé
		library.active = app.settings.playerSkin.empty() ? DefaultAppearance() : SkinAppearance(app.settings.playerSkin);
	applied = library.active;
	draft = m_stable = applied;
	m_stableHash = m_seenHash = m_appliedHash = ContentHash(applied);
	m_folders = app.opt.data / "avatars";
	FocusCamera();
}

void AvatarStudio::Attach(App &app, ui::Context &view) {
	m_view = &view;
	Open(app);
}
void AvatarStudio::Detach() {
	if (!m_folder.empty() && m_synced.look != ContentHash(draft))
		(void)SyncFolder();
	m_view = nullptr;
	preview = {};
	thumbnails.Clear();
}
ui::Context &AvatarStudio::Ui(App &app) const { return m_view ? *m_view : app.Ui(); }

bool AvatarStudio::SyncFolder() {
	if (m_folder.empty())
		return false;
	m_writing = {}; // une écriture en cours finit seule : ses fichiers sont les mêmes, en plus ancien
	Synced now;
	now.ok = WriteFolder(draft, m_folder, m_unreadable, &now.files);
	now.look = ContentHash(draft);
	now.stamp = m_lastStamp = FolderStamp(m_folder);
	m_synced = std::move(now);
	return m_synced.ok;
}

void AvatarStudio::FollowFolder(App &app, float dt, bool busy) {
	if (m_folder.empty() || !m_view)
		return;
	if (m_writing.Poll())
		m_synced = *m_writing.Get(), m_lastStamp = m_synced.stamp;
	if (m_writing.Loading() || busy)
		return;
	const uint64_t look = m_seenHash;
	m_idle += dt, m_check += dt;
	if (look != m_synced.look) {
		if (m_idle > 1.f) // le brouillon est posé : ses fichiers suivent
			m_writing.Request(jobs::ThreadPool::Global(), [draft = draft, folder = m_folder, keep = m_unreadable, look](std::stop_token) {
				Synced now;
				now.ok = WriteFolder(draft, folder, keep, &now.files);
				now.look = look, now.stamp = FolderStamp(folder);
				return now;
			});
		return;
	}
	if (m_check < 0.8f)
		return;
	m_check = 0.f;
	const uint64_t stamp = FolderStamp(m_folder);
	if (stamp == m_synced.stamp || stamp != std::exchange(m_lastStamp, stamp)) // un autre logiciel écrit peut-être encore
		return;
	BundleResult r = MergeFolder(draft, m_synced.files, m_folder);
	m_synced.stamp = stamp;
	m_unreadable = r.skipped;
	if (!r.skipped.empty())
		Ui(app).Notify(ui::TrArg(L("ui.avatar.bundle.skipped"), r.skipped.front()), Ui(app).Style().warning);
	if (!r.look || ContentHash(*r.look) == look)
		return;
	draft = std::move(*r.look);
	SetStatus(L("ui.avatar.bundle.reloaded"));
}

void AvatarStudio::Open(App &app) {
	draft = applied;
	if (draft.baseSkin.empty())
		draft.baseSkin = !app.settings.playerSkin.empty() ? app.settings.playerSkin : app.content.skins.empty() ? "" : app.content.skins.front().id;
	m_undo.clear(), m_redo.clear(), m_actions.clear();
	m_stable = draft;
	m_stableHash = m_seenHash = ContentHash(draft);
	m_appliedHash = ContentHash(applied);
	// Dossier de travail : ce qui y a changé depuis la dernière fois rejoint le brouillon.
	m_folder = library.folder.empty() ? FreeFolder(m_folders, applied.name) : m_folders / library.folder;
	library.folder = m_folder.filename().string();
	m_synced = {}, m_unreadable.clear(), m_idle = m_check = 0.f;
	if (std::error_code ec; std::filesystem::exists(m_folder / "avatar.json", ec)) {
		BundleResult r = MergeFolder(draft, HashFiles(PackLook(draft)), m_folder);
		m_unreadable = r.skipped;
		if (r.look && ContentHash(*r.look) != m_stableHash)
			draft = std::move(*r.look), SetStatus(L("ui.avatar.bundle.reloaded"));
	}
	trig = {};
	stroke = {};
	cursor.reset();
	skinPickerOpen = gameplayPreview = dragging = false;
	spin = 0.f;
	selectedLayerId.clear(), selectedPiece.clear(), selectedOrnament.clear(), openColor.clear(), search.clear();
	slotFilter = -1, activeCustomLayer = selectedShape = selectedAppendix = 0;
	hexEdit = ColorToHex(PaletteAt(draft, PaletteRole(size_t(paletteRole))).color);
	FocusCamera();
	Touch();
}

void AvatarStudio::Cancel(App &) {
	draft = m_stable = applied;
	m_actions.clear();
	skinPickerOpen = false;
	trig = {};
	stroke = {};
	Touch();
}

bool AvatarStudio::Apply(App &app) {
	draft.name = std::string(String(draft.name).Trim());
	if (draft.name.empty())
		draft.name = L("ui.avatar.outfit.unnamed");
	if (!Validate(draft).errors.empty()) {
		statusMessage = L("ui.avatar.apply.errors");
		Ui(app).Notify(statusMessage, Ui(app).Style().danger);
		Select(StudioCategory::Wardrobe, 3);
		return false;
	}
	std::erase_if(draft.customLayers, [](const CustomVoxelLayer &l) { return l.grid.Count() == 0; }); // ouverts, jamais sculptés
	activeCustomLayer = std::clamp(activeCustomLayer, 0, std::max(0, int(draft.customLayers.size()) - 1));
	library.active = draft;
	if (!SaveLibrary(LibraryPath(app), library)) {
		statusMessage = L("ui.avatar.apply.save_failed");
		Ui(app).Notify(statusMessage, Ui(app).Style().danger);
		Touch();
		return false;
	}
	applied = draft;
	m_appliedHash = m_seenHash = ContentHash(applied);
	(void)SyncFolder();
	app.playerAppearance = std::make_shared<Appearance>(applied);
	if (!applied.baseSkin.empty()) {
		app.settings.playerSkin = applied.baseSkin;
		app.settings.Save(app.settingsFile);
	}
	if (app.game) {
		app.game->SetPlayerSkin(applied.baseSkin);
		app.game->SetPlayerAppearance(app.playerAppearance);
	}
	if (app.client)
		app.client->SendAppearance(applied);
	statusMessage = ui::TrArg(L("ui.avatar.applied"), applied.name);
	Ui(app).Notify(statusMessage, Ui(app).Style().success);
	Touch();
	return true;
}

void AvatarStudio::Update(App &app, float dt) {
	{
		FileTask task = FileTask::None;
		std::string path;
		{
			const std::scoped_lock lock(m_pending->mutex);
			std::swap(task, m_pending->task);
			std::swap(path, m_pending->path);
		}
		if (task != FileTask::None && !path.empty())
			FinishFile(app, task, path);
	}
	for (std::function<void()> &action : std::exchange(m_actions, {})) {
		action();
		Touch();
	}
	animTime += dt;
	thumbnails.BeginFrame();
	for (float *t : {&trig.damage, &trig.emote, &trig.jump, &trig.fall, &trig.attack, &trig.cold, &trig.rain, &trig.heal, &trig.forcedBlink, &trig.micro})
		if (*t > 0.f && (*t -= dt) <= 0.f)
			*t = 0.f, m_refresh = true; // le bouton du déclencheur s'éteint
	if (trig.manualTime > 0.f && (trig.manualTime -= dt) <= 0.f)
		trig.manualTime = 0.f, trig.manualOverride = false, m_refresh = true;
	if (!dragging) {
		camera.yaw += spin * dt;
		spin *= std::exp(-6.f * dt);
	}
	// Historique : un geste terminé fait une étape.
	const uint64_t hash = ContentHash(draft);
	const ui::Context &u = Ui(app);
	const bool busy = hold || u.MouseDown(sdl3::MouseButton::Left) || u.MouseDown(sdl3::MouseButton::Right);
	if (!busy && (m_refresh || hash != m_seenHash)) { // libellés, budget, vignettes
		m_idle = hash != m_seenHash ? 0.f : m_idle;
		m_seenHash = hash;
		m_refresh = false;
		Touch();
	}
	if (hash != m_stableHash && !busy) {
		m_undo.push_back(std::exchange(m_stable, draft));
		if (m_undo.size() > parameters::history::kAvatar)
			m_undo.erase(m_undo.begin());
		m_redo.clear();
		m_stableHash = hash;
	}
	FollowFolder(app, dt, busy);
}

void AvatarStudio::Undo() {
	if (m_undo.empty())
		return;
	m_redo.push_back(std::move(draft));
	draft = m_stable = std::move(m_undo.back());
	m_undo.pop_back();
	m_stableHash = ContentHash(draft);
}
void AvatarStudio::Redo() {
	if (m_redo.empty())
		return;
	m_undo.push_back(std::move(draft));
	draft = m_stable = std::move(m_redo.back());
	m_redo.pop_back();
	m_stableHash = ContentHash(draft);
}

ExpressionState AvatarStudio::CurrentExpression() const {
	ExpressionInputs in;
	in.dead = trig.dead;
	in.damage = trig.damage;
	in.emote = trig.emote;
	in.sprinting = trig.sprinting;
	in.jump = trig.jump;
	in.fall = trig.fall;
	in.attack = trig.attack;
	in.cold = trig.cold;
	in.rain = trig.rain;
	in.inventoryFull = trig.inventoryFull;
	in.heal = trig.heal;
	in.manualOverride = trig.manualOverride;
	in.manual = trig.manual;
	in.micro = trig.micro > 0.f ? trig.microKind : MicroExpression::None;
	in.time = animTime;
	in.lookX = lookX;
	in.lookY = lookY;
	ExpressionState out = ResolveExpression(draft.face, in);
	if (trig.forcedBlink > 0.f)
		out.blink = std::max(out.blink, std::sin(std::clamp(trig.forcedBlink / 0.4f, 0.f, 1.f) * 3.14159f));
	return out;
}

const Validation &AvatarStudio::CurrentValidation() {
	if (const uint64_t hash = ContentHash(draft) ^ (draft.name.empty() ? 1 : 0); hash != m_validationHash) {
		m_validationHash = hash;
		m_validation = Validate(draft);
	}
	return m_validation;
}

void AvatarStudio::Select(StudioCategory c, int tab) {
	category = c;
	if (tab >= 0)
		Tab() = tab;
	skinPickerOpen = false;
	openColor.clear();
	if (c == StudioCategory::Voxels && draft.customLayers.empty())
		AddVoxelLayer();
	FocusCamera();
	Touch();
}

void AvatarStudio::FocusCamera() {
	PreviewCamera c;
	switch (category) {
	case StudioCategory::Morphology:
		switch (MorphologyMenu(Tab())) {
		case MorphologyMenu::Chest: c.focus = PreviewFocus::Torso, c.yaw = 0.8f; break;
		case MorphologyMenu::Lower: c.yaw = 0.8f; break; // pattes et queues dépassent largement les jambes
		case MorphologyMenu::Wings: c.yaw = 2.6f, c.zoom = 0.8f; break;
		case MorphologyMenu::Tail: c.yaw = 2.3f; break;
		default: break;
		}
		break;
	case StudioCategory::Face:
		c.focus = PreviewFocus::Head;
		c.yaw = 0.35f;
		if (const FaceMenu menu = FaceMenu(Tab()); menu == FaceMenu::Ears || menu == FaceMenu::Horns)
			c.yaw = 0.6f, c.zoom = 0.75f; // elles dépassent de la tête
		break;
	case StudioCategory::Outfit: {
		const AvatarLayer *layer = FindLayer(draft, selectedLayerId);
		const int slot = Tab() == 1 && layer ? int(layer->slot) : Tab() == 0 ? slotFilter : -1;
		switch (slot < 0 ? Slot::Count : Slot(slot)) {
		case Slot::Head:
		case Slot::Face:
		case Slot::Neck: c.focus = PreviewFocus::Head; break;
		case Slot::Torso:
		case Slot::Underlay:
		case Slot::Belt: c.focus = PreviewFocus::Torso; break;
		case Slot::Back: c.focus = PreviewFocus::Body, c.yaw = 2.6f; break;
		case Slot::Hands: c.focus = PreviewFocus::Hands; break;
		case Slot::Legs: c.focus = PreviewFocus::Legs; break;
		case Slot::Feet: c.focus = PreviewFocus::Feet; break;
		default: break;
		}
		break;
	}
	case StudioCategory::Voxels:
		if (const CustomVoxelLayer *l = ActiveVoxelLayer())
			switch (l->grid.anchor) {
			case BodyAnchor::Head: c.focus = PreviewFocus::Head; break;
			case BodyAnchor::Back: c.focus = PreviewFocus::Torso, c.yaw = 2.6f; break;
			case BodyAnchor::LegRight:
			case BodyAnchor::LegLeft: c.focus = PreviewFocus::Legs; break;
			default: c.focus = PreviewFocus::Torso; break;
			}
		c.zoom = 0.8f; // la grille dépasse la partie qu'elle entoure
		break;
	default: break;
	}
	camera = c;
	spin = 0.f;
}

void AvatarStudio::Randomize(uint64_t seed, std::string_view theme) {
	Appearance next = RandomizeAppearance(draft, seed, theme == "random" ? std::string_view{} : theme);
	next.name = draft.name;
	next.baseSkin = draft.baseSkin;
	next.wearSkin = false;
	draft = std::move(next);
	selectedLayerId.clear();
	activeCustomLayer = 0;
	SetStatus(L("ui.avatar.random.done"));
}

void AvatarStudio::SaveLibraryFile(App &app) const {
	Library copy = library;
	copy.active = applied;
	SaveLibrary(LibraryPath(app), copy);
}

CustomVoxelLayer *AvatarStudio::ActiveVoxelLayer() {
	if (draft.customLayers.empty())
		return nullptr;
	activeCustomLayer = std::clamp(activeCustomLayer, 0, int(draft.customLayers.size()) - 1);
	return &draft.customLayers[size_t(activeCustomLayer)];
}

void AvatarStudio::AddVoxelLayer() {
	if (draft.customLayers.size() >= 8)
		return;
	CustomVoxelLayer l;
	l.name = std::format("{} {}", L("ui.avatar.voxel.default_layer"), draft.customLayers.size() + 1);
	l.color = voxelColor;
	l.grid.EnsureSize();
	draft.customLayers.push_back(std::move(l));
	activeCustomLayer = int(draft.customLayers.size()) - 1;
}

bool AvatarStudio::Import(std::optional<Appearance> look) {
	if (!look) {
		SetStatus(L("ui.avatar.share.invalid"));
		return false;
	}
	if (!Validate(*look).errors.empty()) {
		SetStatus(L("ui.avatar.share.invalid_budget"));
		return false;
	}
	const std::string name = draft.name;
	draft = std::move(*look);
	if (draft.name.empty())
		draft.name = name;
	selectedLayerId.clear();
	activeCustomLayer = 0;
	SetStatus(L("ui.avatar.share.imported"));
	return true;
}

std::span<const uint8_t> AvatarStudio::SkinImage::Get(App &app, const std::string &wanted) {
	if (id != wanted || pixels.empty()) {
		id = wanted;
		pixels = app.content.PlayerSkinPixels(id);
	}
	return pixels;
}
std::span<const uint8_t> AvatarStudio::SkinPixels(App &app) { return m_skin.Get(app, draft.baseSkin); }
std::span<const uint8_t> AvatarStudio::AppliedSkin(App &app) { return m_appliedSkin.Get(app, applied.baseSkin); }

// ── Fichiers ─────────────────────────────────────────────────────────────────

void AvatarStudio::RunFile(FileTask task, std::string path) {
	if (!path.empty()) {
		const std::scoped_lock lock(m_pending->mutex);
		m_pending->task = task;
		m_pending->path = std::move(path);
		return;
	}
	const auto done = [pending = m_pending, task](const sdl3::DialogResult &res, int) {
		if (!res.Ok())
			return;
		const std::scoped_lock lock(pending->mutex);
		pending->task = task;
		pending->path = std::string(res.First());
	};
	const auto filter = [](std::string_view key, const char *types) { return sdl3::DialogFilter{String(ui::Tr(key)), String(types)}; };
	switch (task) {
	case FileTask::ImportLook: sdl3::dialog::ShowOpenFile(done, {filter("ui.avatar.file.look", "json;png")}, String(""), false); break;
	case FileTask::ImportVoxels: sdl3::dialog::ShowOpenFile(done, {filter("ui.avatar.file.voxels", "vox;qb;obj;gltf;glb;png")}, String(""), false); break;
	case FileTask::ExportJson: sdl3::dialog::ShowSaveFile(done, {filter("ui.avatar.file.json", "json")}, String("avatar.json")); break;
	case FileTask::ExportPng: sdl3::dialog::ShowSaveFile(done, {filter("ui.avatar.file.png", "png")}, String("avatar.png")); break;
	case FileTask::ExportVoxels: sdl3::dialog::ShowSaveFile(done, {filter("ui.avatar.file.voxels", "vox;qb")}, String("avatar.vox")); break;
	case FileTask::ImportBundle: sdl3::dialog::ShowOpenFile(done, {filter("ui.avatar.file.bundle", "voxavatar;zip;7z")}, String(""), false); break;
	case FileTask::ExportBundle: sdl3::dialog::ShowSaveFile(done, {filter("ui.avatar.file.bundle", "voxavatar;zip")}, String("avatar.voxavatar")); break;
	case FileTask::ImportImage: sdl3::dialog::ShowOpenFile(done, {filter("ui.avatar.file.image", "png;jpg;jpeg;webp;bmp")}, String(""), false); break;
	case FileTask::ImportSound: sdl3::dialog::ShowOpenFile(done, {filter("ui.avatar.file.sound", "wav;ogg")}, String(""), false); break;
	case FileTask::ImportMesh: sdl3::dialog::ShowOpenFile(done, {filter("ui.avatar.file.mesh", "obj")}, String(""), false); break;
	case FileTask::ExportMesh: sdl3::dialog::ShowSaveFile(done, {filter("ui.avatar.file.mesh", "obj")}, String("piece.obj")); break;
	default: break;
	}
}

void AvatarStudio::FinishFile(App &app, FileTask task, const std::string &path) {
	namespace fs = std::filesystem;
	std::string extension = fs::path(path).extension().string();
	std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	const auto withExtension = [&](const char *e) { return extension.empty() ? path + e : path; };
	std::error_code ec;
	switch (task) {
	case FileTask::ImportLook: {
		if (extension == ".png") {
			Import(LoadSharePng(path));
			break;
		}
		std::ifstream in(path, std::ios::binary);
		if (!in || fs::file_size(path, ec) > 24u << 20)
			SetStatus(L("ui.avatar.share.import_failed"));
		else
			Import(FromJsonText(std::string(std::istreambuf_iterator<char>(in), {})));
		break;
	}
	case FileTask::ExportJson: {
		fs::create_directories(fs::path(path).parent_path(), ec);
		std::ofstream out(withExtension(".json"), std::ios::binary);
		out << ToJsonText(draft, true);
		out.close();
		SetStatus(L(out ? "ui.avatar.share.exported" : "ui.avatar.share.export_failed"));
		break;
	}
	case FileTask::ExportPng: {
		fs::create_directories(fs::path(path).parent_path(), ec);
		constexpr int kW = parameters::avatarCamera::kPortraitWidth, kH = parameters::avatarCamera::kPortraitHeight;
		PreviewCamera cam;
		cam.zoom = 0.94f;
		PreviewSettings ps;
		ps.light = light;
		ps.time = animTime;
		ps.expression.expression = draft.face.defaultExpression;
		ps.skin = SkinPixels(app);
		const bool ok = SaveSharePng(withExtension(".png"), RenderAvatar(draft, kW, kH, cam, ps), kW, kH, draft);
		SetStatus(L(ok ? "ui.avatar.share.exported" : "ui.avatar.share.export_failed"));
		break;
	}
	case FileTask::ImportVoxels: {
		if (extension == ".png") { // skin 2D : un calque en relief par partie du corps
			std::vector<CustomVoxelLayer> relief;
			if (const auto img = sdl3::LoadImageRgba(fs::path(path)))
				relief = SkinRelief(NormalizeSkin(img.Value().ToRgba8(), img.Value().GetWidth(), img.Value().GetHeight()), 64, 64, true);
			if (relief.empty()) {
				SetStatus(L("ui.avatar.voxel.error.read"));
				break;
			}
			relief.resize(std::min(relief.size(), size_t(8)));
			draft.customLayers = std::move(relief);
			activeCustomLayer = 0;
			SetStatus(L("ui.avatar.voxel.imported"));
			break;
		}
		if (!ActiveVoxelLayer())
			AddVoxelLayer();
		CustomVoxelLayer &layer = *ActiveVoxelLayer();
		CustomVoxelGrid grid = layer.grid;
		const std::string error = ImportVoxelFile(path, grid, voxelColor, importSize);
		if (error.empty())
			layer.grid = std::move(grid);
		SetStatus(L(error.empty() ? "ui.avatar.voxel.imported" : error));
		break;
	}
	case FileTask::ExportVoxels: {
		const CustomVoxelLayer *layer = ActiveVoxelLayer();
		const std::string error = layer ? ExportVoxelFile(withExtension(".vox"), layer->grid) : "ui.avatar.voxel.error.empty";
		SetStatus(L(error.empty() ? "ui.avatar.voxel.exported" : error));
		break;
	}
	case FileTask::ExportBundle: {
		const std::string error = avatar::ExportBundle(draft, withExtension(".voxavatar"));
		SetStatus(L(error.empty() ? "ui.avatar.share.exported" : error));
		break;
	}
	case FileTask::ImportBundle: {
		(void)SyncFolder(); // l'ancien personnage garde son dossier
		BundleResult r = avatar::ImportBundle(path, m_folders);
		if (!r.look || !Validate(*r.look).errors.empty()) {
			SetStatus(L(r.look ? "ui.avatar.share.invalid_budget" : r.error));
			break;
		}
		draft = std::move(*r.look);
		m_unreadable.clear();
		if (!r.folder.empty())
			m_folder = r.folder, library.folder = m_folder.filename().string();
		m_synced = {.files = HashFiles(PackLook(draft)), .look = ContentHash(draft), .stamp = FolderStamp(m_folder), .ok = true};
		m_lastStamp = m_synced.stamp;
		selectedLayerId.clear();
		activeCustomLayer = 0;
		SetStatus(!r.error.empty() ? L(r.error) : r.skipped.empty() ? ui::TrArg(L("ui.avatar.bundle.extracted"), m_folder.string()) : ui::TrArg(L("ui.avatar.bundle.skipped"), r.skipped.front()));
		break;
	}
	case FileTask::ImportImage: {
		auto image = LoadPieceImage(fs::path(path).stem().string(), ReadBytes(path, 32u << 20));
		if (!image || draft.images.size() >= PieceLimits{}.images) {
			SetStatus(L("ui.avatar.image.import_failed"));
			break;
		}
		if (image->name.empty())
			image->name = "image";
		if (const auto known = std::ranges::find(draft.images, image->name, &PieceImage::name); known != draft.images.end())
			*known = std::move(*image); // même nom : nouvelle version
		else
			draft.images.push_back(std::move(*image));
		SanitizePieces(draft);
		SetStatus(L("ui.avatar.image.imported"));
		break;
	}
	case FileTask::ImportSound: {
		AvatarSound sound;
		sound.name = fs::path(path).stem().string();
		sound.SetData(ReadBytes(path, ClipLimits{}.soundBytes));
		const size_t before = draft.sounds.size();
		if (sound.Valid())
			std::erase_if(draft.sounds, [&](const AvatarSound &s) { return s.name == sound.name; }), draft.sounds.push_back(std::move(sound));
		SanitizeClips(draft);
		SetStatus(L(draft.sounds.size() >= std::max(before, size_t(1)) ? "ui.avatar.sound.imported" : "ui.avatar.sound.import_failed"));
		break;
	}
	case FileTask::ImportMesh: {
		const std::vector<uint8_t> text = ReadBytes(path, BundleLimits{}.fileBytes);
		const PieceLimits most;
		const polymesh::ObjLimits size{.points = most.points, .faces = most.triangles};
		std::vector<std::string> materials;
		auto mesh = polymesh::ReadObj({reinterpret_cast<const char *>(text.data()), text.size()}, &materials, size);
		if (!mesh || mesh->TriangleCount() > most.triangles || (filePiece < 0 && draft.pieces.size() >= most.pieces)) {
			SetStatus(L("ui.avatar.mesh.import_failed"));
			break;
		}
		if (filePiece < 0 || size_t(filePiece) >= draft.pieces.size()) {
			MeshPiece p;
			p.id = FreePieceId(draft, fs::path(path).stem().string());
			p.name = fs::path(path).stem().string();
			// Un modèle venu d'ailleurs a rarement la bonne échelle : le plus grand côté tient dans un mètre.
			const math::FAABB box = mesh->Bounds();
			const FVector3 extent = box.max - box.min;
			if (const float side = std::max({extent.x, extent.y, extent.z}); side > 1.f)
				for (FVector3 &v : mesh->points)
					v = (v - box.Center()) * (1.f / side);
			ShapeFor(p, draft);
			draft.pieces.push_back(std::move(p));
			filePiece = int(draft.pieces.size()) - 1;
		}
		MeshPiece &p = draft.pieces[size_t(filePiece)];
		p.materials.resize(std::clamp(materials.size(), p.materials.size(), most.materials));
		for (polymesh::Face &f : mesh->faces)
			f.material = std::min<uint16_t>(f.material, uint16_t(p.materials.size() - 1));
		p.SetMesh(std::move(*mesh));
		SetStatus(L("ui.avatar.mesh.imported"));
		break;
	}
	case FileTask::ExportMesh: {
		if (filePiece < 0 || size_t(filePiece) >= draft.pieces.size())
			break;
		const MeshPiece &p = draft.pieces[size_t(filePiece)];
		std::ofstream out(withExtension(".obj"), std::ios::binary);
		out << polymesh::WriteObj(p.Mesh(), p.id);
		out.close();
		SetStatus(L(out ? "ui.avatar.share.exported" : "ui.avatar.share.export_failed"));
		break;
	}
	default: break;
	}
	Touch();
}

} // namespace voxelia::avatar
