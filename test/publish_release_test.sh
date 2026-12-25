#!/bin/bash
# Dry-run publish_release: tarball layout, checksum, standalone CLI, library link, and git tag checks.
set -euo pipefail

fail() {
    echo "publish_release_test: $*" >&2
    exit 1
}

# Locate the publish_release binary in this test's runfiles.
publish=""
for candidate in \
    "$TEST_SRCDIR/_main/publish_release" \
    "$TEST_SRCDIR/_main/tools/publish_release.sh" \
    "$(dirname "$0")/../tools/publish_release.sh"; do
    if [ -x "$candidate" ] || [ -f "$candidate" ]; then
        publish="$candidate"
        break
    fi
done
[ -n "$publish" ] || fail "cannot find publish_release"

# GNU // + /<offset> and BSD #1/<len> archives, so one platform cannot break the other.
merge_test=""
for candidate in \
    "$TEST_SRCDIR/_main/tools/merge_archives_test.py" \
    "$(dirname "$0")/../tools/merge_archives_test.py"; do
    if [ -f "$candidate" ]; then
        merge_test="$candidate"
        break
    fi
done
[ -n "$merge_test" ] || fail "cannot find merge_archives_test.py"
python3 "$merge_test" || fail "merge_archives_test.py failed"

out="$TEST_TMPDIR/out"
mkdir -p "$out"

tag="v0.1.0"
"$publish" --dry-run --tag "$tag" --out-dir "$out" > "$TEST_TMPDIR/publish.out" \
    || fail "publish_release --dry-run --tag failed: $(cat "$TEST_TMPDIR/publish.out")"

# Platform in the asset name is one of the four supported hosts.
asset=""
for name in \
    "stt-${tag}-linux-x86_64.tar.gz" \
    "stt-${tag}-linux-arm64.tar.gz" \
    "stt-${tag}-darwin-arm64.tar.gz" \
    "stt-${tag}-darwin-x86_64.tar.gz"; do
    if [ -f "$out/$name" ]; then
        asset="$name"
        break
    fi
done
[ -n "$asset" ] || fail "no tarball in $out: $(ls -la "$out")"
[ -f "$out/$asset.sha256" ] || fail "missing $asset.sha256"

# Checksum file matches the tarball.
if command -v sha256sum >/dev/null 2>&1; then
    actual="$(sha256sum "$out/$asset" | awk '{print $1}')"
else
    actual="$(shasum -a 256 "$out/$asset" | awk '{print $1}')"
fi
listed="$(awk '{print $1}' "$out/$asset.sha256")"
[ "$actual" = "$listed" ] || fail "sha256 mismatch: file $actual listed $listed"
grep -q "$actual" "$TEST_TMPDIR/publish.out" || fail "dry-run output did not print the sha256"
grep -q "http_archive(" "$TEST_TMPDIR/publish.out" || fail "dry-run output missing http_archive snippet"
grep -q "dry-run: GitHub was not touched" "$TEST_TMPDIR/publish.out" || fail "dry-run did not say GitHub was untouched"

extract="$TEST_TMPDIR/extract"
mkdir -p "$extract"
tar -C "$extract" -xzf "$out/$asset"

[ -x "$extract/bin/stt_cli" ] || fail "extracted tree missing bin/stt_cli"
[ -f "$extract/include/stt/stt.h" ] || fail "extracted tree missing include/stt/stt.h"
[ -f "$extract/BUILD.bazel" ] || fail "extracted tree missing BUILD.bazel"
[ -f "$extract/lib/libstt.a" ] || fail "extracted tree missing lib/libstt.a"
grep -q 'name = "stt"' "$extract/BUILD.bazel" || fail "BUILD.bazel missing //:stt"
grep -q 'name = "stt_cli"' "$extract/BUILD.bazel" || fail "BUILD.bazel missing //:stt_cli"
grep -q 'include/stt/stt.h' "$extract/BUILD.bazel" || fail "BUILD.bazel missing the public header"

# Standalone: no Bazel runfiles.
help_out="$TEST_TMPDIR/help.out"
(
    cd "$extract"
    env -u RUNFILES_DIR -u RUNFILES_MANIFEST_FILE -u JAVA_RUNFILES -u TEST_SRCDIR \
        ./bin/stt_cli help > "$help_out"
) || fail "extracted bin/stt_cli help failed"
grep -q "speech to text" "$help_out" || fail "help output: $(head -3 "$help_out")"

