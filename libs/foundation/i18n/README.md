# foundation.i18n

Internationalisation partagée par toutes les applications et tous les modules de la
bibliothèque : traducteur clé → texte, découverte automatique du catalogue de langues et
formatage sécurisé (projet compilé sans exceptions).

## Catalogue d'une application

Un dossier `i18n/` **ou** `lang/` contient un fichier JSON par langue (`fr.json`,
`en.json`, `ja.json`…). `i18n::FindDirectory("nom-app")` le trouve automatiquement depuis
le dossier courant, le dossier de l'exécutable et leurs parents (par exemple
`apps/sandbox/i18n`, `games/voxelia/i18n`, ou le dossier de l'application lui-même).

```json
{
  "locale": "en",
  "language": "English",
  "strings": {
    "worldsettings.daylen": "Day length",
    "sandbox.faces": "{} faces · {} edges"
  }
}
```

Les clés sont des identifiants sémantiques stables (`section.clef`, `section.sous.0`).
Toutes les langues d'un dossier exposent le même ensemble de clés ; les valeurs gardent
les mêmes champs de formatage `{}` / `{:g}` (vérifié par `tools/check_i18n.py`).
Le format plat sans objet `strings` est également accepté (les clés `locale` et
`language` sont alors traitées comme métadonnées).

## Utilisation

```cpp
#include <i18n/i18n.hpp>

i18n::SetupOptions options;
options.appName = "sandbox";             // découverte de apps/sandbox/i18n ou lang
options.source = "fr";                   // repli si une clé manque
options.fallback = "en";
options.preferred = {"fr-FR", "en"};     // ou ui::SystemLanguages() sous SDL3
const i18n::SetupResult setup = i18n::Setup(options);

i18n::Tr("worldsettings.daylen");        // « Day length » (ou la clé si absente)
i18n::Fmt("sandbox.faces", 6, 12);       // « 6 faces · 12 edges »
i18n::FmtArg("sandbox.applied", label);  // premier {} complété
```

Sous SDL3, la façade `ui/i18n.hpp` conserve l'API historique (`ui::Tr`, `ui::TrF`,
`ui::TrArg`, `ui::TrList`, `ui::LoadLanguage`, `ui::I18n`, `ui::SetTranslator`) et ajoute
`ui::SystemLanguages()` (langues préférées du système via `SDL_GetPreferredLocales`).
`ui::Ui::SetTranslator(&ui::I18n())` réapplique les traductions aux widgets retenus dès
que le traducteur change (`Ui::Version`).

## Découverte et chargement

- `i18n::FindDirectory(appName, roots)` cherche `i18n/` ou `lang/` dans l'arborescence de
  l'application (racines explicites, dossier courant et ses parents, dossier de
  l'exécutable et ses parents, `apps|games|examples/<app>`).
- `i18n::DiscoverLanguages(directory, source)` parse les fichiers `<code>.json` et lit leur
  champ `language` (nom natif) ; la langue source est placée en tête.
- `i18n::LoadLanguage(code, directory, source)` charge la langue et superpose le fichier
  source comme repli ; en cas d'échec, la langue précédente reste chargée (atomique).
- `i18n::Setup(options)` enchaîne découverte, catalogue et choix de la langue demandée,
  préférée ou de repli.

## Tests

```sh
cpp-maker test foundation.i18n
python3 tools/check_i18n.py
```
