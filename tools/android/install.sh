#!/usr/bin/env bash
# Installe et lance un APK sur le téléphone.
#
#   tools/android/install.sh <slug | chemin.apk>
#
# Sans argument de type fichier, cherche build/android/apps/<slug>/app/build/outputs/apk/debug/app-debug.apk.
set -euo pipefail
source "$(dirname "$0")/env.sh"

arg="${1:-}"
if [[ -z "$arg" ]]; then
	echo "usage : tools/android/install.sh <slug | chemin.apk>" >&2
	exit 2
fi

if [[ -f "$arg" ]]; then
	apk="$arg"
else
	apk="$ANDROID_OUT/apps/$arg/app/build/outputs/apk/debug/app-debug.apk"
fi
[[ -f "$apk" ]] || { echo "erreur : APK introuvable : $apk" >&2; exit 1; }
command -v adb >/dev/null || { echo "erreur : adb introuvable" >&2; exit 1; }

package="$("$ANDROID_BUILD_TOOLS/aapt2" dump badging "$apk" 2>/dev/null | sed -n "s/^package: name='\([^']*\)'.*/\1/p" | head -1)"
[[ -n "$package" ]] || { echo "erreur : impossible de lire le package de $apk" >&2; exit 1; }

echo "→ installation de $apk ($package)"
android_adb install -r -d "$apk"
echo "→ lancement"
android_adb shell monkey -p "$package" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || \
	android_adb shell am start -n "$package/org.libsdl.app.SDLActivity" >/dev/null
echo "OK : $package"