# Compile and link a tiny program against the prebuilt header and archive.
smoke_cc="$TEST_TMPDIR/smoke.cc"
smoke_bin="$TEST_TMPDIR/smoke"
cat > "$smoke_cc" <<'EOF'
#include <stt/stt.h>
int main() {
    if (stt::Engines().empty()) {
        return 1;
    }
    return stt::CheckWords("hello world").size() == 2 ? 0 : 1;
}
EOF

cxx="${CXX:-}"
if [ -z "$cxx" ]; then
    for candidate in g++ clang++ c++; do
        if command -v "$candidate" >/dev/null 2>&1 &&
            echo '#include <cstddef>' | "$candidate" -std=c++20 -x c++ -c - -o /dev/null >/dev/null 2>&1; then
            cxx="$candidate"
            break
        fi
    done
fi
[ -n "$cxx" ] || fail "need a C++20 compiler"

# Match the deployment target of the objects Bazel built on this host.
if [ "$(uname -s)" = Darwin ] && [ -z "${MACOSX_DEPLOYMENT_TARGET:-}" ]; then
    MACOSX_DEPLOYMENT_TARGET="$(vtool -show-build "$extract/bin/stt_cli" | awk '/minos / { print $2; exit }')"
    [ -n "$MACOSX_DEPLOYMENT_TARGET" ] || fail "cannot read the macOS deployment target of bin/stt_cli"
    export MACOSX_DEPLOYMENT_TARGET
fi

link_extra=()
whole_start=()
whole_end=()
case "$(uname -s)" in
    Linux)
        link_extra=(-lm -lpthread -ldl)
        whole_start=(-Wl,--whole-archive)
        whole_end=(-Wl,--no-whole-archive)
        ;;
esac

# bash 3.2 with set -u treats "${arr[@]}" as unbound when arr is empty (macOS /bin/bash).
"$cxx" -std=c++20 -O0 -I "$extract/include" "$smoke_cc" \
    ${whole_start[@]+"${whole_start[@]}"} "$extract/lib/libstt.a" ${whole_end[@]+"${whole_end[@]}"} \
    ${link_extra[@]+"${link_extra[@]}"} -o "$smoke_bin" \
    || fail "smoke link against the prebuilt library failed"
"$smoke_bin" || fail "smoke binary failed"

# --- git tag checks against a local bare origin --------------------------------

git_root="$TEST_TMPDIR/git"
mkdir -p "$git_root"
origin="$git_root/origin.git"
work="$git_root/work"

git init --bare -b main "$origin" >/dev/null
git clone "$origin" "$work" >/dev/null 2>&1
git -C "$work" config user.name "publish_release_test"
git -C "$work" config user.email "publish_release_test@example.invalid"
echo "one" > "$work/file.txt"
git -C "$work" add file.txt
git -C "$work" commit -m "one" >/dev/null
git -C "$work" push origin HEAD >/dev/null 2>&1

run_publish() {
    local label="$1"
    shift
    local log="$TEST_TMPDIR/${label}.log"
    set +e
    BUILD_WORKSPACE_DIRECTORY="$work" "$publish" "$@" > "$log" 2>&1
    local status=$?
    set -e
    echo "$status"
}

expect_fail() {
    local label="$1"
    local needle="$2"
    shift 2
    local status
    status="$(run_publish "$label" "$@")"
    [ "$status" != 0 ] || fail "$label: expected failure, succeeded: $(cat "$TEST_TMPDIR/${label}.log")"
    grep -q -- "$needle" "$TEST_TMPDIR/${label}.log" \
        || fail "$label: expected \"$needle\" in: $(cat "$TEST_TMPDIR/${label}.log")"
}

expect_ok() {
    local label="$1"
    shift
    local status
    status="$(run_publish "$label" "$@")"
    [ "$status" = 0 ] || fail "$label: expected success: $(cat "$TEST_TMPDIR/${label}.log")"
    grep -q "dry-run: GitHub was not touched" "$TEST_TMPDIR/${label}.log" \
        || fail "$label: dry-run did not finish: $(cat "$TEST_TMPDIR/${label}.log")"
}

