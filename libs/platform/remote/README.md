# platform.remote

De quoi donner à une application une API JSON que des programmes de l'utilisateur, une IA par exemple, peuvent
lire et appeler : registre de méthodes typées qui se décrit lui-même, serveur JSON-RPC 2.0 sur une socket
locale, client. Sans SDL ni interface ; pour une application graphique, voir
[`graphics.remote_ui`](../../graphics/remote_ui/README.md), qui ajoute le pilotage des widgets.

## Déclarer des méthodes

```cpp
#include <remote/server.hpp>

using namespace remote;

Api api("notes", "A note-taking application.");
api.SetGuide("Notes have an id and a text. Nothing is saved until document.save.");

api.Read("note.get", "Text of a note.", {Int("id", "Id of the note").Required()}, [&](const Args &a) -> Reply {
	const Note *n = notes.Find(a.Int("id"));
	if (!n)
		return Error{ErrorCode::NotFound, std::format("no note {}", a.Int("id"))};
	return Object({{"id", n->id}, {"text", n->text}});
});
api.Change("note.set", "Changes a note.",
           {Int("id", "Id of the note").Required(), Text("color", "Color").OneOf({"yellow", "blue"}).Default("yellow")},
           [&](const Args &a) -> Reply { … });

Server server(api);
if (const auto socket = server.Start(); !socket)  // $XDG_RUNTIME_DIR/apps-lib/notes-<pid>.sock
	Say(socket.Error());
while (running)
	server.Poll();                                 // une fois par image ; n'attend jamais
```

- Types, bornes, choix et valeurs par défaut sont vérifiés avant l'appel : la fonction ne reçoit que des
  paramètres valables. Un nom inconnu est refusé avec les noms les plus proches.
- `api.describe` est fournie d'office : résumé, guide, et le schéma JSON des paramètres de chaque méthode.
- `Read` / `Change` annonce au client ce qu'il peut appeler sans risque.
- Un appel qui dure rend une `Task` : une coroutine avancée d'un pas par image, sans thread ni verrou.

```cpp
Task Save(std::filesystem::path path) {
	StartSaving(path);
	while (saving)
		co_yield Wait();                           // image suivante
	co_yield Done(Object({{"path", path.string()}}));
}
```

## Protocole

Une requête JSON-RPC par ligne, une réponse par ligne :

```sh
$ echo '{"jsonrpc":"2.0","id":1,"method":"note.get","params":{"id":3}}' | nc -U $XDG_RUNTIME_DIR/apps-lib/notes-4242.sock
{"jsonrpc":"2.0","id":1,"result":{"id":3,"text":"…"}}
```

| Code | Nom | Sens |
|---|---|---|
| −32700, −32600 | `parse_error`, `invalid_request` | le message n'est pas une requête |
| −32601, −32602 | `unknown_method`, `invalid_params` | méthode ou paramètres à corriger |
| −32000 | `refused` | demande comprise mais refusée (modifications non enregistrées…) |
| −32001 | `not_found` | l'objet visé n'existe pas |
| −32002 | `failed` | l'opération a échoué (fichier illisible…) |

Côté client, `Discover()` liste les applications qui écoutent, `Connection::Open` et `Call` leur parlent
(appels bloquants, avec un délai).

## Accès

La socket est un fichier d'un dossier que seul l'utilisateur peut ouvrir (droits 0700), et l'identité de chaque
client est revérifiée par le noyau : ni le réseau, ni un navigateur, ni un autre compte ne l'atteignent. En
revanche, tout programme de la même session peut s'y connecter : une application ne devrait l'ouvrir qu'à la
demande de l'utilisateur, et le montrer. Systèmes sans socket Unix : `Start` rend une erreur.

## Tests

```sh
cpp-maker test platform.remote
```
