#!/usr/bin/env python3
"""Read GNU and BSD archives so a fix for one format cannot drop the other."""

from __future__ import annotations

import pathlib
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import merge_archives  # noqa: E402


def _header(name: str, size: int) -> bytes:
    header = f"{name:<16}{0:<12}{0:<6}{0:<6}{0o100644:<8}{size:<10}`\n".encode("ascii")
    if len(header) != 60:
        raise SystemExit(f"bad test header for {name!r}")
    return header


def _member(name: str, body: bytes) -> bytes:
    out = _header(name, len(body)) + body
    if len(body) % 2 == 1:
        out += b"\n"
    return out


def write_gnu_archive(path: pathlib.Path) -> None:
    # GNU ar: "//" holds long names, "/<offset>" points into that table, "/" is the symbol index.
    long_a = "double_metaphone.pic.o"
    long_b = "miniaudio_impl.pic.o"
    table = long_a.encode("ascii") + b"/\n" + long_b.encode("ascii") + b"/\n"
    body_a = b"GNU-A"
    body_b = b"GNU-B-LONG"
    body_short = b"SHORT"
    data = b"!<arch>\n"
    data += _member("/", b"\0\0\0\0")
    data += _member("//", table)
    data += _member("/0", body_a)
    data += _member(f"/{len(long_a) + 2}", body_b)
    data += _member("short.o/", body_short)
    path.write_bytes(data)


def write_bsd_archive(path: pathlib.Path) -> None:
    # BSD / macOS ar: "#1/<len>" stores the real name at the start of the member body.
    def bsd_member(name: str, payload: bytes) -> bytes:
        encoded = name.encode("ascii") + b"\0"
        # Pad the stored name so the object body stays aligned.
        if len(encoded) % 2 == 1:
            encoded += b"\0"
        body = encoded + payload
        return _member(f"#1/{len(encoded)}", body)

    data = b"!<arch>\n"
    data += bsd_member("__.SYMDEF", b"\0\0\0\0")
    data += bsd_member("double_metaphone.pic.o", b"BSD-A")
    data += bsd_member("repack.o", b"BSD-REPACK-1")
    data += bsd_member("repack.o", b"BSD-REPACK-2")
    path.write_bytes(data)


def expect(members: list[tuple[str, bytes]], want: list[tuple[str, bytes]], label: str) -> None:
    if members != want:
        raise SystemExit(f"{label}: got {members!r}, want {want!r}")


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        gnu = root / "gnu.a"
        bsd = root / "bsd.a"
        write_gnu_archive(gnu)
        write_bsd_archive(bsd)

        expect(
            merge_archives.read_ar(gnu),
            [
                ("double_metaphone.pic.o", b"GNU-A"),
                ("miniaudio_impl.pic.o", b"GNU-B-LONG"),
                ("short.o", b"SHORT"),
            ],
            "GNU // + /<offset>",
        )
        expect(
            merge_archives.read_ar(bsd),
            [
                ("double_metaphone.pic.o", b"BSD-A"),
                ("repack.o", b"BSD-REPACK-1"),
                ("repack.o", b"BSD-REPACK-2"),
            ],
            "BSD #1/<len>",
        )

        merged = root / "merged.a"
        merge_archives.write_ar(
            merged,
            merge_archives.read_ar(gnu) + merge_archives.read_ar(bsd),
        )
        expect(
            merge_archives.read_ar(merged),
            [
                ("double_metaphone.pic.o", b"GNU-A"),
                ("miniaudio_impl.pic.o", b"GNU-B-LONG"),
                ("short.o", b"SHORT"),
                ("double_metaphone.pic.o", b"BSD-A"),
                ("repack.o", b"BSD-REPACK-1"),
                ("repack.o", b"BSD-REPACK-2"),
            ],
            "merged GNU+BSD members",
        )
    print("merge_archives_test: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
