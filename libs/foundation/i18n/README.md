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

## Repli, champs et clés absentes

Une clé est cherchée dans la langue demandée, puis dans la langue de repli (`en`), puis dans
celle des sources (`fr`) ; sinon la clé elle-même s'affiche et le journal la signale une fois
(`i18n::MissingKeys()` les liste). Les champs peuvent changer d'ordre avec des numéros :
`"{} par {}"` se traduit par `"{1} の {0}"`. Une traduction dont les champs ne correspondent
pas est écartée au chargement au profit du repli : elle ne peut pas arrêter le programme.

## Pluriels et formats

```cpp
i18n::TrN("ui.worlds.count", 3);     // « 3 mondes » : clé ui.worlds.count.other
i18n::FormatNumber(1234.5, 1);       // « 1 234,5 » en français, « 1,234.5 » en anglais
i18n::FormatPercent(0.5);            // « 50 % », « 50% »
i18n::FormatBytes(1536 * 1024);      // « 1,5 Mo », « 1.5 MB »
i18n::FormatDate(2026, 12, 25);      // « 25/12/2026 », « 12/25/2026 », « 2026/12/25 »
i18n::FormatTime(14, 5);             // « 14:05 », « 2:05 PM »
```

Les formes d'un pluriel sont des clés sœurs : `.one`, `.few`, `.many`, `.other` (règles du
CLDR). `other` suffit pour le japonais et le chinois.

## Catalogues complémentaires et chargement en arrière-plan

`SetOverlayDirectories` ajoute des dossiers de catalogues (plugins) ; à clé égale, l'application
est prioritaire. `BuildCatalog(RequestFor("ja"))` n'utilise aucun état global : il peut
s'exécuter sur un thread de fond, puis `InstallCatalog` remplace le traducteur sur le thread
principal. `Tr` s'appelle depuis le thread principal.

## Pseudo-localisation

La langue `qps` (`i18n::kPseudoLanguage`) allonge les textes d'environ 40 %, les accentue et y
ajoute des idéogrammes : un texte resté normal est codé en dur, un texte coupé déborde.

## Découverte et chargement

- `i18n::FindDirectory(appName, roots)` cherche `i18n/` ou `lang/` dans l'arborescence de
  l'application (racines explicites, dossier courant et ses parents, dossier de
  l'exécutable et ses parents, `apps|games|examples/<app>`).
- `i18n::DiscoverLanguages(directory, source)` parse les fichiers `<code>.json` et lit leur
  champ `language` (nom natif) ; la langue source est placée en tête.
- `i18n::LoadLanguage(code, directory, source)` charge la langue par-dessus ses replis ; en cas d'échec, la langue précédente reste chargée (atomique).
- `i18n::Setup(options)` enchaîne découverte, catalogue et choix de la langue demandée,
  préférée ou de repli.

## Tests

```sh
cpp-maker test foundation.i18n
python3 tools/check_i18n.py
```
