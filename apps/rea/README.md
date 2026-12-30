# rea

Station de **rétro-ingénierie de programmes compilés**, construite sur `foundation.rea`,
`engine.disasm`, `graphics.ui` et `graphics.remote_ui`. Elle charge n'importe quel binaire par
détection d'octets (ELF, PE/.NET, Mach-O, WebAssembly, Java/JAR, DEX/APK, bytecodes
Python/Lua/Erlang, ROM console, archives, fichier brut), l'analyse nativement (fonctions,
graphe d'appels, lifting C x86-64, imports/exports, entités, métadonnées, durcissement,
entropie, signatures, YARA) et peut piloter les outils externes de `re-tools` (Ghidra headless,
JADX, apktool, Frida, ADB).

```sh
cpp-maker run rea -- build/host/release/bin/example-ui   # ouvre un programme
rea <binaire|apk|wasm|rom>                               # ouvre directement un fichier
build/host/debug/bin/rea --report=/tmp/analyse.md /bin/ls # analyse hors interface
build/host/debug/bin/rea --report=/tmp/analyse.json --format=json app.apk

# ROM brute : architecture, adresse de base et longueur de désassemblage
rea rom.gba --arch=arm --base=0x08000000 --length=0x4000
rea rom.bin --arch=thumb --base=0x08000000
# API JSON locale pour une IA / des programmes (via apps/pilot)
rea --remote=/chemin/socket
```

Options : `--arch=…` (`x86_64`, `x86`, `arm`, `thumb`, `aarch64`, `mips32`, `riscv32`,
`riscv64`), `--base=0x…`, `--length=…`, `--lang=fr|en`, `--remote[=dossier]`,
`--report=sortie` + `--format=md|json`, et les options communes
(`--frames`, `--screenshot`, `--wait`…).

## Formats et vues

| Onglet | Contenu |
|---|---|
| **Symboles** (gauche) | fonctions analysées (symboles, exports, entrée, heuristique `call`/`endbr64` sur x86-64 stripé), filtre, appelants |
| **Sections** (gauche) | sections et segments : adresse, taille, entropie, drapeaux X/W/R |
| **Code** (centre) | listing désassemblé + décompilé C x86-64 + annotations (commentaire/renommage), ou désassemblage linéaire multi-architecture pour les ROM/firmwares/binaires non x86 |
| **Entités** (centre) | classes, méthodes, champs, interfaces, ressources, composants Android, fonctions WASM, fichiers d'archive… |
| **Entropie** (centre) | entropie globale et barres par section/bloc |
| **Aperçu** (droite) | identité (langage, outillage), packer, empreintes, durcissement |
| **Graphe** | graphe de flot de contrôle de la fonction sélectionnée (cliquable) |
| **Appels / Références** | appelants/appels et références de données (chaînes, globales) |
| **Métadonnées** | couples clé/valeur par format (`elf`, `pe`, `dotnet`, `macho`, `wasm`, `apk`, `dex`, `java`, `pyc`, `beam`, `firmware`, `archive`) |
| **Imports / Exports** | dépendances, imports et exports |
| **Chaînes / Octets** | chaînes ASCII filtrables ; hexdump de la fonction ou du fichier |
| **Sécurité** | PIE/ASLR, NX/DEP, RELRO, canari, FORTIFY, CFG, SEH, signature de code, build-id, imports, notes |
| **Signatures** | signatures d'algorithmes (AES, SHA, MD5, BLAKE2, CRC32, Base64…) et règles YARA (packers/runtimes) |
| **Outils** | outils externes détectés (Ghidra, JADX, apktool, Frida, ADB, binutils, dotnet, il2cppdumper…) |
| **En-tête** | format détaillé, architecture, point d'entrée, empreintes, interpréteur, segments, sections |

## Outils externes intégrés

Le dossier `re-tools` (ou `$RE_TOOLS_DIR`) est découvert automatiquement : Ghidra headless
(`analyzeHeadless`), JADX, apktool, Frida, ADB, ainsi que binutils, Rizin, dotnet, binwalk,
unblob, UPX… Le menu **Outils** lance :
- **Décompiler avec JADX** (APK, DEX, JAR, classe) vers un dossier ;
- **Décoder l'APK avec apktool** vers un dossier ;
- **Décompiler avec Ghidra** : écrit un script Java `DecompileAll.java` dans un dossier de
  travail, l'exécute en headless et produit un fichier C par fonction ;
