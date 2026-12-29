// Studio du personnage : état, historique, fichiers et persistance (interface : studio_panels.cpp).
#include "voxelia/avatar/studio.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <core/hash.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/sdl3.hpp>
#include <ui/i18n.hpp>

#include "voxelia/app/app.hpp"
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
	FocusCamera();
}

void AvatarStudio::Open(App &app) {
	draft = applied;
	if (draft.baseSkin.empty())
		draft.baseSkin = !app.settings.playerSkin.empty() ? app.settings.playerSkin : app.content.skins.empty() ? "" : app.content.skins.front().id;
	m_undo.clear(), m_redo.clear(), m_actions.clear();
	m_stable = draft;
	m_stableHash = m_seenHash = AppearanceHash(draft);
	trig = {};
	stroke = {};
	cursor.reset();
	category = StudioCategory::Morphology;
	pose = PreviewPose::Idle;
	skinPickerOpen = gameplayPreview = dragging = false;
	spin = 0.f;
	selectedLayerId.clear(), openColor.clear(), search.clear(), statusMessage.clear();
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
		app.Ui().Notify(statusMessage, app.Ui().Style().danger);
		Select(StudioCategory::Wardrobe, 3);
		return false;
	}
	std::erase_if(draft.customLayers, [](const CustomVoxelLayer &l) { return l.grid.Count() == 0; }); // ouverts, jamais sculptés
	activeCustomLayer = std::clamp(activeCustomLayer, 0, std::max(0, int(draft.customLayers.size()) - 1));
	library.active = draft;
	if (!SaveLibrary(LibraryPath(app), library)) {
		statusMessage = L("ui.avatar.apply.save_failed");
		app.Ui().Notify(statusMessage, app.Ui().Style().danger);
		Touch();
		return false;
	}
	applied = draft;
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
	app.Ui().Notify(statusMessage, app.Ui().Style().success);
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
	if (const ui::Context &keys = app.Ui(); keys.Ctrl() && !app.interface->Typing()) { // dans un champ, le raccourci annule la saisie
		if (keys.KeycodePressed(SDLK_Y) || (keys.Shift() && keys.KeycodePressed(SDLK_Z)))
			Redo();
		else if (keys.KeycodePressed(SDLK_Z))
			Undo();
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
	const uint64_t hash = AppearanceHash(draft);
	const ui::Context &u = app.Ui();
	const bool busy = u.MouseDown(sdl3::MouseButton::Left) || u.MouseDown(sdl3::MouseButton::Right);
	if (!busy && (m_refresh || hash != m_seenHash)) { // libellés, budget, vignettes
		m_seenHash = hash;
		m_refresh = false;
		Touch();
	}
	if (hash != m_stableHash && !busy) {
		m_undo.push_back(std::exchange(m_stable, draft));
		if (m_undo.size() > 60)
			m_undo.erase(m_undo.begin());
		m_redo.clear();
		m_stableHash = hash;
	}
}

void AvatarStudio::Undo() {
	if (m_undo.empty())
		return;
	m_redo.push_back(std::move(draft));
	draft = m_stable = std::move(m_undo.back());
	m_undo.pop_back();
	m_stableHash = AppearanceHash(draft);
}
void AvatarStudio::Redo() {
	if (m_redo.empty())
		return;
	m_undo.push_back(std::move(draft));
	draft = m_stable = std::move(m_redo.back());
	m_redo.pop_back();
	m_stableHash = AppearanceHash(draft);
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
	if (const uint64_t hash = AppearanceHash(draft) ^ (draft.name.empty() ? 1 : 0); hash != m_validationHash) {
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
	case StudioCategory::Face:
		c.focus = PreviewFocus::Head;
		c.yaw = 0.35f;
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
		if (!in || fs::file_size(path, ec) > 4u << 20)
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
		constexpr int kW = 480, kH = 640;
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
	default: break;
	}
	Touch();
}

} // namespace voxelia::avatar
