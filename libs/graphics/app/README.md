# graphics.app

Cycle de vie des applications graphiques : contexte SDL, fenêtre (barre de titre
personnalisée en option), rendu 2D, polices du canvas, interface immédiate, boucle à pas
fixe (`FixedStepClock`) et rendu interpolé, options `--frames=N` / `--screenshot=F.png`
pour les essais automatiques.

```cpp
class Demo final : public app::Application {
	void OnFixedUpdate(double step) override { /* simulation */ }
	void OnRender(const sdl3::FRect &area, double alpha) override { /* dessin */ }
};

int main(int argc, char **argv) {
	app::AppConfig config;
	config.title = "Démo";
	config.customFrame = true;
	config.ParseArgs(argc, argv);
	return Demo().Run(config);
}
```

## Barre de titre de l'application

Avec `customFrame` et `ownTitleBar`, l'application dessine sa barre de titre dans son propre arbre de
widgets (menus, onglets, `ui::WindowControls`). `OnRender` reçoit alors toute la fenêtre. À chaque image,
`SetFrameLayout(ui::FrameLayoutOf(…))` indique où se trouvent les zones de déplacement et de
redimensionnement ; `ApplyFrameAction` exécute réduire, agrandir et fermer (qui passe par `OnCloseRequested`).

## Thèmes

`ui::MidnightTheme()` (défaut), `ui::LightTheme()` et `ui::ContrastTheme()` rendent un
`ui::Theme` commun aux applications (example-ui, scribe). Les widgets immédiats de `graphics.ui`
dérivent leurs fonds des couleurs du thème (boutons, champs, barres de défilement, onglets,
séparateurs de la disposition ancrable) : un thème clair n'affiche plus de pavés sombres.

## Pilotage

`OnBeforeEvents()` précède la lecture des évènements de l'image : ceux qui y sont déposés par `SDL_PushEvent`
sont traités comme ceux de l'utilisateur. `OnFrameDrawn()` suit le dessin, avant l'affichage : l'image peut être
capturée. `TitleButtonPlaces()` donne les boutons de la barre de titre et leur place.
[`graphics.remote_ui`](../remote_ui/README.md) s'en sert pour conduire une application par requêtes JSON.
