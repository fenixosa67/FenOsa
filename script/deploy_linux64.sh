#!/bin/bash
set -euo pipefail

# The relocatable Qt prefix from throneproj/buildqt that FenOsa was built against.
QT_PREFIX="${QT_PREFIX:-$GITHUB_WORKSPACE/Qt}"

rm -rf "$DEST"
mkdir -p "$DEST/usr/lib" "$DEST/usr/plugins/platforms"

#### copy binary ####
cp "$GITHUB_WORKSPACE/build/FenOsa" "$DEST"

#### copy FenOsa.png ####
cp "$GITHUB_WORKSPACE/res/public/FenOsa.png" "$DEST"

if [[ -n "${CORE_DIR:-}" ]]; then
    cp "$CORE_DIR/FenOsaCore" "$CORE_DIR/libcronet.so" "$DEST/"
else
    source "$(dirname "$0")/extract_core_artifact.sh"
fi
bash "$(dirname "$0")/fetch_rulesets.sh" "$DEST/rule-sets" "$GITHUB_WORKSPACE/build/srslist.h"

#### copy plugins ####
cp "$QT_PREFIX/plugins/platforms/libqxcb.so" "$QT_PREFIX/plugins/platforms/libqwayland.so" "$DEST/usr/plugins/platforms"
for dir in platformthemes platforminputcontexts imageformats iconengines wayland-shell-integration wayland-decoration-client tls; do
    if [ -d "$QT_PREFIX/plugins/$dir" ]; then cp -r "$QT_PREFIX/plugins/$dir" "$DEST/usr/plugins"; fi
done

#### copy libs: what FenOsa and the plugins load from Qt/lib, followed through DT_NEEDED ####
mapfile -t queue < <(find "$DEST/usr/plugins" -type f -name '*.so' | sort)
queue=("$DEST/FenOsa" "${queue[@]}")
declare -A copied=()
for ((i = 0; i < ${#queue[@]}; i++)); do
    for lib in $(readelf -d -W "${queue[i]}" | sed -n 's/.*(NEEDED).*\[\(.*\)\]$/\1/p'); do
        case "$lib" in
        libQt6*.so.* | libxcb-cursor.so.* | libxcb-util.so.*) ;;
        *) continue ;;
        esac
        [ -z "${copied[$lib]:-}" ] || continue
        copied[$lib]=1
        src="$QT_PREFIX/lib/$lib"
        if [[ ! -e "$src" && "$lib" == libxcb-* ]]; then src="/usr/lib/x86_64-linux-gnu/$lib"; fi
        cp -L "$src" "$DEST/usr/lib/$lib"
        queue+=("$DEST/usr/lib/$lib")
    done
done
ls "$DEST/usr/lib"

# Strip before patchelf: strip can break a file patchelf had to grow.
strip --strip-unneeded "$DEST"/usr/lib/* "$DEST"/usr/plugins/*/*.so

#### fix rpath ####
# Only where it differs: Qt's installed RUNPATHs already resolve in this layout.
set_runpath() {
    [ "$(patchelf --print-rpath "$2")" = "$1" ] || patchelf --set-rpath "$1" "$2"
}
for lib in "$DEST"/usr/lib/*; do
    set_runpath '$ORIGIN' "$lib"
done
for plugin in "$DEST"/usr/plugins/*/*.so; do
    set_runpath '$ORIGIN/../../lib' "$plugin"
done
set_runpath '$ORIGIN/usr/lib' "$DEST/FenOsa"

# handle debug info
objcopy --only-keep-debug "$DEST/FenOsa" "$DEST/FenOsa.debug"
strip --strip-debug --strip-unneeded "$DEST/FenOsa"
objcopy --add-gnu-debuglink="$DEST/FenOsa.debug" "$DEST/FenOsa"
