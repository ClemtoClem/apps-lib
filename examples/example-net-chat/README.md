# example-net-chat

Messagerie de réseau local (`platform.net`) : découverte UDP des voisins, messages et fichiers
TCP avec progression. Gère aussi la cellule Wi-Fi ad hoc (`net::wifi`, colonne Wi-Fi de
l'interface).

```sh
cpp-maker run example-net-chat
build/host/release/bin/example-net-chat --nick Alice --frames=120 --screenshot=capture.png
# deux instances sur le même réseau :
build/host/release/bin/example-net-chat --nick Bob --peer <adresse> --say "bonjour"
```

| Option | Rôle |
|---|---|
| `--nick NOM` | pseudo |
| `--peer HÔTE` | ajoute un pair manuellement |
| `--say TEXTE` | envoie un message au lancement |
| `--device`, `--discovery-port`, `--tcp-port`, `--download-dir` | réseau |
| `--no-broadcast`, `--no-wifi` | désactive la découverte / la gestion Wi-Fi |

| Touche | Action |
|---|---|
| Échap | quitter |

![example-net-chat](../../screenshots/example-net-chat.png)
