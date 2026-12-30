// Voxelia — écrans de formulaire en interface **retenue** (factory builder) : Paramètres,
// Créer un nouveau monde, Paramètres du monde.
//
// Motif à généraliser : le contenu est décrit par des builders (`ui::SettingRow`,
// `ui::Slider`, `ui::Switch`, `ui::ComboBox`, `ui::Heading`, `ui::Modal`), le style général
// vient d'un CSS statique (`ui_style.hpp`, `ui::StyleSheet::Parse`) et les textes sont
// traduits par leur `Id` (`ui::I18n` → `ui::Ui::SetTranslator`).
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <functional>
#include <span>
#include <utility>

#include <i18n/i18n.hpp>
#include <ui/i18n.hpp>
#include <ui/icons.hpp>
#include <ui/retained.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/ui/plugins.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

namespace {

constexpr ui::icons::MaterialIcons kCategoryIcons[] = {ui::icons::MaterialIcons::MONITOR, ui::icons::MaterialIcons::SPORTS_ESPORTS,
													   ui::icons::MaterialIcons::VOLUME_UP, ui::icons::MaterialIcons::DASHBOARD,
													   ui::icons::MaterialIcons::SPEED};
constexpr float kControlW = 260.f; ///< largeur commune des contrôles (colonne alignée à droite)
constexpr float kResetW = 32.f;	   ///< bouton « valeur par défaut »

[[nodiscard]] char32_t Icon(ui::icons::MaterialIcons i) { return ui::icons::Codepoint(i); }

// Un widget sans texte ici le reçoit du catalogue par son `Id` : clé `id` (titre), `id.placeholder`
// (description, absente : aucune).

/// Groupe de réglages : en-tête de section (icône, titre en capitales, filet) puis carte des lignes.
ui::WidgetBuilder Group(const char *id, ui::icons::MaterialIcons icon, std::initializer_list<ui::WidgetBuilder> rows) {
	return ui::Column().Gap(6).Children({ui::Section("", Icon(icon)).Id(id), ui::Column().Class("card").Gap(0).Children(rows)});
}

/// Variante pour un contenu construit dynamiquement (`card` : colonne d'éléments) ; `title` : texte d'un plugin.
ui::WidgetBuilder GroupCard(std::string id, ui::icons::MaterialIcons icon, ui::WidgetBuilder card, std::string_view title = {}) {
	return ui::Column().Gap(6).Children({ui::Section(title, Icon(icon)).Id(std::move(id)), std::move(card).Class("card")});
}

ui::WidgetBuilder SettingLine(std::string id, ui::WidgetBuilder control) { return ui::SettingRow("").Id(std::move(id)).Child(std::move(control)); }

/// Suivi d'un réglage affiché : la flèche se grise à la valeur par défaut, le curseur d'un entier suit son champ.
struct TrackedSetting {
	std::string id;
	std::function<bool()> isDefault;
	std::function<float()> value; // vide : le widget est lié à son champ
};
std::vector<TrackedSetting> g_tracked; ///< réglages de l'écran construit

/// Contrôle d'un paramètre, suivi du bouton qui lui rend sa valeur par défaut (grisé quand il l'a déjà).
ui::WidgetBuilder WithReset(std::string id, ui::WidgetBuilder control, std::function<bool()> isDefault, std::function<void()> reset, std::function<float()> value = {}) {
	g_tracked.push_back({id, std::move(isDefault), std::move(value)});
	return ui::Row().Gap(8).AlignItems(ui::Align::Center).Justify(ui::Justify::End).Children({std::move(control), ui::ToolButton(Icon(ui::icons::MaterialIcons::RESTART_ALT))
		.Id(id + ".reset").Width(kResetW).Height(kResetW).FontSize(20).Tooltip(std::string(ui::Tr("ui.plugins.setting_reset"))).OnClick(std::move(reset))});
}

/// Contrôle sans valeur par défaut, aligné sur ceux qui portent la flèche.
ui::WidgetBuilder WithoutReset(ui::WidgetBuilder control) {
	return ui::Row().Gap(8).AlignItems(ui::Align::Center).Justify(ui::Justify::End).Children({std::move(control), ui::Box().Width(kResetW)});
}

/// Ligne d'un réglage borné : curseur aux bornes et au pas de `p`. Le `Slider` retenu lie un `float` ; pour un
/// entier, `OnChange` arrondit et `SyncFormScreens` relit la valeur. `applied` : effet immédiat (aperçu).
template <typename T>
ui::WidgetBuilder NumberSetting(const char *id, T &field, const math::Parameter<T> &p, std::string_view suffix = {}, std::function<void()> applied = {}) {
	ui::WidgetBuilder slider = ui::Slider(p.Float()).Id(std::string(id) + ".slider").Width(kControlW);
	if (!suffix.empty())
		slider.ShowValue(p.decimals, suffix);
	std::function<float()> value;
	if constexpr (std::is_integral_v<T>) {
		slider.OnChange([&field, applied](float v) {
			field = T(std::lround(v));
			if (applied)
				applied();
		});
		value = [&field] { return float(field); };
	} else {
		slider.Bind(field);
		if (applied)
			slider.OnChange([applied](float) { applied(); });
	}
	return SettingLine(id, WithReset(id, std::move(slider), [&field, p] { return p.IsDefault(field); }, [&field, p, applied] {
		field = p.value;
		if (applied)
			applied();
	}, std::move(value)));
}

/// Ligne de réglage booléen (interrupteur) ; `byDefault` : valeur rendue par la flèche.
ui::WidgetBuilder BoolSetting(const char *id, bool &field, bool byDefault) {
	return SettingLine(id, WithReset(id, ui::Switch().Bind(field), [&field, byDefault] { return field == byDefault; }, [&field, byDefault] { field = byDefault; }));
}

// ── Catégories ─────────────────────────────────────────────────────────────

const Settings kDefaults; ///< valeurs rendues par les flèches

ui::WidgetBuilder GraphicsCategory(App &app) {
	Settings &s = app.draft;
	return ui::Column().Gap(14).Children({
		Group("settings.sec.display", ui::icons::MaterialIcons::MONITOR, {
			NumberSetting("settings.viewDistance", s.viewDistance, parameters::graphics::kViewDistance),
			NumberSetting("settings.verticalDistance", s.verticalDistance, parameters::graphics::kVerticalDistance),
			NumberSetting("settings.fov", s.fov, parameters::graphics::kFov),
			BoolSetting("settings.vsync", s.vsync, kDefaults.vsync),
		}),
		Group("settings.sec.ambiance", ui::icons::MaterialIcons::WB_SUNNY, {
			NumberSetting("settings.fogStart", s.fogStart, parameters::graphics::kFogStart),
			NumberSetting("settings.brightness", s.brightness, parameters::graphics::kBrightness),
			NumberSetting("settings.textureLod", s.textureLodInterval, parameters::graphics::kTextureLodInterval),
			NumberSetting("settings.reflections", s.reflectionBounces, parameters::graphics::kReflectionBounces),
			BoolSetting("settings.sunShadows", s.sunShadows, kDefaults.sunShadows),
			BoolSetting("settings.connectedGlass", s.connectedGlass, kDefaults.connectedGlass),
		}),
		Group("settings.sec.entities", ui::icons::MaterialIcons::PETS, {
			BoolSetting("settings.showEntities", s.showEntities, kDefaults.showEntities),
			NumberSetting("settings.entityRadius", s.entityRenderRadius, parameters::graphics::kEntityRenderRadius),
			NumberSetting("settings.maxEntities", s.maxEntities, parameters::graphics::kMaxEntities),
		}),
	});
}

ui::WidgetBuilder ControlsCategory(App &app) {
	Settings &s = app.draft;
	// Raccourcis : touche(s) à gauche, action à droite.
	const auto key = [](const std::string &id) {
		return ui::Row().Class("keyrow").Gap(12).AlignItems(ui::Align::Center).Children({
			ui::Label(ui::Tr(id + ".keys")).Class("key").Width(200),
			ui::Label("").Id(id).Class("muted").Grow().Ellipsis(),
		});
	};
	return ui::Column().Gap(14).Children({
		Group("settings.sec.mouse", ui::icons::MaterialIcons::MOUSE, {
			NumberSetting("settings.sensitivity", s.sensitivity, parameters::controls::kSensitivity),
			BoolSetting("settings.invertY", s.invertY, kDefaults.invertY),
		}),
		Group("settings.sec.movement", ui::icons::MaterialIcons::DIRECTIONS_RUN, {
			NumberSetting("settings.flySpeed", s.flySpeed, parameters::controls::kFlySpeed),
			NumberSetting("settings.sprintSpeed", s.sprintFlySpeed, parameters::controls::kSprintFlySpeed),
		}),
		Group("settings.sec.keys", ui::icons::MaterialIcons::KEYBOARD, {
			key("settings.key.move"),
			key("settings.key.updown"),
			key("settings.key.sprint"),
			key("settings.key.use"),
			key("settings.key.pick"),
			key("settings.key.drop"),
			key("settings.key.hotbar"),
			key("settings.key.fly"),
			key("settings.key.hud"),
			key("settings.key.console"),
			key("settings.key.fkeys"),
			key("settings.key.studio"),
		}),
	});
}

ui::WidgetBuilder AudioCategory(App &app) {
	Settings &s = app.draft;
	// Volume en pourcentage, appliqué immédiatement (aperçu) ; « Annuler » rétablit l'ancien.
	const auto volume = [&app, &s](const char *id, float &field, const math::F32Parameter &p) {
		return NumberSetting(id, field, p, {}, [&app, &s] { app.audio.SetVolumes(s.masterVolume, s.musicVolume, s.effectsVolume); });
	};
	return ui::Column().Gap(14).Children({
		Group("settings.sec.volumes", ui::icons::MaterialIcons::VOLUME_UP, {
			volume("settings.masterVolume", s.masterVolume, parameters::audio::kMasterVolume),
			volume("settings.musicVolume", s.musicVolume, parameters::audio::kMusicVolume),
			volume("settings.effectsVolume", s.effectsVolume, parameters::audio::kEffectsVolume),
		}),
		Group("settings.sec.music", ui::icons::MaterialIcons::MUSIC_NOTE, {
			BoolSetting("settings.menuMusic", s.menuMusic, kDefaults.menuMusic),
			BoolSetting("settings.shuffleMusic", s.shuffleMusic, kDefaults.shuffleMusic),
			SettingLine("settings.track", WithoutReset(ui::Button("").Id("settings.nextTrack").Width(kControlW).OnClick([&app] { app.audio.Next(); }))),
		}),
	});
}

ui::WidgetBuilder InterfaceCategory(App &app) {
	Settings &s = app.draft;
	// Langue : « système » puis les langues proposées (noms dans leur propre langue).
	std::vector<std::string> languages = {std::string(ui::Tr("settings.language.combo.0"))};
	int current = 0;
	for (size_t i = 0; i < i18n::Languages().size(); ++i) {
		languages.emplace_back(i18n::Languages()[i].name);
		if (s.language == i18n::Languages()[i].code)
			current = int(i) + 1;
	}
	return ui::Column().Gap(14).Children({
		Group("settings.sec.interface", ui::icons::MaterialIcons::DASHBOARD, {
			SettingLine("settings.language", WithoutReset(ui::ComboBox().Id("settings.language.combo").Options(std::move(languages)).SelectedIndex(current).Width(kControlW).OnIndexChanged([&app](int i) {
				app.draft.language = i <= 0 ? std::string() : i18n::Languages()[size_t(i - 1)].code;
			}))),
			NumberSetting("settings.uiScale", s.uiScale, parameters::graphics::kUiScale),
			BoolSetting("settings.showDebug", s.showDebug, kDefaults.showDebug),
			BoolSetting("settings.showTips", s.showTips, kDefaults.showTips),
			BoolSetting("settings.menuBackground", s.menuBackground, kDefaults.menuBackground),
		}),
		Group("settings.sec.gameplay", ui::icons::MaterialIcons::SPORTS_ESPORTS, {
			SettingLine("settings.difficulty", WithReset("settings.difficulty", ui::ComboBox().Id("settings.difficulty.combo").Options({ui::Tr(kDifficulties[1]), ui::Tr(kDifficulties[2])}).Bind(s.difficulty).Width(kControlW),
				[&s] { return s.difficulty == kDefaults.difficulty; }, [&s] { s.difficulty = kDefaults.difficulty; })),
		}),
	});
}

ui::WidgetBuilder PerformanceCategory(App &app) {
	Settings &s = app.draft;
	return ui::Column().Gap(14).Children({
		Group("settings.sec.simulation", ui::icons::MaterialIcons::PETS, {
			NumberSetting("settings.simDistance", s.simulationDistance, parameters::performance::kSimulationDistance),
			NumberSetting("settings.queryRadius", s.entityQueryRadius, parameters::performance::kEntityQueryRadius),
		}),
		Group("settings.sec.loading", ui::icons::MaterialIcons::MEMORY, {
			NumberSetting("settings.maxLoads", s.maxPendingLoads, parameters::performance::kMaxPendingLoads),
			NumberSetting("settings.maxMeshes", s.maxPendingMeshes, parameters::performance::kMaxPendingMeshes),
			NumberSetting("settings.uploadBudget", s.uploadBudgetMB, parameters::performance::kUploadBudget, ui::Tr("settings.uploadBudget.unit")),
		}),
	});
}

ui::WidgetBuilder BuildSettingsModal(App &app) {
	// Navigation latérale (icône + nom de la catégorie) ; la catégorie active est mise en
	// évidence par `SyncFormScreens`, le contenu défile à droite.
	ui::WidgetBuilder nav = ui::Column().Class("nav").Gap(4).Width(210);
	for (int i = 0; i < 5; ++i)
		nav.Child(ui::Selectable("").Id(std::format("settings.tabs.{}", i)).Icon(Icon(kCategoryIcons[size_t(i)])).Height(40).OnClick([&app, i] {
			app.settingsCategory = i;
			if (ui::Widget scroll = app.formsUi->Find("settings.scroll"))
				scroll.Get()->scroll.y = 0.f; // nouvelle catégorie : en haut
		}));
	nav.Child(ui::Spacer());
	nav.Child(ui::Label(std::format("Voxelia {}", kVersion)).Class("muted").FontSize(12));
	return ui::Modal().Id("settings").OnClose([&app] {
		app.audio.SetVolumes(app.settings.masterVolume, app.settings.musicVolume, app.settings.effectsVolume);
		app.screen = app.settingsReturn;
	})
		.Width(980).Height(680)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("").Id("settings.subtitle").Class("muted").FontSize(13),
			ui::Row().Gap(18).Grow().Children({
				std::move(nav),
				ui::Scroll().Id("settings.scroll").Grow().Child(ui::Column().Class("page").Gap(0).Children({
					GraphicsCategory(app).Id("settings.cat.0"),
					ControlsCategory(app).Id("settings.cat.1"),
					AudioCategory(app).Id("settings.cat.2"),
					InterfaceCategory(app).Id("settings.cat.3"),
					PerformanceCategory(app).Id("settings.cat.4"),
				})),
			}),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Button("").Id("settings.defaults").OnClick([&app] {
					const std::string lastWorld = app.draft.lastWorld;
					const auto disabled = app.draft.disabledPlugins;
					const std::string chosen = app.draft.game;
					const std::string language = app.draft.language;
					app.draft = Settings{};
					app.draft.lastWorld = lastWorld;
					app.draft.disabledPlugins = disabled;
					app.draft.game = chosen;
					app.draft.language = language;
					app.audio.SetVolumes(app.draft.masterVolume, app.draft.musicVolume, app.draft.effectsVolume);
				}),
				ui::Spacer(),
				ui::Button("").Id("settings.cancel").OnClick([&app] {
					app.audio.SetVolumes(app.settings.masterVolume, app.settings.musicVolume, app.settings.effectsVolume);
					app.screen = app.settingsReturn;
				}),
				ui::PrimaryButton("").Id("settings.save").OnClick([&app] {
					app.settings = app.draft;
					app.ApplySettings();
					app.settings.Save(app.settingsFile);
					app.Ui().Notify(std::string(ui::Tr("settings.saved")), app.Ui().Style().success);
					app.screen = app.settingsReturn;
				}),
			}),
		}));
}

} // namespace

