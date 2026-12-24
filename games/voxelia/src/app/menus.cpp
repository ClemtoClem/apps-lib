// Voxelia — écrans de menu (inspirés de l'interface de Voxelia dans SDL3_Wrapper) :
// panneau latéral sur le monde animé, dialogues à en-tête, sections vertes, lignes de
// paramètres avec bouton « valeur par défaut ».
//
// L'interface est **conservée** (inspirée de Flutter) : `BuildInterface` construit
// l'arborescence à l'initialisation via le **factory builder** (`ui::Column`, `ui::Dialog`,
// `ui::Section`, `ui::Setting*`, `ui::MenuButton`…) et la boucle principale l'affiche
// automatiquement (`WidgetTree::Begin / Render / End`). La fonction de construction est
// ré-évaluée à chaque image (comme le `build` de Flutter), si bien que les listes
// dynamiques (mondes, mods, skins) restent à jour. Les écrans au dessin personnalisé
// (menu principal, aperçus 3D, grilles de cartes) passent par `ui::Custom`.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cwctype>
#include <format>

#include <sdl3/sdl3.hpp>

#include <core/hash.hpp>
#include <core/string.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

using Rect = sdl3::FRect;
using sdl3::Rgba;
namespace icons = ui::icons;

namespace {

constexpr std::string_view kTips[] = {
	"vox.f3.shows.statistics.chunks.database.entity.grid",
	"vox.summon.core.sheep.100000.the.ecs.simulates.a.hundred",
	"vox.chunks.6.queries.the.database.morton.index.without",
	"vox.f10.opens.voxelia.studio.in.a.second.window.edit.and.run",
	"vox.f9.opens.the.servers.window.create.start.and.configure",
	"vox.multiplayer.join.a.server.as.visitor.survival.creative",
	"vox.each.modified.setting.shows.an.arrow.one.click.restores",
	"vox.sql.select.from.events.order.by.tick.desc.limit.5.the",
	"vox.mod.settings.are.declared.in.their.mod.json.and.apply.to",
	"vox.f2.takes.a.screenshot.f5.saves.the.world",
};

sdl3::Texture *SkinTexture(App &app, const SkinDef &skin) {
	if (const auto it = app.skinTextures.find(skin.texture); it != app.skinTextures.end())
		return &it->second;
	const std::optional<fs::path> path = app.content.SkinTexturePath(skin.texture);
	if (!path)
		return nullptr;
	auto t = sdl3::Texture::CreateFromFile(app.Canvas().Renderer(), String(path->string()));
	if (!t)
		return nullptr;
	t.Value().SetScaleMode(sdl3::ScaleMode::NEAREST);
	t.Value().SetBlendMode(sdl3::BlendMode::BLEND);
	auto [ins, _] = app.skinTextures.emplace(skin.texture, std::move(t.Value()));
	return &ins->second;
}

/// Personnage vu de face d'après un skin (gabarit 64×32 ou 64×64, haute définition
/// acceptée) : tête, torse, bras, jambes, puis calques (veste, chapeau). Le
/// personnage (16×32 unités) est centré dans `area` en gardant ses proportions.
void DrawSkinFront(App &app, const SkinDef &skin, const Rect &area) {
	sdl3::Texture *tex = SkinTexture(app, skin);
	if (!tex)
		return;
	sdl3::Canvas &c = app.Canvas();
	const float tw = float(tex->GetWidth()), th = float(tex->GetHeight());
	if (tw <= 0.f || th <= 0.f)
		return;
	const float k = std::min(area.w / 16.f, area.h / 32.f);
	const float ox = std::round(area.x + (area.w - 16.f * k) * 0.5f), oy = std::round(area.y + (area.h - 32.f * k) * 0.5f);
	const float t = tw / 64.f; // facteur des skins haute définition
	const bool tall = th >= tw; // 64×64 : membres gauches et calques distincts
	auto part = [&](float sx, float sy, float sw, float sh, float dx, float dy, bool flip = false) {
		c.ImageRegion(*tex, tw, th, {sx * t, sy * t, sw * t, sh * t}, {ox + dx * k, oy + dy * k, sw * k, sh * k}, flip);
	};
	part(8, 8, 8, 8, 4, 0);	   // tête
	part(20, 20, 8, 12, 4, 8); // torse
	part(44, 20, 4, 12, 0, 8); // bras droit
	part(4, 20, 4, 12, 4, 20); // jambe droite
	if (tall) {
		part(36, 52, 4, 12, 12, 8); // bras gauche
		part(20, 52, 4, 12, 8, 20); // jambe gauche
		part(20, 36, 8, 12, 4, 8);	// veste
		part(44, 36, 4, 12, 0, 8);	// manche droite
		part(52, 52, 4, 12, 12, 8); // manche gauche
		part(4, 36, 4, 12, 4, 20);	// pantalon droit
		part(4, 52, 4, 12, 8, 20);	// pantalon gauche
	} else {
		part(44, 20, 4, 12, 12, 8, true); // membres gauches = miroir des droits
		part(4, 20, 4, 12, 8, 20, true);
	}
	part(40, 8, 8, 8, 4, 0); // chapeau (calque)
}

/// Personnage en 3D d'après un skin : six pavés (tête, torse, bras, jambes) et leurs
/// calques (chapeau, veste, manches, pantalon), texturés selon le gabarit 64×64
/// (ou 64×32, membres gauches en miroir), tournés, projetés en perspective sur le
/// CPU, faces arrière éliminées, triées de l'arrière vers l'avant (algorithme du
/// peintre) et ombrées selon leur orientation. Glisser à la souris fait tourner le
/// modèle (inertie) ; au repos, il pivote lentement.
void DrawSkin3D(App &app, const SkinDef &skin, const Rect &area, float dt, bool interactive) {
	sdl3::Canvas &c = app.Canvas();
	ui::Context &u = app.Ui();
	App::SkinView &v = app.skinView;
	// ── Interaction ──────────────────────────────────────────────────────
	if (interactive) {
		const auto it = u.Interact(u.MakeId("##skin3d"), area);
		if (it.held) {
			if (!v.dragging) {
				v.dragging = true;
				v.lastX = u.MouseX();
				v.lastY = u.MouseY();
			}
			const float dx = u.MouseX() - v.lastX, dy = u.MouseY() - v.lastY;
			v.yaw += dx * 0.012f;
			v.pitch = std::clamp(v.pitch + dy * 0.008f, -0.7f, 0.7f);
			v.velocity = dt > 0 ? std::clamp(dx * 0.012f / dt, -12.f, 12.f) : 0.f;
			v.lastX = u.MouseX();
			v.lastY = u.MouseY();
			v.idle = 0.f;
		} else {
			v.dragging = false;
		}
	}
	if (!v.dragging) {
		v.yaw += v.velocity * dt; // inertie
		v.velocity *= std::exp(-3.5f * dt);
		v.idle += dt;
		if (v.idle > 2.5f && std::fabs(v.velocity) < 0.3f) { // au repos : rotation lente, regard qui revient à l'horizontale
			v.yaw += 0.45f * dt;
			v.pitch += (0.08f - v.pitch) * std::min(1.f, 1.5f * dt);
		}
	}
	sdl3::Texture *tex = SkinTexture(app, skin);
	if (!tex)
		return;
	const float tw = float(tex->GetWidth()), thh = float(tex->GetHeight());
	if (tw <= 0.f || thh <= 0.f)
		return;
	const bool tall = thh >= tw;
	const float vScale = (tw / 64.f) / thh; // texel (gabarit 64) → v normalisé

	// ── Géométrie (unités = pixels du gabarit, Y vers le haut, face avant vers +Z) ──
	struct Face {
		float p[4][3]; // coins : haut-gauche, haut-droit, bas-droit, bas-gauche (sens de la texture)
		float n[3];
		float uv[4]; // u, v, largeur, hauteur (texels du gabarit)
		bool overlay;
	};
	std::vector<Face> faces;
	faces.reserve(72);
	auto box = [&](float x0, float y0, float z0, float w, float h, float d, float tu, float tv, float inflate, bool overlay, bool mirror) {
		const float x1 = x0 + w + inflate, y1 = y0 + h + inflate, z1 = z0 + d + inflate;
		x0 -= inflate;
		y0 -= inflate;
		z0 -= inflate;
		const Face f[6] = {
			{{{x0, y1, z1}, {x1, y1, z1}, {x1, y0, z1}, {x0, y0, z1}}, {0, 0, 1}, {tu + d, tv + d, w, h}, overlay},				// avant
			{{{x1, y1, z0}, {x0, y1, z0}, {x0, y0, z0}, {x1, y0, z0}}, {0, 0, -1}, {tu + 2 * d + w, tv + d, w, h}, overlay},	// arrière
			{{{x0, y1, z0}, {x0, y1, z1}, {x0, y0, z1}, {x0, y0, z0}}, {-1, 0, 0}, {tu, tv + d, d, h}, overlay},				// côté droit
			{{{x1, y1, z1}, {x1, y1, z0}, {x1, y0, z0}, {x1, y0, z1}}, {1, 0, 0}, {tu + d + w, tv + d, d, h}, overlay},		// côté gauche
			{{{x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}}, {0, 1, 0}, {tu + d, tv, w, d}, overlay},				// dessus
			{{{x0, y0, z1}, {x1, y0, z1}, {x1, y0, z0}, {x0, y0, z0}}, {0, -1, 0}, {tu + d + w, tv, w, d}, overlay},			// dessous
		};
		for (Face face : f) {
			if (mirror) { // membre gauche d'un skin 64×32 : membre droit réfléchi en X
				for (auto &pt : face.p)
					pt[0] = -pt[0];
				face.n[0] = -face.n[0];
			}
			faces.push_back(face);
		}
	};
	box(-4, 24, -4, 8, 8, 8, 0, 0, 0, false, false);	// tête
	box(-4, 12, -2, 8, 12, 4, 16, 16, 0, false, false); // torse
	box(-8, 12, -2, 4, 12, 4, 40, 16, 0, false, false); // bras droit
	box(-4, 0, -2, 4, 12, 4, 0, 16, 0, false, false);	// jambe droite
	if (tall) {
		box(4, 12, -2, 4, 12, 4, 32, 48, 0, false, false); // bras gauche
		box(0, 0, -2, 4, 12, 4, 16, 48, 0, false, false);  // jambe gauche
		box(-4, 12, -2, 8, 12, 4, 16, 32, 0.25f, true, false); // veste
		box(-8, 12, -2, 4, 12, 4, 40, 32, 0.25f, true, false); // manche droite
		box(4, 12, -2, 4, 12, 4, 48, 48, 0.25f, true, false);  // manche gauche
		box(-4, 0, -2, 4, 12, 4, 0, 32, 0.25f, true, false);   // pantalon droit
		box(0, 0, -2, 4, 12, 4, 0, 48, 0.25f, true, false);	   // pantalon gauche
	} else {
		box(-8, 12, -2, 4, 12, 4, 40, 16, 0, false, true); // bras gauche (miroir)
		box(-4, 0, -2, 4, 12, 4, 0, 16, 0, false, true);   // jambe gauche (miroir)
	}
	box(-4, 24, -4, 8, 8, 8, 32, 0, 0.5f, true, false); // chapeau

	// ── Transformation : lacet puis tangage autour du centre, perspective douce ──
	const float cy = std::cos(v.yaw), sy = std::sin(v.yaw), cp = std::cos(v.pitch), sp = std::sin(v.pitch);
	auto rotate = [&](const float in[3], float out[3]) {
		const float x = in[0], y = in[1] - 16.f, z = in[2];
		const float x1 = cy * x + sy * z, z1 = -sy * x + cy * z;
		out[0] = x1;
		out[1] = cp * y - sp * z1;
		out[2] = sp * y + cp * z1;
	};
	auto rotateDir = [&](const float in[3], float out[3]) {
		const float x1 = cy * in[0] + sy * in[2], z1 = -sy * in[0] + cy * in[2];
		out[0] = x1;
		out[1] = cp * in[1] - sp * z1;
		out[2] = sp * in[1] + cp * z1;
	};
	constexpr float kCamera = 70.f; // distance de la caméra (unités du gabarit)
	const float scale = std::min(area.h / 38.f, area.w / 26.f);
	const float ox = area.x + area.w * 0.5f, oy = area.y + area.h * 0.5f + scale * 1.5f;

	struct Projected {
		float xy[8];
		float uv[8];
		float depth;
		sdl3::Color tint;
	};
	std::vector<Projected> visible;
	visible.reserve(faces.size());
	const float light[3] = {0.35f, 0.55f, 0.76f};
	for (const Face &f : faces) {
		float n[3], q[4][3];
		rotateDir(f.n, n);
		for (int i = 0; i < 4; ++i)
			rotate(f.p[i], q[i]);
		const float centre[3] = {(q[0][0] + q[2][0]) * 0.5f, (q[0][1] + q[2][1]) * 0.5f, (q[0][2] + q[2][2]) * 0.5f};
		const float toCam[3] = {-centre[0], -centre[1], kCamera - centre[2]};
		if (n[0] * toCam[0] + n[1] * toCam[1] + n[2] * toCam[2] <= 0.f)
			continue; // face tournée vers l'arrière
		Projected pr{};
		for (int i = 0; i < 4; ++i) {
			const float persp = kCamera / (kCamera - q[i][2]);
			pr.xy[2 * i] = ox + q[i][0] * persp * scale;
			pr.xy[2 * i + 1] = oy - q[i][1] * persp * scale;
		}
		constexpr float e = 0.02f; // évite de déborder sur les texels voisins
		const float u0 = (f.uv[0] + e) / 64.f, u1 = (f.uv[0] + f.uv[2] - e) / 64.f;
		const float v0 = (f.uv[1] + e) * vScale, v1 = (f.uv[1] + f.uv[3] - e) * vScale;
		const float uvs[8] = {u0, v0, u1, v0, u1, v1, u0, v1};
		std::copy(uvs, uvs + 8, pr.uv);
		pr.depth = centre[2] + (f.overlay ? 0.01f : 0.f);
		const float lambert = std::max(0.f, n[0] * light[0] + n[1] * light[1] + n[2] * light[2]);
		const auto shade = static_cast<uint8_t>(std::clamp(255.f * (0.55f + 0.45f * lambert), 0.f, 255.f));
		pr.tint = Rgba(shade, shade, shade);
		visible.push_back(pr);
	}
	std::ranges::sort(visible, {}, &Projected::depth);

	// Ombre au sol puis faces, de la plus lointaine à la plus proche.
	const float shadowW = 12.f * scale, shadowY = oy + 16.f * scale;
	c.FillRoundRect({ox - shadowW * 0.5f, shadowY - 1.5f * scale, shadowW, 3.f * scale}, 1.5f * scale, Rgba(0, 0, 0, 50));
	c.FillRoundRect({ox - shadowW * 0.35f, shadowY - 1.f * scale, shadowW * 0.7f, 2.f * scale}, 1.f * scale, Rgba(0, 0, 0, 40));
	for (const Projected &pr : visible)
		c.TexturedQuad(*tex, pr.xy, pr.uv, pr.tint);
}

// ══════════════════════════════════════════════════════════════════════════
// Écrans du jeu en interface retenue (factory builder) : menu principal, skins, console,
// barre d'état. L'arbre n'est reconstruit que lorsque ce qu'il affiche change (`ScreenKey`) ;
// entre-temps, seule la présentation tourne — plus de relecture du disque à chaque image.
// ══════════════════════════════════════════════════════════════════════════

/// Hachage FNV-1a incrémental : clé de reconstruction de l'interface.
struct Signature {
	uint64_t value = 1469598103934665603ull;
	template <typename T> Signature &Add(const T &v) {
		value = (value ^ uint64_t(std::hash<T>{}(v))) * 1099511628211ull;
		return *this;
	}
};

[[nodiscard]] char32_t Ico(icons::MaterialIcons i) { return icons::Codepoint(i); }

/// Carte translucide des menus (musique, joueur, astuce) : icône, titre, contenu, action.
ui::WidgetBuilder MenuCard(char32_t icon, sdl3::Color iconColor, std::string_view title, ui::WidgetBuilder body, ui::WidgetBuilder action = ui::Box()) {
	return ui::Row().Class("menu-card").Gap(12).AlignItems(ui::Align::Center).Children({
		ui::ImageView(icon).Width(26.f).Height(26.f).Color(iconColor),
		ui::Column().Gap(2).Grow().Children({ui::Label(title).Bold(), std::move(body)}),
		std::move(action),
	});
}

ui::WidgetBuilder BuildMainMenu(App &app) {
	const ui::Theme &th = app.Ui().Style();
	sdl3::Canvas &c = app.Canvas();
	const float panelW = std::min(460.f, c.Width() * 0.42f);
	// ── Panneau latéral : titre, actions ──
	ui::WidgetBuilder actions = ui::Column().Gap(6);
	const auto &worlds = app.menuWorlds;
	const auto last = std::ranges::find(worlds, app.settings.lastWorld, &std::pair<std::string, WorldSettings>::first);
	if (last != worlds.end()) {
		const WorldSettings &ws = last->second;
		const std::string folder = last->first;
		actions.Child(ui::MenuButton(ui::Tr("vox.play"),
									 std::format("« {} » — {}, {}", ws.name, ui::Tr(kGameModes[std::clamp(ws.gameMode, 0, 1)]),
												 ws.lastPlayed.empty() ? std::string(ui::Tr("vox.never.played")) : ws.lastPlayed),
									 Ico(icons::MaterialIcons::PLAY_ARROW))
						  .Class("primary")
						  .OnClick([&app, folder] { app.StartGame(folder, std::nullopt); }));
	} else {
		actions.Child(ui::MenuButton(ui::Tr("vox.play"), ui::Tr("vox.create.a.first.world"), Ico(icons::MaterialIcons::PLAY_ARROW)).Class("primary").OnClick([&app] {
			app.newWorld = WorldSettings{};
			app.newWorld.seed = core::Mix64(sdl3::GetTicksMS()) % 1000000000;
			app.newSeedText = std::to_string(app.newWorld.seed);
			app.screen = Screen::NewWorld;
		}));
	}
	size_t enabled = 0;
	for (const auto &m : app.content.mods.Mods())
		enabled += !app.settings.disabledMods.contains(m.id);
	actions.Children({
		ui::MenuButton(ui::Tr("vox.new.world"), ui::Tr("vox.choose.the.mode.generation.and.creatures"), Ico(icons::MaterialIcons::ADD)).OnClick([&app] {
			app.newWorld = WorldSettings{};
			app.newWorld.seed = core::Mix64(sdl3::GetTicksMS() * 7919) % 1000000000;
			app.newSeedText = std::to_string(app.newWorld.seed);
			app.screen = Screen::NewWorld;
		}),
		ui::MenuButton(ui::Tr("vox.worlds"), ui::TrF("vox.saved.world.s", worlds.size()), Ico(icons::MaterialIcons::PUBLIC)).OnClick([&app] { app.screen = Screen::Worlds; }),
		ui::MenuButton(ui::Tr("vox.multiplayer"), ui::Tr("vox.join.a.server.on.the.network"), Ico(icons::MaterialIcons::LAN)).OnClick([&app] { app.screen = Screen::Multiplayer; }),
		ui::MenuButton(ui::Tr("vox.mods"), ui::TrF("vox.installed.enabled.settings", app.content.mods.Mods().size(), enabled), Ico(icons::MaterialIcons::EXTENSION))
			.OnClick([&app] { app.screen = Screen::Mods; }),
		ui::MenuButton(ui::Tr("vox.servers"), ui::Tr("vox.manage.local.servers.f9"), Ico(icons::MaterialIcons::DNS)).OnClick([&app] { app.OpenServers(); }),
		ui::MenuButton(ui::Tr("vox.settings"), ui::Tr("vox.graphics.controls.audio.interface"), Ico(icons::MaterialIcons::SETTINGS)).OnClick([&app] {
			app.draft = app.settings;
			app.settingsReturn = Screen::Main;
			app.screen = Screen::Settings;
		}),
		ui::MenuButton(ui::Tr("vox.player.skin"), ui::Tr("vox.choose.your.appearance"), Ico(icons::MaterialIcons::PERSON)).OnClick([&app] {
			app.selectedSkin = app.settings.playerSkin;
			app.skinQuery.clear();
			app.skinPage = 0;
			app.skinReturn = Screen::Main;
			app.screen = Screen::Skins;
		}),
		ui::MenuButton(ui::Tr("vox.open.the.studio"), ui::Tr("vox.mod.ide.in.another.window.f10"), Ico(icons::MaterialIcons::VIEW_IN_AR)).OnClick([&app] { app.OpenStudio(); }),
	});
	ui::WidgetBuilder side = ui::Column().Class("menu-side").Width(panelW).Gap(10).Children({
		ui::Label("VOXELIA").Class("menu-title"),
		ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({ui::Box().Width(26.f).Height(4.f).Background(th.accent), ui::Label(ui::Tr("vox.build.explore.survive")).Class("menu-subtitle")}),
		ui::Box().Height(20.f),
		// Les actions défilent si la fenêtre est petite ; « Quitter » reste toujours visible.
		ui::Scroll().Grow().Child(std::move(actions)),
		ui::Button(ui::Tr("vox.quit.game")).OnClick([&app] { app.RequestQuit(); }),
		ui::Label(ui::TrF("vox.voxelia.ecs.voxel.engine.block.s", kVersion, app.content.blocks.Count(), app.Device().Driver() ? app.Device().Driver() : "SDL_GPU"))
			.FontSize(12.f).Opacity(0.6f).Ellipsis(),
	});

	// ── Zone de droite : musique, personnage 3D, joueur, astuce ──
	ui::WidgetBuilder right = ui::Column().Gap(12).Grow().Padding(20);
	if (app.audio.Ready()) {
		const std::string track = app.audio.CurrentTrack();
		right.Child(ui::Row().Children({
			ui::Spacer(),
			MenuCard(Ico(icons::MaterialIcons::MUSIC_NOTE), th.accent, ui::Tr("vox.music"), ui::Label(track.empty() ? std::string(ui::Tr("vox.silence")) : track).FontSize(12.f).Opacity(0.7f).Ellipsis(),
					 ui::ToolButton(Ico(icons::MaterialIcons::SKIP_NEXT)).Tooltip(std::string(ui::Tr("vox.next.track"))).OnClick([&app] { app.audio.Next(); }))
				.Width(290.f),
		}));
	}
	const SkinDef *skin = app.content.FindSkin(app.settings.playerSkin);
	if (!skin && !app.content.skins.empty())
		skin = &app.content.skins.front();
	const float colW = std::min(300.f, c.Width() - panelW - 80.f);
	if (skin && colW > 180.f) {
		const std::string skinId = skin->id;
		right.Child(ui::Row().Grow().Children({
			ui::Spacer(),
			ui::Column().Width(colW).Gap(10).Children({
				// Personnage en 3D, glisser pour le faire tourner (dessin et saisie immédiats).
				ui::Custom([&app, skinId](ui::Context &u) {
					if (const SkinDef *s = app.content.FindSkin(skinId))
						DrawSkin3D(app, *s, u.Remaining(), u.Dt(), true);
				}).Grow().Tooltip(std::string(ui::Tr("vox.drag.to.rotate.the.character"))),
				MenuCard(Ico(icons::MaterialIcons::PERSON), th.accent, ui::Tr("vox.player"), ui::Label(skinId.substr(skinId.find(':') + 1)).FontSize(12.f).Opacity(0.7f).Ellipsis(),
						 ui::Button(ui::Tr("vox.change")).OnClick([&app] {
							 app.selectedSkin = app.settings.playerSkin;
							 app.skinQuery.clear();
							 app.skinPage = 0;
							 app.skinReturn = Screen::Main;
							 app.screen = Screen::Skins;
						 })),
			}),
		}));
	} else {
		right.Child(ui::Spacer());
	}
	if (app.settings.showTips && c.Width() - panelW > 300.f) // texte enroulé : en colonne (hauteur selon la largeur)
		right.Child(ui::Row().Children({
			ui::Spacer(),
			ui::Column().Class("menu-card").Gap(6).Width(std::min(420.f, c.Width() - panelW - 60.f)).Children({
				ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
					ui::ImageView(Ico(icons::MaterialIcons::LIGHTBULB)).Width(22.f).Height(22.f).Color(th.warning),
					ui::Label(ui::Tr("vox.tip")).Bold().Color(th.warning),
				}),
				ui::Label(ui::Tr(kTips[app.tipIndex % std::size(kTips)])).WordWrap().FontSize(13.f),
			}),
		}));
	return ui::Row().Grow().Children({std::move(side), std::move(right)});
}

