// Voxelia — écrans de formulaire en interface **retenue** (factory builder) : Paramètres,
// Créer un nouveau monde, Paramètres du monde.
//
// Motif à généraliser : le contenu est décrit par des builders (`ui::SettingRow`,
// `ui::Slider`, `ui::Switch`, `ui::ComboBox`, `ui::Heading`, `ui::Modal`), le style général
// vient d'un CSS statique (`ui_style.hpp`, `ui::StyleSheet::Parse`) et les textes sont
// traduits par leur `Id` (`ui::I18n` → `ui::Ui::SetTranslator`).
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include <ui/icons.hpp>
#include <ui/retained.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

namespace {

constexpr std::string_view kCategoryTabs[] = {"Graphismes", "Commandes", "Audio", "Interface", "Performances"};
constexpr ui::icons::MaterialIcons kCategoryIcons[] = {ui::icons::MaterialIcons::MONITOR, ui::icons::MaterialIcons::SPORTS_ESPORTS,
													   ui::icons::MaterialIcons::VOLUME_UP, ui::icons::MaterialIcons::DASHBOARD,
													   ui::icons::MaterialIcons::SPEED};
constexpr float kControlW = 260.f; ///< largeur commune des contrôles (colonne alignée à droite)

[[nodiscard]] char32_t Icon(ui::icons::MaterialIcons i) { return ui::icons::Codepoint(i); }

/// Groupe de réglages : en-tête de section (icône, titre en capitales, filet) puis carte des lignes.
ui::WidgetBuilder Group(const char *id, std::string_view title, ui::icons::MaterialIcons icon, std::initializer_list<ui::WidgetBuilder> rows) {
	return ui::Column().Gap(6).Children({ui::Section(title, Icon(icon)).Id(id), ui::Column().Class("card").Gap(0).Children(rows)});
}

/// Variante pour un contenu construit dynamiquement (`card` : colonne d'éléments).
ui::WidgetBuilder GroupCard(std::string id, std::string_view title, ui::icons::MaterialIcons icon, ui::WidgetBuilder card) {
	return ui::Column().Gap(6).Children({ui::Section(title, Icon(icon)).Id(std::move(id)), std::move(card).Class("card")});
}

/// Ligne de réglage entier : le `Slider` retenu lie un `float` ; `OnChange` arrondit,
/// `SyncFormScreens` relit la valeur (réinitialisation « Valeurs par défaut »).
ui::WidgetBuilder IntSetting(const char *id, int &field, float min, float max, std::string_view title, std::string_view desc,
							 std::string_view suffix = {}) {
	return ui::SettingRow(title, desc).Id(id).Child(
		ui::Slider(min, max).Id(std::string(id) + ".slider").ShowValue(0, suffix).OnChange([&field](float v) { field = int(std::lround(v)); }).Width(kControlW));
}

/// Ligne de réglage flottant (liée directement), valeur affichée avec `decimals` décimales.
ui::WidgetBuilder FloatSetting(const char *id, float &field, float min, float max, std::string_view title, std::string_view desc, int decimals = 2,
							   std::string_view suffix = {}) {
	return ui::SettingRow(title, desc).Id(id).Child(ui::Slider(min, max).Bind(field).ShowValue(decimals, suffix).Width(kControlW));
}

/// Ligne de réglage booléen (interrupteur).
ui::WidgetBuilder BoolSetting(const char *id, bool &field, std::string_view title, std::string_view desc) {
	return ui::SettingRow(title, desc).Id(id).Child(ui::Switch().Bind(field));
}

// ── Catégories ─────────────────────────────────────────────────────────────

ui::WidgetBuilder GraphicsCategory(App &app) {
	Settings &s = app.draft;
	return ui::Column().Gap(14).Children({
		Group("settings.sec.display", "Affichage", ui::icons::MaterialIcons::MONITOR, {
			IntSetting("settings.viewDistance", s.viewDistance, 2.f, 24.f, "Distance de vue", "Rayon horizontal des chunks chargés et affichés."),
			IntSetting("settings.verticalDistance", s.verticalDistance, 1.f, 6.f, "Distance verticale", "Couches de chunks au-dessus et au-dessous du joueur."),
			FloatSetting("settings.fov", s.fov, 50.f, 110.f, "Champ de vision", "", 0, "°"),
			BoolSetting("settings.vsync", s.vsync, "Synchronisation verticale", "Limite les images par seconde au rafraîchissement de l'écran."),
		}),
		Group("settings.sec.ambiance", "Ambiance", ui::icons::MaterialIcons::WB_SUNNY, {
			FloatSetting("settings.fogStart", s.fogStart, 0.1f, 0.95f, "Début du brouillard", "Fraction de la distance de vue où le brouillard commence."),
			FloatSetting("settings.brightness", s.brightness, 0.5f, 1.6f, "Luminosité", ""),
			FloatSetting("settings.textureLod", s.textureLodInterval, 2.f, 64.f, "Distance de détail des textures",
						 "Au-delà de N blocs, on saute un pixel de plus tous les N blocs (plus la valeur est grande, plus les textures restent nettes loin).", 0),
			FloatSetting("settings.reflections", s.reflectionBounces, 0.f, 6.f, "Réflexions (rebonds)",
						 "Intensité des reflets sur les matériaux réfléchissants (métaux, verre, glace).", 1),
		}),
		Group("settings.sec.entities", "Entités", ui::icons::MaterialIcons::PETS, {
			BoolSetting("settings.showEntities", s.showEntities, "Afficher les entités", "Créatures et objets mobiles."),
			IntSetting("settings.entityRadius", s.entityRenderRadius, 0.f, 6.f, "Rayon d'affichage des entités", "En chunks autour du joueur."),
			IntSetting("settings.maxEntities", s.maxEntities, 8.f, 256.f, "Maximum d'entités",
					   "Nombre maximal de pnj, animaux et monstres qui peuvent apparaître autour du joueur."),
		}),
	});
}

ui::WidgetBuilder ControlsCategory(App &app) {
	Settings &s = app.draft;
	// Raccourcis : touche(s) à gauche, action à droite.
	const auto key = [](const char *id, std::string_view keys, std::string_view action) {
		return ui::Row().Class("keyrow").Gap(12).AlignItems(ui::Align::Center).Children({
			ui::Label(keys).Class("key").Width(200),
			ui::Label(action).Id(id).Class("muted").Grow().Ellipsis(),
		});
	};
	return ui::Column().Gap(14).Children({
		Group("settings.sec.mouse", "Souris", ui::icons::MaterialIcons::MOUSE, {
			FloatSetting("settings.sensitivity", s.sensitivity, 0.5f, 8.f, "Sensibilité", ""),
			BoolSetting("settings.invertY", s.invertY, "Inverser l'axe vertical", ""),
		}),
		Group("settings.sec.movement", "Déplacement", ui::icons::MaterialIcons::DIRECTIONS_RUN, {
			FloatSetting("settings.flySpeed", s.flySpeed, 4.f, 40.f, "Vitesse de vol", "Blocs par seconde.", 0),
			FloatSetting("settings.sprintSpeed", s.sprintFlySpeed, 10.f, 120.f, "Vitesse de vol rapide", "Avec Ctrl.", 0),
		}),
		Group("settings.sec.keys", "Touches", ui::icons::MaterialIcons::KEYBOARD, {
			key("settings.key.move", "ZQSD / WASD", "se déplacer"),
			key("settings.key.updown", "Espace / Maj", "monter, sauter / descendre, s'accroupir"),
			key("settings.key.sprint", "Ctrl / double-W", "courir"),
			key("settings.key.use", "Clic gauche / droit / E", "casser / poser / utiliser"),
			key("settings.key.pick", "Clic du milieu", "prélever le bloc visé dans la barre d'outils"),
			key("settings.key.drop", "Q / Ctrl+Q", "jeter un objet / toute la pile"),
			key("settings.key.hotbar", "1–9, molette", "barre d'outils"),
			key("settings.key.fly", "F / double-Espace", "vol"),
			key("settings.key.hud", "F1", "masquer / afficher l'interface"),
			key("settings.key.console", "T, Entrée, /", "console"),
			key("settings.key.fkeys", "F2 · F3 · F4 · F5", "capture · statistiques · éditeur · sauvegarde"),
			key("settings.key.studio", "F10 · F11", "Voxelia Studio · plein écran"),
		}),
	});
}

ui::WidgetBuilder AudioCategory(App &app) {
	Settings &s = app.draft;
	// Volume en pourcentage, appliqué immédiatement (aperçu) ; « Annuler » rétablit l'ancien.
	const auto volume = [&app, &s](const char *id, float &field, std::string_view title) {
		return ui::SettingRow(title, "").Id(id).Child(ui::Slider(0.f, 1.f).Bind(field).ShowValue(2).Width(kControlW).OnChange([&app, &s](float) {
			app.audio.SetVolumes(s.masterVolume, s.musicVolume, s.effectsVolume);
		}));
	};
	return ui::Column().Gap(14).Children({
		Group("settings.sec.volumes", "Volumes", ui::icons::MaterialIcons::VOLUME_UP, {
			volume("settings.masterVolume", s.masterVolume, "Volume général"),
			volume("settings.musicVolume", s.musicVolume, "Musique"),
			volume("settings.effectsVolume", s.effectsVolume, "Effets et interface"),
		}),
		Group("settings.sec.music", "Musique", ui::icons::MaterialIcons::MUSIC_NOTE, {
			BoolSetting("settings.menuMusic", s.menuMusic, "Musique dans les menus", "Thème principal derrière les menus."),
			BoolSetting("settings.shuffleMusic", s.shuffleMusic, "Lecture aléatoire en jeu", "Sinon, les pistes s'enchaînent dans l'ordre."),
			ui::SettingRow("Piste en cours", "").Id("settings.track").Child(
				ui::Button("Piste suivante").Id("settings.nextTrack").Width(kControlW).OnClick([&app] { app.audio.Next(); })),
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
		Group("settings.sec.interface", "Interface", ui::icons::MaterialIcons::DASHBOARD, {
			ui::SettingRow("Langue", "Appliquée à l'enregistrement des paramètres.")
				.Id("settings.language")
				.Child(ui::ComboBox().Id("settings.language.combo").Options(std::move(languages)).SelectedIndex(current).Width(kControlW).OnIndexChanged([&app](int i) {
					app.draft.language = i <= 0 ? std::string() : i18n::Languages()[size_t(i - 1)].code;
				})),
			FloatSetting("settings.uiScale", s.uiScale, 0.75f, 1.75f, "Échelle de l'interface", "Multiplie l'échelle de l'écran.", 2, "×"),
			BoolSetting("settings.showDebug", s.showDebug, "Statistiques de débogage (F3)", ""),
			BoolSetting("settings.showTips", s.showTips, "Astuces du menu", ""),
			BoolSetting("settings.menuBackground", s.menuBackground, "Monde animé derrière les menus",
						"Un monde de démonstration tourne lentement en arrière-plan."),
		}),
		Group("settings.sec.gameplay", "Jouabilité", ui::icons::MaterialIcons::SPORTS_ESPORTS, {
			ui::SettingRow("Difficulté", "Difficile : les créatures ont plus de vie et infligent plus de dégâts (exposé aux scripts via game.difficulty).")
				.Id("settings.difficulty")
				.Child(ui::ComboBox().Id("settings.difficulty.combo").Options({"Normale", "Difficile"}).Bind(s.difficulty).Width(kControlW)),
		}),
	});
}

ui::WidgetBuilder PerformanceCategory(App &app) {
	Settings &s = app.draft;
	return ui::Column().Gap(14).Children({
		Group("settings.sec.simulation", "Simulation", ui::icons::MaterialIcons::PETS, {
			IntSetting("settings.simDistance", s.simulationDistance, 1.f, 12.f, "Distance de simulation", "Chunks où les créatures bougent."),
			IntSetting("settings.queryRadius", s.entityQueryRadius, 0.f, 6.f, "Rayon de recherche d'entités", "Chunks voisins interrogés par la grille spatiale."),
		}),
		Group("settings.sec.loading", "Chargement", ui::icons::MaterialIcons::MEMORY, {
			IntSetting("settings.maxLoads", s.maxPendingLoads, 4.f, 256.f, "Chargements simultanés", "Requêtes base / génération en vol sur le pool."),
			IntSetting("settings.maxMeshes", s.maxPendingMeshes, 2.f, 128.f, "Maillages simultanés", ""),
			IntSetting("settings.uploadBudget", s.uploadBudgetMB, 1.f, 128.f, "Budget de téléversement GPU", "Par image.", " Mo"),
		}),
	});
}

ui::WidgetBuilder BuildSettingsModal(App &app) {
	// Navigation latérale (icône + nom de la catégorie) ; la catégorie active est mise en
	// évidence par `SyncFormScreens`, le contenu défile à droite.
	ui::WidgetBuilder nav = ui::Column().Class("nav").Gap(4).Width(210);
	for (int i = 0; i < 5; ++i)
		nav.Child(ui::Selectable(kCategoryTabs[size_t(i)]).Id(std::format("settings.tabs.{}", i)).Icon(Icon(kCategoryIcons[size_t(i)])).Height(40).OnClick([&app, i] {
			app.settingsCategory = i;
			if (ui::Widget scroll = app.formsUi->Find("settings.scroll"))
				scroll.Get()->scroll.y = 0.f; // nouvelle catégorie : en haut
		}));
	nav.Child(ui::Spacer());
	nav.Child(ui::Label(std::format("Voxelia {}", kVersion)).Class("muted").FontSize(12));
	return ui::Modal().Title("Paramètres").Id("settings").OnClose([&app] {
		app.audio.SetVolumes(app.settings.masterVolume, app.settings.musicVolume, app.settings.effectsVolume);
		app.screen = app.settingsReturn;
	})
		.Width(980).Height(680)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("Graphismes, commandes, audio, interface et performances").Id("settings.subtitle").Class("muted").FontSize(13),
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
				ui::Button("Valeurs par défaut").Id("settings.defaults").OnClick([&app] {
					const std::string lastWorld = app.draft.lastWorld;
					const auto disabled = app.draft.disabledMods;
					const std::string language = app.draft.language;
					app.draft = Settings{};
					app.draft.lastWorld = lastWorld;
					app.draft.disabledMods = disabled;
					app.draft.language = language;
					app.audio.SetVolumes(app.draft.masterVolume, app.draft.musicVolume, app.draft.effectsVolume);
				}),
				ui::Spacer(),
				ui::Button("Annuler").Id("settings.cancel").OnClick([&app] {
					app.audio.SetVolumes(app.settings.masterVolume, app.settings.musicVolume, app.settings.effectsVolume);
					app.screen = app.settingsReturn;
				}),
				ui::PrimaryButton("Enregistrer").Id("settings.save").OnClick([&app] {
					app.settings = app.draft;
					app.ApplySettings();
					app.settings.Save(app.settingsFile);
					app.Ui().Notify("Paramètres enregistrés", app.Ui().Style().success);
					app.screen = app.settingsReturn;
				}),
			}),
		}));
}

} // namespace