// ── Aides réutilisables pour les formulaires ───────────────────────────────

namespace {

/// Ligne de saisie de texte ; `id.example` (facultative) : exemple affiché dans le champ vide.
ui::WidgetBuilder TextSetting(const char *id, std::string &field) {
	return SettingLine(id, ui::LineEdit().Bind(field).Placeholder(ui::TrOr(std::string(id) + ".example", "")).Width(kControlW));
}

/// Libellés traduits d'une liste de clés.
std::vector<std::string> TrOptions(std::span<const std::string_view> keys) {
	std::vector<std::string> out;
	for (const std::string_view key : keys)
		out.emplace_back(ui::Tr(key));
	return out;
}

/// Ligne de choix (index lié directement) ; `options` : clés i18n.
ui::WidgetBuilder ChoiceSetting(const char *id, int &index, std::span<const std::string_view> options) {
	return SettingLine(id, ui::ComboBox().Id(std::string(id) + ".combo").Options(TrOptions(options)).Bind(index).Width(kControlW));
}

/// Ligne d'information (clé du libellé / valeur) pour les paramètres figés d'un monde.
ui::WidgetBuilder InfoRow(std::string_view label, std::string value) {
	return ui::Row().Class("keyrow").Gap(10).AlignItems(ui::Align::Center).Children({
		ui::Label(ui::Tr(label)).Class("muted").Width(190),
		ui::Label(value).Ellipsis().Grow().Tooltip(value),
	});
}

/// Ligne « graine » : champ de saisie + bouton de graine aléatoire.
ui::WidgetBuilder SeedRow(App &app) {
	return SettingLine("newworld.seed",
		ui::Row().Gap(8).Children({
			ui::LineEdit().Bind(app.newSeedText).Width(kControlW - 44.f),
			ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::REFRESH)).Tooltip(ui::Tr("newworld.seed.random")).OnClick([&app] {
				app.newSeedText = std::to_string(core::Mix64(sdl3::GetTicksMS() ^ core::HashString(app.newSeedText)) % 1000000000);
			}),
		}));
}

