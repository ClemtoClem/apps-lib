# pilot

Service local qui permet à un programme, et surtout à une IA, d'utiliser les applications du dépôt par requêtes
JSON : [`daw`](../daw/README.md) (studio de musique), [`sandbox`](../sandbox/README.md) (modeleur 3D),
[`rea`](../rea/README.md) (rétro-ingénierie de programmes compilés) et le jeu [`mute`](../../games/mute/README.md). Il trouve les applications ouvertes ou les
lance, leur transmet les requêtes et rend les réponses et les captures.

```
IA (client MCP) ──stdio──┐
                         ├─ pilot ──socket locale──┬─ daw
terminal, script ────────┘                         ├─ sandbox
                                                   ├─ rea
                                                   └─ mute
```

```sh
cpp-maker build release pilot daw sandbox mute
```

## Brancher une IA

`pilot mcp` est un serveur [MCP](https://modelcontextprotocol.io) sur l'entrée et la sortie standard. Pour Claude
Code, depuis la racine du dépôt :

```sh
claude mcp add applications -- "$PWD/build/host/release/bin/pilot" mcp
```

Pour un autre client, la configuration habituelle :

```json
{"mcpServers": {"applications": {"command": "/chemin/apps-lib/build/host/release/bin/pilot", "args": ["mcp"]}}}
```

| Outil | Rôle |
|---|---|
| `list_apps` | applications ouvertes, et celles qui peuvent être lancées |
| `launch_app` | ouvre une application et attend qu'elle soit prête |
| `describe_app` | notions, unités, marche à suivre et méthodes ; avec `methods`, les paramètres exacts |
| `call` | appelle une méthode : lire, modifier, enregistrer, exporter, cliquer |
| `screenshot` | montre la fenêtre, ou un seul élément, au modèle |
| `close_app` | ferme l'application |

Les versions du protocole jusqu'à 2025-11-25 (ouverture par `initialize`) et la version 2026-07-28
(`server/discover`) sont acceptées. Les messages sont traités l'un après l'autre : pendant un long export, le
serveur ne répond pas aux autres.

## En ligne de commande

```sh
pilot launch sandbox
pilot describe sandbox entity.                 # méthodes et paramètres
pilot call sandbox entity.add_shape '{"shape": "box", "size": [4, 2.5, 3], "name": "Cabane"}'
pilot call sandbox camera.set '{"view": "iso"}'
pilot screenshot sandbox cabane.png
pilot call sandbox document.save '{"path": "/tmp/cabane.scene"}'
pilot quit sandbox
```

```sh
pilot launch daw
pilot call daw document.new '{"content": "demo"}'
pilot call daw transport.play
pilot call daw --timeout=600 document.export '{"path": "/tmp/demo.wav"}'
```

```sh
pilot launch rea                                 # ouvre la station d'analyse
pilot call rea document.open '{"path": "/bin/ls"}'   # charge ELF, PE, Mach-O, APK, WASM, .NET…
pilot call rea binary.info
pilot call rea functions.list '{"limit": 20}'
pilot call rea function.get '{"name": "main"}'
pilot call rea entities.list '{"kind": "method", "limit": 50}'
pilot call rea report.export '{"path": "/tmp/ls.md"}'
pilot call rea tools.list
pilot call rea --timeout=900 tools.run '{"tool": "ghidra", "output": "/tmp/ls.c"}'
```

Le résultat est du JSON sur la sortie standard ; une demande refusée s'explique sur la sortie d'erreur et rend le
code 1. `pilot --help` donne toutes les options.

## Piloter une application déjà ouverte

Une application n'écoute que si l'utilisateur l'a voulu : lancée par `pilot`, avec l'option `--remote`, ou par
**Réglages → Pilotage par des programmes**. Un indicateur dans sa fenêtre montre alors que le pilotage est actif et
combien de programmes sont connectés ; le même menu l'arrête. Ce réglage n'est pas gardé d'un lancement à l'autre.

## Ce que l'API protège

- Rien ne passe par le réseau : la socket est un fichier que seul l'utilisateur peut ouvrir.
- Un fichier existant n'est remplacé qu'avec `"overwrite": true`.
- Une modification non enregistrée n'est perdue qu'avec `"discard": true`.
- Chaque modification faite par requête est une étape d'annulation : Ctrl+Z la défait.

Ces garde-fous évitent les erreurs, pas les abus : une IA branchée ici peut écrire des fichiers avec les droits de
l'utilisateur, et un script de scène enregistré par elle s'exécute dans le mode Jeu.

## Rendre une autre application pilotable

1. Suivre [`graphics.remote_ui`](../../libs/graphics/remote_ui/README.md) et accepter l'option `--remote[=dossier]`.
2. Fournir au moins `app.state` et `app.quit`, dont `pilot` se sert.
3. L'ajouter à `kApps` dans [`launcher.hpp`](include/pilot/launcher.hpp).

## Tests

```sh
cpp-maker test pilot        # protocole et outils, devant une application factice
```

`cpp-maker test daw sandbox` conduit les vraies applications par leur socket, sans écran.
