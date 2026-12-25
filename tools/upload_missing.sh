#!/bin/bash
# Puts release packages on GitHub, adding only what the release lacks:
#
#   tools/upload_missing.sh OWNER/REPO TAG PACKAGE.tar.gz...
#
# Each package has its PACKAGE.tar.gz.sha256 beside it. A published package is never replaced: other
# projects pin it by SHA-256, and building it again does not give the same bytes. A package that was
# published without its checksum gets the checksum of the published file.
set -euo pipefail

[ $# -ge 3 ] || {
    echo "usage: upload_missing.sh OWNER/REPO TAG PACKAGE.tar.gz..." >&2
    exit 2
}
repo="$1"
tag="$2"
shift 2

if ! gh release view "$tag" --repo "$repo" >/dev/null 2>&1; then
    # Fails without harm when another upload made the release just now.
    gh release create "$tag" --repo "$repo" --verify-tag --title "$tag" \
        --notes "Prebuilt packages of ${tag}, each with its SHA-256 beside it." || true
fi
published="$(gh release view "$tag" --repo "$repo" --json assets --jq '.assets[].name')"

is_published() { printf '%s\n' "$published" | grep -Fxq -- "$1"; }

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | awk '{print $1}'
}

for package in "$@"; do
    name="$(basename "$package")"
    if ! is_published "$name"; then
        gh release upload "$tag" "$package" --repo "$repo"
        # A checksum without its package is left over from an upload that failed.
        gh release upload "$tag" "$package.sha256" --repo "$repo" --clobber
        echo "published: $name"
    elif is_published "$name.sha256"; then
        echo "already published, left as it is: $name"
    else
        work="$(mktemp -d)"
        gh release download "$tag" --repo "$repo" --pattern "$name" --dir "$work"
        printf '%s  %s\n' "$(sha256 "$work/$name")" "$name" > "$work/$name.sha256"
        gh release upload "$tag" "$work/$name.sha256" --repo "$repo"
        rm -rf "$work"
        echo "already published, checksum added: $name"
    fi
done
