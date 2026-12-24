# engine.consoles

Systèmes émulés (Game Boy / Color, Game Boy Advance, Nintendo DS, NES), construits sur le cadre
[`engine.emu`](../emu/README.md). Espace de noms `consoles`.

## Game Boy / Game Boy Color (`consoles/gbc/`)

```
gbc
└─ board      bus 16 bits, RAM de travail (8 banques), E/S, DMA de l'OAM, HDMA, vitesse double
   ├─ cpu     Sharp LR35902 (durées d'instruction exactes, désassembleur)
   ├─ cart    cartouche : ROM seule, MBC1, MBC2, MBC3 (horloge), MBC5 ── ram (emu::Nvram)
   ├─ screen  160 × 144
   ├─ sound   stéréo 48 kHz
   ├─ ppu     modes 0-3 par temporisateur, fond, fenêtre, objets, palettes couleur
   ├─ apu     2 voies carrées, onde, bruit, séquenceur 512 Hz, passe-haut
   ├─ timer   DIV / TIMA
   └─ pad     right, left, up, down, a, b, select, start
```

Horloge maîtresse à 8 388 608 Hz : un cycle processeur vaut deux tops (un seul en vitesse
double). Démarrage direct sur la cartouche, sans BIOS. Option `model` : `auto`, `dmg`, `cgb`.

## Game Boy Advance et Nintendo DS (`consoles/gba/`, `consoles/nds/`, `consoles/arm/`)

Les deux consoles partagent le cœur ARM du module (`consoles::arm` : interpréteurs ARM7TDMI et
ARM946E-S, vidéo 2D et 3D, son, cartouches, BIOS logiciel ; repris de l'émulateur SDL3_Wrapper,
lignée NooDS), placé dans l'arbre `emu` par la carte `consoles::arm::Board`.

```
gba | nds
└─ board      carte ARM (une « instruction » = une image)
   ├─ screen  240 × 160 (GBA) ou 256 × 384 : les deux écrans DS empilés
   ├─ sound   stéréo 32 kHz
   ├─ pad     a, b, select, start, right, left, up, down, r, l (+ x, y sur DS)
   └─ touch   écran tactile DS (moitié basse de l'écran)
```

- BIOS : `gbaBios.bin` requis pour la GBA (option `direct-boot=1` pour sauter l'introduction) ;
  la DS démarre directement sur la cartouche. Recherche dans `assets/bios-firmware`.
- Débogueur : registres R0-R15 et CPSR, désassemblage ARM/Thumb, lecture mémoire sans toucher
  aux registres d'E/S.

## NES (`consoles/nes/`)

Noyau NES (processeur 6502, PPU, APU) également fourni.

## Chargement des ROM

`emu::SystemRegistry::Identify` / `LoadRom` acceptent un fichier simple ou une archive
(`foundation.archive`) : la première entrée dont l'extension correspond à un système est retenue
(les archives ne contenant que des correctifs IPS/UPS sont écartées).

## Tests

```sh
cpp-maker test engine.consoles
```

Les tests assemblent de petites cartouches synthétiques pour vérifier sans jeu du commerce les
calculs ARM / Thumb, la vidéo, les touches, le stylet, les états et la réinitialisation. Les ROM
de référence de Blargg (`cpu_instrs`, `instr_timing`) sont exécutées si `GBC_TEST_ROMS` désigne
leur dossier.