ui::WidgetBuilder BuildSkinScreen(App &app) {
	const ui::Theme &th = app.Ui().Style();
	const SkinDef *selected = app.content.FindSkin(app.selectedSkin);
	if (!selected && !app.content.skins.empty()) {
		app.selectedSkin = app.content.skins.front().id;
		selected = &app.content.skins.front();
	}
	std::vector<const SkinDef *> shown;
	const std::string q = String(app.skinQuery).ToLower();
	for (const SkinDef &sk : app.content.skins)
		if (q.empty() || String(sk.name).ToLower().find(q) != std::string::npos || String(sk.id).ToLower().find(q) != std::string::npos)
			shown.push_back(&sk);
	// Autant de rangées que la fenêtre en contient (fenêtre, titre, recherche et marges déduits).
	constexpr int kCols = 10;
	constexpr float kCellH = 112.f, kGap = 8.f;
	const int kRows = std::clamp(int((std::min(680.f, app.Canvas().Height() - 60.f) - 150.f + kGap) / (kCellH + kGap)), 1, 8), kPerPage = kCols * kRows;
	const int pages = std::max(1, int((shown.size() + size_t(kPerPage) - 1) / size_t(kPerPage)));
	app.skinPage = std::clamp(app.skinPage, 0, pages - 1);

	// ── Aperçu (gauche) ──
	ui::WidgetBuilder preview = ui::Column().Class("card").Gap(10).Padding(16).Width(290.f);
	if (selected) {
		const std::string id = selected->id, label = id.substr(id.find(':') + 1);
		preview.Child(ui::Custom([&app, id](ui::Context &u) {
			if (const SkinDef *s = app.content.FindSkin(id))
				DrawSkin3D(app, *s, u.Remaining(), u.Dt(), true);
		}).Grow());
		preview.Child(ui::Label(label).Bold().TextAlign(ui::TextAlign::Center).Ellipsis());
		if (app.settings.playerSkin == id)
			preview.Child(ui::Badge(ui::Tr("vox.current.skin"), th.success).AlignSelf(ui::Align::Center));
		else
			preview.Child(ui::PrimaryButton(ui::Tr("vox.use.this.skin")).OnClick([&app, id, label] {
				app.settings.playerSkin = id;
				app.settings.Save(app.settingsFile);
				if (app.game)
					app.game->SetPlayerSkin(id);
				app.Ui().Notify(ui::TrArg("vox.skin.applied", label), app.Ui().Style().success);
				app.screen = app.skinReturn;
			}));
	}
	// ── Recherche, pagination, grille (droite) ──
	ui::WidgetBuilder grid = ui::Box().Display(ui::Display::Grid).GridColumns(kCols).Gap(kGap).Grow().OnWheelY([&app, pages](float dy) {
		app.skinPage = std::clamp(app.skinPage - (dy > 0 ? 1 : -1), 0, pages - 1);
	});
	for (int i = 0; i < kPerPage; ++i) {
		const size_t idx = size_t(app.skinPage) * size_t(kPerPage) + size_t(i);
		if (idx >= shown.size())
			break;
		const std::string id = shown[idx]->id;
		grid.Child(ui::Custom([&app, id](sdl3::Canvas &, const sdl3::FRect &r) {
			if (const SkinDef *s = app.content.FindSkin(id))
				DrawSkinFront(app, *s, r);
		}).Class(id == app.selectedSkin ? "skin-cell selected" : "skin-cell").Height(kCellH).Tooltip(id).OnButtonLeft([&app, id] { app.selectedSkin = id; }));
	}
	ui::WidgetBuilder right = ui::Column().Gap(12).Grow().Children({
		ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
			ui::ImageView(Ico(icons::MaterialIcons::SEARCH)).Width(22.f).Height(22.f).Opacity(0.7f),
			ui::LineEdit().Id("skins.search").Bind(app.skinQuery).Placeholder(std::string(ui::Tr("vox.number.or.name.prince.rogue"))).AutoFocus().Grow().OnEdited([&app] { app.skinPage = 0; }),
			ui::ToolButton(Ico(icons::MaterialIcons::ARROW_BACK)).Tooltip(std::string(ui::Tr("vox.previous.page"))).Disabled(app.skinPage == 0).OnClick([&app] { --app.skinPage; }),
			ui::Label(ui::TrF("vox.page", app.skinPage + 1, pages)).Width(110.f).TextAlign(ui::TextAlign::Center),
			ui::ToolButton(Ico(icons::MaterialIcons::ARROW_FORWARD)).Tooltip(std::string(ui::Tr("vox.next.page"))).Disabled(app.skinPage + 1 >= pages).OnClick([&app] { ++app.skinPage; }),
		}),
	});
	if (shown.empty())
		right.Child(ui::EmptyState(Ico(icons::MaterialIcons::SEARCH), ui::Tr("vox.no.skin.matches.the.search")).Grow());
	else
		right.Child(std::move(grid));
	return ui::Modal().Title(std::string(ui::Tr("vox.player.skin"))).Width(1180).Height(680).OnClose([&app] { app.screen = app.skinReturn; }).Child(ui::Column().Gap(12).Children({
		ui::Label(ui::TrF("vox.skins.available.mod.textures.skins", app.content.skins.size())).Class("muted").FontSize(13.f),
		ui::Row().Gap(20).Grow().Children({std::move(preview), std::move(right)}),
	}));
}

