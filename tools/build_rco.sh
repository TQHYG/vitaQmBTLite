#!/usr/bin/env bash
# Regenerate module_user/resource/vitaQmBTLite.rco from its XML source.
#
# The .rco is committed so that normal builds (and CI) do not need a host C toolchain or network
# access. Run this after editing module_user/resource/vitaQmBTLite.xml or the textures.
#
# Requirements: cmake, a host C/C++ compiler, git, network access on first run.

set -euo pipefail

PSP2CXML_TAG="d971a9a9892c122b4edef15d335326b2a551fec4"

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
work="$root/build-tools"
src="$work/psp2cxml-tool"
build="$work/psp2cxml-tool-build"
tool="$build/psp2cxml-tool"

if [[ ! -x "$tool" ]]; then
    mkdir -p "$work"
    if [[ ! -d "$src/.git" ]]; then
        git clone https://github.com/Princess-of-Sleeping/psp2cxml-tool "$src"
    fi
    git -C "$src" fetch --depth 1 origin "$PSP2CXML_TAG" 2>/dev/null || true
    git -C "$src" checkout "$PSP2CXML_TAG"
    cmake -S "$src" -B "$build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$build" --parallel "$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
fi

cd "$root/module_user/resource"
# psp2cxml-tool refuses paths without a directory separator, so keep the "./" prefix.
"$tool" ./vitaQmBTLite.xml
ls -l vitaQmBTLite.rco
