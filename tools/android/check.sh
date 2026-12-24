#!/usr/bin/env bash
# Vérifie l'outillage Android, l'appareil connecté et le préfixe SDL3 Android.
set -euo pipefail
source "$(dirname "$0")/env.sh"

errors=0
check_cmd() {
	if command -v "$1" >/dev/null 2>&1; then android_ok "$1 : $(command -v "$1")"; else android_bad "$1 introuvable"; errors=$((errors + 1)); fi
}
check_file() {
	if [[ -e "$2" ]]; then android_ok "$1 : $2"; else android_bad "$1 manquant : $2"; errors=$((errors + 1)); fi
}

echo "Projet      : $PROJECT_ROOT"
echo "SDK Android : $ANDROID_HOME"
echo "NDK         : ${ANDROID_NDK_HOME:-absent}"
echo "ABI / API   : $ANDROID_ABI / $ANDROID_API"
echo "Build-tools : ${ANDROID_BUILD_TOOLS:-absent}"
echo "SDL3 source : $SDL3_SRC"
echo "Préfixe SDL : $ANDROID_PREFIX"
echo
echo "Outils"
check_cmd adb
check_cmd cmake
check_cmd ninja
check_cmd java
check_cmd javac
check_cmd unzip
[[ -n "${ANDROID_BUILD_TOOLS:-}" ]] && check_cmd "$ANDROID_BUILD_TOOLS/aapt2" "$ANDROID_BUILD_TOOLS/aapt2"
[[ -n "${ANDROID_BUILD_TOOLS:-}" ]] && check_cmd "$ANDROID_BUILD_TOOLS/d8" "$ANDROID_BUILD_TOOLS/d8"
[[ -n "${ANDROID_BUILD_TOOLS:-}" ]] && check_cmd "$ANDROID_BUILD_TOOLS/zipalign" "$ANDROID_BUILD_TOOLS/zipalign"
[[ -n "${ANDROID_BUILD_TOOLS:-}" ]] && check_cmd "$ANDROID_BUILD_TOOLS/apksigner" "$ANDROID_BUILD_TOOLS/apksigner"

echo
echo "Fichiers"
check_file "toolchain CMake NDK" "$ANDROID_TOOLCHAIN_FILE"
check_file "compilateur C++" "$ANDROID_CXX"
check_file "android.jar" "$ANDROID_PLATFORM_JAR"
check_file "projet Android SDL3" "$SDL3_SRC/SDL/android-project/gradlew"
check_file "libSDL3.so Android" "$ANDROID_PREFIX/lib/libSDL3.so"
check_file "libSDL3_image.a Android" "$ANDROID_PREFIX/lib/libSDL3_image.a"
check_file "libSDL3_ttf.a Android" "$ANDROID_PREFIX/lib/libSDL3_ttf.a"
check_file "libSDL3_mixer.a Android" "$ANDROID_PREFIX/lib/libSDL3_mixer.a"
check_file "libSDL3_net.a Android" "$ANDROID_PREFIX/lib/libSDL3_net.a"

echo
echo "Appareil"
if command -v adb >/dev/null 2>&1; then
	android_adb devices -l | sed 's/^/  /'
	if android_adb get-state >/dev/null 2>&1; then
		android_ok "appareil prêt"
		android_adb shell getprop ro.product.model | sed 's/^/  modèle : /'
	else
		android_warn "aucun appareil autorisé (adb)"
	fi
fi

echo
if ((errors > 0)); then
	echo "$errors élément(s) manquant(s). Lance : tools/android/build-sdl3.sh"
	exit 1
fi
android_ok "environnement Android complet"
