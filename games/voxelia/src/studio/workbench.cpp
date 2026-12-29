// Voxelia Studio — services partagés par les panneaux (workbench.hpp).
#include "voxelia/studio/workbench.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <ui/i18n.hpp>

#include "voxelia/plugins/plugin_toolchain.hpp"
#include "voxelia/studio/avatar_workshop.hpp"
#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/worldgen_workshop.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace {

/// Relève les fichiers de `path` ; faux si rien n'y est modifiable.
bool ReadFolder(const fs::path &path, const std::string &shown, ui::TreeItem &out, Workbench::FileIndex &index, const std::stop_token &stop) {
	std::error_code ec;
	std::vector<fs::path> folders, files;
	for (const auto &e : fs::directory_iterator(path, fs::directory_options::skip_permission_denied, ec))
		if (e.is_directory(ec))
			folders.push_back(e.path());
		else if (IsCodeFile(e.path()) || e.path().extension() == ".png")
			files.push_back(e.path());
	std::ranges::sort(folders);
	std::ranges::sort(files);
	for (const fs::path &d : folders) {
		if (stop.stop_requested())
			return false;
		ui::TreeItem child{.id = d.string(), .label = d.filename().string(), .iconColor = sdl3::Color{0, 0, 0, 0}, .isDir = true, .children = {}};
		if (ReadFolder(d, shown + "/" + child.label, child, index, stop))
			out.children.push_back(std::move(child));
	}
	for (const fs::path &f : files) {
		ui::TreeItem leaf{.id = f.string(), .label = f.filename().string(), .iconColor = sdl3::Color{0, 0, 0, 0}, .children = {}};
		leaf.icon = Ico(f.extension() == ".png" ? MI::IMAGE : f.extension() == ".json" ? MI::DATA_OBJECT : LanguageOf(f) == Language::Cpp ? MI::CODE : MI::DESCRIPTION);
		index.files.emplace_back(shown + "/" + leaf.label, f);
		out.children.push_back(std::move(leaf));
	}
	return !out.children.empty();
}

} // namespace

Workbench::Workbench(App &application, sdl3::Window &win, sdl3::Renderer &ren, ui::Context &immediate)
	: app(application), window(win), renderer(ren), context(immediate), models(std::make_unique<ModelWorkshop>(application)),
	  worldgen(std::make_unique<WorldgenWorkshop>(application)), avatar(std::make_unique<AvatarWorkshop>(application, immediate)), m_status(i18n::Msg("studio.status.ready")) {}
Workbench::~Workbench() { worker.WaitIdle(); }

void Workbench::Update() {
	ui::Signature stamp;
	for (const voxel::PluginInfo &p : app.content.plugins.Plugins())
		stamp.Add(p.id).Add(p.directory.string());
	if (m_filesStale || stamp.value != m_pluginsStamp) {
		m_filesStale = false;
		m_pluginsStamp = stamp.value;
		std::vector<std::pair<std::string, fs::path>> plugins;
		for (const voxel::PluginInfo &p : app.content.plugins.Plugins())
			plugins.emplace_back(p.id, p.directory);
		m_files.Request(jobs::ThreadPool::Global(), [plugins = std::move(plugins)](std::stop_token stop) {
			FileIndex index;
			for (const auto &[id, dir] : plugins) {
				ui::TreeItem root{.id = dir.string(), .label = id, .icon = Ico(MI::EXTENSION), .iconColor = sdl3::Color{0, 0, 0, 0}, .isDir = true, .children = {}};
				(void)ReadFolder(dir, id, root, index, stop);
				index.tree.push_back(std::move(root)); // même vide : on peut y créer des fichiers
			}
			return index;
		});
	}
	if (m_files.Poll())
		++m_filesVersion;
}

void Workbench::FrameEntity(ecs::Entity e, bool resetOrbit) {
	Game *g = World();
	const auto *t = g && g->Ecs().IsAlive(e) ? g->Ecs().Get<voxel::Transform>(e) : nullptr;
	if (!t)
		return;
	const auto *k = g->Ecs().Get<voxel::Kind>(e);
	const EntityCamera cam = k ? g->GetContent().EntityCameraOf(k->id) : EntityCamera{};
	viewport.SetTarget(t->position + cam.offset + math::FVector3{0.f, cam.height * 0.5f, 0.f});
	viewport.SetDistance(cam.distance);
	viewport.SetFov(cam.fov * math::DEG2RAD);
	if (resetOrbit)
		viewport.SetOrbit(0.6f, -0.35f);
}

