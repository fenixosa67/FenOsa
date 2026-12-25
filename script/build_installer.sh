#!/usr/bin/env bash
# Makes Feno-Setup.exe out of the unpacked program. Runs in Git Bash on Windows, needs Inno Setup 6.7 or newer.
# PACKING=lzma2/fast makes a trial quicker and its file larger.
set -euo pipefail
usage="usage: build_installer.sh <version> <folder with Feno.exe> <folder for the setup> [name of the file without .exe]"
version="${1:?$usage}" payload="${2:?$usage}" out="${3:?$usage}" name="${4:-Feno-Setup}"
test -f "$payload/Feno.exe" -a -f "$payload/FenoCore.exe"
iscc="${ISCC:-$(command -v iscc.exe || echo '/c/Program Files (x86)/Inno Setup 6/ISCC.exe')}"
# ISCC is a native Windows program: stop MSYS from rewriting its /-switches as paths.
MSYS_NO_PATHCONV=1 "$iscc" /Q \
    "/DAppVersion=${version#v}" \
    "/DPayload=$(cygpath -aw "$payload")" \
    "/DPacking=${PACKING:-lzma2/ultra64}" \
    "/O$(cygpath -aw "$out")" \
    "/F$name" \
    "$(cygpath -aw "$(dirname "$0")/windows_installer.iss")"
