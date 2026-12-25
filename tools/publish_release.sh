#!/bin/bash
# Pack this host's stt_cli and static library as a GitHub Release tarball.
# bazel run -c opt //:publish_release
# bazel run -c opt //:publish_release -- --dry-run --tag v0.1.0
set -euo pipefail

fail() {
    echo "publish_release: $*" >&2
    exit 1
}

usage() {
    cat <<'EOF'
publish_release: pack this host's stt as a GitHub Release tarball.

  bazel run -c opt //:publish_release
  bazel run -c opt //:publish_release -- --dry-run [--tag TAG] [--out-dir DIR]

  The release tag is the single tag on git HEAD. Tag that commit; a tag that is not on
  the remote yet is pushed once the package is ready, just before the upload.
  --tag is accepted only with --dry-run, for a packaging check that has no git tree.

  --platform NAME      darwin-arm64, darwin-x86_64, linux-x86_64 or linux-arm64
  --out-dir DIR        where to write the tarball (default: a new temp directory)
  --dry-run            write and verify the tarball; do not call gh or touch GitHub
  --remote NAME        git remote the tag is on, or is pushed to (default origin)
  --repo OWNER/NAME    GitHub repository (default ggeorgiev2/stt)
EOF
}

# --- locate files built by Bazel ------------------------------------------------

