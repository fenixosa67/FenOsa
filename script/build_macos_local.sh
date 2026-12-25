#!/bin/bash
# Builds Feno.app on this Mac, for this Mac's processor. Run: bash script/build_macos_local.sh
# Installs nothing. Go modules and two Go helpers are downloaded into ../mac-build. Mirrors script/deploy_macos.sh, without CI.
# Apple silicon: needs macOS 14.4, takes Qt from PATH. Intel: runs from macOS 11 on, for Macs that get no newer system;
# the official Qt and Go no longer support it, so their patched builds are downloaded and checked here.
set -euo pipefail
cd "$(dirname "$0")/.."

[ "$(uname -s)" = Darwin ] || { echo "This script runs on a Mac." >&2; exit 1; }

case "$(uname -m)" in
    arm64) GOARCH=arm64; CPU=arm64; CORE_OS=darwin; MIN_OS=14.4 ;;
    x86_64) GOARCH=amd64; CPU=x86_64; CORE_OS=darwinlegacy; MIN_OS=11.0 ;;
    *) echo "Unknown processor $(uname -m)" >&2; exit 1 ;;
esac

OUT="$(cd .. && pwd)/mac-build"
mkdir -p "$OUT/gopath" "$OUT/app"

fetch() {
    curl -fsSL --retry 3 "$1" -o "$2"
    echo "$3  $2" | shasum -a 256 -c -
}

if [ "$CPU" = x86_64 ]; then
    tools="$OUT/tools"
    rm -rf "$tools" golang.org
    mkdir -p "$tools/protoc" golang.org
    fetch https://github.com/throneproj/buildqt/releases/download/Qt_6.12.1_legacy/Qt_6.12.1_legacy_macos.tar.xz \
        "$tools/qt.tar.xz" b013bafad1adaa747936b750d26de4540e975ca1b845018df8eff2c75334aab2
    fetch https://github.com/throneproj/go/releases/download/go1.27.5_legacy/go1.27.5.darwin-amd64.tar.gz \
        "$tools/go.tar.gz" f47874b31ffb601a4ed305bb3f0c20c812731d5ed7f57b87e4509848d15df09f
    fetch https://github.com/protocolbuffers/protobuf/releases/download/v36.2/protoc-36.2-osx-x86_64.zip \
        "$tools/protoc.zip" 228cc7add4616cc14ca5e80dee83209d44449a7aee95a914ae748fa374efb078
    tar xJf "$tools/qt.tar.xz" -C "$tools"
    # build_go.sh looks for the patched Go here.
    tar xzf "$tools/go.tar.gz" -C golang.org
    unzip -q "$tools/protoc.zip" -d "$tools/protoc"
    export PATH="$tools/Qt/bin:$tools/protoc/bin:$PATH"
fi

missing=()
xcrun --find clang >/dev/null 2>&1 || missing+=("Xcode Command Line Tools")
for tool in cmake ninja go protoc qmake6 macdeployqt; do command -v "$tool" >/dev/null || missing+=("$tool"); done
if [ ${#missing[@]} -gt 0 ]; then
    printf 'Not found: %s\n' "${missing[@]}" >&2
    echo "qmake6 and macdeployqt come with Qt 6: add its bin folder to PATH." >&2
    exit 1
fi

export GOPATH="$OUT/gopath" GOBIN="$OUT/gopath/bin" GOFLAGS=-modcacherw GOTELEMETRY=off
export PATH="$GOBIN:$PATH"

echo "1/4 engine"
go install google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.12
go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2
# build_go.sh empties DEST, so it gets a folder of its own.
GOOS=$CORE_OS GOARCH=$GOARCH DEST="$OUT/core" bash script/build_go.sh

echo "2/4 program"
cp script/srslist.h "$OUT/app/"
cmake -S . -B "$OUT/app" -G Ninja -DCMAKE_BUILD_TYPE=Release -DINPUT_VERSION="${INPUT_VERSION:-}" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN_OS -DCMAKE_OSX_ARCHITECTURES=$CPU -DCMAKE_PREFIX_PATH="$(qmake6 -query QT_INSTALL_PREFIX)"
cmake --build "$OUT/app" --target FenOsa --parallel 4

echo "3/4 packing"
APP="$OUT/app/Feno.app"
cp "$OUT/core/FenoCore" "$APP/Contents/MacOS/"
macdeployqt "$APP"
# Resources, not MacOS: codesign expects only code in MacOS.
if [ -f ../program/rule-sets/geosite.dat ]; then
    mkdir -p "$APP/Contents/Resources/rule-sets"
    cp ../program/rule-sets/*.srs ../program/rule-sets/*.dat "$APP/Contents/Resources/rule-sets/"
else
    bash script/fetch_rulesets.sh "$APP/Contents/Resources/rule-sets" script/srslist.h
fi
cp LICENSE "$APP/Contents/Resources/LICENSE.txt"
cp NOTICE.md "$APP/Contents/Resources/"

if [ "$CPU" = x86_64 ]; then
    # The Qt frameworks are universal; an Intel Mac needs only its own half.
    find "$APP/Contents/Frameworks" "$APP/Contents/PlugIns" -type f | while read -r f; do
        [ "$(lipo -archs "$f" 2>/dev/null | wc -w)" -gt 1 ] || continue
        lipo "$f" -thin x86_64 -output "$f.thin"
        mv "$f.thin" "$f"
    done
fi

# One file built for a newer system is enough to keep the program from starting on an old Mac.
find "$APP/Contents" -type f | while read -r f; do
    lipo -archs "$f" >/dev/null 2>&1 || continue
    needs=$(otool -l "$f" | awk '$1 == "cmd" { c = $2 } (c == "LC_BUILD_VERSION" && $1 == "minos") || (c == "LC_VERSION_MIN_MACOSX" && $1 == "version") { print $2 }' | sort -V | tail -n 1)
    if [ "$(printf '%s\n' "$needs" "$MIN_OS" | sort -V | tail -n 1)" != "$MIN_OS" ]; then
        echo "${f#"$APP/"} needs macOS $needs, newer than $MIN_OS" >&2
        exit 1
    fi
done
# New in macOS 12: the patched Go links it as optional. A plain link would stop the engine from starting on macOS 11.
if [ "$CPU" = x86_64 ] && nm -m "$APP/Contents/MacOS/FenoCore" | grep "(undefined) external _SecTrustCopyCertificateChain " >/dev/null; then
    echo "FenoCore requires SecTrustCopyCertificateChain, which macOS 11 does not have" >&2
    exit 1
fi

echo "4/4 signing for this Mac"
codesign --force --deep --sign - "$APP"
# The list names the core as it is now. It is one more file in the program, so the program is signed again, but not the core.
bash script/sign_core.sh "$APP/Contents/Resources/FenoCore.signed" "${INPUT_VERSION:-$(cat cmake/version.txt)}" "darwin-$GOARCH" \
    "$APP/Contents/MacOS/FenoCore"
# Last: changing any file after this breaks the signature.
codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"
rm -rf "$OUT/Feno.app"
mv "$APP" "$OUT/Feno.app"
echo "Ready: $OUT/Feno.app"