// ── Aides réutilisables pour les formulaires ───────────────────────────────

namespace {

/// Ligne de saisie de texte.
ui::WidgetBuilder TextSetting(const char *id, std::string &field, std::string_view title, std::string_view desc,
							  std::string_view placeholder) {
	return ui::SettingRow(title, desc).Id(id).Child(
		ui::LineEdit().Bind(field).Placeholder(std::string(placeholder)).Width(kControlW));
}

/// Ligne de choix (index lié directement).
ui::WidgetBuilder ChoiceSetting(const char *id, int &index, std::initializer_list<std::string_view> options,
								std::string_view title, std::string_view desc) {
	return ui::SettingRow(title, desc).Id(id).Child(
		ui::ComboBox().Id(std::string(id) + ".combo").Options(options).Bind(index).Width(kControlW));
}

/// Ligne d'information (libellé / valeur) pour les paramètres figés d'un monde.
ui::WidgetBuilder InfoRow(std::string_view label, std::string value) {
	return ui::Row().Class("keyrow").Gap(10).AlignItems(ui::Align::Center).Children({
		ui::Label(ui::Tr(label)).Class("muted").Width(190),
		ui::Label(value).Ellipsis().Grow().Tooltip(value),
	});
}

/// Ligne « graine » : champ de saisie + bouton de graine aléatoire.
ui::WidgetBuilder SeedRow(App &app) {
	return ui::SettingRow("Graine", "Un même nombre redonne le même monde.").Id("newworld.seed").Child(
		ui::Row().Gap(8).Children({
			ui::LineEdit().Bind(app.newSeedText).Width(kControlW - 44.f),
			ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::REFRESH)).Tooltip("Nouvelle graine aléatoire").OnClick([&app] {
				app.newSeedText = std::to_string(core::Mix64(sdl3::GetTicksMS() ^ core::HashString(app.newSeedText)) % 1000000000);
			}),
		}));
}

