# graphics.remote_ui

Rend une application `graphics.app` + `graphics.ui` pilotable par requêtes JSON : `remote::AppService` réunit
ses méthodes ([`platform.remote`](../../platform/remote/README.md)), la conduite de son interface et la socket.

```cpp
#include <remote_ui/service.hpp>

bool OnInit() override {
	m_service = std::make_unique<remote::AppService>(*this, "notes", "A note-taking application.");
	m_service->Driver().AddLayer("main", [this] { return m_ui.get(); });   // une ou plusieurs interfaces
	m_service->Methods().Change("document.save", "Saves the note.", {…}, [this](const remote::Args &a) -> remote::Reply { … });
	if (m_options.remote)
		(void)m_service->Start();                                          // fermé tant que ce n'est pas demandé
	return true;
}
void OnBeforeEvents() override { m_service->BeforeEvents(); }
void OnFrameDrawn() override { m_service->FrameDrawn(); }
void OnShutdown() override { m_service.reset(); }                          // avant l'interface qu'il conduit
```

## Méthodes ajoutées

| Méthode | Effet |
|---|---|
| `ui.tree` | éléments visibles : référence, type, texte, valeur, état, place ; menu ouvert, boîtes, notifications |
| `ui.click`, `ui.drag`, `ui.scroll` | gestes de souris, avec bouton, modificateurs et point précis |
| `ui.type`, `ui.key` | texte et touches (`ctrl+s`, `f5`) |
| `ui.set`, `ui.choose` | valeur d'un champ, d'une case, d'un curseur ; choix d'une liste ou d'un menu |
| `ui.wait` | attend un élément ou un texte |
| `ui.screenshot` | image PNG de la fenêtre ou d'un seul élément |

Un élément se désigne par la référence que donne `ui.tree` (`transport.play`, `mixer>2>0`, `dock.tabs#tab2`,
`popup#item3`, `titlebar#language`) ou par son texte, s'il est seul à le porter.

Les gestes sont déposés dans la file d'évènements de SDL : ce qui marche à la souris marche ici, et un élément
grisé, caché ou derrière une boîte est refusé. La souris réelle est ignorée pendant un geste, puis retrouve sa
place. Les captures sont à l'échelle de l'interface : un point de l'image est un point de `ui.click`.

Les boîtes de dialogue du système (ouvrir, enregistrer) sont hors de la fenêtre, donc hors de portée :
l'application doit proposer ses propres méthodes. `remote::CheckOutputPath` refuse les chemins relatifs et les
fichiers existants que l'appelant n'a pas demandé de remplacer.

## Tests

```sh
cpp-maker test graphics.remote_ui
```
