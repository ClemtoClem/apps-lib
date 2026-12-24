#!/usr/bin/env bash
# Génère un APK debug à partir d'un libmain.so déjà compilé.
#
#   tools/android/package.sh <slug> <libmain.so> [options]
#
# Options :
#   --label TEXTE           nom affiché (défaut : slug)
#   --package-id ID         applicationId (défaut : org.appslib.<slug>)
#   --orientation VALEUR    portrait | fullSensor | sensorLandscape (défaut : fullSensor)
#   --assets DOSSIER        assets à embarquer (défaut : aucun)
#   --version-code N        (défaut : 1)
#   --version-name X        (défaut : 1.0)
#
# Le gabarit Java vient de SDL3 ($SDL3_SRC/SDL/android-project) : aucune copie
# propriétaire n'est ajoutée au dépôt. Les .so du préfixe Android sont embarqués.
set -euo pipefail
source "$(dirname "$0")/env.sh"

usage() {
	sed -n '2,17p' "$0" | sed 's/^# \{0,1\}//'
}

slug="${1:-}"
lib="${2:-}"
if [[ -z "$slug" || -z "$lib" ]]; then usage; exit 2; fi
shift 2

label="$slug"
package_id="org.appslib.${slug//[^A-Za-z0-9_.]/_}"
orientation="fullSensor"
assets_dir=""
version_code="1"
version_name="1.0"

while [[ $# -gt 0 ]]; do
	case "$1" in
		--label) label="$2"; shift 2 ;;
		--package-id) package_id="$2"; shift 2 ;;
		--orientation) orientation="$2"; shift 2 ;;
		--assets) assets_dir="$2"; shift 2 ;;
		--version-code) version_code="$2"; shift 2 ;;
		--version-name) version_name="$2"; shift 2 ;;
		-h|--help) usage; exit 0 ;;
		*) echo "option inconnue : $1" >&2; exit 2 ;;
	esac
done

[[ -f "$lib" ]] || { echo "erreur : $lib introuvable" >&2; exit 1; }
[[ -f "$SDL3_SRC/SDL/android-project/gradlew" ]] || { echo "erreur : projet Android SDL3 introuvable" >&2; exit 1; }
[[ -f "$ANDROID_PREFIX/lib/libSDL3.so" ]] || { echo "erreur : libSDL3.so Android absent ; lance tools/android/build-sdl3.sh" >&2; exit 1; }

app_dir="$ANDROID_OUT/apps/$slug"
echo "→ préparation de $app_dir"
rm -rf "$app_dir"
mkdir -p "$app_dir"
cp -a "$(dirname "$0")/app-template/." "$app_dir/"

# Glue Java SDL3 (zlib) et wrapper Gradle, copiés depuis les sources SDL3.
cp "$SDL3_SRC/SDL/android-project/gradlew" "$app_dir/gradlew"
chmod +x "$app_dir/gradlew"
cp -a "$SDL3_SRC/SDL/android-project/gradle" "$app_dir/gradle"
mkdir -p "$app_dir/app/src/main/java"
cp -a "$SDL3_SRC/SDL/android-project/app/src/main/java/org" "$app_dir/app/src/main/java/"
mkdir -p "$app_dir/app/src/main/res"
cp -a "$SDL3_SRC/SDL/android-project/app/src/main/res/mipmap-"* "$app_dir/app/src/main/res/"

# Substitution des jetons du gabarit.
python3 - "$app_dir" "$label" "$package_id" "$orientation" "$version_code" "$version_name" <<'PY'
import pathlib, sys
root, label, pkg, orientation, vcode, vname = sys.argv[1:7]
values = {
    "__LABEL__": label,
    "__APPLICATION_ID__": pkg,
    "__NAMESPACE__": pkg,
    "__ORIENTATION__": orientation,
    "__VERSION_CODE__": vcode,
    "__VERSION_NAME__": vname,
    "__MIN_SDK__": "24",
    "__TARGET_SDK__": "36",
    "__ABI__": "arm64-v8a",
    "__NDK_VERSION__": "28.2.13676358",
}
for path in pathlib.Path(root).rglob("*"):
    if not path.is_file() or path.suffix not in {".gradle", ".xml", ".properties", ".pro"}:
        continue
    text = path.read_text(encoding="utf-8")
    for key, value in values.items():
        text = text.replace(key, value)
    path.write_text(text, encoding="utf-8")
PY

# Bibliothèques natives : libmain.so + SDL3 + dépendances partagées + libc++.
jni="$app_dir/app/src/main/jniLibs/$ANDROID_ABI"
mkdir -p "$jni"
cp "$lib" "$jni/libmain.so"
cp "$ANDROID_PREFIX/lib/"*.so "$jni/" 2>/dev/null || true
libcxx="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so"
[[ -f "$libcxx" ]] && cp "$libcxx" "$jni/"

if [[ -n "$assets_dir" ]]; then
	[[ -d "$assets_dir" ]] || { echo "erreur : assets $assets_dir introuvable" >&2; exit 1; }
	mkdir -p "$app_dir/app/src/main/assets"
	cp -a "$assets_dir/." "$app_dir/app/src/main/assets/"
fi

echo "sdk.dir=$ANDROID_HOME" >"$app_dir/local.properties"

echo "→ gradle assembleDebug"
(cd "$app_dir" && ./gradlew --no-daemon --console=plain assembleDebug)

apk="$app_dir/app/build/outputs/apk/debug/app-debug.apk"
[[ -f "$apk" ]] || { echo "erreur : APK non produit" >&2; exit 1; }
echo
echo "APK : $apk"
"$ANDROID_BUILD_TOOLS/aapt2" dump badging "$apk" 2>/dev/null | grep -E "^package:|^application-label:" | sed 's/^/  /'