/// Ligne « générateur de mod » : générateurs déclarés par les mods activés (mod.json).
ui::WidgetBuilder ModGeneratorRow(App &app) {
	std::vector<std::string> names{"Aucun"};
	std::vector<const voxel::ModGenerator *> generators{nullptr};
	for (const voxel::ModInfo &m : app.content.mods.Mods())
		if (m.enabled)
			for (const voxel::ModGenerator &g : m.generators) {
				names.push_back(std::format("{} ({})", g.name, m.name));
				generators.push_back(&g);
			}
	int current = 0;
	for (size_t i = 1; i < generators.size(); ++i)
		if (generators[i]->id == app.newWorld.scriptGenerator)
			current = int(i);
	return ui::SettingRow("Générateur de mod", "Terrain écrit en script par un mod (îles flottantes…), appliqué après le type de génération.")
		.Id("newworld.modgen")
		.Child(ui::ComboBox().Id("newworld.modgen.combo").Options(std::move(names)).SelectedIndex(current)
				   .OnChange([&app, generators](int idx) {
					   if (idx <= 0 || size_t(idx) >= generators.size())
						   app.newWorld.scriptGenerator.clear();
					   else
						   UseModGenerator(app.newWorld, *generators[size_t(idx)]);
				   })
				   .Width(kControlW));
}

// ── « Créer un nouveau monde » ────────────────────────────────────────────

