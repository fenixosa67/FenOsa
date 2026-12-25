#!/bin/bash
# Packs Feno.app into a disk image: a window with the program, an arrow and the folder of the programs. Runs on a Mac with Python 3.
set -euo pipefail
usage="usage: build_dmg.sh <Feno.app> <file.dmg>"
app="${1:?$usage}" dmg="${2:?$usage}"
here="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# dmgbuild writes the look of the window itself. Other tools ask Finder to do it, and that is refused where nobody is signed in.
python3 -m venv "$work/python"
"$work/python/bin/pip" install --quiet --disable-pip-version-check dmgbuild==2.0.0 ds_store==1.3.4 mac_alias==2.2.4
rm -f "$dmg"
# The system may still be busy with the image that was made a moment ago.
for attempt in 1 2 3; do
    "$work/python/bin/dmgbuild" -s "$here/dmg_settings.py" -D app="$app" -D art="$here/../res/installer" -D icon="$here/../res/FenOsa.icns" \
        "Feno" "$dmg" && break
    [ "$attempt" -lt 3 ] || exit 1
    sleep 5
done

# What a user will drag out of it has to be the program as it was signed.
mount="$work/image"
hdiutil attach "$dmg" -nobrowse -readonly -mountpoint "$mount" >/dev/null
trap 'hdiutil detach "$mount" -force >/dev/null 2>&1 || true; rm -rf "$work"' EXIT
codesign --verify --deep --strict "$mount/$(basename "$app")"
test "$(readlink "$mount/Applications")" = /Applications
test -f "$mount/.DS_Store"
