#!/bin/bash
# tools/upload_missing.sh against a stand-in for gh that keeps a release in a directory.
set -euo pipefail

fail() { echo "FAIL: $*" >&2; exit 1; }

upload="$PWD/tools/upload_missing.sh"
work="$TEST_TMPDIR/work"
mkdir -p "$work/bin" "$work/new"
export RELEASE="$work/release"
cat > "$work/bin/gh" <<'GH'
#!/bin/bash
set -euo pipefail
verb="$2"; shift 3
clobber=0; files=(); pattern=""; dir=""; json=0
while [ $# -gt 0 ]; do
    case "$1" in
        --clobber) clobber=1 ;;
        --repo | --title | --notes | --jq) shift ;;
        --json) json=1; shift ;;
        --pattern) shift; pattern="$1" ;;
        --dir) shift; dir="$1" ;;
        --verify-tag) ;;
        -*) echo "gh stand-in: unknown option $1" >&2; exit 1 ;;
        *) files+=("$1") ;;
    esac
    shift
done
case "$verb" in
    view) [ -d "$RELEASE" ] || exit 1; [ "$json" = 0 ] || ls "$RELEASE" ;;
    create) mkdir "$RELEASE" ;;
    download) cp "$RELEASE/$pattern" "$dir/" ;;
    upload)
        for f in "${files[@]}"; do
            to="$RELEASE/$(basename "$f")"
            [ ! -e "$to" ] || [ "$clobber" = 1 ] || { echo "exists: $to" >&2; exit 1; }
            cp "$f" "$to"
        done ;;
    *) exit 1 ;;
esac
GH
chmod +x "$work/bin/gh"
export PATH="$work/bin:$PATH"

# Packages whose bytes say which build they are from.
build() {
    local p
    for p in mac linux; do
        echo "$p of build $1" > "$work/new/$p.tar.gz"
        echo "checksum of $p of build $1" > "$work/new/$p.tar.gz.sha256"
    done
}
holds() { grep -q "$2" "$RELEASE/$1" || fail "$3: $1 holds: $(cat "$RELEASE/$1")"; }
run() { bash "$upload" owner/repo v1 "$@" > "$work/log" || fail "upload_missing.sh failed: $(cat "$work/log")"; }

build 1
run "$work/new/mac.tar.gz"
holds mac.tar.gz "build 1" "a new release"
[ ! -e "$RELEASE/linux.tar.gz" ] || fail "linux was not given"

# The other platform is added; the published one stays.
build 2
run "$work/new/mac.tar.gz" "$work/new/linux.tar.gz"
holds mac.tar.gz "build 1" "a second run"
holds mac.tar.gz.sha256 "build 1" "a second run"
holds linux.tar.gz "build 2" "a second run"
grep -q "left as it is: mac.tar.gz" "$work/log" || fail "not said that mac was left"

# Nothing is missing: nothing changes.
build 3
run "$work/new/mac.tar.gz" "$work/new/linux.tar.gz"
holds linux.tar.gz "build 2" "a third run"

# A lost checksum is made from the published file.
rm "$RELEASE/mac.tar.gz.sha256"
run "$work/new/mac.tar.gz"
sum="$( (command -v sha256sum >/dev/null && sha256sum "$RELEASE/mac.tar.gz" || shasum -a 256 "$RELEASE/mac.tar.gz") | awk '{print $1}')"
[ "$(cat "$RELEASE/mac.tar.gz.sha256")" = "$sum  mac.tar.gz" ] || fail "wrong checksum added"

# A checksum left over without its package goes with the new package.
rm "$RELEASE/linux.tar.gz"
run "$work/new/linux.tar.gz"
holds linux.tar.gz "build 3" "a leftover checksum"
holds linux.tar.gz.sha256 "build 3" "a leftover checksum"

echo "upload_missing_test: ok"
