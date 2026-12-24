#!/bin/bash
# Builds the packages for Android: script/build_android.sh 1.2.3 [task of Gradle ...]
# Needs Go, a JDK of 17 or newer, and the SDK of Android with an NDK of 28 or newer, whose libraries suit phones with large memory pages.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION="${1:-$(cat cmake/version.txt)}"
shift || true

: "${ANDROID_HOME:?The folder of the Android SDK}"
if [[ -z "${ANDROID_NDK_HOME:-}" || "$(basename "${ANDROID_NDK_HOME:-}")" < 28 ]]; then
  ANDROID_NDK_HOME="$ANDROID_HOME/ndk/$(ls "$ANDROID_HOME/ndk" | grep -E '^(28|29)[.]' | sort -V | tail -1)"
fi
export ANDROID_NDK_HOME

if [[ ! -f android/app/libs/core.aar || -z "${KEEP_CORE:-}" ]]; then
  GOBIN="$PWD/android/build/go"
  export GOBIN PATH="$PWD/android/build/go:$PATH"
  mkdir -p android/app/libs
  pushd core
  go install github.com/sagernet/gomobile/cmd/gomobile github.com/sagernet/gomobile/cmd/gobind
  SINGBOX=$(go list -m -f '{{.Version}}' github.com/sagernet/sing-box)
  # The same settings as in script/build_go.sh.
  gomobile bind -v -target android -androidapi 21 -javapkg io.github.fenixosa67.feno.core -trimpath \
    -tags "with_clash_api,with_quic,with_wireguard,with_utls,badlinkname,tfogo_checklinkname0" \
    -ldflags "-w -s -buildid= -X 'github.com/sagernet/sing-box/constant.Version=$SINGBOX' -X 'runtime.godebugDefault=multipathtcp=0,tlsdemote256ecc=0' -checklinkname=0" \
    -o ../android/app/libs/core.aar ./mobile
  popd
fi

cd android
./gradlew --no-daemon "-PfenoVersion=$VERSION" "${@:-:app:assembleRelease}"
cd ..

if [[ $# == 0 ]]; then
  from=android/app/build/outputs/apk/release
  cp "$from/app-universal-release.apk" Feno-android.apk
  for abi in arm64-v8a armeabi-v7a x86_64 x86; do cp "$from/app-$abi-release.apk" "Feno-android-$abi.apk"; done
  ls -l Feno-android*.apk
fi