ui::WidgetBuilder BuildConsole(App &app) {
	sdl3::Canvas &c = app.Canvas();
	return ui::Column().Grow().Children({
		ui::Spacer(),
		ui::Custom([&app](ui::Context &u) {
			if (app.game && !app.terminal.Draw(u, u.Remaining(), *app.game, u.Dt())) {
				app.consoleOpen = false;
				app.CaptureMouse(true);
			}
		}).Width(std::min(1180.f, c.Width() - 24.f)).Height(std::clamp(c.Height() * 0.56f, 220.f, 620.f)),
		ui::Box().Height(84.f), // au-dessus de la barre d'outils du jeu
	}).Padding(12);
}

ui::WidgetBuilder BuildStatusBar(App &app) {
	std::string text = ui::TrF("vox.main.menu.voxelia.f10.voxelia.studio.mod.s.sdl3", kVersion, app.content.mods.Mods().size());
	if ((app.screen == Screen::Paused || app.screen == Screen::Features) && app.game)
		text = ui::TrF("vox.pause.f10.voxelia.studio", app.game->WorldInfo().name);
	const std::string track = app.audio.CurrentTrack();
	return ui::Row().Class("statusbar").Height(26.f).AlignItems(ui::Align::Center).Gap(12).Children({
		ui::Label(text).FontSize(13.f).Opacity(0.7f).Ellipsis().Grow(),
		ui::Label(track.empty() ? std::string() : std::format("♪ {}", track)).FontSize(13.f).Opacity(0.7f),
	});
}

