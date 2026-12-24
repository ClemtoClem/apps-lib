#!/usr/bin/env bash
# Environnement commun des scripts Android (à sourcer, pas à exécuter).
#   source tools/android/env.sh
#
# Variables surchargeables : ANDROID_HOME, ANDROID_NDK_HOME, ANDROID_ABI,
# ANDROID_API, SDL3_SRC, ANDROID_PREFIX, ANDROID_BUILD_DIR, ANDROID_SERIAL.

set -euo pipefail

_android_script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="${CPP_MAKER_ROOT:-$(cd "$_android_script_dir/../.." && pwd)}"

ANDROID_HOME="${ANDROID_HOME:-$HOME/Android/Sdk}"
ANDROID_ABI="${ANDROID_ABI:-arm64-v8a}"
ANDROID_API="${ANDROID_API:-24}"
ANDROID_SERIAL="${ANDROID_SERIAL:-}"

if [[ -z "${ANDROID_NDK_HOME:-}" ]]; then
	if [[ -d "$ANDROID_HOME/ndk" ]]; then
		ANDROID_NDK_HOME="$(find "$ANDROID_HOME/ndk" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -1)"
	else
		ANDROID_NDK_HOME=""
	fi
fi

if [[ -z "${ANDROID_BUILD_TOOLS:-}" && -d "$ANDROID_HOME/build-tools" ]]; then
	ANDROID_BUILD_TOOLS="$(find "$ANDROID_HOME/build-tools" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -1)"
fi

ANDROID_PLATFORM_JAR="${ANDROID_PLATFORM_JAR:-$ANDROID_HOME/platforms/android-36/android.jar}"
SDL3_SRC="${SDL3_SRC:-$HOME/development/sdl3}"
ANDROID_OUT="${ANDROID_OUT:-$PROJECT_ROOT/build/android}"
ANDROID_BUILD_DIR="${ANDROID_BUILD_DIR:-$ANDROID_OUT/$ANDROID_ABI/build}"
ANDROID_PREFIX="${ANDROID_PREFIX:-$ANDROID_OUT/$ANDROID_ABI/prefix}"
ANDROID_TOOLCHAIN_FILE="${ANDROID_NDK_HOME:+$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake}"

ANDROID_CC=""
ANDROID_CXX=""
ANDROID_AR=""
ANDROID_STRIP=""
if [[ -n "$ANDROID_NDK_HOME" ]]; then
	_ndk_bin="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
	ANDROID_CC="$_ndk_bin/aarch64-linux-android${ANDROID_API}-clang"
	ANDROID_CXX="$_ndk_bin/aarch64-linux-android${ANDROID_API}-clang++"
	ANDROID_AR="$_ndk_bin/llvm-ar"
	ANDROID_STRIP="$_ndk_bin/llvm-strip"
fi

export PROJECT_ROOT ANDROID_HOME ANDROID_NDK_HOME ANDROID_ABI ANDROID_API
export ANDROID_BUILD_TOOLS ANDROID_PLATFORM_JAR SDL3_SRC ANDROID_OUT ANDROID_BUILD_DIR
export ANDROID_PREFIX ANDROID_TOOLCHAIN_FILE ANDROID_CC ANDROID_CXX ANDROID_AR ANDROID_STRIP
if [[ -n "$ANDROID_SERIAL" ]]; then
	export ANDROID_SERIAL
else
	unset ANDROID_SERIAL
fi

android_adb() {
	if [[ -n "${ANDROID_SERIAL:-}" ]]; then
		adb -s "$ANDROID_SERIAL" "$@"
	else
		adb "$@"
	fi
}

android_ok() { printf '  \033[32m✓\033[0m %s\n' "$*"; }
android_warn() { printf '  \033[33m!\033[0m %s\n' "$*"; }
android_bad() { printf '  \033[31m✗\033[0m %s\n' "$*"; }