ui::WidgetBuilder BuildNewWorldModal(App &app) {
	WorldSettings &w = app.newWorld;
	using MI = ui::icons::MaterialIcons;
	ui::WidgetBuilder left = ui::Column().Class("page").Gap(14).Children({
		Group("newworld.sec.general", "Général", MI::TEXT_FIELDS, {
			TextSetting("newworld.name", w.name, "Nom du monde", "Nom affiché dans la liste des mondes.", "Nouveau monde"),
			TextSetting("newworld.desc", w.description, "Description", "Facultative.", "Une vallée paisible, un défi de survie…"),
		}),
		Group("newworld.sec.rules", "Mode de jeu et règles", MI::GAVEL, {
			ChoiceSetting("newworld.gamemode", w.gameMode, {kGameModes[0], kGameModes[1]}, "Mode de jeu",
						  "Survie : gravité et marche. Créatif : vol et blocs illimités."),
			ChoiceSetting("newworld.difficulty", w.difficulty, {kDifficulties[0], kDifficulties[1], kDifficulties[2]}, "Difficulté",
						  "Paisible : aucun monstre. Difficile : monstres plus nombreux et plus résistants."),
			ui::SettingRow("Commandes et triche", "Autorise /tp, /time, /summon, /fly (modifiable plus tard).").Id("newworld.cheats").Child(ui::Switch().Bind(w.cheats)),
		}),
		Group("newworld.sec.gen", "Génération du terrain", MI::TERRAIN, {
			ChoiceSetting("newworld.generator", w.generator, {kGenerators[0], kGenerators[1], kGenerators[2], kGenerators[3], kGenerators[4]},
						  "Type de génération", "Biomes et relief, monde plat, relief amplifié, archipel, ou vide pour un générateur de mod."),
			ModGeneratorRow(app),
			SeedRow(app),
			ui::SettingRow("Relief", "Amplitude des collines et des montagnes.").Id("newworld.relief").Child(
				ui::Slider(0.2f, 2.5f).Bind(w.relief).ShowValue(2, "×").Width(kControlW)),
			ui::SettingRow("Arbres", "Forêts, taïgas et cactus.").Id("newworld.trees").Child(ui::Switch().Bind(w.trees)),
		}),
	});
	ui::WidgetBuilder right = ui::Column().Class("page").Gap(14).Children({
		Group("newworld.sec.creatures", "Créatures et événements", MI::PETS, {
			ui::SettingRow("Apparition des créatures", "Moutons, renards et lamas dans les chunks générés.").Id("newworld.creatures").Child(ui::Switch().Bind(w.creatures)),
		}),
		Group("newworld.sec.time", "Temps", MI::SCHEDULE, {
			ui::SettingRow("Cycle jour / nuit", "Le soleil avance ; désactivé, l'heure reste figée.").Id("newworld.daycycle").Child(ui::Switch().Bind(w.dayCycle)),
			ui::SettingRow("Durée d'une journée", "Durée réelle d'un cycle jour / nuit.").Id("newworld.daylen").Child(
				ui::ComboBox().Id("newworld.daylen.combo").Options({kDayLengths[0], kDayLengths[1], kDayLengths[2], kDayLengths[3]})
					.OnChange([&w](int idx) { w.dayLengthMinutes = kDayLengthValues[idx]; }).Width(kControlW)),
			ui::SettingRow("Heure de départ", "Moment de la journée à la création.").Id("newworld.start").Child(
				ui::ComboBox().Id("newworld.start.combo").Options({kStartTimes[0], kStartTimes[1], kStartTimes[2], kStartTimes[3]})
					.OnChange([&w](int idx) { w.startTime = kStartTimeValues[idx]; }).Width(kControlW)),
		}),
		Group("newworld.sec.summary", "Résumé", MI::INFO, {
			ui::Label("").Id("newworld.summary").WordWrap().Class("keyrow"),
			ui::Label("").Id("newworld.folder").Class("muted").FontSize(12).WordWrap().Class("keyrow"),
		}),
	});
	return ui::Modal().Title("Créer un nouveau monde").Id("newworld").OnClose([&app] { app.screen = Screen::Main; }).Width(1120).Height(700)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("Toutes les options se modifient plus tard, sauf la génération du terrain.").Id("newworld.subtitle").Class("muted").FontSize(13),
			ui::Row().Gap(18).Grow().Children({
				ui::Scroll().Grow().Child(std::move(left)),
				ui::Scroll().Grow().Child(std::move(right)),
			}),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Spacer(),
				ui::Button("Retour").Id("newworld.back").OnClick([&app] { app.screen = Screen::Main; }),
				ui::PrimaryButton("Créer le monde").Id("newworld.create").OnClick([&app] {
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
	return ui::Modal().Title(std::format("Paramètres du monde — {}", w.name)).Id("worldsettings").OnClose([&app, back] { app.screen = back; }).Width(860).Height(680)
		.Child(ui::Column().Gap(8).Children({
			ui::Text(live ? "Partie en cours : les changements s'appliquent immédiatement." : std::format("Monde enregistré dans {}.", app.WorldsDir().string()))
				.Id("worldsettings.subtitle").Class("muted").FontSize(13),
			ui::Scroll().Grow().Child(ui::Column().Class("page").Gap(14).Children({
				Group("worldsettings.sec.general", "Général", ui::icons::MaterialIcons::TEXT_FIELDS, {
					TextSetting("worldsettings.name", w.name, "Nom du monde", "", ""),
					TextSetting("worldsettings.desc", w.description, "Description", "", ""),
				}),
				Group("worldsettings.sec.rules", "Mode de jeu et règles", ui::icons::MaterialIcons::GAVEL, {
					ChoiceSetting("worldsettings.gamemode", w.gameMode, {kGameModes[0], kGameModes[1]}, "Mode de jeu",
								  "Survie : gravité et marche. Créatif : vol et blocs illimités."),
					ChoiceSetting("worldsettings.difficulty", w.difficulty, {kDifficulties[0], kDifficulties[1], kDifficulties[2]}, "Difficulté",
								  "Paisible : aucun monstre. Difficile : monstres plus nombreux et plus résistants."),
					ui::SettingRow("Commandes et triche", "Autorise /tp, /time, /summon, /fly.").Id("worldsettings.cheats").Child(ui::Switch().Bind(w.cheats)),
				}),
				Group("worldsettings.sec.time", "Temps", ui::icons::MaterialIcons::SCHEDULE, {
					ui::SettingRow("Cycle jour / nuit", "Le soleil avance ; désactivé, l'heure reste figée.").Id("worldsettings.daycycle").Child(ui::Switch().Bind(w.dayCycle)),
					ui::SettingRow("Durée d'une journée", "Durée réelle d'un cycle jour / nuit.").Id("worldsettings.daylen").Child(
						ui::ComboBox().Id("worldsettings.daylen.combo").Options({kDayLengths[0], kDayLengths[1], kDayLengths[2], kDayLengths[3]})
							.SelectedIndex(IndexOf(kDayLengthValues, 4, w.dayLengthMinutes))
							.OnChange([&w](int idx) { w.dayLengthMinutes = kDayLengthValues[idx]; }).Width(kControlW)),
				}),
				Group("worldsettings.sec.gen", "Génération (figée à la création)", ui::icons::MaterialIcons::TERRAIN, {
					InfoRow("Type", std::string(ui::Tr(kGenerators[size_t(std::clamp(w.generator, 0, 4))]))),
					InfoRow("Graine", std::to_string(w.seed)),
					InfoRow("Relief", std::format("×{:.2f}", w.relief)),
					InfoRow("Créatures / arbres", std::format("{} / {}", ui::Tr(w.creatures ? "oui" : "non"), ui::Tr(w.trees ? "oui" : "non"))),
				}),
				Group("worldsettings.sec.data", "Données", ui::icons::MaterialIcons::STORAGE, {
					InfoRow("Créé le", w.created.empty() ? "?" : w.created),
					InfoRow("Dernière partie", w.lastPlayed.empty() ? std::string(ui::Tr("vox.never")) : w.lastPlayed),
					InfoRow("Temps de jeu", std::format("{} h {:02} min", int(w.playSeconds / 3600), int(std::fmod(w.playSeconds / 60, 60)))),
					InfoRow("Dossier", (app.WorldsDir() / app.editWorldFolder).string()),
				}),
			})),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Spacer(),
				ui::Button("Annuler").Id("worldsettings.cancel").OnClick([&app, back] { app.screen = back; }),
				ui::PrimaryButton("Enregistrer").Id("worldsettings.save").OnClick([&app, live, back] {
					if (live) {
						app.game->ApplyWorldSettings(app.editWorld);
						app.game->WorldInfo().Save(app.game->WorldDir());
					} else {
						app.editWorld.Save(app.WorldsDir() / app.editWorldFolder);
					}
					app.Ui().Notify("Paramètres du monde enregistrés", app.Ui().Style().success);
					app.screen = back;
				}),
			}),
		}));
}

// ── « Configuration » d'un mod (champs dynamiques lus dans le mod) ────────