# HEAD has no tag.
expect_fail no_tag "HEAD has no tag" --dry-run --out-dir "$TEST_TMPDIR/git-out-no-tag"

# Tag exists locally on HEAD but is not on origin: a dry run says so and does not push it.
git -C "$work" tag v0.1.0
expect_ok unpushed --dry-run --out-dir "$TEST_TMPDIR/git-out-unpushed"
grep -q "publishing pushes it" "$TEST_TMPDIR/unpushed.log" || fail "unpushed: the tag is not mentioned"
[ -z "$(git -C "$work" ls-remote --tags origin)" ] || fail "unpushed: a dry run pushed the tag"

# A remote that cannot be read is an error, not a missing tag.
expect_fail unreachable "cannot read the tags" --dry-run --remote nowhere --out-dir "$TEST_TMPDIR/git-out-nowhere"

# Tag on origin points at a different commit than HEAD.
git -C "$work" push origin v0.1.0 >/dev/null 2>&1
echo "two" >> "$work/file.txt"
git -C "$work" commit -am "two" >/dev/null
git -C "$work" tag -f v0.1.0 HEAD >/dev/null
expect_fail moved "HEAD is" --dry-run --out-dir "$TEST_TMPDIR/git-out-moved"

# Working tree is dirty. The tag was moved, so the push must replace origin's tag.
git -C "$work" push --force origin v0.1.0 >/dev/null 2>&1
echo "dirty" >> "$work/file.txt"
expect_fail dirty "working tree is not clean" --dry-run --out-dir "$TEST_TMPDIR/git-out-dirty"
git -C "$work" checkout -- file.txt

# Clean tree, lightweight tag on HEAD matches origin.
expect_ok lightweight --dry-run --out-dir "$TEST_TMPDIR/git-out-light"
grep -q "stt-v0.1.0-" "$TEST_TMPDIR/lightweight.log" || fail "lightweight: missing asset name"

# Clean tree, annotated tag on HEAD matches origin.
git -C "$work" tag -d v0.1.0 >/dev/null
git -C "$work" push origin :refs/tags/v0.1.0 >/dev/null 2>&1
git -C "$work" tag -a v0.2.0 -m v0.2.0
git -C "$work" push origin v0.2.0 >/dev/null 2>&1
expect_ok annotated --dry-run --out-dir "$TEST_TMPDIR/git-out-annotated"
grep -q "stt-v0.2.0-" "$TEST_TMPDIR/annotated.log" || fail "annotated: missing asset name"

# A real publish with a tag that is not on origin pushes the tag, then uploads. gh is a stand-in
# that keeps the release in a directory and wants the tag there before the release.
git -C "$work" push origin :refs/tags/v0.2.0 >/dev/null 2>&1
mkdir -p "$TEST_TMPDIR/bin"
cat > "$TEST_TMPDIR/bin/gh" <<'GH'
#!/bin/bash
set -euo pipefail
[ "$1" = release ] || exit 0
case "$2" in
    view)
        [ -d "$RELEASE" ] || exit 1
        case "$*" in *assets*) ls "$RELEASE" ;; *) echo "https://example.invalid/release" ;; esac ;;
    create)
        [ -n "$(git ls-remote --tags "$ORIGIN" "refs/tags/$3")" ] || exit 1
        mkdir "$RELEASE" ;;
    upload) cp "$4" "$RELEASE/" ;;
    download) cat "$RELEASE"/*.sha256 ;;
esac
GH
chmod +x "$TEST_TMPDIR/bin/gh"
status="$(PATH="$TEST_TMPDIR/bin:$PATH" RELEASE="$TEST_TMPDIR/release" ORIGIN="$origin" \
    run_publish real --out-dir "$TEST_TMPDIR/git-out-real")"
[ "$status" = 0 ] || fail "real: $(cat "$TEST_TMPDIR/real.log")"
[ "$(ls "$TEST_TMPDIR/release" | wc -l)" -eq 2 ] || fail "real: package or checksum not uploaded"

# --tag is rejected on a real publish.
expect_fail tag_without_dry_run "--tag is only allowed with --dry-run" --tag v0.2.0

echo "publish_release_test: ok"
