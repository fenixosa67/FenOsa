#!/bin/bash
# Builds FenOsa.app on this Mac, for this Mac's processor. Run: bash script/build_macos_local.sh
# Installs nothing. Go modules and two Go helpers are downloaded into ../mac-build. Mirrors script/deploy_macos.sh, without CI.
set -euo pipefail
cd "$(dirname "$0")/.."

[ "$(uname -s)" = Darwin ] || { echo "This script runs on a Mac." >&2; exit 1; }
missing=()
xcrun --find clang >/dev/null 2>&1 || missing+=("Xcode Command Line Tools")
for tool in cmake ninja go protoc qmake6 macdeployqt; do command -v "$tool" >/dev/null || missing+=("$tool"); done
if [ ${#missing[@]} -gt 0 ]; then
    printf 'Not found: %s\n' "${missing[@]}" >&2
    echo "qmake6 and macdeployqt come with Qt 6: add its bin folder to PATH." >&2
    exit 1
fi

case "$(uname -m)" in
    arm64) GOARCH=arm64; CPU=arm64 ;;
    x86_64) GOARCH=amd64; CPU=x86_64 ;;
    *) echo "Unknown processor $(uname -m)" >&2; exit 1 ;;
esac

OUT="$(cd .. && pwd)/mac-build"
mkdir -p "$OUT/gopath" "$OUT/app"
export GOPATH="$OUT/gopath" GOBIN="$OUT/gopath/bin" GOFLAGS=-modcacherw GOTELEMETRY=off
export PATH="$GOBIN:$PATH"

echo "1/4 engine"
go install google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.12
go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2
# build_go.sh empties DEST, so it gets a folder of its own.
GOOS=darwin GOARCH=$GOARCH DEST="$OUT/core" bash script/build_go.sh

echo "2/4 program"
cp script/srslist.h "$OUT/app/"
cmake -S . -B "$OUT/app" -G Ninja -DCMAKE_BUILD_TYPE=Release -DINPUT_VERSION="${INPUT_VERSION:-0.2.1}" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.4 -DCMAKE_OSX_ARCHITECTURES=$CPU -DCMAKE_PREFIX_PATH="$(qmake6 -query QT_INSTALL_PREFIX)"
cmake --build "$OUT/app" --target FenOsa --parallel 4

echo "3/4 packing"
APP="$OUT/app/FenOsa.app"
cp "$OUT/core/FenOsaCore" "$APP/Contents/MacOS/"
macdeployqt "$APP"
# Resources, not MacOS: codesign expects only code in MacOS.
if [ -d ../program/rule-sets ]; then
    mkdir -p "$APP/Contents/Resources/rule-sets"
    cp ../program/rule-sets/*.srs "$APP/Contents/Resources/rule-sets/"
else
    bash script/fetch_rulesets.sh "$APP/Contents/Resources/rule-sets" script/srslist.h
fi
cp LICENSE "$APP/Contents/Resources/LICENSE.txt"
cp NOTICE.md "$APP/Contents/Resources/"

echo "4/4 signing for this Mac"
# Last: changing any file after this breaks the signature.
codesign --force --deep --sign - "$APP"
codesign --verify --deep "$APP"
rm -rf "$OUT/FenOsa.app"
mv "$APP" "$OUT/FenOsa.app"
echo "Ready: $OUT/FenOsa.app"
