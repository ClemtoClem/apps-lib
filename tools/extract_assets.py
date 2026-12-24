#!/usr/bin/env python3
"""Extrait les sprites et sons d'origine de Blood Invasion utilisés par la
tranche verticale C/SDL-UI.

Source : bundles Unity Addressables extraits de split_UnityDataAssetPack.apk
(voir docs/games/blood-invasion/EXTRACTION.md). Le script ne
modifie pas l'APK ; il lit les bundles avec UnityPy et écrit dans
games/blood-invasion/assets/{sprites,audio}.

Prérequis :
    pip install --user --break-system-packages UnityPy Pillow

Exemples :
    python3 tools/extract_assets.py --audio
    python3 tools/extract_assets.py --audio \
        --bundles build/extracted/blood-invasion/unity/assetpack/assets/aa/Android \
        --out games/blood-invasion/assets
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

try:
    import UnityPy
except ImportError:
    sys.exit("UnityPy absent : pip install --user --break-system-packages UnityPy Pillow")

HERE = Path(__file__).resolve()
DEFAULT_BUNDLES = (
    HERE.parents[1]
    / "build/extracted/blood-invasion/unity/assetpack/assets/aa/Android"
)
DEFAULT_OUT = HERE.parents[1] / "games/blood-invasion/assets"

# Sprites du jeu d'origine -> noms de fichiers utilisés par l'application C.
SPRITES = {
    "Logo_1": "logo.png",
    "Background": "background.png",
    "Icon Currency Blood": "icon_blood.png",
    "Icon Currency Gold": "icon_gold.png",
    "Icon Currency Crystal": "icon_crystal.png",
    "Icon Currency Heart": "icon_heart.png",
    "Icon Currency Soul": "icon_soul.png",
    "Icon AD Rewarded 0": "icon_ad_rewarded.png",
    "Icon Reward Chest Open": "icon_chest.png",
    "Icon Stage 1": "icon_stage1.png",
    "Icon Stage 2": "icon_stage2.png",
    "icon Stage 3": "icon_stage3.png",
    "icon Stage 4": "icon_stage4.png",
    "icon Stage 5": "icon_stage5.png",
    "icon Stage 6": "icon_stage6.png",
    "icon Stage 7": "icon_stage7.png",
    "Icon Upgrade AttackPower": "icon_upgrade_attack.png",
    "Icon Upgrade HP": "icon_upgrade_hp.png",
    "Icon Upgrade AttackRange": "icon_upgrade_range.png",
    "Icon Upgrade MoveSpped": "icon_upgrade_speed.png",
    "Icon Upgrade Cargo": "icon_upgrade_cargo.png",
    "Icon Upgrade CriticalChance": "icon_upgrade_crit.png",
    "Icon Item Crown Vampire Lord": "player.png",
    "NPC.Enemy1.Archaeologist0": "enemy_archaeologist.png",
    "NPC.Enemy2.GraveRobber0": "enemy_graverobber.png",
    "NPC.Enemy7.Witch0": "enemy_witch.png",
    "NPC.Enemy9.Guard0": "enemy_guard.png",
    "NPC.Enemy4.Monk0": "enemy_monk.png",
    "NPC.Enemy27.Cleric0": "enemy_cleric.png",
    "NPC.Enemy31.Jester0": "enemy_jester.png",
    "NPC.Enemy14.GiantKnight0_Boss": "enemy_boss.png",
    "NPC.Enemy37.SkeletonMiner0": "enemy_skeleton.png",
    "NPC.Enemy3.Sycophant0": "enemy_sycophant.png",
    "NPC.Enemy10.Noble0": "enemy_noble.png",
    "NPC.Enemy10.Noble0_MiniBoss": "enemy_noble_miniboss.png",
    "NPC.Enemy15.Farmer0": "enemy_farmer.png",
    "NPC.Enemy20.Citizen0": "enemy_citizen.png",
    "NPC.Enemy21.Blacksmith0": "enemy_blacksmith.png",
    "NPC.Enemy22.Knight0": "enemy_knight.png",
    "NPC.Enemy22.Knight0_MiniBoss": "enemy_knight_miniboss.png",
    "NPC.Enemy18.Bull0_MiniBoss": "enemy_bull.png",
    "NPC.Enemy29.HolyKnight0_Boss": "enemy_holyknight_boss.png",
    "NPC.Enemy32.ArcticWolf0": "enemy_wolf.png",
    "NPC.Enemy33.SnowWitch0_MiniBoss": "enemy_snowwitch.png",
    "NPC.Enemy36.IceKing0_Boss": "enemy_iceking_boss.png",
    "NPC.Enemy37.SkeletonMiner0_MiniBoss": "enemy_skeleton_miner.png",
    "NPC.Enemy38.SkeletonRobber0": "enemy_skeleton_robber.png",
    "NPC.Enemy40.MineWitch0": "enemy_mine_witch.png",
    "NPC.Enemy42.MineGolem0_MiniBoss": "enemy_golem.png",
    "NPC.Enemy45.DwarfMiner0": "enemy_dwarf.png",
    "NPC.Enemy46.CrimsonDemon0_Boss": "enemy_demon_boss.png",
    "NPC.Enemy47.NoviceSmith0": "enemy_smith.png",
    "NPC.Enemy48.RelicThief0": "enemy_relic_thief.png",
    "NPC.Enemy52.DwarfKing0_MiniBoss": "enemy_dwarf_king.png",
    "NPC.Enemy57.GiantGargoyle_Boss": "enemy_gargoyle_boss.png",
    "NPC.Enemy14.GiantKnight0_MiniBoss": "enemy_giant_miniboss.png",
    "NPC.Enemy12.Assassin0": "enemy_assassin.png",
    "NPC.Enemy5.Hunter1_MiniBoss": "enemy_hunter.png",
    "NPC.Enemy28.Crystal1": "enemy_crystal.png",
    "Icon Item Weapon": "item_weapon.png",
    "Icon Item Armor": "item_armor.png",
    "Icon Item Boots": "item_boots.png",
    "Icon Item Crown": "item_crown.png",
    "Icon Item Ring": "item_ring.png",
    "Icon Item Necklace": "item_necklace.png",
    "Icon Item Artifact 1": "item_artifact1.png",
    "Icon Item Artifact 2": "item_artifact2.png",
    "Icon Item Artifact 3": "item_artifact3.png",
    "Icon Item Artifact 4": "item_artifact4.png",
    "Icon Item Artifact 5": "item_artifact5.png",
    "Icon Item Artifact 6": "item_artifact6.png",
    "Icon Currency Blood Stone": "currency_blood_stone.png",
    "Icon Currecny Artifact Shard 1": "currency_artifact_shard.png",
    "Icon Item Artifact Shard 1": "item_artifact_shard.png",
    "Icon Item Chest Key Normal": "item_key_normal.png",
    "Icon Item Chest Key Rare": "item_key_rare.png",
    "Icon Item Chest Key S Grade": "item_key_srank.png",
    "Icon Skill BloodBlade": "skill_bloodblade.png",
    "Icon Skill BloodSurge": "skill_bloodsurge.png",
    "Icon Skill DeadEye": "skill_deadeye.png",
    "Sacrifice Altar": "altar.png",
    "Base WorldMap": "worldmap.png",
    "Chest 1": "chest_1.png",
    "Chest 2": "chest_2.png",
    "Popup DiliveryBat character01": "bat.png",
    "Tentacle": "tentacle.png",
    "BloodBlade": "bloodblade.png",
    "Blood": "blood.png",
    "Gold": "gold.png",
    "Crystal": "crystal.png",
    "Heart": "heart.png",
    "Soul": "soul.png",
    "Button Base Positive": "button_positive.png",
}

# Clips audio extraits (non lus pour l'instant par la tranche verticale).
AUDIO = {
    "SFX_TENTACLE_STRIKE": "sfx_tentacle_strike.wav",
    "Blood collect": "sfx_blood_collect.wav",
    "Chest Common Open": "sfx_chest_open.wav",
    "BI_BGM_STAGE_BOSS": "bgm_stage_boss.wav",
    "SFX_UI_PICKUP": "sfx_ui_pickup.wav",
    "BI_BGM_STAGE1": "bgm_stage1.wav",
    "SFX_ALTAR_BLOOD_PULSE": "sfx_altar_pulse.wav",
    "SFX_Crit_Tentacle": "sfx_crit.wav",
    "ESM_Level_Up_Sound_FX_Arcade_Casino_Kids_Mobile_App": "sfx_levelup.wav",
    "EquipmentInfo_Upgrade": "sfx_equip.wav",
    "Sacrifice Open Completed Artifact": "sfx_artifact.wav",
}


def find_bundles(root: Path) -> list[Path]:
    paths: list[Path] = []
    for pat in ("shared_assets_all*.bundle", "duplicate_assets_all*.bundle",
                "*_unitybuiltinassets_*.bundle", "stage1_assets_all*.bundle"):
        for p in sorted(root.glob(pat)):
            if p not in paths:
                paths.append(p)
    return paths


def safe_name(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", name)


def extract_sprites(bundles: list[Path], out_dir: Path) -> tuple[int, int]:
    out_dir.mkdir(parents=True, exist_ok=True)
    done: dict[str, Path] = {}
    found: set[str] = set()
    for bundle in bundles:
        try:
            env = UnityPy.load(str(bundle))
        except Exception as exc:  # bundle illisible
            print(f"! {bundle.name}: {exc}", file=sys.stderr)
            continue
        for obj in env.objects:
            if obj.type.name != "Sprite":
                continue
            try:
                data = obj.read()
                name = data.m_Name
            except Exception:
                continue
            if name in found or name not in SPRITES:
                continue
            found.add(name)
            # Le vrai fond 32x32 est dans le bundle unitybuiltinassets ; le
            # « Background » des autres bundles peut être un placeholder.
            dest = out_dir / SPRITES[name]
            try:
                img = data.image
                img.save(dest)
                done[name] = dest
                print(f"✓ sprite {name} → {dest.name} {img.size}")
            except Exception as exc:
                print(f"! sprite {name}: {exc}", file=sys.stderr)
    # Certains bundles contiennent un Background plus grand : on garde le
    # dernier extrait s'il provient du bundle builtinassets (déjà dans SPRITES).
    missing = sorted(set(SPRITES) - set(done))
    for name in missing:
        print(f"! sprite introuvable : {name}")
    return len(done), len(missing)


def extract_audio(bundles: list[Path], out_dir: Path) -> tuple[int, int]:
    out_dir.mkdir(parents=True, exist_ok=True)
    done: set[str] = set()
    for bundle in bundles:
        try:
            env = UnityPy.load(str(bundle))
        except Exception:
            continue
        for obj in env.objects:
            if obj.type.name != "AudioClip":
                continue
            try:
                data = obj.read()
                name = data.m_Name
            except Exception:
                continue
            if name in done or name not in AUDIO:
                continue
            try:
                samples = data.samples
                raw = next(iter(samples.values()))
                dest = out_dir / AUDIO[name]
                dest.write_bytes(raw)
                done.add(name)
                print(f"✓ audio {name} → {dest.name} ({len(raw)} octets)")
            except Exception as exc:
                print(f"! audio {name}: {exc}", file=sys.stderr)
    missing = sorted(set(AUDIO) - done)
    for name in missing:
        print(f"! audio introuvable : {name}")
    return len(done), len(missing)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bundles", type=Path, default=DEFAULT_BUNDLES,
                    help=f"dossier des bundles Unity (défaut : {DEFAULT_BUNDLES})")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT,
                    help=f"dossier assets de destination (défaut : {DEFAULT_OUT})")
    ap.add_argument("--audio", action="store_true", help="extraire aussi les sons")
    args = ap.parse_args()

    if not args.bundles.is_dir():
        print(f"Dossier de bundles introuvable : {args.bundles}", file=sys.stderr)
        return 1
    bundles = find_bundles(args.bundles)
    if not bundles:
        print(f"Aucun bundle Unity trouvé dans {args.bundles}", file=sys.stderr)
        return 1
    print(f"{len(bundles)} bundle(s) : " + ", ".join(b.name for b in bundles))
    n_sprites, miss_sprites = extract_sprites(bundles, args.out / "sprites")
    n_audio = miss_audio = 0
    if args.audio:
        n_audio, miss_audio = extract_audio(bundles, args.out / "audio")
    print(f"Terminé : {n_sprites} sprite(s), {n_audio} audio ; "
          f"{miss_sprites + miss_audio} manquant(s).")
    return 1 if (miss_sprites and not n_sprites) else 0


if __name__ == "__main__":
    raise SystemExit(main())