/// Ce qu'affiche l'interface : tant que cette clé ne change pas, l'arbre est conservé.
uint64_t ScreenKey(App &app) {
	Signature k;
	k.Add(int(app.screen)).Add(app.consoleOpen).Add(ui::I18n().Version()).Add(app.Canvas().Width()).Add(app.Canvas().Height());
	k.Add(app.audio.CurrentTrack()).Add(app.content.mods.Mods().size()).Add(app.settings.disabledMods.size()).Add(app.settings.playerSkin);
	if (app.screen == Screen::Main)
		k.Add(app.tipIndex).Add(app.settings.showTips).Add(app.settings.lastWorld).Add(app.menuWorlds.size()).Add(app.content.skins.size());
	if (app.screen == Screen::Skins)
		k.Add(app.skinQuery).Add(app.skinPage).Add(app.selectedSkin);
	return k.value;
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════
// Construction de l'interface (factory builder)
// ══════════════════════════════════════════════════════════════════════════
void BuildInterface(App &app) {
	app.interface = std::make_unique<ui::Ui>(app.Canvas(), app.Events());
	app.interface->SetImmediateContext(&app.Ui());
	style::Apply(*app.interface, app.Ui().Style()); // style unique de Voxelia (ui_style.hpp)
	UpdateInterface(app, 0.f);
}

void UpdateInterface(App &app, float dt) {
	// Liste des mondes : relue en entrant dans le menu puis toutes les 3 s (plus à chaque image).
	const uint64_t now = sdl3::GetTicksMS();
	if (app.screen == Screen::Main && (app.menuWorldsScreen != Screen::Main || now >= app.menuWorldsAt)) {
		app.menuWorlds = app.ListWorlds();
		app.menuWorldsAt = now + 3000;
	}
	app.menuWorldsScreen = app.screen;
	// Astuce tournante.
	if (app.screen == Screen::Main && app.settings.showTips && (app.tipTimer += dt) > 9.f) {
		app.tipTimer = 0;
		app.tipIndex = (app.tipIndex + 1) % std::size(kTips);
	}
	app.interface->Rebuild(ScreenKey(app), [&app] {
		ui::WidgetBuilder body = ui::Box().Grow();
		switch (app.screen) {
		case Screen::Main: body = BuildMainMenu(app); break;
		case Screen::Skins: body = BuildSkinScreen(app); break;
		case Screen::Playing:
			if (app.consoleOpen && app.game)
				body = BuildConsole(app);
			break;
		default: break; // écrans de formulaire : `formsUi`
		}
		ui::WidgetBuilder root = ui::Column().Grow().Children({std::move(body).Grow()});
		if (app.screen != Screen::Playing)
			root.Child(BuildStatusBar(app));
		return root;
	});
}

void DrawConsole(App &app) { UpdateInterface(app, 0.f); } // console : partie de l'interface retenue

} // namespace voxelia