- **Tracer avec Frida** (`frida-trace`).

Les processus sont lancés sans shell, avec délai maximal et arrêt du groupe en cas de
dépassement ; les sorties sont bornées.

## Projet et export

- **Projet JSON** : commentaires et renommages par adresse, sauvegardés/rouverts (Ctrl+S).
- **Export C** : un fichier `<fonction>.c` par fonction x86-64 analysée.
- **Rapports** : Markdown lisible ou JSON complet (format, empreintes, sections, imports,
  entités, métadonnées, fonctions avec pseudo-C, chaînes, signatures, YARA, entropie,
  annotations).

## Raccourcis clavier

| Touche | Action |
|---|---|
| Ctrl+O | ouvrir un fichier |
| Ctrl+S | enregistrer le projet |
| Ctrl+G | aller à une adresse |
| Alt+← / Alt+→ | précédent / suivant |
| Échap | fermer l'invite ou quitter |

## Pilotage par `apps/pilot` (IA)

L'application expose une API JSON (`platform.remote` + `graphics.remote_ui`) sur une socket
locale, ouverte avec `--remote`, lancée par `pilot`, ou via **Outils → Pilotage par des
programmes**. Le service [`apps/pilot`](../pilot/README.md) fournit le serveur MCP qui
l'expose à une IA.

```sh
pilot launch rea
pilot call rea document.open '{"path": "/bin/ls"}'
pilot call rea binary.info
pilot call rea functions.list '{"query": "main", "limit": 20}'
pilot call rea function.get '{"name": "main"}'
pilot call rea entities.list '{"limit": 50}'
pilot call rea strings.list '{"query": "error", "limit": 20}'
pilot call rea security.get
pilot call rea tools.list
pilot call rea report.export '{"path": "/tmp/ls.md"}'
pilot call rea --timeout=900 tools.run '{"tool": "ghidra", "output": "/tmp/ls.c"}'
pilot screenshot rea /tmp/rea.png
pilot quit rea
```

Méthodes principales (textes en anglais, comme le reste des API distantes) :

| Méthode | Effet |
|---|---|
| `app.state`, `app.quit`, `app.actions` | état courant et fermeture |
| `document.open` (`path` absolu), `document.reload`, `document.close` | charger / recharger / fermer |
| `binary.info`, `security.get`, `sections.list`, `segments.list` | en-tête, durcissement, sections, segments |
| `functions.list` (`query`,`offset`,`limit`), `function.get` (`name` ou `address`, `decompile`), `function.select`, `disassemble` | fonctions, pseudo-C, désassemblage brut |
| `symbols.list`, `imports.list`, `exports.list`, `dependencies.list` | tables de symboles |
| `entities.list` (`kind`,`query`), `metadata.get` (`group`) | entités et métadonnées de format |
| `strings.list` (`query`,`min_length`), `signatures.list`, `entropy.get`, `yara.scan` | chaînes, signatures, entropie, règles personnalisées |
| `tools.list`, `tools.run` (`tool`, `input`, `output`, `overwrite`, `timeout`) | outils externes (jadx, apktool, ghidra, frida, adb) |
| `report.export` (`path`, `format` md/json, `overwrite`) | rapport complet |
| `project.annotate`, `project.annotations`, `project.save`, `project.open` | annotations et projet |
| `view.show` (`tab`), `function.select` + `ui.*` (`ui.screenshot`…) | interface |

Les chemins sont absolus ; les fichiers existants ne sont remplacés qu'avec `"overwrite": true`.
`function.get` accepte une adresse hexadécimale (`"0x401000"`) ou un entier ; les noms
renommés par annotation sont reconnus. `tools.run` refuse un dossier de sortie non vide sans
`"overwrite": true`. Le délai des outils longs se règle avec `timeout` (secondes, jusqu'à
3600).

## Tests

```sh
cpp-maker test rea        # API distante (application sans écran) et rapport hors interface
```

![rea](../../screenshots/rea.png)
