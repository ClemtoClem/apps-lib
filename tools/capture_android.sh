#!/usr/bin/env bash
# Capture des écrans d'un jeu Android pour l'analyse UI (EDEN, etc.).
#
#   tools/capture_android.sh <package> <slug> [--seconds 90] [--interval 2] [--video]
#
# Le téléphone doit être déverrouillé et le jeu ouvert (le script tente de le lancer).
# Les captures vont dans build/captures/<slug>/ (ignoré par git). Le script ne fait
# aucun reverse, ne déchiffre rien et n'automatise pas le gameplay : navigue toi-même.
set -euo pipefail

if [[ $# -lt 2 || "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
	cat <<'EOF'
Capture des écrans d'un jeu Android pour l'analyse UI.

  tools/capture_android.sh <package> <slug> [--seconds 90] [--interval 2] [--video]

Exemple :
  tools/capture_android.sh net.gameduo.dfd eden --seconds 120 --interval 2 --video

Déverrouille le téléphone, lance le jeu, puis navigue dans les menus pendant la capture.
Sortie : build/captures/<slug>/screens/*.png, eventuellement video.mp4 et data/.
EOF
	exit 0
fi

package="$1"
slug="$2"
shift 2
seconds=90
interval=2
video=0
while [[ $# -gt 0 ]]; do
	case "$1" in
		--seconds) seconds="$2"; shift 2 ;;
		--interval) interval="$2"; shift 2 ;;
		--video) video=1; shift ;;
		*) echo "option inconnue : $1" >&2; exit 2 ;;
	esac
done

command -v adb >/dev/null || { echo "erreur : adb introuvable" >&2; exit 1; }
adb get-state >/dev/null 2>&1 || { echo "erreur : aucun appareil adb autorisé" >&2; exit 1; }

dir="build/captures/$slug"
mkdir -p "$dir/screens" "$dir/data"

echo "→ réveil / lancement de $package"
adb shell input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || true
adb shell wm dismiss-keyguard >/dev/null 2>&1 || true
adb shell monkey -p "$package" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true

if [[ $video -eq 1 ]]; then
	echo "→ vidéo (max ${seconds}s)"
	adb shell screenrecord --time-limit "$seconds" /sdcard/capture_${slug}.mp4 >/dev/null 2>&1 &
	video_pid=$!
fi

echo "→ captures toutes les ${interval}s pendant ${seconds}s. Navigue dans le jeu."
echo "  (Ctrl+C pour arrêter plus tôt)"
start=$(date +%s)
i=0
cleanup() {
	echo
	echo "→ arrêt, récupération des données"
	if [[ $video -eq 1 ]]; then
		wait "$video_pid" 2>/dev/null || true
		adb pull "/sdcard/capture_${slug}.mp4" "$dir/video.mp4" >/dev/null 2>&1 || true
		adb shell rm -f "/sdcard/capture_${slug}.mp4" >/dev/null 2>&1 || true
	fi
	# Fichiers applicatifs externes (sauvegardes, caches, .dat) — lecture seule.
	adb shell "find /sdcard/Android/data/$package/files -maxdepth 1 -type f 2>/dev/null" |
		while IFS= read -r path; do
			[[ -n "$path" ]] || continue
			adb pull "$path" "$dir/data/$(basename "$path")" >/dev/null 2>&1 || true
		done
	echo "Captures : $dir"
}
trap cleanup EXIT INT TERM

while :; do
	now=$(date +%s)
	(( now - start < seconds )) || break
	adb exec-out screencap -p >"$dir/screens/$(printf '%04d' "$i").png" 2>/dev/null || true
	i=$((i + 1))
	sleep "$interval"
done
