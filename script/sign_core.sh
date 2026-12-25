#!/bin/bash
# Writes the list of the core's files with their sums, signed with the key of the releases. With it the core of an installed
# Feno passes its administrator rights on to this one, and the user is not asked again: see core/internal/renewal.
# The key is that of the Android version, in FENO_KEY_FILE and FENO_KEY_PASSWORD. Without it there is no list, and after the
# update to such a build the user has to give the rights once more.
set -euo pipefail
list="${1:?usage: sign_core.sh <list> <version> <system-cpu> <file>...}" version="${2#v}" system="$3"
shift 3
if [ -z "${FENO_KEY_FILE:-}" ]; then
    echo "No key: the core is not signed"
    exit 0
fi

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
chmod 700 "$work"
{
    printf 'Feno core 1\nversion %s\nsystem %s\n' "$version" "$system"
    for file in "$@"; do
        printf 'file %s %s\n' "$(openssl dgst -sha256 -r < "$file" | cut -c 1-64)" "$(basename "$file")"
    done
} > "$work/list"
openssl pkcs12 -in "$FENO_KEY_FILE" -nocerts -nodes -passin env:FENO_KEY_PASSWORD -out "$work/key" 2> /dev/null
openssl dgst -sha256 -sign "$work/key" -out "$work/signature" "$work/list"
# The core has the other half of the key, and would refuse what does not fit it.
openssl dgst -sha256 -verify "$(dirname "$0")/../core/internal/renewal/release.pub" -signature "$work/signature" "$work/list"
{
    cat "$work/list"
    printf 'signature %s\n' "$(openssl base64 -A -in "$work/signature")"
} > "$list"
