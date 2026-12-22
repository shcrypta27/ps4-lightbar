#!/bin/sh
set -e
: "${OO_PS4_TOOLCHAIN:?Set OO_PS4_TOOLCHAIN to your OpenOrbis toolchain path}"
: "${GOLDHEN_SDK:?Set GOLDHEN_SDK to your GoldHEN_Plugins_SDK path}"
cd "$(dirname "$0")"
[ -f "$GOLDHEN_SDK/libGoldHEN_Hook.a" ] || make -C "$GOLDHEN_SDK"
make clean all