/// Ligne « générateur de plugin » : générateurs déclarés par les plugins activés (plugin.json).
ui::WidgetBuilder PluginGeneratorRow(App &app) {
	std::vector<std::string> names{std::string(ui::Tr("ui.none.2"))};
	std::vector<const voxel::PluginGenerator *> generators{nullptr};
	for (const voxel::PluginInfo &m : app.content.plugins.Plugins())
		if (m.enabled)
			for (const voxel::PluginGenerator &g : m.generators) {
				if (g.hidden)
					continue;
				names.push_back(std::format("{} ({})", g.name, m.name));
				generators.push_back(&g);
			}
	int current = 0;
	for (size_t i = 1; i < generators.size(); ++i)
		if (generators[i]->id == app.newWorld.scriptGenerator)
			current = int(i);
	return SettingLine("newworld.modgen", ui::ComboBox().Id("newworld.modgen.combo").Options(std::move(names)).SelectedIndex(current)
				   .OnChange([&app, generators](int idx) {
					   if (idx <= 0 || size_t(idx) >= generators.size())
						   app.newWorld.scriptGenerator.clear();
					   else
						   UsePluginGenerator(app.newWorld, *generators[size_t(idx)]);
				   })
				   .Width(kControlW));
}

// ── « Créer un nouveau monde » ────────────────────────────────────────────

ui::WidgetBuilder BuildNewWorldModal(App &app) {
	WorldSettings &w = app.newWorld;
	using MI = ui::icons::MaterialIcons;
	ui::WidgetBuilder left = ui::Column().Class("page").Gap(14).Children({
		Group("newworld.sec.general", MI::TEXT_FIELDS, {
			TextSetting("newworld.name", w.name),
			TextSetting("newworld.desc", w.description),
		}),
		Group("newworld.sec.rules", MI::GAVEL, {
			ChoiceSetting("newworld.gamemode", w.gameMode, kGameModes),
			ChoiceSetting("newworld.difficulty", w.difficulty, kDifficulties),
			SettingLine("newworld.cheats", ui::Switch().Bind(w.cheats)),
		}),
		Group("newworld.sec.gen", MI::TERRAIN, {
			ChoiceSetting("newworld.generator", w.generator, kGenerators),
			PluginGeneratorRow(app),
			SeedRow(app),
			SettingLine("newworld.relief",
				ui::Slider(parameters::world::kRelief).Bind(w.relief).Width(kControlW)),
			SettingLine("newworld.trees", ui::Switch().Bind(w.trees)),
		}),
	});
	ui::WidgetBuilder right = ui::Column().Class("page").Gap(14).Children({
		Group("newworld.sec.creatures", MI::PETS, {
			SettingLine("newworld.creatures", ui::Switch().Bind(w.creatures)),
		}),
		Group("newworld.sec.time", MI::SCHEDULE, {
			SettingLine("newworld.daycycle", ui::Switch().Bind(w.dayCycle)),
			SettingLine("newworld.daylen",
				ui::ComboBox().Id("newworld.daylen.combo").Options(TrOptions(kDayLengths))
					.OnChange([&w](int idx) { w.dayLengthMinutes = kDayLengthValues[idx]; }).Width(kControlW)),
			SettingLine("newworld.start",
				ui::ComboBox().Id("newworld.start.combo").Options(TrOptions(kStartTimes))
					.OnChange([&w](int idx) { w.startTime = kStartTimeValues[idx]; }).Width(kControlW)),
		}),
		Group("newworld.sec.summary", MI::INFO, {
			ui::Label("").Id("newworld.summary").WordWrap().Class("keyrow"),
			ui::Label("").Id("newworld.folder").Class("muted").FontSize(12).WordWrap().Class("keyrow"),
		}),
	});
	return ui::Modal().Id("newworld").OnClose([&app] { app.screen = Screen::Main; }).Width(1120).Height(700)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("").Id("newworld.subtitle").Class("muted").FontSize(13),
			ui::Row().Gap(18).Grow().Children({
				ui::Scroll().Grow().Child(std::move(left)),
				ui::Scroll().Grow().Child(std::move(right)),
			}),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Spacer(),
				ui::Button("").Id("newworld.back").OnClick([&app] { app.screen = Screen::Main; }),
				ui::PrimaryButton("").Id("newworld.create").OnClick([&app] {
					if (app.newWorld.name.empty())
						return;
					uint64_t seed = 0;
					if (std::from_chars(app.newSeedText.data(), app.newSeedText.data() + app.newSeedText.size(), seed).ec != std::errc{})
						seed = core::HashString(app.newSeedText) % 1000000000;
					app.newWorld.seed = seed;
					app.newWorld.created = NowText();
					std::string folder = WorldFolderName(app.newWorld.name);
					for (int n = 2; fs::exists(app.WorldsDir() / folder); ++n)
						folder = std::format("{}-{}", WorldFolderName(app.newWorld.name), n);
					app.StartGame(folder, app.newWorld);
				}),
			}),
		}));
}

// ── « Paramètres du monde » ───────────────────────────────────────────────