ui::WidgetBuilder BuildModSettingsModal(App &app) {
	const voxel::ModInfo *m = app.content.mods.Find(app.selectedMod);
	if (!m)
		return ui::Modal();
	// Groupes, dans l'ordre de première apparition.
	std::vector<std::string> groups;
	for (const voxel::ModSetting &s : m->settings)
		if (std::find(groups.begin(), groups.end(), s.group) == groups.end())
			groups.push_back(s.group);

	ui::WidgetBuilder body = ui::Column().Class("page").Gap(14);
	for (const std::string &group : groups) {
		ui::WidgetBuilder card = ui::Column().Class("card").Gap(0);
		for (const voxel::ModSetting &s : m->settings) {
			if (s.group != group)
				continue;
			const std::string id = "modsettings." + s.id;
			const voxel::ModSetting *sp = &s;
			if (s.type == "bool") {
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(
					ui::Switch().Id(id + ".sw").OnClick([&app, m, sp]() {
						const dataio::NodePtr next = dataio::Node::MakeBool(!app.modDraft.Get(*m, *sp)->AsBool());
						if (next->Equals(sp->defaultValue))
							app.modDraft.Reset(m->id, sp->id);
						else
							app.modDraft.Set(m->id, sp->id, next);
					})));
			} else if (s.type == "int") {
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(
					ui::Slider(float(s.min), float(s.max)).Id(id + ".slider").OnChange([&app, m, sp](float v) {
						const dataio::NodePtr next = dataio::Node::MakeInt(int64_t(std::lround(v)));
						if (next->Equals(sp->defaultValue))
							app.modDraft.Reset(m->id, sp->id);
						else
							app.modDraft.Set(m->id, sp->id, next);
					}).ShowValue(0).Width(kControlW)));
			} else if (s.type == "string") {
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(
					ui::LineEdit().Id(id + ".edit").OnEdited([&app, m, sp]() {
						if (ui::Widget w = app.formsUi->Find("modsettings." + sp->id + ".edit")) {
							const dataio::NodePtr next = dataio::Node::MakeString(std::string(w.Get()->text));
							if (next->Equals(sp->defaultValue))
								app.modDraft.Reset(m->id, sp->id);
							else
								app.modDraft.Set(m->id, sp->id, next);
						}
					}).Width(kControlW)));
			} else { // float
				card.Child(ui::SettingRow(s.label, s.description).Id(id).Child(
					ui::Slider(float(s.min), float(s.max)).Id(id + ".slider").OnChange([&app, m, sp](float v) {
						const dataio::NodePtr next = dataio::Node::MakeFloat(std::round(double(v) * 100.0) / 100.0);
						if (next->Equals(sp->defaultValue))
							app.modDraft.Reset(m->id, sp->id);
						else
							app.modDraft.Set(m->id, sp->id, next);
					}).ShowValue(2).Width(kControlW)));
			}
		}
		body.Child(ui::Column().Gap(6).Children({
			ui::Section(group.empty() ? std::string_view("Général") : std::string_view(group), Icon(ui::icons::MaterialIcons::TUNE)).Id("modsettings.sec." + group),
			std::move(card),
		}));
	}
	return ui::Modal().Title(std::format("Configuration — {}", m->name)).Id("modsettings").OnClose([&app] { app.screen = app.modReturn; }).Width(900).Height(660)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("Valeurs par défaut pour tous les mondes").Id("modsettings.subtitle").Class("muted").FontSize(13),
			ui::Scroll().Grow().Child(std::move(body)),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Button("Valeurs par défaut").Id("modsettings.defaults").OnClick([&app, m] { app.modDraft.ResetMod(m->id); }),
				ui::Spacer(),
				ui::Button("Annuler").Id("modsettings.cancel").OnClick([&app] { app.screen = app.modReturn; }),
				ui::PrimaryButton("Enregistrer").Id("modsettings.save").OnClick([&app] {
					app.modSettings = app.modDraft;
					app.modSettings.Save(app.modSettingsFile);
					app.Ui().Notify(std::format("Paramètres de « {} » enregistrés", app.content.mods.Find(app.selectedMod)->name), app.Ui().Style().success);
					app.screen = app.modReturn;
				}),
			}),
		}));
}

// ── « Mondes » et « Mods » (listes) ───────────────────────────────────────

/// Item de menu contextuel simple (libellé + action).
ui::MenuItem Item(std::string label, std::function<void()> action) {
	ui::MenuItem m;
	m.label = std::move(label);
	m.action = std::move(action);
	return m;
}

