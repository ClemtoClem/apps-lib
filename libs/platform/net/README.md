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

## `net::session`, `net::snapshot`, `net::audio` — multijoueur autoritaire et voix

- **`snapshot.hpp`** : structures sérialisables validées (entrées joueurs, joueurs, objets
  physiques/extractibles, ennemis, éléments de décor déplacés (`FixtureState`, 256 au plus), mission,
  résultat). Encodeurs/décodeurs binaires bornés qui
  rendent `NONE` sur charge utile tronquée ou incohérente.
- **`session.hpp`** : `HostSession::Start(config)` et `ClientSession::Connect(config)`. TCP fiable
  (`JoinRequest/Accepted/Rejected`, roster, prêt, `PlayerInput`, requêtes saisir/lâcher/utiliser,
  mission, snapshots fiables, chat, déconnexion) et UDP non fiable (snapshots fragmentés `MU` de
  1 100 octets réassemblés par numéro, voix `MV`). `Poll(nowMs)` non bloquant puis `TakeEvents()`.

```cpp
net::session::SessionConfig cfg;
cfg.nickname = "hote"; cfg.tcpPort = 48700; cfg.udpPort = 48701; cfg.maxPlayers = 4;
auto host = net::session::HostSession::Start(cfg);
host.Value()->Poll(nowMs);
host.Value()->SendStartMission(mission);
host.Value()->BroadcastSnapshot(snapshot, /*reliable=*/false); // UDP fragmenté, ou TCP
host.Value()->SendVoice(voicePacket);                          // routé par proximité/radio
```

- **Hôte qui ne joue pas** : avec `SessionConfig::hostPlays = false` (serveur dédié), l'hôte figure dans la
  liste avec `PeerInfo::playing` faux ; l'application ne lui donne pas de personnage.
- **Version du protocole** : `kProtocolVersion` (6). Un client d'une autre version est refusé à la connexion.
  Chaque joueur a `kPockets` (4) petits objets sur lui (`PlayerState::pockets`) et un emplacement actif (`slot`).
  Les évènements du monde portent aussi la matière de la surface touchée (`surface`).
  La mission passe par `kPhaseTransit` (trajet) entre le salon et l'arrivée.
- **`lan.hpp`** : parties du réseau local. `lan::Announcer` diffuse une annonce par seconde (nom, détail,
  port, joueurs), `lan::Scanner` tient la liste de celles des 3,5 dernières secondes. Port UDP 48710 ; les
  annonces viennent du réseau, elles sont donc bornées et validées.

```cpp
auto announcer = net::lan::Announcer::Open();              // chez l'hôte
announcer.Value()->Update({.app = "mute/2", .name = "Partie", .tcpPort = 48700}, nowMs);

auto scanner = net::lan::Scanner::Open("mute/2");          // chez celui qui cherche
if (scanner.Value()->Poll(nowMs))
	Show(scanner.Value()->Games());
```

- **`audio_transport.hpp`** : `EncodeAdpcm/DecodeAdpcm` (IMA 4 bits autonome), `EncodeVoicePacket`
  / `DecodeVoicePacket` (magie `MV`, codec, flags radio/confort, émetteur, séquence, horodatage,
  échantillons, RMS×10), `VoicePacketizer`, **`JitterBuffer`** (cible de 2 trames, réordonnancement,
  doublons/retards, débordement, PLC à décroissance réglable, statistiques de gigue) et
  **`ProximityRouter`** (routage serveur par portée ou radio).

```cpp
net::audio::VoicePacketizer tx(/*senderId=*/2);
auto bytes = tx.Packetize(samples16k, nowMs, /*radio=*/false);
net::audio::JitterBuffer jb({.targetDelayPackets = 2});
jb.Push(net::audio::DecodeVoicePacket(bytes).Value(), arrivalMs);
auto play = jb.Next();   // trame réelle ou masquée (concealed)
```

Les tests `platform.net` couvrent la sérialisation, le jitter buffer/PLC, le routage et une
boucle réelle hôte + deux clients en TCP/UDP sur la boucle locale (lobby, entrées, snapshots
fragmentés, voix de proximité et radio, refus quand la session est complète).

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