ui::WidgetBuilder BuildWorldSettingsModal(App &app) {
	WorldSettings &w = app.editWorld;
	const bool live = app.game && app.game->WorldDir().filename() == app.editWorldFolder;
	const Screen back = live ? Screen::Paused : Screen::Worlds;
	return ui::Modal().Title(i18n::Fmt("worldsettings.title", w.name)).Id("worldsettings").OnClose([&app, back] { app.screen = back; }).Width(860).Height(680)
		.Child(ui::Column().Gap(8).Children({
			ui::Text(live ? std::string(ui::Tr("worldsettings.live")) : i18n::Fmt("worldsettings.saved_in", app.WorldsDir().string()))
				.Id("worldsettings.subtitle").Class("muted").FontSize(13),
			ui::Scroll().Grow().Child(ui::Column().Class("page").Gap(14).Children({
				Group("worldsettings.sec.general", ui::icons::MaterialIcons::TEXT_FIELDS, {
					TextSetting("worldsettings.name", w.name),
					TextSetting("worldsettings.desc", w.description),
				}),
				Group("worldsettings.sec.rules", ui::icons::MaterialIcons::GAVEL, {
					ChoiceSetting("worldsettings.gamemode", w.gameMode, kGameModes),
					ChoiceSetting("worldsettings.difficulty", w.difficulty, kDifficulties),
					SettingLine("worldsettings.cheats", ui::Switch().Bind(w.cheats)),
				}),
				Group("worldsettings.sec.time", ui::icons::MaterialIcons::SCHEDULE, {
					SettingLine("worldsettings.daycycle", ui::Switch().Bind(w.dayCycle)),
					SettingLine("worldsettings.daylen",
						ui::ComboBox().Id("worldsettings.daylen.combo").Options(TrOptions(kDayLengths))
							.SelectedIndex(IndexOf(kDayLengthValues, 4, w.dayLengthMinutes))
							.OnChange([&w](int idx) { w.dayLengthMinutes = kDayLengthValues[idx]; }).Width(kControlW)),
				}),
				Group("worldsettings.sec.gen", ui::icons::MaterialIcons::TERRAIN, {
					InfoRow("worldsettings.info.type", std::string(ui::Tr(kGenerators[size_t(parameters::world::kGenerator.Clamp(w.generator))]))),
					InfoRow("newworld.seed", std::to_string(w.seed)),
					InfoRow("newworld.relief", std::format("×{:.2f}", w.relief)),
					InfoRow("world.creatures.trees", std::format("{} / {}", ui::Tr(w.creatures ? "ui.yes" : "ui.no"), ui::Tr(w.trees ? "ui.yes" : "ui.no"))),
				}),
				Group("worldsettings.sec.data", ui::icons::MaterialIcons::STORAGE, {
					InfoRow("ui.created.on", w.created.empty() ? "?" : w.created),
					InfoRow("ui.last.played", w.lastPlayed.empty() ? std::string(ui::Tr("ui.never")) : w.lastPlayed),
					InfoRow("world.play.time", i18n::Fmt("ui.duration.hours_minutes", int(w.playSeconds / 3600), int(std::fmod(w.playSeconds / 60, 60)))),
					InfoRow("ui.folder.2", (app.WorldsDir() / app.editWorldFolder).string()),
				}),
			})),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Spacer(),
				ui::Button("").Id("worldsettings.cancel").OnClick([&app, back] { app.screen = back; }),
				ui::PrimaryButton("").Id("worldsettings.save").OnClick([&app, live, back] {
					if (live) {
						app.game->ApplyWorldSettings(app.editWorld);
						app.game->WorldInfo().Save(app.game->WorldDir());
					} else {
						app.editWorld.Save(app.WorldsDir() / app.editWorldFolder);
					}
					app.Ui().Notify(std::string(ui::Tr("worldsettings.saved")), app.Ui().Style().success);
					app.screen = back;
				}),
			}),
		}));
}

// ── « Configuration » d'un plugin (champs dynamiques lus dans le plugin) ────────

/// Contrôle d'un paramètre et la flèche qui lui rend la valeur déclarée par le plugin.
ui::WidgetBuilder WithPluginReset(App &app, const voxel::PluginInfo *plugin, const voxel::PluginSetting *setting, ui::WidgetBuilder control) {
	return WithReset("pluginsettings." + setting->id, std::move(control), [&app, plugin, setting] { return !app.pluginDraft.IsOverridden(plugin->id, setting->id); },
		[&app, plugin, setting] { app.pluginDraft.Reset(plugin->id, setting->id); });
}

/// Réglage déclaré par un plugin (`plugin.json`) : ses bornes, au pas de 1 ou de 0,01.
math::F32Parameter PluginParameter(const voxel::PluginSetting &s) {
	const bool whole = s.type == "int";
	math::F32Parameter p;
	p.min = float(s.min), p.max = float(s.max);
	p.step = whole ? 1.f : 0.01f, p.decimals = whole ? 0 : 2;
	return p.WithDefault(s.defaultValue ? float(s.defaultValue->AsNumber()) : p.min);
}

ui::WidgetBuilder BuildPluginSettingsModal(App &app) {
	const voxel::PluginInfo *m = app.content.plugins.Find(app.selectedPlugin);
	if (!m)
		return ui::Modal();
	// Groupes, dans l'ordre de première apparition.
	std::vector<std::string> groups;
	for (const voxel::PluginSetting &s : m->settings)
		if (std::find(groups.begin(), groups.end(), s.group) == groups.end())
			groups.push_back(s.group);

	ui::WidgetBuilder body = ui::Column().Class("page").Gap(14);
	for (const std::string &group : groups) {
		ui::WidgetBuilder card = ui::Column().Class("card").Gap(0);
		for (const voxel::PluginSetting &s : m->settings) {
			if (s.group != group)
				continue;
			const std::string id = "pluginsettings." + s.id;
			const voxel::PluginSetting *sp = &s;
			if (s.type == "bool") {
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(WithPluginReset(app, m, sp,
					ui::Switch().Id(id + ".sw").OnClick([&app, m, sp]() {
						const dataio::NodePtr next = dataio::Node::MakeBool(!app.pluginDraft.Get(*m, *sp)->AsBool());
						if (next->Equals(sp->defaultValue))
							app.pluginDraft.Reset(m->id, sp->id);
						else
							app.pluginDraft.Set(m->id, sp->id, next);
					}))));
			} else if (s.type == "int") {
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(WithPluginReset(app, m, sp,
					ui::Slider(PluginParameter(s)).Id(id + ".slider").OnChange([&app, m, sp](float v) {
						const dataio::NodePtr next = dataio::Node::MakeInt(int64_t(std::lround(v)));
						if (next->Equals(sp->defaultValue))
							app.pluginDraft.Reset(m->id, sp->id);
						else
							app.pluginDraft.Set(m->id, sp->id, next);
					}).Width(kControlW))));
			} else if (s.type == "string") {
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(WithPluginReset(app, m, sp,
					ui::LineEdit().Id(id + ".edit").OnEdited([&app, m, sp]() {
						if (ui::Widget w = app.formsUi->Find("pluginsettings." + sp->id + ".edit")) {
							const dataio::NodePtr next = dataio::Node::MakeString(std::string(w.Get()->text));
							if (next->Equals(sp->defaultValue))
								app.pluginDraft.Reset(m->id, sp->id);
							else
								app.pluginDraft.Set(m->id, sp->id, next);
						}
					}).Width(kControlW))));
			} else { // float
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(WithPluginReset(app, m, sp,
					ui::Slider(PluginParameter(s)).Id(id + ".slider").OnChange([&app, m, sp](float v) {
						const dataio::NodePtr next = dataio::Node::MakeFloat(std::round(double(v) * 100.0) / 100.0);
						if (next->Equals(sp->defaultValue))
							app.pluginDraft.Reset(m->id, sp->id);
						else
							app.pluginDraft.Set(m->id, sp->id, next);
					}).Width(kControlW))));
			}
		}
		body.Child(ui::Column().Gap(6).Children({
			ui::Section(group, Icon(ui::icons::MaterialIcons::TUNE)).Id("pluginsettings.sec." + group),
			std::move(card),
		}));
	}
	return ui::Modal().Title(i18n::Fmt("ui.plugins.settings_title", m->name)).Id("pluginsettings").OnClose([&app] { app.screen = app.pluginReturn; }).Width(900).Height(660)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("").Id("pluginsettings.subtitle").Class("muted").FontSize(13),
			ui::Scroll().Grow().Child(std::move(body)),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Button("").Id("pluginsettings.defaults").OnClick([&app, m] { app.pluginDraft.ResetPlugin(m->id); }),
				ui::Spacer(),
				ui::Button("").Id("pluginsettings.cancel").OnClick([&app] { app.screen = app.pluginReturn; }),
				ui::PrimaryButton("").Id("pluginsettings.save").OnClick([&app] {
					app.pluginSettings = app.pluginDraft;
					app.pluginSettings.Save(app.pluginSettingsFile);
					app.Ui().Notify(i18n::Fmt("ui.plugins.settings_saved", app.content.plugins.Find(app.selectedPlugin)->name), app.Ui().Style().success);
					app.screen = app.pluginReturn;
				}),
			}),
		}));
}

// ── « Mondes » et « Plugins » (listes) ───────────────────────────────────────