void Workbench::SetBrushBlock(std::string_view name) {
	brush.block = app.content.blocks.Find(name);
	brush.name = std::string(name);
	brush.pick = false;
	SetStatus(i18n::Msg("studio.edit.brush", brush.name));
}

std::string Workbench::PluginOf(const fs::path &path) const {
	for (const voxel::PluginInfo &p : app.content.plugins.Plugins())
		if (const fs::path rel = path.lexically_normal().lexically_relative(p.directory.lexically_normal()); !rel.empty() && *rel.begin() != "..")
			return p.id;
	return {};
}

std::optional<fs::path> Workbench::ResolveFile(std::string_view cited) const {
	const fs::path rel(cited);
	std::error_code ec;
	for (const fs::path &base : {fs::path(), app.opt.plugins, FindProjectRoot(app.opt.plugins)}) // sortie du compilateur : relative au projet
		if (fs::is_regular_file(base / rel, ec))
			return base / rel;
	for (const voxel::PluginInfo &p : app.content.plugins.Plugins()) {
		if (fs::exists(p.directory / rel, ec))
			return p.directory / rel;
		for (const fs::path &source : p.sources)
			if (source.generic_string().ends_with(cited))
				return source;
	}
	return std::nullopt;
}

sdl3::Texture *Workbench::TexturePreview(const std::string &name) {
	if (const auto it = m_textures.find(name); it != m_textures.end())
		return &it->second;
	const uint16_t *layer = app.content.layerOf.Find(name);
	if (!layer)
		return nullptr;
	auto made = sdl3::Texture::Create(renderer, voxel::kTextureSize, voxel::kTextureSize, sdl3::PixelFormat::RGBA32);
	if (!made)
		return nullptr;
	made.Value().SetScaleMode(sdl3::ScaleMode::NEAREST);
	made.Value().Update(app.content.textureLayers.data() + size_t(*layer) * voxel::kTextureSize * voxel::kTextureSize * 4, voxel::kTextureSize * 4);
	return &m_textures.emplace(name, std::move(made.Value())).first->second;
}

sdl3::Color Workbench::BlockColor(std::string_view name) {
	if (const auto it = m_colors.find(name); it != m_colors.end())
		return it->second;
	sdl3::Color out = sdl3::Rgba(150, 110, 190);
	if (const voxel::BlockId id = app.content.blocks.Find(name); id != voxel::kAir) {
		constexpr size_t kBytes = size_t(voxel::kTextureSize) * voxel::kTextureSize * 4;
		const size_t at = size_t(app.content.blocks.Get(id).layers[size_t(voxel::Face::PosY)]) * kBytes;
		if (at + kBytes <= app.content.textureLayers.size()) {
			float sum[4] = {}; // couleurs pondérées par l'opacité
			for (size_t p = at; p < at + kBytes; p += 4) {
				const float a = float(app.content.textureLayers[p + 3]);
				for (size_t k = 0; k < 3; ++k)
					sum[k] += float(app.content.textureLayers[p + k]) * a;
				sum[3] += a;
			}
			if (sum[3] > 0)
				out = sdl3::Rgba(uint8_t(sum[0] / sum[3]), uint8_t(sum[1] / sum[3]), uint8_t(sum[2] / sum[3]));
		}
	}
	m_colors.emplace(name, out);
	return out;
}

void Workbench::ForgetTextures() {
	m_textures.clear();
	m_colors.clear();
}

void Workbench::SetProblems(std::string_view source, std::vector<Problem> problems) {
	const size_t before = std::erase_if(m_problems, [&](const Problem &p) { return p.source == source; });
	if (before == 0 && problems.empty())
		return;
	std::ranges::move(problems, std::back_inserter(m_problems));
	std::ranges::stable_sort(m_problems, {}, &Problem::warning); // erreurs d'abord
	++m_problemsVersion;
}

Panel::Panel(Workbench &b, Info info) : bench(b), m_info(std::move(info)), m_ui(style::MakeToolUi(b.context, b.window.GetId())) {
	m_ui->SetClaimsKeyboard(true); // taper dans un champ ne déclenche pas les raccourcis des vues
}

PanelList CreatePanels(Workbench &bench) {
	PanelList out;
	for (const auto add : {AddFilePanels, AddCodePanels, AddOutputPanels, AddWorldPanels, AddInspectPanels, AddWorkshopPanels, AddDataPanels, AddTextPanels, AddPluginPanels, AddAvatarPanels})
		add(bench, out);
	return out;
}

} // namespace voxelia::studio
