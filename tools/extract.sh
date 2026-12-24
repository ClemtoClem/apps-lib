#!/usr/bin/env bash
# ============================================================================
# extract.sh — récupère et prépare localement les données d'un jeu Android.
#
#   ./extract.sh <package | chemin.apk> [slug]
#
# Exemples :
#   ./extract.sh com.sugarscone.bloodinvasion blood-invasion
#   ./extract.sh ~/Téléchargements/eden.apk eden
#
# Le script :
#   1. vérifie adb / apktool / java / unzip ;
#   2. récupère tous les splits via « adb shell pm path » (ou copie l'APK fourni) ;
#   3. décode le manifeste et les ressources avec apktool (repli sans smali) ;
#   4. extrait assets/ et lib/ de chaque APK dans build/extracted/<slug>/unzip/ ;
#   5. écrit un manifeste (tailles, SHA-256, chemins Unity détectés).
#
# Tout reste dans build/extracted/ (ignoré par git). Aucun déchiffrement,
# aucun contournement de DRM : les fichiers protégés sont seulement signalés.
# ============================================================================
set -euo pipefail

ADB="${ADB:-adb}"
APKTOOL="${APKTOOL:-apktool}"
OUT_ROOT="${OUT_ROOT:-build/extracted}"
SERIAL="${ANDROID_SERIAL:-}"

usage() {
	cat <<'EOF'
extract.sh — récupère et prépare localement les données d'un jeu Android.

  ./extract.sh <package | chemin.apk> [slug]

Exemples :
  ./extract.sh com.sugarscone.bloodinvasion blood-invasion
  ./extract.sh ~/Téléchargements/eden.apk eden

Le script :
  1. vérifie adb / apktool / java / unzip ;
  2. récupère tous les splits via « adb shell pm path » (ou copie l'APK fourni) ;
  3. décode le manifeste et les ressources avec apktool (repli sans smali) ;
  4. extrait assets/ et lib/ de chaque APK dans build/extracted/<slug>/unzip/ ;
  5. écrit un manifeste (tailles, SHA-256, chemins Unity détectés).

Tout reste dans build/extracted/ (ignoré par git). Aucun déchiffrement,
aucun contournement de DRM : les fichiers protégés sont seulement signalés.
EOF
}

need() {
	command -v "$1" >/dev/null 2>&1 || {
		printf 'erreur : « %s » introuvable. Installe-le ou définis %s.\n' "$1" "${2:-$1}" >&2
		exit 1
	}
}

if [[ $# -lt 1 || "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
	usage
	exit 0
fi

target="$1"
slug="${2:-}"
if [[ -z "$slug" ]]; then
	slug="$(basename "$target")"
	slug="${slug%.apk}"
	slug="${slug//[^A-Za-z0-9._-]/_}"
fi

need unzip
need java
need "$APKTOOL" APKTOOL

out="$OUT_ROOT/$slug"
apks="$out/apks"
unzip_dir="$out/unzip"
mkdir -p "$apks" "$unzip_dir" "$out/apktool"

adb_cmd=("$ADB")
if [[ -n "$SERIAL" ]]; then
	adb_cmd+=(-s "$SERIAL")
fi

if [[ "$target" == *.apk || "$target" == *.APK ]]; then
	printf '→ copie de %s\n' "$target"
	cp -f "$target" "$apks/base.apk"
else
	need "$ADB" ADB
	printf '→ appareils :\n'
	"${adb_cmd[@]}" devices -l
	mapfile -t paths < <("${adb_cmd[@]}" shell pm path "$target" 2>/dev/null | tr -d '\r' | sed 's/^package://')
	if [[ ${#paths[@]} -eq 0 ]]; then
		printf 'erreur : package « %s » introuvable sur l’appareil.\n' "$target" >&2
		exit 1
	fi
	for path in "${paths[@]}"; do
		name="$(basename "$path")"
		printf '→ %s\n' "$name"
		if ! "${adb_cmd[@]}" pull "$path" "$apks/$name"; then
			printf '  pull direct refusé, tentative exec-out…\n' >&2
			"${adb_cmd[@]}" exec-out cat "$path" >"$apks/$name"
		fi
	done
fi

base="$apks/base.apk"
[[ -f "$base" ]] || {
	printf 'erreur : base.apk absent.\n' >&2
	exit 1
}

printf '→ apktool (manifeste + ressources)\n'
if ! "$APKTOOL" d -f -o "$out/apktool/base" "$base" >"$out/apktool/apktool.log" 2>&1; then
	printf '  baksmali impossible ; repli sans sources (-s).\n' >&2
	"$APKTOOL" d -f -s -o "$out/apktool/base" "$base" >>"$out/apktool/apktool.log" 2>&1
fi

printf '→ extraction assets/ et lib/ de chaque APK\n'
for apk in "$apks"/*.apk; do
	name="$(basename "$apk" .apk)"
	dest="$unzip_dir/$name"
	mkdir -p "$dest"
	unzip -q -o "$apk" 'assets/*' 'lib/*' -d "$dest" 2>/dev/null || true
done

: >"$out/MANIFEST.tsv"
printf 'apk\tsize\tsha256\n' >>"$out/MANIFEST.tsv"
for apk in "$apks"/*.apk; do
	sha="$(sha256sum "$apk" | cut -d' ' -f1)"
	size="$(stat -c '%s' "$apk")"
	printf '%s\t%s\t%s\n' "$(basename "$apk")" "$size" "$sha" >>"$out/MANIFEST.tsv"
done

printf '→ fichiers Unity / natifs détectés\n'
{
	echo "metadata:"
	find "$unzip_dir" -path '*/assets/bin/Data/Managed/Metadata/global-metadata.dat' -printf '  %p (%s octets)\n' || true
	echo "il2cpp:"
	find "$unzip_dir" -name 'libil2cpp.so' -printf '  %p (%s octets)\n' || true
	echo "unity:"
	find "$unzip_dir" -name 'libunity.so' -printf '  %p (%s octets)\n' || true
	echo "addressables:"
	find "$unzip_dir" -path '*/assets/aa/*' -name '*.bundle' -printf '  %p\n' | head -20 || true
} | tee "$out/SUMMARY.txt"

printf '\nTerminé : %s\n' "$out"
printf 'Manifeste : %s\n' "$out/MANIFEST.tsv"
printf 'Analyse UI/assets : tools/unity_inventory.py <bundles> %s/assets_export\n' "$out"
