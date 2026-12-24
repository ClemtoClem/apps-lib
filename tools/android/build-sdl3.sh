#!/usr/bin/env bash
# Construit SDL3 + SDL3_image + SDL3_ttf + SDL3_mixer + SDL3_net pour Android.
#   tools/android/build-sdl3.sh [--force]
#
# Sortie : build/android/<abi>/prefix/ (headers, .so, .a, .pc, CMake config).
# Aucune dépendance hôte n'est modifiée. Les codecs lourds (AVIF, JXL, WebP,
# TIFF, GME, MIDI, Opus, WavPack) sont désactivés pour garder un build rapide.
set -euo pipefail
source "$(dirname "$0")/env.sh"

force=0
[[ "${1:-}" == "--force" ]] && force=1

[[ -n "$ANDROID_NDK_HOME" ]] || {
	echo "erreur : NDK introuvable (ANDROID_NDK_HOME)." >&2
	exit 1
}
[[ -d "$SDL3_SRC/SDL" ]] || {
	echo "erreur : sources SDL3 introuvables dans $SDL3_SRC" >&2
	exit 1
}

mkdir -p "$ANDROID_OUT"
jobs="$(nproc)"
common=(
	-G Ninja
	-DCMAKE_TOOLCHAIN_FILE="$ANDROID_TOOLCHAIN_FILE"
	-DANDROID_ABI="$ANDROID_ABI"
	-DANDROID_PLATFORM="android-$ANDROID_API"
	-DANDROID_STL=c++_shared
	-DCMAKE_BUILD_TYPE=Release
	-DCMAKE_INSTALL_PREFIX="$ANDROID_PREFIX"
	-DCMAKE_PREFIX_PATH="$ANDROID_PREFIX"
	-DSDL3_DIR="$ANDROID_PREFIX/lib/cmake/SDL3"
	-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH
	-DCMAKE_POSITION_INDEPENDENT_CODE=ON
)

configure_and_build() {
	local name="$1" src="$2"
	shift 2
	local build="$ANDROID_BUILD_DIR/$name"
	if [[ $force -eq 1 ]]; then rm -rf "$build"; fi
	mkdir -p "$build"
	echo "→ $name"
	cmake -S "$src" -B "$build" "${common[@]}" "$@" >"$build/configure.log"
	cmake --build "$build" --target install -j "$jobs" >"$build/build.log"
}

configure_and_build sdl "$SDL3_SRC/SDL" \
	-DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF \
	-DSDL_EXAMPLES=OFF -DSDL_INSTALL=ON -DSDL_WERROR=OFF

configure_and_build sdl_image "$SDL3_SRC/SDL_image" \
	-DBUILD_SHARED_LIBS=OFF -DSDLIMAGE_SAMPLES=OFF -DSDLIMAGE_TESTS=OFF \
	-DSDLIMAGE_VENDORED=ON -DSDLIMAGE_AVIF=OFF -DSDLIMAGE_JXL=OFF \
	-DSDLIMAGE_TIF=OFF -DSDLIMAGE_WEBP=OFF

configure_and_build sdl_ttf "$SDL3_SRC/SDL_ttf" \
	-DBUILD_SHARED_LIBS=OFF -DSDLTTF_SAMPLES=OFF -DSDLTTF_TESTS=OFF \
	-DSDLTTF_VENDORED=ON -DSDLTTF_HARFBUZZ=OFF -DSDLTTF_PLUTOSVG=OFF

configure_and_build sdl_mixer "$SDL3_SRC/SDL_mixer" \
	-DBUILD_SHARED_LIBS=OFF -DSDLMIXER_TESTS=OFF -DSDLMIXER_EXAMPLES=OFF \
	-DSDLMIXER_VENDORED=ON -DSDLMIXER_GME=OFF -DSDLMIXER_MIDI=OFF \
	-DSDLMIXER_OPUS=OFF -DSDLMIXER_WAVPACK=OFF \
	-DSDLMIXER_VORBIS_VORBISFILE=OFF -DSDLMIXER_VORBIS_STB=ON

configure_and_build sdl_net "$SDL3_SRC/SDL_net" \
	-DBUILD_SHARED_LIBS=OFF -DSDLNET_SAMPLES=OFF

configure_and_build sdl_shadercross "$SDL3_SRC/SDL_shadercross" \
	-DBUILD_SHARED_LIBS=OFF -DSDLSHADERCROSS_SHARED=OFF -DSDLSHADERCROSS_STATIC=ON \
	-DSDLSHADERCROSS_VENDORED=ON -DSDLSHADERCROSS_DXC=OFF -DSDLSHADERCROSS_CLI=OFF \
	-DSDLSHADERCROSS_TESTS=OFF -DSDLSHADERCROSS_INSTALL=ON

echo
echo "Installé dans $ANDROID_PREFIX"
find "$ANDROID_PREFIX/lib" -maxdepth 1 -type f -printf '  %f\n' | sort