/// Durée lisible : « 1 h 21 min ».
std::string PlayTime(double seconds) {
	const int minutes = int(seconds / 60.0);
	return minutes >= 60 ? std::format("{} h {:02} min", minutes / 60, minutes % 60) : std::format("{} min", minutes);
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
		title.Child(ui::PrimaryButton("Renommer").OnClick([&app, f] {
			if (auto r = RenameWorld(app.WorldsDir(), f, app.renameText); !r)
				app.Ui().Notify(r.Error(), app.Ui().Style().danger);
			app.renameFolder.clear();
			app.formsDirty = true;
		}));
		title.Child(ui::Button("Annuler").OnClick([&app] {
			app.renameFolder.clear();
			app.formsDirty = true;
		}));
	} else {
		title.Child(ui::Text(s.name).Bold().FontSize(16));
		title.Child(ui::Badge(ui::Tr(kGameModes[size_t(std::clamp(s.gameMode, 0, 1))]), s.gameMode == 1 ? sdl3::Rgba(90, 160, 255) : sdl3::Rgba(90, 200, 120)));
		if (s.gameMode == 0)
			title.Child(ui::Badge(ui::Tr(kDifficulties[size_t(std::clamp(s.difficulty, 0, 2))]), sdl3::Rgba(150, 160, 180)));
	}
	const std::string details = std::format("{} · {} · {} · {} {}", s.lastPlayed.empty() ? std::string(ui::Tr("vox.never.played")) : s.lastPlayed, PlayTime(s.playSeconds),
											SizeText(w.bytes), ui::Tr("vox.seed"), s.seed);
	ui::WidgetBuilder info = ui::Column().Gap(4).Grow().Children({
		std::move(title),
		ui::Label(details).Class("muted").FontSize(12).Ellipsis(),
		ui::Label(s.description.empty() ? std::string(ui::Tr(kGenerators[size_t(std::clamp(s.generator, 0, 4))])) : s.description).Class("muted").FontSize(12).Ellipsis(),
	});
	ui::WidgetBuilder actions = ui::Row().Gap(4).AlignItems(ui::Align::Center);
	if (deleting) { // confirmation sur place : rien ne disparaît par erreur
		actions.Child(ui::Label(ui::Tr("vox.delete.this.world")).FontSize(13));
		actions.Child(ui::DangerButton("Oui, supprimer").Id(std::format("world.{}.confirm", index)).OnClick([&app, f, s] {
			if (auto r = TrashWorld(app.WorldsDir(), f); r) {
				app.trashedWorld = r.Value();
				app.trashedFolder = f;
				app.Ui().Notify(std::format("« {} » est à la corbeille (Annuler en bas de la liste)", s.name), app.Ui().Style().warning);
			} else {
				app.Ui().Notify(r.Error(), app.Ui().Style().danger);
			}
			app.deleteFolder.clear();
			app.formsDirty = true;
		}));
		actions.Child(ui::Button("Non").OnClick([&app] {
			app.deleteFolder.clear();
			app.formsDirty = true;
		}));
	} else {
		actions.Child(tool(MI::TUNE, "Réglages du monde", "settings", [&app, f, s] {
			app.editWorld = s;
			app.editWorldFolder = f;
			app.screen = Screen::WorldSettings;
		}));
		actions.Child(tool(MI::EDIT, "Renommer", "rename", [&app, f, s] {
			app.renameFolder = f;
			app.renameText = s.name;
			app.deleteFolder.clear();
			app.formsDirty = true;
		}));
		actions.Child(tool(MI::CONTENT_COPY, "Dupliquer", "duplicate", [&app, f, s] {
			if (auto r = DuplicateWorld(app.WorldsDir(), f); r)
				app.Ui().Notify(std::format("« {} » dupliqué", s.name), app.Ui().Style().success);
			else
				app.Ui().Notify(r.Error(), app.Ui().Style().danger);
			app.formsDirty = true;
		}));
		actions.Child(tool(MI::DELETE, "Supprimer", "delete", [&app, f] {
			app.deleteFolder = f;
			app.renameFolder.clear();
			app.formsDirty = true;
		}));
		actions.Child(ui::PrimaryButton("Jouer").Id(std::format("world.{}.play", index)).OnClick([&app, f] { app.StartGame(f, std::nullopt); }));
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
		list.Child(ui::EmptyState(ui::icons::Codepoint(ui::icons::MaterialIcons::PUBLIC), "Aucun monde", "Créez votre premier monde avec le bouton « Nouveau monde »."));
	for (size_t i = 0; i < app.worldList.size(); ++i)
		list.Child(WorldCard(app, app.worldList[i], i));
	ui::WidgetBuilder footer = ui::Row().Class("footer").Gap(8).AlignItems(ui::Align::Center);
	footer.Child(ui::Label(std::format("{} · {}", app.worldList.size() == 1 ? std::string(ui::Tr("vox.1.world")) : std::format("{} {}", app.worldList.size(), ui::Tr("vox.worlds.2")), app.WorldsDir().string()))
					 .Class("muted").FontSize(12).Grow().Ellipsis());
	if (!app.trashedWorld.empty())
		footer.Child(ui::Button("Annuler la suppression").Id("worlds.undo").OnClick([&app] {
			if (auto r = RestoreWorld(app.trashedWorld, app.WorldsDir(), app.trashedFolder); !r)
				app.Ui().Notify(r.Error(), app.Ui().Style().danger);
			app.trashedWorld.clear();
			app.formsDirty = true;
		}));
	footer.Child(ui::Button("Fermer").OnClick([&app] { app.screen = Screen::Main; }));
	footer.Child(ui::PrimaryButton("Nouveau monde").Id("worlds.new").OnClick([&app] {
		app.newWorld = WorldSettings{};
		app.newWorld.seed = core::Mix64(sdl3::GetTicksMS()) % 1000000000;
		app.newSeedText = std::to_string(app.newWorld.seed);
		app.screen = Screen::NewWorld;
	}));
	return ui::Modal().Title("Mondes").Id("worlds").OnClose([&app] { app.screen = Screen::Main; }).Width(1040).Height(660)
		.Child(ui::Column().Gap(10).Children({
			ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
				ui::LineEdit().Id("worlds.search").Bind(app.worldQuery).Placeholder(std::string(ui::Tr("vox.search.name.description.seed"))).Grow(),
				ui::ComboBox().Id("worlds.sort").Options({"Dernière partie", "Nom", "Date de création", "Taille"}).SelectedIndex(int(app.worldSort))
					.OnChange([&app](int i) {
						app.worldSort = WorldSort(std::clamp(i, 0, 3));
						app.formsDirty = true;
					}).Width(190),
				ui::ComboBox().Id("worlds.mode").Options({"Tous les modes", "Survie", "Créatif"}).SelectedIndex(app.worldMode)
					.OnChange([&app](int i) { app.worldMode = i; }).Width(170),
			}),
			ui::Scroll().Grow().Child(std::move(list).Class("page")),
			ui::Separator(),
			std::move(footer),
		}));
}

ui::WidgetBuilder BuildModsModal(App &app) {
	auto &mods = app.content.mods.Mods();
	ui::WidgetBuilder list = ui::Column().Gap(4);
	for (const voxel::ModInfo &m : mods) {
		const bool on = !app.settings.disabledMods.contains(m.id);
		const std::string id = m.id;
		const std::string subtitle = std::format("{} · v{} · {} bloc(s) · {} script(s){}", m.author.empty() ? "inconnu" : m.author, m.version,
												 m.blockCount, m.scripts.size(), on ? "" : " · désactivé");
		// Entrée cliquable (détails) + interrupteur d'activation (le contenu de base reste actif).
		const voxel::ModInfo *mp = &m;
		list.Child(ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
			ui::MenuButton(m.name, subtitle, ui::icons::Codepoint(ui::icons::MaterialIcons::EXTENSION)).Grow()
					   .OnClick([&app, id] {
						   app.selectedMod = id;
						   app.screen = Screen::ModDetail;
					   })
					   .ContextMenu({
						   Item("Détails", [&app, id] {
							   app.selectedMod = id;
							   app.screen = Screen::ModDetail;
						   }),
						   Item("Configurer", [&app, id] {
							   app.selectedMod = id;
							   app.modDraft = app.modSettings;
							   app.modReturn = Screen::Mods;
							   app.screen = Screen::ModSettings;
						   }),
						   Item(on ? "Désactiver" : "Activer", [&app, m, on] { app.ToggleMod(m, !on); }),
					   }),
			ui::Switch().Selected(on).Disabled(m.id == "core").Tooltip(std::string(ui::Tr(m.id == "core" ? "Contenu de base : toujours actif" : "Activer ou désactiver le mod")))
				.OnClick([&app, mp] { app.ToggleMod(*mp, app.settings.disabledMods.contains(mp->id)); }),
		}));
	}
	return ui::Modal().Title("Mods").Id("mods").OnClose([&app] { app.screen = Screen::Main; }).Width(820).Height(620)
		.Child(ui::Column().Gap(8).Children({
			ui::Text(std::format("{} mod(s) · les changements s'appliquent au prochain monde", mods.size())).Id("mods.subtitle").Class("muted").FontSize(13),
			ui::Scroll().Grow().Child(std::move(list).Class("page")),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).AlignItems(ui::Align::Center).Children({
				ui::Label(ui::Tr("vox.click.details.right.click.configure.enable.or.disable")).Class("muted").FontSize(12).Grow().Ellipsis(),
				ui::Button(ui::Tr("vox.open.the.studio")).OnClick([&app] { app.OpenStudio(); }),
				ui::PrimaryButton(ui::Tr("vox.close")).OnClick([&app] { app.screen = Screen::Main; }),
			}),
		}));
}