/// Item de menu contextuel simple (libellé + action).
ui::MenuItem Item(std::string label, std::function<void()> action) {
	ui::MenuItem m;
	m.label = std::move(label);
	m.action = std::move(action);
	return m;
}

/// Durée lisible : « 1 h 21 min », dans la langue courante.
std::string PlayTime(double seconds) {
	const int minutes = int(seconds / 60.0);
	return minutes >= 60 ? i18n::Fmt("ui.duration.hours_minutes", minutes / 60, minutes % 60) : i18n::Fmt("ui.duration.minutes", minutes);
}

/// Vignette d'un monde (image recadrée), ou icône de terrain.
ui::WidgetBuilder WorldThumbnail(const WorldEntry &w) {
	if (w.thumbnail.empty())
		return ui::ImageView(ui::icons::Codepoint(ui::icons::MaterialIcons::TERRAIN)).Width(160).Height(90).Class("thumb");
	return ui::ImageView(w.thumbnail.string()).Width(160).Height(90).Class("thumb");
}

ui::WidgetBuilder WorldCard(App &app, const WorldEntry &w, size_t index) {
	using MI = ui::icons::MaterialIcons;
	const std::string f = w.folder;
	const WorldSettings s = w.settings;
	auto tool = [&](MI icon, std::string_view tip, std::string_view id, std::function<void()> fn) {
		return ui::ToolButton(ui::icons::Codepoint(icon)).Id(std::format("world.{}.{}", index, id)).Tooltip(std::string(ui::Tr(tip))).Width(34).Height(34).OnClick(std::move(fn));
	};
	ui::WidgetBuilder title = ui::Row().Gap(8).AlignItems(ui::Align::Center);
	const bool renaming = app.renameFolder == f, deleting = app.deleteFolder == f;
	if (renaming) {
		title.Child(ui::LineEdit().Id("world.rename").Bind(app.renameText).Width(260));
		title.Child(ui::PrimaryButton(ui::Tr("studio.explorer.rename")).OnClick([&app, f] {
			if (auto r = RenameWorld(app.WorldsDir(), f, app.renameText); !r)
				app.Ui().Notify(i18n::Localize(r.Error()), app.Ui().Style().danger);
			app.renameFolder.clear();
			app.formsDirty = true;
		}));
		title.Child(ui::Button(ui::Tr("ui.action.cancel")).OnClick([&app] {
			app.renameFolder.clear();
			app.formsDirty = true;
		}));
	} else {
		title.Child(ui::Text(s.name).Bold().FontSize(16));
		title.Child(ui::Badge(ui::Tr(kGameModes[size_t(std::clamp(s.gameMode, 0, 1))]), s.gameMode == 1 ? sdl3::Rgba(90, 160, 255) : sdl3::Rgba(90, 200, 120)));
		if (s.gameMode == 0)
			title.Child(ui::Badge(ui::Tr(kDifficulties[size_t(std::clamp(s.difficulty, 0, 2))]), sdl3::Rgba(150, 160, 180)));
	}
	const std::string details = std::format("{} · {} · {} · {}", s.lastPlayed.empty() ? std::string(ui::Tr("ui.never.played")) : s.lastPlayed, PlayTime(s.playSeconds),
											i18n::Localize(SizeText(w.bytes)), i18n::Fmt("ui.worlds.seed", s.seed));
	ui::WidgetBuilder info = ui::Column().Gap(4).Grow().Children({
		std::move(title),
		ui::Label(details).Class("muted").FontSize(12).Ellipsis(),
		ui::Label(s.description.empty() ? std::string(ui::Tr(kGenerators[size_t(std::clamp(s.generator, 0, 4))])) : s.description).Class("muted").FontSize(12).Ellipsis(),
	});
	ui::WidgetBuilder actions = ui::Row().Gap(4).AlignItems(ui::Align::Center);
	if (deleting) { // confirmation sur place : rien ne disparaît par erreur
		actions.Child(ui::Label(ui::Tr("world.delete.this.world")).FontSize(13));
		actions.Child(ui::DangerButton(ui::Tr("ui.worlds.delete.confirm")).Id(std::format("world.{}.confirm", index)).OnClick([&app, f, s] {
			if (auto r = TrashWorld(app.WorldsDir(), f); r) {
				app.trashedWorld = r.Value();
				app.trashedFolder = f;
				app.Ui().Notify(i18n::Fmt("ui.worlds.trashed", s.name), app.Ui().Style().warning);
			} else {
				app.Ui().Notify(i18n::Localize(r.Error()), app.Ui().Style().danger);
			}
			app.deleteFolder.clear();
			app.formsDirty = true;
		}));
		actions.Child(ui::Button(ui::Tr("ui.worlds.delete.keep")).OnClick([&app] {
			app.deleteFolder.clear();
			app.formsDirty = true;
		}));
	} else {
		actions.Child(tool(MI::TUNE, "pause.worldsettings", "settings", [&app, f, s] {
			app.editWorld = s;
			app.editWorldFolder = f;
			app.screen = Screen::WorldSettings;
		}));
		actions.Child(tool(MI::EDIT, "studio.explorer.rename", "rename", [&app, f, s] {
			app.renameFolder = f;
			app.renameText = s.name;
			app.deleteFolder.clear();
			app.formsDirty = true;
		}));
		actions.Child(tool(MI::CONTENT_COPY, "studio.explorer.duplicate", "duplicate", [&app, f, s] {
			if (auto r = DuplicateWorld(app.WorldsDir(), f); r)
				app.Ui().Notify(i18n::Fmt("ui.worlds.duplicated", s.name), app.Ui().Style().success);
			else
				app.Ui().Notify(i18n::Localize(r.Error()), app.Ui().Style().danger);
			app.formsDirty = true;
		}));
		actions.Child(tool(MI::DELETE, "ui.action.delete", "delete", [&app, f] {
			app.deleteFolder = f;
			app.renameFolder.clear();
			app.formsDirty = true;
		}));
		actions.Child(ui::PrimaryButton(ui::Tr("ui.menu.play")).Id(std::format("world.{}.play", index)).OnClick([&app, f] { app.StartGame(f, std::nullopt); }));
	}
	return ui::Row().Id(std::format("world.card.{}", index)).Class("card").Gap(14).AlignItems(ui::Align::Center).Children({
		WorldThumbnail(w),
		std::move(info),
		std::move(actions),
	});
}

ui::WidgetBuilder BuildWorldsModal(App &app) {
	app.worldList = ListWorlds(app.WorldsDir(), app.worldSort);
	ui::WidgetBuilder list = ui::Column().Gap(8);
	if (app.worldList.empty())
		list.Child(ui::EmptyState(ui::icons::Codepoint(ui::icons::MaterialIcons::PUBLIC), ui::Tr("ui.worlds.empty"), ui::Tr("ui.worlds.empty.hint")));
	for (size_t i = 0; i < app.worldList.size(); ++i)
		list.Child(WorldCard(app, app.worldList[i], i));
	ui::WidgetBuilder footer = ui::Row().Class("footer").Gap(8).AlignItems(ui::Align::Center);
	footer.Child(ui::Label(std::format("{} · {}", i18n::TrN("ui.worlds.total", int64_t(app.worldList.size())), app.WorldsDir().string()))
					 .Class("muted").FontSize(12).Grow().Ellipsis());
	if (!app.trashedWorld.empty())
		footer.Child(ui::Button(ui::Tr("ui.worlds.undo_delete")).Id("worlds.undo").OnClick([&app] {
			if (auto r = RestoreWorld(app.trashedWorld, app.WorldsDir(), app.trashedFolder); !r)
				app.Ui().Notify(i18n::Localize(r.Error()), app.Ui().Style().danger);
			app.trashedWorld.clear();
			app.formsDirty = true;
		}));
	footer.Child(ui::Button(ui::Tr("ui.action.close")).OnClick([&app] { app.screen = Screen::Main; }));
	footer.Child(ui::PrimaryButton("").Id("worlds.new").OnClick([&app] {
		app.PrepareNewWorld();
		app.screen = Screen::NewWorld;
	}));
	return ui::Modal().Id("worlds").OnClose([&app] { app.screen = Screen::Main; }).Width(1040).Height(660)
		.Child(ui::Column().Gap(10).Children({
			ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
				ui::LineEdit().Id("worlds.search").Bind(app.worldQuery).Placeholder(std::string(ui::Tr("world.search.name.description.seed"))).Grow(),
				ui::ComboBox().Id("worlds.sort").Options({ui::Tr("ui.last.played"), ui::Tr("ui.name"), ui::Tr("ui.worlds.sort.created"), ui::Tr("ui.worlds.sort.size")}).SelectedIndex(int(app.worldSort))
					.OnChange([&app](int i) {
						app.worldSort = WorldSort(std::clamp(i, 0, 3));
						app.formsDirty = true;
					}).Width(190),
				ui::ComboBox().Id("worlds.mode").Options({ui::Tr("ui.worlds.mode.all"), ui::Tr(kGameModes[0]), ui::Tr(kGameModes[1])}).SelectedIndex(app.worldMode)
					.OnChange([&app](int i) { app.worldMode = i; }).Width(170),
			}),
			ui::Scroll().Grow().Child(std::move(list).Class("page")),
			ui::Separator(),
			std::move(footer),
		}));
}

