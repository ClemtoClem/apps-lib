#!/usr/bin/env bash
# Compile un jeu pour Android et produit un APK.
#
#   tools/android/build-game.sh <jeu> [--target CIBLE] [--lib CHEMIN.so] [options APK]
#
# Convention : le jeu est un module partagé « <jeu>-android » (entrée SDL_main)
# ou une application cpp-maker (« games/<jeu>/ ») dont les objets -fPIC sont
# reliés en bibliothèque partagée exportant SDL_main. Le script compile la cible
# avec la toolchain android-arm64, puis délègue l'empaquetage à package.sh.
#
# Exemple :
#   tools/android/build-game.sh blood-invasion
#   tools/android/build-game.sh blood-invasion --assets games/blood-invasion/assets
set -euo pipefail
source "$(dirname "$0")/env.sh"

game="${1:-}"
if [[ -z "$game" ]]; then
	echo "usage : tools/android/build-game.sh <jeu> [--target CIBLE] [--lib CHEMIN.so] [options APK]" >&2
	exit 2
fi
shift

target="${game}-android"
game_source="$PROJECT_ROOT/games/$game"
case "$game" in
	blood-invasion)
		target="blood-invasion"
		game_source="$PROJECT_ROOT/games/blood-invasion"
		;;
esac
lib=""
package_args=()
while [[ $# -gt 0 ]]; do
	case "$1" in
		--target) target="$2"; shift 2 ;;
		--lib) lib="$2"; shift 2 ;;
		--label|--package-id|--orientation|--assets|--version-code|--version-name)
			package_args+=("$1" "$2"); shift 2 ;;
		-h|--help)
			sed -n '2,17p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
		*) package_args+=("$1"); shift ;;
	esac
done

echo "→ cpp-maker build release -t android-arm64 $target"
cpp-maker build release -t android-arm64 "$target"

if [[ -z "$lib" ]]; then
	info="$(cpp-maker info "$target" 2>/dev/null || true)"
	if grep -q '^  type  *executable' <<<"$info"; then
		# Application cpp-maker : ses objets -fPIC sont déjà compilés ; on rejoue
		# la commande de lien cpp-maker avec -shared pour produire libmain.so.
		lib="$PROJECT_ROOT/build/android-arm64/release/lib/lib${target}.so"
		cpp-maker export ninja release "$target" -t android-arm64 >/dev/null
		python3 - "$PROJECT_ROOT/build/android-arm64/release/build.ninja" "$target" "$lib" <<'PYLINK'
import pathlib, shlex, subprocess, sys
ninja, target, out = sys.argv[1:4]
lines = pathlib.Path(ninja).read_text(encoding="utf-8").splitlines()
cmd = None
for i, line in enumerate(lines):
    if line.startswith("build ") and line.split(":", 1)[0].endswith(f"/bin/{target}"):
        for follow in lines[i + 1 : i + 8]:
            if follow.startswith("  cmd = "):
                cmd = follow[len("  cmd = ") :].strip()
                break
            if follow.startswith("build "):
                break
        break
if not cmd:
    sys.exit(f"commande de lien introuvable pour {target} dans {ninja}")
args = shlex.split(cmd)
if "-o" not in args:
    sys.exit(f"option -o absente de la commande de lien de {target}")
args.insert(args.index("-o"), "-shared")
args[args.index("-o") + 1] = out
subprocess.run(args, check=True)
PYLINK
		"$ANDROID_STRIP" --strip-unneeded "$lib"
	else
		lib="$(find "$PROJECT_ROOT/build/android-arm64/release/lib" -maxdepth 1 -name "lib${target}.so" -print -quit 2>/dev/null || true)"
	fi
fi
if [[ -z "$lib" || ! -f "$lib" ]]; then
	echo "erreur : librairie partagée introuvable pour '$target'." >&2
	echo "  Crée un module type = \"shared\" nommé '$target' (voir docs/games/ANDROID.md)," >&2
	echo "  ou passe --lib CHEMIN.so." >&2
	exit 1
fi

# Assets de l'APK : polices par défaut, ui.css, assets et data pack du jeu
# (sprites/audio d'origine extraits dans games/blood-invasion/assets).
has_assets=0
for arg in "${package_args[@]:-}"; do
	[[ "$arg" == "--assets" ]] && has_assets=1
done
if [[ $has_assets -eq 0 ]]; then
	staging="$ANDROID_OUT/assets-stage/$game"
	rm -rf "$staging"
	mkdir -p "$staging/fonts" "$staging/data"
	for font in DejaVuSans.ttf DejaVuSans-Bold.ttf DejaVuSansMono.ttf MaterialIcons-Regular.otf; do
		[[ -f "$PROJECT_ROOT/assets/fonts/$font" ]] && cp "$PROJECT_ROOT/assets/fonts/$font" "$staging/fonts/"
	done
	[[ -f "$PROJECT_ROOT/assets/ui.css" ]] && cp "$PROJECT_ROOT/assets/ui.css" "$staging/"
	if [[ -d "$game_source/assets" ]]; then
		cp -a "$game_source/assets/." "$staging/"
	fi
	if [[ -f "$game_source/data/demo.json" ]]; then
		cp "$game_source/data/demo.json" "$staging/data/"
	fi
	package_args+=(--assets "$staging")
fi

exec "$(dirname "$0")/package.sh" "$game" "$lib" "${package_args[@]}"
