#!/bin/bash
# The built-in rule-sets of the route presets (throneproj/routeprofiles Profile_*). FenOsa passes them to the core as
# initial_path, so the first start of a preset does not depend on downloading them.
# With them come geoip.dat and geosite.dat of Xray: servers that a provider sends as whole configurations often need them.
set -euo pipefail

DIR="${1:?usage: fetch_rulesets.sh <dir> [srslist.h]}"
LIST="${2:-build/srslist.h}"
NAMES=(
    geoip-cn geosite-cn geosite-geolocation-cn geosite-category-anticensorship geosite-gfw geosite-greatfire
    geoip-ir geosite-ir
    geoip-ru geosite-ru geosite-category-ru geosite-ru-available-only-inside geoip-ru-blocked geosite-ru-blocked
)

mkdir -p "$DIR"
for name in "${NAMES[@]}"; do
    url=$(sed -n "s|.*{\"$name\", *\"\([^\"]*\)\"}.*|\1|p" "$LIST")
    [[ -n "$url" ]] || { echo "$name is not in $LIST" >&2; exit 1; }
    curl -fLsS --retry 10 --retry-delay 20 -o "$DIR/$name.srs" "$url"
    [[ "$(head -c 3 "$DIR/$name.srs")" == SRS ]] || { echo "$name from $url is not a binary rule-set" >&2; exit 1; }
done

# The same addresses as in include/database/SettingsValues.h.
GEO=https://github.com/Loyalsoldier/v2ray-rules-dat/raw/release
sum_of() { { sha256sum "$1" 2>/dev/null || shasum -a 256 "$1"; } | cut -d ' ' -f 1; }
for name in geoip.dat geosite.dat; do
    # New ones come out every day: the file and its sum can be of two days.
    for try in 1 2 3; do
        curl -fLsS --retry 10 --retry-delay 20 -o "$DIR/$name" "$GEO/$name"
        sum=$(curl -fLsS --retry 10 --retry-delay 20 "$GEO/$name.sha256sum" | cut -d ' ' -f 1)
        [[ "$(sum_of "$DIR/$name")" != "$sum" ]] || continue 2
        sleep 20
    done
    echo "$name does not match its checksum" >&2
    exit 1
done