ui::WidgetBuilder BuildPluginsModal(App &app) {
	const std::vector<voxel::PluginInfo> plugins = app.PluginPlan();
	const ui::Theme &th = app.Ui().Style();
	ui::WidgetBuilder list = ui::Column().Gap(4);
	for (const style::PluginGroup &group : style::GroupPlugins(plugins)) {
		list.Child(ui::Section(ui::Tr(group.title)));
		for (const voxel::PluginInfo *m : group.plugins) {
			const std::string id = m->id;
			const bool on = m->enabled;
			const std::string subtitle = std::format("{} · v{} · {} · {}", m->author.empty() ? std::string(ui::Tr("ui.plugins.unknown_author")) : m->author, m->version,
													 style::PluginKindLabel(*m), style::PluginStateText(plugins, *m));
			const auto details = [&app, id] {
				app.selectedPlugin = id;
				app.screen = Screen::PluginDetail;
			};
			std::vector<ui::MenuItem> menu;
			menu.reserve(3);
			menu.push_back(Item(std::string(ui::Tr("ui.plugins.details")), details));
			menu.push_back(Item(std::string(ui::Tr("moddetail.config")), [&app, id] {
				app.selectedPlugin = id;
				app.pluginDraft = app.pluginSettings;
				app.pluginReturn = Screen::Plugins;
				app.screen = Screen::PluginSettings;
			}));
			if (style::PluginSwitchable(*m))
				menu.push_back(Item(std::string(ui::Tr(on ? "ui.plugins.disable" : "ui.plugins.enable")), [&app, id, on] { app.TogglePlugin(id, !on); }));
			// Entrée cliquable (détails) + interrupteur d'activation.
			list.Child(ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
				ui::MenuButton(m->name, subtitle, ui::icons::Codepoint(ui::icons::MaterialIcons::EXTENSION)).Grow().OnClick(details).ContextMenu(std::move(menu)),
				ui::Box().Width(8).Height(8).Background(style::PluginStateColor(th, *m)).BorderRadius(math::Corners{4, 4, 4, 4}),
				style::PluginSwitch(plugins, *m, false, {}, [&app, id](bool value) { app.TogglePlugin(id, value); }),
			}));
		}
	}
	return ui::Modal().Id("plugins").OnClose([&app] { app.screen = Screen::Main; }).Width(820).Height(620)
		.Child(ui::Column().Gap(8).Children({
			ui::Text(i18n::TrN("ui.plugins.changes_next_world", int64_t(plugins.size()))).Class("muted").FontSize(13),
			ui::Scroll().Grow().Child(std::move(list).Class("page")),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).AlignItems(ui::Align::Center).Children({
				ui::Label(ui::Tr("ui.click.details.right.click.configure.enable.or.disable")).Class("muted").FontSize(12).Grow().Ellipsis(),
				ui::Button(ui::Tr("ui.menu.open_studio")).OnClick([&app] { app.OpenStudio(); }),
				ui::PrimaryButton(ui::Tr("ui.action.close")).OnClick([&app] { app.screen = Screen::Main; }),
			}),
		}));
}

// ── « Pause » (menu d'actions) ────────────────────────────────────────────
ui::WidgetBuilder BuildPauseModal(App &app) {
	// Hauteur selon le contenu (pas de vide sous les actions).
	return ui::Modal().Id("pause").OnClose([&app] { app.screen = Screen::Playing; app.CaptureMouse(true); }).Width(460)
		.Child(ui::Column().Gap(6).Children({
			ui::Text(app.game ? i18n::Fmt("ui.quoted", app.game->WorldInfo().name) : std::string{}).Id("pause.world").Class("muted").FontSize(13),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::PLAY_ARROW)).Id("pause.resume").OnClick([&app] {
				app.screen = Screen::Playing;
				app.CaptureMouse(true);
			}),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::SETTINGS)).Id("pause.settings").OnClick([&app] {
				app.draft = app.settings;
				app.settingsReturn = Screen::Paused;
				app.screen = Screen::Settings;
			}),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::PERSON)).Id("pause.skin").OnClick([&app] {
				app.OpenAvatarStudio();
			}),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::PUBLIC)).Id("pause.worldsettings").OnClick([&app] {
				app.editWorld = app.game->WorldInfo();
				app.editWorldFolder = app.game->WorldDir().filename().string();
				app.screen = Screen::WorldSettings;
			}),
			ui::MenuButton(ui::Tr("ui.features"), ui::Tr("ui.features.hint"), ui::icons::Codepoint(ui::icons::MaterialIcons::TUNE)).Id("pause.features").OnClick([&app] {
				app.screen = Screen::Features;
			}),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::VIEW_IN_AR)).Id("pause.studio").OnClick([&app] { app.OpenStudio(); }),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::SAVE)).Id("pause.save").OnClick([&app] {
				app.game->Save();
				app.Ui().Notify(std::string(ui::Tr("ui.world_saved")), app.Ui().Style().success);
			}),
			ui::MenuButton("", "", ui::icons::Codepoint(ui::icons::MaterialIcons::EXIT_TO_APP)).Id("pause.quit").OnClick([&app] { app.LeaveGame(); }),
		}));
}

// ── « Règles du monde » : fonctionnalités des plugins, réglées pour ce monde ──

/// Identifiant de widget d'une fonctionnalité / d'un paramètre.
std::string FeatureWidget(std::string_view id, std::string_view key = {}) {
	return key.empty() ? std::format("features.{}.sw", id) : std::format("features.{}.{}", id, key);
}

/// Bornes d'un curseur : celles du paramètre, sinon une plage autour du défaut.
std::pair<float, float> SliderRange(const FeatureParam &p) {
	const double def = p.defaultValue ? p.defaultValue->AsNumber() : 0.0;
	const double lo = p.min > -1e299 ? p.min : std::min(0.0, def * 4.0);
	const double hi = p.max < 1e299 ? p.max : std::max({1.0, def * 4.0, lo + 1.0});
	return {float(lo), float(hi)};
}

void NotifyFeature(App &app, const std::string &id, Map extra) {
	if (!app.game)
		return;
	extra.emplace("id", Value(id));
	extra.emplace("active", Value(app.game->Features().Enabled(id)));
	app.game->Emit("feature_changed", Value(std::move(extra)));
}

