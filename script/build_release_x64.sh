#!/usr/bin/env bash
# Run in a clean GitHub Actions checkout with an initialized compiler environment.
set -euo pipefail
: "${INPUT_VERSION:?expected a release version}" "${GITHUB_WORKSPACE:?expected an Actions checkout}"
target="${1:?expected windows-amd64 or linux-amd64}"

fetch() {
    curl -fsSL --retry 3 "$1" -o "$2"
    echo "$3  $2" | sha256sum --check -
}

# Match the static MSVC runtime used by CMake and the relocatable Linux Qt layout
# expected by deploy_linux64.sh. Verify downloaded tools before unpacking them.
qt=https://github.com/throneproj/buildqt/releases/download/Qt_6.12.1/Qt_6.12.1
protoc=https://github.com/protocolbuffers/protobuf/releases/download/v36.2/protoc-36.2
case "$target" in
    windows-amd64)
        fetch "${qt}_x64.7z" qt.7z 4db955f70d3df4b44b05ff5773791e443c7386d191c2f92ca91a4b2c908685c0
        fetch https://github.com/throneproj/env_windows_legacy/releases/download/latest/openssl_x64.7z openssl.7z 0cc10ca8bd88a08f1f4275edf8c3f285c5988803e693d4dc8a12a85a9e544412
        fetch "$protoc-win64.zip" protoc.zip f0c128dc0d8492eceece83bb459a4c0e316764b929ffbf1aa416357fd644edd3
        7z x qt.7z
        7z x openssl.7z
        7z x -oprotoc protoc.zip
        export OPENSSL_ROOT_DIR="$PWD/openssl"
        ;;
    linux-amd64)
        fetch "${qt}_linux_x86_64.tar.xz" qt.tar.xz cfe224df896439a9645f7cbe1d2e0d993a4246f6215e547efd62d0e671a1b238
        fetch "$protoc-linux-x86_64.zip" protoc.zip 121f6c7afe1d4d0e3ea6aab9432038599250134cbf4474cb1167d2c7decd4278
        tar xJf qt.tar.xz
        unzip -q protoc.zip -d protoc
        export CRONET_PUREGO=1
        ;;
    *) exit 2 ;;
esac
export PATH="$PWD/protoc/bin:$PATH"
go install google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.12
go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2
GOOS="${target%-amd64}" GOARCH=amd64 DEST="$PWD/build/core" bash script/build_go.sh

cp script/srslist.h build/
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_UNITY_BUILD=OFF \
    -DCMAKE_PREFIX_PATH="$PWD/Qt/lib/cmake" -DINPUT_VERSION="$INPUT_VERSION"
cmake --build build --parallel 4 --target FenOsa -- -k 0

export DEST="$PWD/deployment/Feno"
if [[ "$target" == windows-amd64 ]]; then
    mkdir -p "$DEST"
    cp build/Feno.exe build/core/FenoCore.exe build/core/libcronet.dll "$DEST/"
    bash script/sign_core.sh "$DEST/FenoCore.signed" "$INPUT_VERSION" "$target" "$DEST/FenoCore.exe" "$DEST/libcronet.dll"
    bash script/fetch_rulesets.sh "$DEST/rule-sets" build/srslist.h
    cp LICENSE "$DEST/LICENSE.txt"
    cp NOTICE.md "$DEST/"
    cd deployment
    7z a -tzip -mx=5 "../Feno-$target.zip" Feno
    cd ..
    bash script/build_installer.sh "$INPUT_VERSION" "$DEST" "$PWD"
else
    CORE_DIR="$PWD/build/core" bash script/deploy_linux64.sh
    rm "$DEST/Feno.debug"
    cp LICENSE "$DEST/LICENSE.txt"
    cp NOTICE.md "$DEST/"
    printf '[Paths]\nPlugins=usr/plugins\n' > "$DEST/qt.conf"
    test -x "$DEST/FenoCore"
    bash script/sign_core.sh "$DEST/FenoCore.signed" "$INPUT_VERSION" "$target" "$DEST/FenoCore"
    test "$("$DEST/Feno" --headless --version)" = "Feno $INPUT_VERSION"
    cd deployment
    zip -qr "../Feno-$target.zip" Feno
fi
