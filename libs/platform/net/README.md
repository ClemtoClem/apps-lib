# platform.net

Messagerie de réseau local et gestion Wi-Fi ad hoc. Deux sous-modules : `net::chat` (découverte
+ échanges sur SDL_net) et `net::wifi` (configuration via NetworkManager / `nmcli`).

## `net::chat` — découverte et échanges

Découverte des voisins d'un LAN ou d'une cellule Wi-Fi ad hoc (balises UDP, identification
64 bits, pseudo, port TCP) puis échange de messages et de fichiers (trames TCP à CRC-32, chunks
de 32 Kio), le tout non bloquant (`Poll` appelé à chaque image).

```cpp
#include <net/chat.hpp>
#include <sdl3/sdl3.hpp>

auto netCtx = sdl3::NetContext::Create();
net::chat::NodeConfig cfg;
cfg.nickname = "Alice";
cfg.downloadDir = "/tmp/dl";
auto node = net::chat::ChatNode::Start(cfg);

net::chat::ChatNode &n = *node.Value();
n.AddManualPeer("127.0.0.1", 48621);   // ou découverte UDP automatique
while (true) {
    n.Poll(nowMs);                      // découverte, trames, transferts
    // n.Peers(), n.Messages(), n.Transfers()
}
n.SendChat("Bonjour tout le monde");
n.SendFile(peerId, "/tmp/fichier.bin");
```

Protocole : balises `ANNOUNCE` / `PROBE` / `BYE` ; trames `HELLO`, `CHAT`, `FILE_BEGIN`,
`FILE_CHUNK`, `FILE_END`, `FILE_CANCEL`, `BYE`, encodées par `EncodeFrame` / `FrameDecoder`.

## `net::wifi` — cellule Wi-Fi ad hoc (Linux)

Gère le Wi-Fi via `nmcli` (sortie « terse » analysée) : lister les cartes et les réseaux,
créer / rejoindre une cellule IBSS, configurer l'IPv4 lien-local ou manuelle, détecter les
refus de droits et le pare-feu. Fonctions **bloquantes**, injectables pour les tests
(`CommandRunner`).

```cpp
#include <net/wifi.hpp>

net::wifi::AdhocConfig cfg;
cfg.device = "wlan0";
cfg.ssid   = "adhoc-chat";
cfg.channel = 6;
if (cfg.Validate())            // NONE = cohérent
    return 1;

net::wifi::ConfigureReport report = net::wifi::JoinAdhoc(cfg);
if (!report.ok && report.permissionDenied)
    std::puts(net::wifi::ManualInstructions(cfg).CStr());   // marche à suivre manuelle

net::wifi::LeaveAdhoc(cfg);
```

## Tests

```sh
cpp-maker test platform.net
```