ui::WidgetBuilder BuildFeaturesModal(App &app) {
	if (!app.game)
		return ui::Modal();
	FeatureRegistry &reg = app.game->Features();
	ui::WidgetBuilder body = ui::Column().Class("page").Gap(14);
	for (const std::string &category : reg.Categories()) {
		ui::WidgetBuilder card = ui::Column().Class("card").Gap(0);
		for (const Feature &f : reg.All()) {
			if (f.hidden || f.category != category)
				continue;
			const std::string id = f.id;
			std::string desc = f.description;
			if (!f.dependencies.empty()) {
				desc += "\n";
				desc += ui::Tr("ui.requires");
				for (const std::string &d : f.dependencies) {
					const Feature *dep = reg.Find(d);
					desc += " " + (dep ? dep->name : d);
				}
			}
			card.Child(ui::SettingRow(f.name, desc).Id(std::format("features.{}", id)).Child(
				ui::Switch().Id(FeatureWidget(id)).OnClick([&app, id] {
					FeatureRegistry &r = app.game->Features();
					const Feature *cur = r.Find(id);
					const bool on = cur && !cur->enabled;
					r.SetEnabled(id, on);
					NotifyFeature(app, id, {{"enabled", Value(on)}});
				})));
			for (const FeatureParam &p : f.params) {
				const std::string wid = FeatureWidget(id, p.key);
				const std::string key = p.key;
				auto setParam = [&app, id, key](dataio::NodePtr v) {
					if (auto r = app.game->Features().SetParam(id, key, v); r)
						NotifyFeature(app, id, {{"key", Value(key)}, {"value", ValueFromJson(r.Value())}});
				};
				ui::WidgetBuilder control;
				if (p.defaultValue->IsBool()) {
					control = ui::Switch().Id(wid).OnClick([&app, id, key, setParam] {
						setParam(dataio::Node::MakeBool(!app.game->Features().Flag(id, key, false)));
					});
				} else if (p.defaultValue->IsNumber()) {
					const auto [lo, hi] = SliderRange(p);
					const int decimals = p.defaultValue->IsInt() && (p.step == 0 || p.step >= 1) ? 0 : (p.step > 0 && p.step < 0.05 ? 3 : 2);
					ui::WidgetBuilder slider = ui::Slider(lo, hi).Id(wid).ShowValue(decimals).Width(kControlW).OnChange([setParam](float v) {
						setParam(dataio::Node::MakeFloat(double(v)));
					});
					if (p.step > 0)
						slider.Step(float(p.step));
					control = std::move(slider);
				} else if (!p.options.empty()) {
					control = ui::ComboBox().Id(wid).Options(p.options).Width(kControlW).OnChange([setParam, options = p.options](int idx) {
						if (idx >= 0 && size_t(idx) < options.size())
							setParam(dataio::Node::MakeString(options[size_t(idx)]));
					});
				} else {
					control = ui::LineEdit().Id(wid).Width(kControlW).OnEdited([&app, wid, setParam] {
						if (ui::Widget w = app.formsUi->Find(wid))
							setParam(dataio::Node::MakeString(std::string(w.Get()->text)));
					});
				}
				card.Child(ui::SettingRow(std::format("    {}", p.label), p.description).Id(wid + ".row").Child(std::move(control)));
			}
		}
		body.Child(GroupCard("features.sec." + category, ui::icons::MaterialIcons::TUNE, std::move(card), category));
	}
	return ui::Modal().Title(i18n::Fmt("ui.features.title", app.game->WorldInfo().name)).Id("features").OnClose([&app] { app.screen = Screen::Paused; })
		.Width(920).Height(700)
		.Child(ui::Column().Gap(12).Children({
			ui::Text(ui::Tr("ui.features.subtitle"))
				.Id("features.subtitle").Class("muted").FontSize(13).WordWrap(),
			ui::Scroll().Grow().Child(std::move(body)),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Button(ui::Tr("settings.defaults")).Id("features.defaults").OnClick([&app] {
					app.game->Features().Reset();
					NotifyFeature(app, "*", {{"reset", Value(true)}});
				}),
				ui::Spacer(),
				ui::PrimaryButton(ui::Tr("ui.action.close")).Id("features.close").OnClick([&app] {
					app.game->Save();
					app.screen = Screen::Paused;
				}),
			}),
		}));
}

// ── « Détail d'un plugin » (panneau d'informations) ───────────────────────────

ui::WidgetBuilder BuildPluginDetailModal(App &app) {
	const std::vector<voxel::PluginInfo> plugins = app.PluginPlan();
	const auto find = [&plugins](std::string_view id) {
		const auto it = std::ranges::find(plugins, id, &voxel::PluginInfo::id);
		return it == plugins.end() ? nullptr : &*it;
	};
	const voxel::PluginInfo *m = find(app.selectedPlugin);
	if (!m)
		return ui::Modal();
	const ui::Theme &th = app.Ui().Style();
	const bool on = m->enabled;

	using MI = ui::icons::MaterialIcons;
	const auto line = [](std::string text, bool muted = false) {
		ui::WidgetBuilder l = ui::Label(text).Ellipsis().Tooltip(text).Class("keyrow");
		if (muted)
			l.Class("muted");
		return l;
	};
	ui::WidgetBuilder scripts = ui::Column().Gap(0);
	scripts.Child(line(std::format("{} · {}{}", i18n::TrN("ui.count.blocks", int64_t(m->blockCount)), i18n::TrN("ui.count.scripts", int64_t(m->sources.size())), m->hasConfig ? " · config.json" : ""), true));
	for (const auto &sc : m->sources)
		scripts.Child(line(fs::relative(sc, m->directory).string()));
	ui::WidgetBuilder left = ui::Column().Class("page").Gap(14);
	left.Child(GroupCard("moddetail.sec.desc", MI::INFO,
						 ui::Column().Child(ui::Label(m->description.empty() ? std::string(ui::Tr("studio.no.description")) : m->description).WordWrap().Class("keyrow"))));
	left.Child(GroupCard("moddetail.sec.content", MI::CATEGORY, std::move(scripts)));
	if (!m->tags.empty()) {
		ui::WidgetBuilder tags = ui::Row().Gap(6).Wrap().Class("keyrow");
		for (const auto &t : m->tags) {
			const std::string key = "plugin.tag." + t; // étiquette courante : traduite ; une autre s'affiche telle quelle
			tags.Child(ui::Badge(ui::I18n().Contains(key) ? std::string(ui::Tr(key)) : t, th.info));
		}
		left.Child(GroupCard("moddetail.sec.tags", MI::LIGHTBULB, ui::Column().Child(std::move(tags))));
	}

	ui::WidgetBuilder deps = ui::Column().Gap(0);
	if (m->dependencies.empty() && m->optionalDependencies.empty())
		deps.Child(line(std::string(ui::Tr("ui.none")), true));
	const auto dependency = [&](const std::string &id, bool optional) {
		const voxel::PluginInfo *dep = find(id);
		const std::string_view state = !dep ? "ui.missing" : dep->enabled ? "ui.plugins.state.dependency_on" : "ui.disabled";
		const sdl3::Color color = dep && dep->enabled ? th.success : optional ? th.textDim : dep ? th.warning : th.danger; // une facultative peut manquer
		deps.Child(ui::Row().Class("keyrow").Gap(10).AlignItems(ui::Align::Center).Children({
			ui::Label(dep ? dep->name : id).Grow().Ellipsis(),
			optional ? ui::Label(ui::Tr("plugin.dependency.optional")).Class("muted").FontSize(12) : ui::WidgetBuilder(ui::Box()),
			ui::Badge(std::string(ui::Tr(state)), color),
		}));
	};
	for (const std::string &d : m->dependencies)
		dependency(d, false);
	for (const std::string &d : m->optionalDependencies)
		dependency(d, true);
	ui::WidgetBuilder params = ui::Column().Gap(0);
	if (m->settings.empty())
		params.Child(line(std::string(ui::Tr("ui.none.2")), true));
	for (const auto &st : m->settings)
		params.Child(line(st.label));
	ui::WidgetBuilder info = ui::Column().Gap(0);
	for (const auto &[k, v] : std::initializer_list<std::pair<std::string_view, std::string>>{
			 {"ui.identifier", m->id}, {"schema.plugin.kind", style::PluginKindLabel(*m)}, {"ui.version", m->version}, {"ui.priority", std::to_string(m->priority)}, {"ui.folder.2", m->directory.string()}})
		info.Child(InfoRow(k, v));
	ui::WidgetBuilder right = ui::Column().Class("page").Gap(14);
	right.Child(GroupCard("moddetail.sec.deps", MI::EXTENSION, std::move(deps)));
	right.Child(GroupCard("moddetail.sec.settings", MI::TUNE, std::move(params)));
	right.Child(GroupCard("moddetail.sec.info", MI::MEMORY, std::move(info)));

	return ui::Modal().Title(m->name).Id("moddetail").OnClose([&app] { app.screen = Screen::Plugins; }).Width(1000).Height(680)
		.Child(ui::Column().Gap(12).Children({
			ui::Text(i18n::Fmt("ui.plugins.author_id", m->author.empty() ? std::string(ui::Tr("ui.plugins.unknown_author")) : m->author, m->id)).Class("muted").FontSize(13),
			ui::Row().Gap(8).Children({
				ui::Badge(m->category.empty() ? ui::Tr("ui.plugins.default_category") : std::string_view(m->category), th.info),
				ui::Badge(style::PluginKindLabel(*m), th.info),
				ui::Badge(style::PluginStateText(plugins, *m), style::PluginStateColor(th, *m)),
				ui::Spacer(),
				ui::Button("").Id("moddetail.config").Disabled(m->settings.empty()).OnClick([&app] {
					app.pluginDraft = app.pluginSettings;
					app.pluginReturn = Screen::PluginDetail;
					app.screen = Screen::PluginSettings;
				}),
				!style::PluginSwitchable(*m)
					? ui::WidgetBuilder(ui::Box())
					: (on ? ui::DangerButton(ui::Tr("ui.plugins.disable")).Id("moddetail.toggle").OnClick([&app, id = m->id] { app.TogglePlugin(id, false); })
						  : ui::PrimaryButton(ui::Tr("ui.plugins.enable")).Id("moddetail.toggle").OnClick([&app, id = m->id] { app.TogglePlugin(id, true); })),
			}),
			ui::Row().Gap(18).Grow().Children({
				ui::Scroll().Grow().Child(std::move(left)),
				ui::Scroll().Grow().Child(std::move(right)),
			}),
		}));
}

} // namespace