script_dir() {
    local src="${BASH_SOURCE[0]}"
    while [ -L "$src" ]; do
        local dir
        dir="$(cd "$(dirname "$src")" && pwd)"
        src="$(readlink "$src")"
        [[ "$src" != /* ]] && src="$dir/$src"
    done
    cd "$(dirname "$src")" && pwd
}

runfiles_root() {
    if [ -n "${RUNFILES_DIR:-}" ] && [ -d "$RUNFILES_DIR" ]; then
        echo "$RUNFILES_DIR"
        return
    fi
    if [ -d "${0}.runfiles" ]; then
        echo "${0}.runfiles"
        return
    fi
    local dir
    dir="$(script_dir)"
    if [ -d "$dir/publish_release.runfiles" ]; then
        echo "$dir/publish_release.runfiles"
        return
    fi
    if [ -d "$dir/../publish_release.runfiles" ]; then
        echo "$dir/../publish_release.runfiles"
        return
    fi
    echo ""
}

find_file() {
    local name="$1"
    shift
    local root candidate
    root="$(runfiles_root)"
    for candidate in "$@"; do
        if [ -n "$candidate" ] && [ -e "$candidate" ]; then
            echo "$candidate"
            return
        fi
    done
    if [ -n "$root" ]; then
        for candidate in \
            "$root/_main/$name" \
            "$root/stt/$name" \
            "$root/_main/${name#./}"; do
            if [ -e "$candidate" ]; then
                echo "$candidate"
                return
            fi
        done
        local found
        found="$(find "$root" -name "$(basename "$name")" -print -quit 2>/dev/null || true)"
        if [ -n "$found" ]; then
            echo "$found"
            return
        fi
    fi
    if [ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]; then
        for candidate in \
            "$BUILD_WORKSPACE_DIRECTORY/bazel-bin/$name" \
            "$BUILD_WORKSPACE_DIRECTORY/$name"; do
            if [ -e "$candidate" ]; then
                echo "$candidate"
                return
            fi
        done
    fi
    if [ -e "bazel-bin/$name" ]; then
        echo "bazel-bin/$name"
        return
    fi
    if [ -e "$name" ]; then
        echo "$name"
        return
    fi
    return 1
}

sha256_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | awk '{print $1}'
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" | awk '{print $1}'
    else
        fail "need sha256sum or shasum"
    fi
}

detect_platform() {
    local os arch
    os="$(uname -s)"
    arch="$(uname -m)"
    case "$os" in
        Darwin) os="darwin" ;;
        Linux) os="linux" ;;
        *) fail "unsupported OS $os (need Darwin or Linux)" ;;
    esac
    case "$arch" in
        arm64 | aarch64) arch="arm64" ;;
        x86_64 | amd64) arch="x86_64" ;;
        *) fail "unsupported architecture $arch (need arm64 or x86_64)" ;;
    esac
    echo "${os}-${arch}"
}

valid_platform() {
    case "$1" in
        darwin-arm64 | darwin-x86_64 | linux-x86_64 | linux-arm64) return 0 ;;
        *) return 1 ;;
    esac
}

valid_tag() {
    local tag="$1"
    [ -n "$tag" ] || return 1
    # Clean tag: letters, digits, dots, underscores, plus, hyphen. No slash or space.
    [[ "$tag" =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ ]] || return 1
    git check-ref-format "refs/tags/$tag" >/dev/null 2>&1
}

git_workspace() {
    if [ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]; then
        echo "$BUILD_WORKSPACE_DIRECTORY"
    else
        pwd
    fi
}

git_in_workspace() {
    git -C "$(git_workspace)" "$@"
}

# The single tag that points at HEAD. Fails when HEAD is untagged or has more than one tag.
detect_head_tag() {
    local workspace tags count tag
    workspace="$(git_workspace)"
    git -C "$workspace" rev-parse --is-inside-work-tree >/dev/null 2>&1 \
        || fail "no git repository at $workspace; tag HEAD first"
    tags="$(git -C "$workspace" tag --points-at HEAD)"
    count=0
    tag=""
    if [ -n "$tags" ]; then
        count="$(printf '%s\n' "$tags" | grep -c . || true)"
        tag="$(printf '%s\n' "$tags" | head -n 1)"
    fi
    if [ "$count" -eq 0 ]; then
        fail "HEAD has no tag; tag this commit first"
    fi
    if [ "$count" -gt 1 ]; then
        fail "HEAD has multiple tags ($(printf '%s' "$tags" | tr '\n' ' ')); keep exactly one tag on HEAD"
    fi
    # Confirm describe agrees that this is an exact tag on HEAD.
    local described
    described="$(git -C "$workspace" describe --tags --exact-match HEAD 2>/dev/null)" \
        || fail "HEAD has no tag; tag this commit first"
    [ "$described" = "$tag" ] || fail "HEAD tag \"$tag\" does not match git describe \"$described\""
    echo "$tag"
}

verify_clean_work_tree() {
    local workspace status
    workspace="$(git_workspace)"
    status="$(git -C "$workspace" status --porcelain)"
    if [ -n "$status" ]; then
        fail "working tree is not clean; commit or stash changes before publishing"$'\n'"$status"
    fi
}

# A tag on the remote must resolve to the same commit as HEAD. Returns 1 when it is not there yet.
# Annotated tags are compared by the peeled refs/tags/TAG^{} SHA.
verify_remote_tag() {
    local tag="$1"
    local remote="$2"
    local workspace head_sha remote_out peeled plain remote_sha
    workspace="$(git_workspace)"
    head_sha="$(git -C "$workspace" rev-parse HEAD)"
    remote_out="$(git -C "$workspace" ls-remote --tags "$remote" "refs/tags/${tag}" "refs/tags/${tag}^{}")" \
        || fail "cannot read the tags of remote $remote"
    [ -n "$remote_out" ] || return 1
    peeled="$(printf '%s\n' "$remote_out" | awk -v ref="refs/tags/${tag}^{}" '$2 == ref { print $1; exit }')"
    plain="$(printf '%s\n' "$remote_out" | awk -v ref="refs/tags/${tag}" '$2 == ref { print $1; exit }')"
    if [ -n "$peeled" ]; then
        remote_sha="$peeled"
    else
        remote_sha="$plain"
    fi
    [ -n "$remote_sha" ] || fail "cannot read tag $tag on remote $remote"
    if [ "$remote_sha" != "$head_sha" ]; then
        fail "tag $tag on $remote is $remote_sha, but HEAD is $head_sha"
    fi
}

is_system_lib() {
    local path="$1"
    local base
    base="$(basename "$path")"
    case "$path" in
        /usr/lib/* | /usr/lib64/* | /lib/* | /lib64/* | /lib/x86_64-linux-gnu/* | /lib/aarch64-linux-gnu/* | /usr/lib/x86_64-linux-gnu/* | /usr/lib/aarch64-linux-gnu/*)
            return 0
            ;;
        /System/* | /usr/lib/system/* | /Library/Apple/*)
            return 0
            ;;
    esac
    case "$base" in
        linux-vdso.so.* | ld-linux*.so.* | ld-linux-*.so.* | libc.so.* | libm.so.* | libdl.so.* | libpthread.so.* | librt.so.* | libgcc_s.so.* | libstdc++.so.* | libresolv.so.* | libutil.so.*)
            return 0
            ;;
        libSystem*.dylib | libc++*.dylib | libobjc*.dylib | libc++abi*.dylib)
            return 0
            ;;
    esac
    return 1
}

# --- arguments -----------------------------------------------------------------

tag=""
platform=""
out_dir=""
dry_run=0
remote="origin"
push_tag=0
repo="ggeorgiev2/stt"
tag_from_flag=0

while [ $# -gt 0 ]; do
    case "$1" in
        -h | --help)
            usage
            exit 0
            ;;
        --tag)
            [ $# -ge 2 ] || fail "--tag needs a value"
            tag="$2"
            tag_from_flag=1
            shift 2
            ;;
        --tag=*)
            tag="${1#--tag=}"
            tag_from_flag=1
            shift
            ;;
        --remote)
            [ $# -ge 2 ] || fail "--remote needs a value"
            remote="$2"
            shift 2
            ;;
        --remote=*)
            remote="${1#--remote=}"
            shift
            ;;
        --platform)
            [ $# -ge 2 ] || fail "--platform needs a value"
            platform="$2"
            shift 2
            ;;
        --platform=*)
            platform="${1#--platform=}"
            shift
            ;;
        --out-dir)
            [ $# -ge 2 ] || fail "--out-dir needs a value"
            out_dir="$2"
            shift 2
            ;;
        --out-dir=*)
            out_dir="${1#--out-dir=}"
            shift
            ;;
        --repo)
            [ $# -ge 2 ] || fail "--repo needs a value"
            repo="$2"
            shift 2
            ;;
        --repo=*)
            repo="${1#--repo=}"
            shift
            ;;
        --dry-run)
            dry_run=1
            shift
            ;;
        --)
            shift
            ;;
        -*)
            fail "unknown option $1"
            ;;
        *)
            fail "unexpected argument $1; the release tag comes from git HEAD"
            ;;
    esac
done

if [ "$tag_from_flag" = 1 ] && [ "$dry_run" != 1 ]; then
    fail "--tag is only allowed with --dry-run; a real publish uses the tag on git HEAD"
fi

if [ "$tag_from_flag" = 1 ]; then
    [ -n "$tag" ] || fail "--tag needs a non-empty value"
    valid_tag "$tag" || fail "tag \"$tag\" is empty or not a clean git tag"
else
    tag="$(detect_head_tag)"
    valid_tag "$tag" || fail "tag \"$tag\" is empty or not a clean git tag"
    verify_clean_work_tree
    verify_remote_tag "$tag" "$remote" || push_tag=1
fi

if [ -z "$platform" ]; then
    platform="$(detect_platform)"
fi
valid_platform "$platform" || fail "platform \"$platform\" must be darwin-arm64, darwin-x86_64, linux-x86_64 or linux-arm64"

if [ -z "$out_dir" ]; then
    out_dir="$(mktemp -d "${TMPDIR:-/tmp}/stt-publish.XXXXXX")"
else
    mkdir -p "$out_dir"
    out_dir="$(cd "$out_dir" && pwd)"
fi

# --- gather build outputs ------------------------------------------------------

stt_cli="$(find_file stt_cli)" || fail "cannot find the built stt_cli; run through bazel run //:publish_release"
[ -f "$stt_cli" ] || fail "stt_cli is not a file: $stt_cli"
[ -x "$stt_cli" ] || chmod +x "$stt_cli"

stt_static="$(find_file libstt_static.a)" || fail "cannot find libstt_static.a; run through bazel run //:publish_release"
header="$(find_file include/stt/stt.h stt/stt.h)" || fail "cannot find include/stt/stt.h"
models_build="$(find_file models/BUILD.bazel)" || true
module_bazel="$(find_file MODULE.bazel)" || true

workspace="${BUILD_WORKSPACE_DIRECTORY:-}"
if [ -z "$workspace" ]; then
    workspace="$(pwd)"
fi

# --- stage the prebuilt Bazel repository --------------------------------------

stage="$(mktemp -d "${TMPDIR:-/tmp}/stt-stage.XXXXXX")"
cleanup() {
    rm -rf "$stage"
}
trap cleanup EXIT

mkdir -p "$stage/bin" "$stage/lib" "$stage/include/stt"
cp "$stt_cli" "$stage/bin/stt_cli"
chmod +x "$stage/bin/stt_cli"
cp "$stt_static" "$stage/lib/libstt.a"
cp "$header" "$stage/include/stt/stt.h"

# Bundle any non-system shared libraries and point the binary at lib/.
bundle_shared_libs() {
    local binary="$1"
    local os="${platform%%-*}"
    if [ "$os" = "linux" ]; then
        if command -v ldd >/dev/null 2>&1; then
            local line lib
            while IFS= read -r line; do
                lib="$(echo "$line" | awk '/=>/ {print $3}')"
                [ -n "$lib" ] && [ "$lib" != "not" ] || continue
                [ -e "$lib" ] || continue
                if is_system_lib "$lib"; then
                    continue
                fi
                cp -L "$lib" "$stage/lib/$(basename "$lib")"
            done < <(ldd "$binary")
        fi
        if command -v patchelf >/dev/null 2>&1; then
            patchelf --set-rpath '$ORIGIN/../lib' "$binary" || true
        elif command -v chrpath >/dev/null 2>&1; then
            chrpath -r '$ORIGIN/../lib' "$binary" || true
        fi
    elif [ "$os" = "darwin" ]; then
        if command -v otool >/dev/null 2>&1; then
            local lib
            while IFS= read -r lib; do
                [ -n "$lib" ] || continue
                case "$lib" in
                    @rpath/* | @loader_path/* | @executable_path/*) continue ;;
                esac
                [ -e "$lib" ] || continue
                if is_system_lib "$lib"; then
                    continue
                fi
                cp -L "$lib" "$stage/lib/$(basename "$lib")"
                if command -v install_name_tool >/dev/null 2>&1; then
                    install_name_tool -change "$lib" "@executable_path/../lib/$(basename "$lib")" "$binary" || true
                fi
            done < <(otool -L "$binary" | awk 'NR>1 {print $1}')
        fi
        if command -v install_name_tool >/dev/null 2>&1; then
            install_name_tool -add_rpath "@executable_path/../lib" "$binary" 2>/dev/null || true
        fi
    fi
}

bundle_shared_libs "$stage/bin/stt_cli"

# BUILD.bazel for the tarball: //:stt and //:stt_cli, public.
os="${platform%%-*}"
linux_linkopts='"-lm", "-lpthread", "-ldl"'
macos_linkopts=""
if [ "$os" = "linux" ]; then
    default_linkopts="$linux_linkopts"
else
    default_linkopts="$macos_linkopts"
fi

cat > "$stage/BUILD.bazel" <<EOF
# Prebuilt stt for ${platform}. Depend on //:stt for the C++ library and //:stt_cli for the binary.
load("@rules_cc//cc:defs.bzl", "cc_import", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_import(
    name = "stt_native",
    static_library = "lib/libstt.a",
    alwayslink = True,
)

cc_library(
    name = "stt",
    hdrs = ["include/stt/stt.h"],
    includes = ["include"],
    linkopts = select({
        "@platforms//os:linux": [${linux_linkopts}],
        "@platforms//os:macos": [${macos_linkopts}],
        "//conditions:default": [${default_linkopts}],
    }),
    deps = [":stt_native"],
)

alias(
    name = "stt_cli",
    actual = "bin/stt_cli",
)

exports_files(["bin/stt_cli"])
EOF

# MODULE.bazel so a bzlmod consumer can archive_override @stt. The prebuilt tree has no
# whisper.cpp sources, so this module only declares the library deps and the model pins.
version="${tag#v}"
python3 - "$stage/MODULE.bazel" "$version" "${module_bazel:-}" <<'PY'
import pathlib, re, sys
dst, version, src = sys.argv[1], sys.argv[2], sys.argv[3]
models = ""
if src and pathlib.Path(src).is_file():
    text = pathlib.Path(src).read_text()
    match = re.search(r"(# Whisper models in ggml format.*)\Z", text, re.S)
    if match:
        models = "\n" + match.group(1).rstrip() + "\n"
        if "http_file = use_repo_rule" not in models:
            models = (
                '\nhttp_file = use_repo_rule("@bazel_tools//tools/build_defs/repo:http.bzl", "http_file")\n'
                + models
            )
pathlib.Path(dst).write_text(
    f'''"""stt: prebuilt speech-to-text library and command-line tool."""

module(
    name = "stt",
    version = "{version}",
)

bazel_dep(name = "apple_support", version = "2.14.0")
bazel_dep(name = "rules_cc", version = "0.2.30")
bazel_dep(name = "platforms", version = "1.0.0")
{models}'''
)
PY

if [ -n "${models_build}" ] && [ -f "$models_build" ]; then
    mkdir -p "$stage/models"
    cp "$models_build" "$stage/models/BUILD.bazel"
elif [ -f "$workspace/models/BUILD.bazel" ]; then
    mkdir -p "$stage/models"
    cp "$workspace/models/BUILD.bazel" "$stage/models/BUILD.bazel"
fi

# --- tarball and checksum ------------------------------------------------------

asset="stt-${tag}-${platform}.tar.gz"
tarball="$out_dir/$asset"
checksum_file="$tarball.sha256"

# Deterministic-enough archive: sorted names, numeric owners.
tar -C "$stage" -czf "$tarball" \
    BUILD.bazel MODULE.bazel bin include lib \
    $( [ -d "$stage/models" ] && echo models )

sha="$(sha256_file "$tarball")"
printf '%s  %s\n' "$sha" "$asset" > "$checksum_file"

# --- verify the extracted tree -------------------------------------------------

verify_dir="$(mktemp -d "${TMPDIR:-/tmp}/stt-verify.XXXXXX")"
tar -C "$verify_dir" -xzf "$tarball"

[ -x "$verify_dir/bin/stt_cli" ] || fail "tarball is missing bin/stt_cli"
[ -f "$verify_dir/include/stt/stt.h" ] || fail "tarball is missing include/stt/stt.h"
[ -f "$verify_dir/BUILD.bazel" ] || fail "tarball is missing BUILD.bazel"
[ -f "$verify_dir/lib/libstt.a" ] || fail "tarball is missing lib/libstt.a"

help_out="$verify_dir/help.out"
if ! (cd "$verify_dir" && env -u RUNFILES_DIR -u RUNFILES_MANIFEST_FILE -u JAVA_RUNFILES -u TEST_SRCDIR \
        ./bin/stt_cli help > "$help_out"); then
    fail "extracted bin/stt_cli help failed"
fi
grep -q "speech to text" "$help_out" || fail "extracted bin/stt_cli help printed unexpected output"

# Link a tiny program against the prebuilt header and archive: no missing symbols.
smoke_cc="$verify_dir/smoke.cc"
smoke_bin="$verify_dir/smoke"
cat > "$smoke_cc" <<'EOF'
#include <stt/stt.h>
#include <iostream>
int main() {
    if (stt::Engines().empty()) {
        return 1;
    }
    const auto words = stt::CheckWords("hello world");
    std::cout << words.size() << "\n";
    return words.size() == 2 ? 0 : 1;
}
EOF

pick_cxx() {
    local candidate
    if [ -n "${CXX:-}" ]; then
        echo "$CXX"
        return
    fi
    for candidate in g++ clang++ c++; do
        if command -v "$candidate" >/dev/null 2>&1; then
            if echo '#include <cstddef>' | "$candidate" -std=c++20 -x c++ -c - -o /dev/null >/dev/null 2>&1; then
                echo "$candidate"
                return
            fi
        fi
    done
    fail "need a C++20 compiler to verify the prebuilt library"
}

cxx="$(pick_cxx)"

# System clang on macOS defaults to an older deployment target than the objects
# Bazel just built, and ld then warns about every archive member.
if [ "$os" = "darwin" ] && [ -z "${MACOSX_DEPLOYMENT_TARGET:-}" ]; then
    MACOSX_DEPLOYMENT_TARGET="$(vtool -show-build "$verify_dir/bin/stt_cli" | awk '/minos / { print $2; exit }')"
    [ -n "$MACOSX_DEPLOYMENT_TARGET" ] || fail "cannot read the macOS deployment target of bin/stt_cli"
    export MACOSX_DEPLOYMENT_TARGET
fi

link_libs=()
if [ "$os" = "linux" ]; then
    link_libs=(-lm -lpthread -ldl)
fi

# GNU ld scans an archive once; --whole-archive matches alwayslink in the tarball BUILD.
whole_start=()
whole_end=()
if [ "$os" = "linux" ]; then
    whole_start=(-Wl,--whole-archive)
    whole_end=(-Wl,--no-whole-archive)
fi

# bash 3.2 with set -u treats "${arr[@]}" as unbound when arr is empty (macOS /bin/bash).
if ! "$cxx" -std=c++20 -O0 -I "$verify_dir/include" "$smoke_cc" \
        ${whole_start[@]+"${whole_start[@]}"} "$verify_dir/lib/libstt.a" ${whole_end[@]+"${whole_end[@]}"} \
        ${link_libs[@]+"${link_libs[@]}"} -o "$smoke_bin"; then
    fail "smoke link against lib/libstt.a failed"
fi
smoke_out="$("$smoke_bin")" || fail "smoke binary failed to run"
[ "$smoke_out" = "2" ] || fail "smoke binary printed $smoke_out"

rm -rf "$verify_dir"

url="https://github.com/${repo}/releases/download/${tag}/${asset}"

print_snippet() {
    cat <<EOF

sha256: ${sha}

http_archive(
    name = "stt",
    sha256 = "${sha}",
    urls = ["${url}"],
)

# To take stt as a Bazel module, the same tarball works as:
archive_override(
    module_name = "stt",
    sha256 = "${sha}",
    urls = ["${url}"],
)
EOF
}

echo "wrote $tarball"
echo "wrote $checksum_file"
echo "out-dir: $out_dir"
echo "platform: $platform"
print_snippet

if [ "$dry_run" = 1 ]; then
    echo
    [ "$push_tag" = 0 ] || echo "tag $tag is not on $remote yet; publishing pushes it"
    echo "dry-run: GitHub was not touched"
    exit 0
fi

# --- publish -------------------------------------------------------------------

command -v gh >/dev/null 2>&1 || fail "gh is not installed; install GitHub CLI or pass --dry-run"
gh auth status >/dev/null 2>&1 || fail "gh is not authenticated; run gh auth login"

cd "$(git_workspace)"

upload_missing="$(find_file tools/upload_missing.sh)" || fail "cannot find tools/upload_missing.sh"
# Pushed only now: the tag starts the release workflow, which builds the platforms that the release
# still lacks a moment later.
[ "$push_tag" = 0 ] || git push "$remote" "refs/tags/$tag"
bash "$upload_missing" "$repo" "$tag" "$tarball"
# A package published before stays, so its checksum is the one to pin.
sha="$(gh release download "$tag" --repo "$repo" --pattern "$asset.sha256" --output - | awk '{print $1}')"

release_url="$(gh release view "$tag" --repo "$repo" --json url -q .url)"
asset_url="https://github.com/${repo}/releases/download/${tag}/${asset}"
sha_url="${asset_url}.sha256"

echo
echo "release: $release_url"
echo "asset: $asset_url"
echo "checksum: $sha_url"
print_snippet