// ── « Pause » (menu d'actions) ────────────────────────────────────────────
ui::WidgetBuilder BuildPauseModal(App &app) {
	// Hauteur selon le contenu (pas de vide sous les actions).
	return ui::Modal().Title("Pause").Id("pause").OnClose([&app] { app.screen = Screen::Playing; app.CaptureMouse(true); }).Width(460)
		.Child(ui::Column().Gap(6).Children({
			ui::Text(app.game ? std::format("« {} »", app.game->WorldInfo().name) : std::string{}).Id("pause.world").Class("muted").FontSize(13),
			ui::MenuButton("Reprendre", "Échap", ui::icons::Codepoint(ui::icons::MaterialIcons::PLAY_ARROW)).Id("pause.resume").OnClick([&app] {
				app.screen = Screen::Playing;
				app.CaptureMouse(true);
			}),
			ui::MenuButton("Paramètres", "Graphismes, commandes, audio, interface", ui::icons::Codepoint(ui::icons::MaterialIcons::SETTINGS)).Id("pause.settings").OnClick([&app] {
				app.draft = app.settings;
				app.settingsReturn = Screen::Paused;
				app.screen = Screen::Settings;
			}),
			ui::MenuButton("Skin du personnage", "Choisir votre apparence", ui::icons::Codepoint(ui::icons::MaterialIcons::PERSON)).Id("pause.skin").OnClick([&app] {
				app.selectedSkin = app.settings.playerSkin;
				app.skinQuery.clear();
				app.skinPage = 0;
				app.skinReturn = Screen::Paused;
				app.screen = Screen::Skins;
			}),
			ui::MenuButton("Paramètres du monde", "Mode de jeu, triche, temps", ui::icons::Codepoint(ui::icons::MaterialIcons::PUBLIC)).Id("pause.worldsettings").OnClick([&app] {
				app.editWorld = app.game->WorldInfo();
				app.editWorldFolder = app.game->WorldDir().filename().string();
				app.screen = Screen::WorldSettings;
			}),
			ui::MenuButton("Règles du monde", "Faim, chute, créatures, physique… (mods)", ui::icons::Codepoint(ui::icons::MaterialIcons::TUNE)).Id("pause.features").OnClick([&app] {
				app.screen = Screen::Features;
			}),
			ui::MenuButton("Ouvrir le studio", "F10", ui::icons::Codepoint(ui::icons::MaterialIcons::VIEW_IN_AR)).Id("pause.studio").OnClick([&app] { app.OpenStudio(); }),
			ui::MenuButton("Sauvegarder", "F5", ui::icons::Codepoint(ui::icons::MaterialIcons::SAVE)).Id("pause.save").OnClick([&app] {
				app.game->Save();
				app.Ui().Notify("Monde sauvegardé", app.Ui().Style().success);
			}),
			ui::MenuButton("Quitter vers le menu", "Le monde est sauvegardé", ui::icons::Codepoint(ui::icons::MaterialIcons::EXIT_TO_APP)).Id("pause.quit").OnClick([&app] { app.LeaveGame(); }),
		}));
}

// ── « Règles du monde » : fonctionnalités des mods, réglées pour ce monde ──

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

void NotifyFeature(App &app, const std::string &id, script::Map extra) {
	if (!app.game)
		return;
	extra.emplace("id", script::Value(id));
	extra.emplace("active", script::Value(app.game->Features().Enabled(id)));
	app.game->Emit("feature_changed", script::Value(std::move(extra)));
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
				desc += ui::Tr("vox.requires");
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
					NotifyFeature(app, id, {{"enabled", script::Value(on)}});
				})));
			for (const FeatureParam &p : f.params) {
				const std::string wid = FeatureWidget(id, p.key);
				const std::string key = p.key;
				auto setParam = [&app, id, key](dataio::NodePtr v) {
					if (auto r = app.game->Features().SetParam(id, key, v); r)
						NotifyFeature(app, id, {{"key", script::Value(key)}, {"value", ScriptValueFromJson(r.Value())}});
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
		body.Child(GroupCard("features.sec." + category, category, ui::icons::MaterialIcons::TUNE, std::move(card)));
	}
	return ui::Modal().Title(std::format("Règles du monde — {}", app.game->WorldInfo().name)).Id("features").OnClose([&app] { app.screen = Screen::Paused; })
		.Width(920).Height(700)
		.Child(ui::Column().Gap(12).Children({
			ui::Text("Fonctionnalités déclarées par les mods (features/*.json). Les changements s'appliquent tout de suite et sont enregistrés avec ce monde.")
				.Id("features.subtitle").Class("muted").FontSize(13).WordWrap(),
			ui::Scroll().Grow().Child(std::move(body)),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).Children({
				ui::Button("Valeurs par défaut").Id("features.defaults").OnClick([&app] {
					app.game->Features().Reset();
					NotifyFeature(app, "*", {{"reset", script::Value(true)}});
				}),
				ui::Spacer(),
				ui::PrimaryButton("Fermer").Id("features.close").OnClick([&app] {
					app.game->Save();
					app.screen = Screen::Paused;
				}),
			}),
		}));
}

// ── « Détail d'un mod » (panneau d'informations) ───────────────────────────

