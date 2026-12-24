#!/bin/sh
# Working directory is the private folder containing the verified release.
set -eu
stage=$PWD
target=$1
pid=$2
case "$stage" in */.fenosa-update-*) ;; *) exit 1 ;; esac
n=0
while kill -0 "$pid" 2>/dev/null; do
    n=$((n+1))
    [ "$n" -lt 90 ] || exit 1
    sleep 1
done
if [ "$(uname)" = Darwin ]; then
    /usr/bin/codesign --verify --deep --strict FenOsa.app
    mv "$target" previous.app
    if ! mv FenOsa.app "$target" || ! /usr/bin/open "$target"; then
        if [ -e "$target" ]; then mv "$target" failed.app; fi
        mv previous.app "$target"
        /usr/bin/open "$target"
        exit 1
    fi
else
    mkdir previous
    rollback() {
        for old in previous/*; do
            [ -e "$old" ] || continue
            name=${old##*/}
            if [ -e "$target/$name" ]; then mv "$target/$name" "$stage/$name"; fi
            mv "$old" "$target/"
        done
        (cd "$target" && ./FenOsa) &
    }
    trap rollback EXIT
    for name in FenOsa FenOsaCore usr libcronet.so rule-sets qt.conf FenOsa.png NOTICE.md LICENSE.txt; do
        [ -e "FenOsa/$name" ] || continue
        if [ -e "$target/$name" ]; then mv "$target/$name" previous/; fi
        mv "FenOsa/$name" "$target/"
    done
    trap - EXIT
    (cd "$target" && ./FenOsa) &
fi
cd /
rm -r "$stage"