void App::BuildFormScreens() {
	formsUi = style::MakeUi(Ui(), Window().GetId());
	// L'arbre est (re)construit à chaque changement d'écran dans `SyncFormScreens`.
}

void App::SyncFormScreens() {
	if (!formsUi)
		return;
	// (Re)construit la modale de l'écran actif quand il change (données fraîches) ou que la langue
	// change (les textes composés ne sont pas retraduits par leur `Id`).
	static uint64_t language = 0;
	const bool translated = std::exchange(language, ui::I18n().Version()) != ui::I18n().Version();
	if (screen != m_builtForm || formsDirty || translated) {
		if (screen != m_builtForm) { // on entre dans l'écran : rien en cours
			renameFolder.clear();
			deleteFolder.clear();
		}
		formsDirty = false;
		m_builtForm = screen;
		g_tracked.clear();
		switch (screen) {
		case Screen::Settings: formsUi->Root(BuildSettingsModal(*this)); break;
		case Screen::NewWorld: formsUi->Root(BuildNewWorldModal(*this)); break;
		case Screen::WorldSettings: formsUi->Root(BuildWorldSettingsModal(*this)); break;
		case Screen::PluginSettings: formsUi->Root(BuildPluginSettingsModal(*this)); break;
		case Screen::PluginDetail: formsUi->Root(BuildPluginDetailModal(*this)); break;
		case Screen::Worlds: formsUi->Root(BuildWorldsModal(*this)); break;
		case Screen::Plugins: formsUi->Root(BuildPluginsModal(*this)); break;
		case Screen::Paused: formsUi->Root(client ? BuildRemotePauseModal(*this) : BuildPauseModal(*this)); break;
		case Screen::Multiplayer: formsUi->Root(BuildMultiplayerModal(*this)); break;
		case Screen::Connecting: formsUi->Root(BuildConnectingModal(*this)); break;
		case Screen::Features:
			formsUi->Root(BuildFeaturesModal(*this));
			if (game) // textes libres : posés une fois (pas de resynchronisation pendant la saisie)
				for (const Feature &f : game->Features().All())
					for (const FeatureParam &p : f.params)
						if (p.value->IsString() && p.options.empty())
							if (ui::Widget w = formsUi->Find(FeatureWidget(f.id, p.key)))
								w.SetText(std::string(p.value->AsString()));
			break;
		default: break;
		}
	}
	// Synchronisations par image (flèches « valeur par défaut », curseurs entiers, catégories, choix indexés).
	for (const TrackedSetting &t : g_tracked) {
		if (ui::Widget w = formsUi->Find(t.id + ".reset"))
			w.SetEnabled(!t.isDefault());
		if (t.value)
			if (ui::Widget w = formsUi->Find(t.id + ".slider"))
				w.SetValue(t.value());
	}
	switch (screen) {
	case Screen::Worlds: // recherche et filtre : cartes masquées sans reconstruire (la saisie reste active)
		for (size_t i = 0; i < worldList.size(); ++i)
			if (ui::Widget w = formsUi->Find(std::format("world.card.{}", i)))
				w.SetHidden(!WorldMatches(worldList[i].settings, worldQuery) ||
							(worldMode > 0 && worldList[i].settings.gameMode != worldMode - 1));
		break;
	case Screen::Settings: {
		for (int i = 0; i < 5; ++i) {
			if (ui::Widget w = formsUi->Find(std::format("settings.cat.{}", i)))
				w.SetHidden(settingsCategory != i);
			if (ui::Widget w = formsUi->Find(std::format("settings.tabs.{}", i)))
				w.SetChecked(settingsCategory == i);
		}
		break;
	}
	case Screen::NewWorld: {
		const WorldSettings &w = newWorld;
		if (ui::Widget c = formsUi->Find("newworld.daylen.combo"))
			c.SetSelectedIndex(IndexOf(kDayLengthValues, 4, w.dayLengthMinutes));
		if (ui::Widget c = formsUi->Find("newworld.start.combo"))
			c.SetSelectedIndex(StartTimeIndex(w.startTime));
		if (ui::Widget b = formsUi->Find("newworld.create"))
			b.SetEnabled(!w.name.empty());
		if (ui::Widget t = formsUi->Find("newworld.folder"))
			t.SetText(w.name.empty() ? std::string{} : ui::TrArg("ui.folder", (WorldsDir() / WorldFolderName(w.name)).string()));
		if (ui::Widget t = formsUi->Find("newworld.summary"))
			t.SetText(std::format("{} · {} · {}", w.name.empty() ? std::string(ui::Tr("ui.unnamed")) : w.name, ui::Tr(kGameModes[size_t(parameters::world::kGameMode.Clamp(w.gameMode))]),
								  ui::Tr(kGenerators[size_t(parameters::world::kGenerator.Clamp(w.generator))])));
		break;
	}
	case Screen::PluginSettings: {
		if (const voxel::PluginInfo *m = content.plugins.Find(selectedPlugin)) {
			for (const voxel::PluginSetting &s : m->settings) {
				const dataio::NodePtr cur = pluginDraft.Get(*m, s);
				const std::string id = "pluginsettings." + s.id;
				if (s.type == "bool") {
					if (ui::Widget w = formsUi->Find(id + ".sw"))
						w.SetChecked(cur->AsBool());
				} else if (s.type == "string") {
					if (ui::Widget w = formsUi->Find(id + ".edit"))
						w.SetText(std::string(cur->AsString()));
				} else if (ui::Widget w = formsUi->Find(id + ".slider")) {
					w.SetValue(float(cur->AsNumber()));
				}
			}
		}
		break;
	}
	case Screen::Features: {
		if (!game)
			break;
		const FeatureRegistry &reg = game->Features();
		for (const Feature &f : reg.All()) {
			if (ui::Widget w = formsUi->Find(FeatureWidget(f.id)))
				w.SetChecked(f.enabled);
			const bool active = reg.Enabled(f.id);
			for (const FeatureParam &p : f.params) {
				const std::string wid = FeatureWidget(f.id, p.key);
				if (ui::Widget row = formsUi->Find(wid + ".row"))
					row.SetEnabled(active);
				ui::Widget w = formsUi->Find(wid);
				if (!w)
					continue;
				if (p.value->IsBool())
					w.SetChecked(p.value->AsBool());
				else if (p.value->IsNumber())
					w.SetValue(float(p.value->AsNumber()));
				else if (!p.options.empty()) {
					const auto it = std::ranges::find(p.options, std::string(p.value->AsString()));
					w.SetSelectedIndex(it == p.options.end() ? 0 : int(it - p.options.begin()));
				}
			}
		}
		break;
	}
	default: break;
	}
}

void App::PresentFormScreens(const sdl3::FRect &area, float dt) {
	if (formsUi)
		formsUi->Present(dt, area);
}

} // namespace voxelia