ui::WidgetBuilder BuildModDetailModal(App &app) {
	const voxel::ModInfo *m = app.content.mods.Find(app.selectedMod);
	if (!m)
		return ui::Modal();
	const ui::Theme &th = app.Ui().Style();
	const bool on = !app.settings.disabledMods.contains(m->id);

	using MI = ui::icons::MaterialIcons;
	const auto line = [](std::string text, bool muted = false) {
		ui::WidgetBuilder l = ui::Label(text).Ellipsis().Tooltip(text).Class("keyrow");
		if (muted)
			l.Class("muted");
		return l;
	};
	ui::WidgetBuilder scripts = ui::Column().Gap(0);
	scripts.Child(line(std::format("{} bloc(s) · {} script(s){}", m->blockCount, m->scripts.size(), m->hasConfig ? " · config.json" : ""), true));
	for (const auto &sc : m->scripts)
		scripts.Child(line(fs::relative(sc, m->directory).string()));
	ui::WidgetBuilder left = ui::Column().Class("page").Gap(14);
	left.Child(GroupCard("moddetail.sec.desc", "Description", MI::INFO,
						 ui::Column().Child(ui::Label(m->description.empty() ? std::string(ui::Tr("vox.no.description")) : m->description).WordWrap().Class("keyrow"))));
	left.Child(GroupCard("moddetail.sec.content", "Contenu", MI::CATEGORY, std::move(scripts)));
	if (!m->tags.empty()) {
		ui::WidgetBuilder tags = ui::Row().Gap(6).Wrap().Class("keyrow");
		for (const auto &t : m->tags)
			tags.Child(ui::Badge(t, th.info));
		left.Child(GroupCard("moddetail.sec.tags", "Mots-clés", MI::LIGHTBULB, ui::Column().Child(std::move(tags))));
	}

	ui::WidgetBuilder deps = ui::Column().Gap(0);
	if (m->dependencies.empty())
		deps.Child(line(std::string(ui::Tr("vox.none")), true));
	for (const auto &d : m->dependencies) {
		const voxel::ModInfo *dep = app.content.mods.Find(d);
		const bool depOn = dep && !app.settings.disabledMods.contains(d);
		deps.Child(ui::Row().Class("keyrow").Gap(10).AlignItems(ui::Align::Center).Children({
			ui::Label(dep ? dep->name : d).Grow().Ellipsis(),
			ui::Badge(std::string(ui::Tr(!dep ? "manquante" : (depOn ? "installée" : "désactivée"))), !dep ? th.danger : (depOn ? th.success : th.warning)),
		}));
	}
	ui::WidgetBuilder params = ui::Column().Gap(0);
	if (m->settings.empty())
		params.Child(line(std::string(ui::Tr("vox.none.2")), true));
	for (const auto &st : m->settings)
		params.Child(line(st.label));
	ui::WidgetBuilder info = ui::Column().Gap(0);
	for (const auto &[k, v] : std::initializer_list<std::pair<std::string_view, std::string>>{
			 {"Identifiant", m->id}, {"Version", m->version}, {"Priorité", std::to_string(m->priority)}, {"Dossier", m->directory.string()}})
		info.Child(InfoRow(k, v));
	ui::WidgetBuilder right = ui::Column().Class("page").Gap(14);
	right.Child(GroupCard("moddetail.sec.deps", "Dépendances", MI::EXTENSION, std::move(deps)));
	right.Child(GroupCard("moddetail.sec.settings", "Paramètres configurables", MI::TUNE, std::move(params)));
	right.Child(GroupCard("moddetail.sec.info", "Informations techniques", MI::MEMORY, std::move(info)));

	return ui::Modal().Title(m->name).Id("moddetail").OnClose([&app] { app.screen = Screen::Mods; }).Width(1000).Height(680)
		.Child(ui::Column().Gap(12).Children({
			ui::Text(std::format("par {} · identifiant « {} »", m->author.empty() ? "inconnu" : m->author, m->id)).Class("muted").FontSize(13),
			ui::Row().Gap(8).Children({
				ui::Badge(m->category.empty() ? "mod" : m->category, th.info),
				ui::Badge(std::format("{} · v{}", on ? "Activé" : "Désactivé", m->version), on ? th.success : th.warning),
				ui::Spacer(),
				ui::Button("Configurer").Id("moddetail.config").Disabled(m->settings.empty()).OnClick([&app] {
					app.modDraft = app.modSettings;
					app.modReturn = Screen::ModDetail;
					app.screen = Screen::ModSettings;
				}),
				(m->id == "core")
					? ui::WidgetBuilder(ui::Box())
					: (on ? ui::DangerButton("Désactiver").Id("moddetail.toggle").OnClick([&app, m] { app.ToggleMod(*m, false); })
						  : ui::PrimaryButton("Activer").Id("moddetail.toggle").OnClick([&app, m] { app.ToggleMod(*m, true); })),
			}),
			ui::Row().Gap(18).Grow().Children({
				ui::Scroll().Grow().Child(std::move(left)),
				ui::Scroll().Grow().Child(std::move(right)),
			}),
		}));
}

} // namespace

void App::BuildFormScreens() {
	formsUi = std::make_unique<ui::Ui>(Canvas(), Events());
	formsUi->SetImmediateContext(&Ui());
	formsUi->SetTranslator(&ui::I18n());
	style::Apply(*formsUi, Ui().Style()); // style unique de Voxelia (thème + feuille générée)
	formsUi->SetWindow(Window().GetId());
	// L'arbre est (re)construit à chaque changement d'écran dans `SyncFormScreens`.
}

void App::SyncFormScreens() {
	if (!formsUi)
		return;
	// (Re)construit la modale de l'écran actif quand il change (données fraîches).
	if (screen != m_builtForm || formsDirty) {
		if (screen != m_builtForm) { // on entre dans l'écran : rien en cours
			renameFolder.clear();
			deleteFolder.clear();
		}
		formsDirty = false;
		m_builtForm = screen;
		switch (screen) {
		case Screen::Settings: formsUi->Root(BuildSettingsModal(*this)); break;
		case Screen::NewWorld: formsUi->Root(BuildNewWorldModal(*this)); break;
		case Screen::WorldSettings: formsUi->Root(BuildWorldSettingsModal(*this)); break;
		case Screen::ModSettings: formsUi->Root(BuildModSettingsModal(*this)); break;
		case Screen::ModDetail: formsUi->Root(BuildModDetailModal(*this)); break;
		case Screen::Worlds: formsUi->Root(BuildWorldsModal(*this)); break;
		case Screen::Mods: formsUi->Root(BuildModsModal(*this)); break;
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
	// Synchronisations par image (catégories, curseurs entiers, choix indexés).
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
		const Settings &s = draft;
		auto syncInt = [&](const char *id, int v) {
			if (ui::Widget w = formsUi->Find(id))
				w.SetValue(float(v));
		};
		syncInt("settings.viewDistance.slider", s.viewDistance);
		syncInt("settings.verticalDistance.slider", s.verticalDistance);
		syncInt("settings.entityRadius.slider", s.entityRenderRadius);
		syncInt("settings.maxEntities.slider", s.maxEntities);
		syncInt("settings.simDistance.slider", s.simulationDistance);
		syncInt("settings.queryRadius.slider", s.entityQueryRadius);
		syncInt("settings.maxLoads.slider", s.maxPendingLoads);
		syncInt("settings.maxMeshes.slider", s.maxPendingMeshes);
		syncInt("settings.uploadBudget.slider", s.uploadBudgetMB);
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
			t.SetText(w.name.empty() ? std::string{} : ui::TrArg("vox.folder", (WorldsDir() / WorldFolderName(w.name)).string()));
		if (ui::Widget t = formsUi->Find("newworld.summary"))
			t.SetText(std::format("{} · {} · {}", w.name.empty() ? std::string(ui::Tr("vox.unnamed")) : w.name, ui::Tr(kGameModes[size_t(std::clamp(w.gameMode, 0, 1))]),
								  ui::Tr(kGenerators[size_t(std::clamp(w.generator, 0, 4))])));
		break;
	}
	case Screen::ModSettings: {
		if (const voxel::ModInfo *m = content.mods.Find(selectedMod)) {
			for (const voxel::ModSetting &s : m->settings) {
				const dataio::NodePtr cur = modDraft.Get(*m, s);
				const std::string id = "modsettings." + s.id;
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
