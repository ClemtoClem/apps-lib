// catalog.cpp — Catalogue des outils et fonctionnalités du sandbox : une description
// structurée (outils, navigation, panneaux, notions, API de script) consultable depuis
// « Aide → Catalogue », avec recherche plein-texte et raccourcis affichés depuis le KeyMap.
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {


void SandboxApp::PopulateCatalog() {
	const auto add = [this](const char *id, const char *category, const char *name, const char *summary, const char *description) {
		m_catalog.Add({id, category, name, 0, summary, description});
	};
	const auto tool = [&](modeling::ToolKind k, const char *summary, const char *description) {
		add(ToolActionId(k), "Outils", modeling::ToolName(k), summary, description);
	};

	// ── Outils ──────────────────────────────────────────────────────────────
	tool(modeling::ToolKind::SELECT, "Sélectionne des faces, des arêtes ou un groupe.",
		 "Cliquez une face, une arête ou un groupe pour le sélectionner. Glissez pour une sélection par cadre (Ctrl : étendre). Double-clic : ouvrir un groupe.");
	tool(modeling::ToolKind::LINE, "Dessine une ligne ou une arête.",
		 "Cliquez le point de départ puis le point d'arrivée. Tapez une longueur puis Entrée pour la fixer. Une ligne fermée forme une face.");
	tool(modeling::ToolKind::RECTANGLE, "Dessine un rectangle sur le plan de travail.",
		 "Cliquez un coin puis le coin opposé. Tapez « largeur;hauteur » puis Entrée (une cote vide suit la souris).");
	tool(modeling::ToolKind::CIRCLE, "Dessine un cercle (ou un arc).",
		 "Cliquez le centre puis un point du rayon. Tapez le rayon (ou « rayon;segments ») puis Entrée.");
	tool(modeling::ToolKind::POLYGON, "Dessine un polygone régulier.",
		 "Cliquez le centre puis un sommet. Le nombre de côtés se règle dans les préférences de l'outil.");
	tool(modeling::ToolKind::PUSH_PULL, "Extrude une face en volume (ou perce un mur).",
		 "Cliquez une face puis tirez la souris. Tapez une hauteur puis Entrée. Pousser jusqu'à la face opposée d'un solide perce une ouverture.");
	tool(modeling::ToolKind::OFFSET, "Copie une arête ou une face en parallèle.",
		 "Cliquez une arête (ou une face) puis tirez vers l'intérieur ou l'extérieur. Tapez la distance puis Entrée.");
	tool(modeling::ToolKind::FOLLOW_ME, "Extrude une face le long d'un chemin.",
		 "Cliquez la face à extruder puis le chemin à suivre ; la face est balayée le long du chemin.");
	tool(modeling::ToolKind::MOVE, "Déplace la sélection.",
		 "Cliquez un point de départ puis la destination. Ctrl pendant le déplacement : copie. Tapez une distance puis Entrée.");
	tool(modeling::ToolKind::ROTATE, "Fait pivoter la sélection autour d'un axe.",
		 "Cliquez le centre puis définissez l'angle. Tapez un angle (degrés) puis Entrée.");
	tool(modeling::ToolKind::SCALE, "Redimensionne la sélection.",
		 "Cliquez un point d'ancrage puis tirez. Tapez un facteur (ou « lx;ly;lz ») puis Entrée.");
	tool(modeling::ToolKind::ERASER, "Efface des arêtes ou des faces.",
		 "Cliquez une arête ou une face pour l'effacer. Effacer une arête interne d'une face la fusionne.");
	tool(modeling::ToolKind::PAINT, "Applique un matériau à une face ou un groupe.",
		 "Choisissez un matériau dans la palette puis cliquez la face (ou le groupe) à peindre.");
	tool(modeling::ToolKind::TAPE, "Mesure une distance et pose des guides.",
		 "Cliquez deux points pour mesurer. Le résultat s'affiche dans la boîte de mesures ; un guide peut être posé.");

	// ── Navigation et vues ─────────────────────────────────────────────────
	add("nav.orbite", "Navigation", "Orbite", "Fait pivoter la caméra autour du modèle.", "Maintenez le bouton du milieu (ou l'outil Orbite) et glissez. Molette : zoom vers le curseur.");
	add("nav.panoramique", "Navigation", "Panoramique", "Décale la vue dans le plan de l'écran.", "Glissez avec le bouton droit (ou Maj + molette glissée).");
	add("camera.zoom_etendu", "Navigation", "Zoom étendu", "Cadre tout le modèle.", "La caméra recule pour montrer l'ensemble de la scène.");
	add("vue.iso", "Navigation", "Vue isométrique", "Projection isométrique de la scène.", "Vue par défaut pour la modélisation en volume.");
	add("vue.dessus", "Navigation", "Vue de dessus", "Regarde la scène depuis le haut.", "Utile pour les plans au sol.");
	add("vue.face", "Navigation", "Vue de face", "Regarde la scène de face.", "Élévation frontale.");
	add("vue.droite", "Navigation", "Vue de droite", "Regarde la scène depuis la droite.", "Élévation latérale.");

	// ── Panneaux ───────────────────────────────────────────────────────────
	add("panneau.inspecteur", "Panneaux", "Inspecteur", "Règle le nœud sélectionné (géométrie, comportement, script).",
		 "Affiche les propriétés de la sélection ; sans sélection, celles de la scène. Les paramètres « export let » d'un script y sont réglables.");
	add("panneau.structure", "Panneaux", "Structure", "Arborescence des groupes et des nœuds.",
		 "Repliez/dépliez avec les flèches, cliquez pour révéler un nœud, glissez-déposez pour changer de parent.");
	add("panneau.materiaux", "Panneaux", "Matériaux", "Palette des matériaux du document.",
		 "Créez, renommez et colorez les matériaux ; appliquez-les avec l'outil Peinture.");
	add("panneau.balises", "Panneaux", "Balises", "Étiquettes pour retrouver et filtrer les groupes.",
		 "Attribuez des balises aux groupes puis filtrez la scène.");
	add("panneau.scenes", "Panneaux", "Scènes", "Vues de caméra enregistrées du document.",
		 "Ajoutez une scène (Caméra → Ajouter une scène) puis basculez entre elles.");
	add("panneau.fichiers", "Panneaux", "Fichiers", "Explorateur des fichiers du projet.",
		 "Double-clic : ouvrir une scène, éditer un script ou un JSON ; clic droit : insérer, importer, attribuer.");
	add("panneau.ressources", "Panneaux", "Ressources", "Modèles glTF, sons et scripts à importer.",
		 "Importez un modèle glTF, attribuez un son ou un script au groupe sélectionné.");
	add("panneau.console", "Panneaux", "Console", "Messages des scripts et erreurs.",
		 "Une erreur cliquée ouvre son script à la ligne fautive.");
	add("panneau.vue3d", "Panneaux", "Vue 3D", "Prévisualisation et édition de la scène 3D.",
		 "Clic : outil courant ; double-clic : ouvrir/fermer un groupe ; molette : zoom ; glissé : orbite/panoramique.");
	add("panneau.vue2d", "Panneaux", "Vue 2D", "Éditeur du calque 2D (HUD du mode Jeu).",
		 "Rectangles, cercles, lignes, textes et images nommés, placés par-dessus la scène 3D.");
	add("panneau.script", "Panneaux", "Script", "Éditeur de code des scripts du projet.",
		 "Coloration, numéros de ligne, indentation automatique ; « Vérifier » surligne les erreurs.");

	// ── Notions ─────────────────────────────────────────────────────────────
	add("notion.groupes", "Notions", "Groupes", "Un groupe regroupe une géométrie avec son propre repère.",
		 "Déplacer un parent emporte ses enfants ; Ctrl+G groupe la sélection ; « Éclater » verse la géométrie dans le parent.");
	add("notion.composants", "Notions", "Composants", "Copies partageant la même géométrie (instances).",
		 "Modifier un composant (groupe ouvert) modifie ses autres instances ; « Rendre unique » le détache.");
	add("notion.calque2d", "Notions", "Calque 2D", "Le calque HUD affiché par-dessus la scène en jeu.",
		 "Éléments nommés modifiables par les scripts (hud.text, hud.move, hud.size…).");
	add("notion.projets", "Notions", "Projets", "Un projet regroupe scènes, objets, modèles et scripts.",
		 "Le fichier « .project » recense le projet ; la scène active s'ouvre au lancement.");
	add("notion.annulation", "Notions", "Annulation", "Annule et rétablit les opérations.",
		 "Ctrl+Z annule, Ctrl+Y rétablit. Après une opération, taper une nouvelle cote la refait (un seul pas d'annulation).");

	// ── Scripts ─────────────────────────────────────────────────────────────
	add("script.behaviour", "Scripts", "Behaviour", "Classe de base d'un groupe scripté.",
		 "Dérivez `class X extends Behaviour` ; méthodes : name, position, move, set_position, rotate, turn, show, hide, distance.");
	add("script.scene", "Scripts", "Scene", "Classe du script de scène.",
		 "`class X extends Scene` : say, time, player, position, move, turn, visible, light, set_player_speed…");
	add("script.physicsbody", "Scripts", "PhysicsBody", "Corps physique d'un groupe.",
		 "Méthodes : push, velocity. Le comportement (solide/dynamique/fantôme) se règle dans l'onglet Jeu.");
	add("script.light3d", "Scripts", "Light3D", "Lampe ponctuelle ou spot du groupe.",
		 "Méthode : light(bool). Couleur, intensité et portée se règlent dans l'inspecteur.");
	add("script.audiosource", "Scripts", "AudioSource", "Source sonore du groupe.",
		 "Méthodes : play, stop. Fichier, volume et boucle se règlent dans l'onglet Jeu.");
	add("script.rappels", "Scripts", "Rappels", "Fonctions appelées par le moteur.",
		 "OnStart, OnUpdate(dt), OnTouch(qui), OnUse, OnTrigger. Un script en erreur est arrêté, la partie continue.");
	add("script.export", "Scripts", "export let", "Paramètre de script réglable dans l'inspecteur.",
		 "`export let vitesse = 4.0` : la valeur par défaut s'affiche dans l'inspecteur, chaque nœud garde la sienne.");
	add("script.import", "Scripts", "import", "Importe un module de script du projet.",
		 "`const i = import \"interactions\"` charge le module ; `class X extends i.Interrupteur` hérite de sa classe.");

	// ── Nouvelles fonctions de modélisation et d'environnement ─────────────
	add("edit.mirror", "Édition", "Miroir", "Symétrie d'une sélection par rapport à un plan X, Y ou Z.",
		 "Édition → Miroir : transforme la sélection sur place ou la duplique en miroir (copie). Le plan passe par le centre de la sélection.");
	add("edit.radial", "Édition", "Réseau circulaire", "Duplique la sélection en cercle autour de son centre.",
		 "Édition → Réseau circulaire : six copies réparties autour de l'axe vertical du groupe ou de la géométrie sélectionnée.");
	add("edit.boolean", "Édition", "Booléens", "Union, soustraction et intersection de deux groupes.",
		 "Sélectionnez exactement deux groupes puis Édition → Booléens. Le premier garde son identité, le second est consommé ; les faces coplanaires sont fusionnées.");
	add("edit.loft", "Édition", "Loft", "Relie deux faces de même nombre de sommets par des faces latérales.",
		 "Sélectionnez deux faces puis Édition → Loft : les sommets sont appariés au mieux et les bords opposés referment le solide.");
	add("edit.bake.ao", "Édition", "Occlusion ambiante", "Cuit une occlusion ambiante approchée dans les faces.",
		 "Édition → Cuire l'occlusion ambiante : des rayons dans l'hémisphère de chaque face assombrissent les zones proches des autres surfaces.");
	add("edit.uv", "Édition", "Édition UV", "Ajuste, fait pivoter ou réinitialise la projection UV des faces.",
		 "Sélectionnez des faces : l'inspecteur propose échelle, rotation et « Ajuster à la face » (UV dans [0,1]²) ; la taille de texture du matériau module la répétition.");
	add("vfx.particles", "Jeu", "Émetteur de particules", "Flamme, fumée, étincelles ou poussière émis par un groupe.",
		 "Onglet Entité (groupe) → Particules : activez l'émetteur puis réglez débit, vitesse, cône, durée de vie, taille et couleur. La visite et l'aperçu les affichent.");
	add("env.ambient", "Jeu", "Audio d'environnement", "Son d'ambiance en boucle et réverbération de la scène.",
		 "Onglet Entité (sans sélection) → Audio d'ambiance : choisissez un fichier de assets/sounds, le volume et la réverbération (mix, pièce, amortissement).");
	add("env.lod", "Rendu", "LOD", "Simplifie l'affichage d'un groupe au-delà d'une distance.",
		 "Onglet Entité (groupe) → Distance LOD : au-delà de cette distance à la caméra, le maillage est simplifié pour économiser le GPU.");
}

ui::WidgetBuilder SandboxApp::BuildCatalogModal() {
	const ui::Theme &th = Theme();
	ui::WidgetBuilder modal = ui::Modal().Id("modal.catalog").Title(std::string(ui::Tr("sandbox.catalog")))
								  .Width(900.f).Height(620.f).OnClose([this] { m_showCatalog = false; });
	modal.Child(ui::Label(ui::Tr("sandbox.catalog.help")).Color(th.textDim).FontSize(12.f).Ellipsis());
	modal.Child(ui::LineEdit().Id("catalog.search").Bind(m_catalogFilter).AutoFocus(true).Height(30.f)
					.Placeholder(ui::Tr("sandbox.catalog.search.placeholder")));
	const std::vector<size_t> matches = m_catalog.Search(m_catalogFilter);
	if (m_catalogSelected >= 0 && size_t(m_catalogSelected) >= m_catalog.entries.size())
		m_catalogSelected = -1;
	if (m_catalogSelected < 0 && !matches.empty())
		m_catalogSelected = int(matches.front());
	ui::WidgetBuilder body = ui::Row().Gap(14.f).Grow();
	ui::WidgetBuilder list = ui::Column().Gap(2.f);
	for (size_t idx : matches) {
		const ui::CatalogEntry &e = m_catalog.entries[idx];
		list.Child(ui::Selectable(e.name).Selected(int(idx) == m_catalogSelected).FontSize(13.f)
					   .Tooltip(e.summary).OnClick([this, idx] { m_catalogSelected = int(idx); }));
	}
	if (matches.empty())
		list.Child(ui::Label(ui::Tr("sandbox.catalog.no.result")).Color(th.textDim).FontSize(13.f));
	body.Child(ui::Scroll().Width(330.f).Grow().Child(std::move(list)));
	ui::WidgetBuilder desc = ui::Column().Gap(6.f).Grow();
	if (m_catalogSelected >= 0 && size_t(m_catalogSelected) < m_catalog.entries.size()) {
		const ui::CatalogEntry &e = m_catalog.entries[size_t(m_catalogSelected)];
		ui::WidgetBuilder head = ui::Row().Gap(8.f).AlignItems(ui::Align::Center);
		head.Child(ui::Label(e.name).Bold().FontSize(19.f).Grow().Ellipsis());
		head.Child(ui::Label(e.category).Color(th.accent).FontSize(12.f).Bold());
		if (const ui::KeyMap::Binding *b = m_keys.Find(e.id); b && b->chord.Valid())
			head.Child(ui::Badge(b->chord.ToString(), th.accent));
		desc.Child(std::move(head));
		desc.Child(ui::Label(e.summary).Color(th.textDim).FontSize(13.5f).WordWrap());
		desc.Child(ui::Separator());
		desc.Child(ui::Scroll().Grow().Child(ui::Label(e.description).FontSize(13.5f).WordWrap()));
	} else {
		desc.Child(ui::Label(ui::Tr("sandbox.catalog.select.entry")).Color(th.textDim).FontSize(14.f));
	}
	body.Child(std::move(desc));
	modal.Child(std::move(body));
	ui::WidgetBuilder foot = ui::Row().Gap(8.f);
	foot.Child(ui::Spacer());
	foot.Child(ui::Button(ui::Tr("sandbox.close")).Width(90.f).OnClick([this] { m_showCatalog = false; }));
	modal.Child(std::move(foot));
	return modal;
}

} // namespace sandbox
