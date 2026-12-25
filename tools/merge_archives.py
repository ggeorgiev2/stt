#!/usr/bin/env python3
"""Merge static archives, keeping duplicate member names (two repack.o files, and so on)."""

from __future__ import annotations

import argparse
import pathlib
import shutil
import subprocess
import sys
import tempfile


# GNU ar uses "/" and "//"; macOS/BSD ar uses "__.SYMDEF" (often as a "#1/" long name).
_INDEX_NAMES = {
    "/",
    "/SYM64/",
    "//",
    "__.SYMDEF",
    "__.SYMDEF SORTED",
    "__.SYMDEF_64",
    "__.SYMDEF_64 SORTED",
}


def _padded_header_name(raw_name: str) -> str:
    """Header name with padding removed. Trailing '/' is kept so '//' stays '//'."""
    return raw_name.rstrip("\0 ")


def _gnu_long_name(longnames: bytes, offset: int, path: pathlib.Path) -> str:
    if offset < 0 or offset >= len(longnames):
        raise SystemExit(f"{path} has a GNU long-name offset {offset} outside the // table")
    end = longnames.find(b"\n", offset)
    piece = longnames[offset:] if end < 0 else longnames[offset:end]
    return piece.decode("ascii").rstrip("/").strip()


def read_ar(path: pathlib.Path) -> list[tuple[str, bytes]]:
    data = path.read_bytes()
    if not data.startswith(b"!<arch>\n"):
        raise SystemExit(f"{path} is not a static archive")
    off = 8
    members: list[tuple[str, bytes]] = []
    longnames = b""
    while off + 60 <= len(data):
        header = data[off : off + 60]
        raw_name = header[0:16].decode("ascii", "replace")
        size = int(header[48:58].decode("ascii").strip() or "0")
        body = data[off + 60 : off + 60 + size]
        off = off + 60 + size
        if off % 2 == 1:
            off += 1
        name = _padded_header_name(raw_name)
        # BSD / macOS: "#1/<len>" and the real name sits at the start of the body.
        if name.startswith("#1/"):
            namelen = int(name[3:].strip() or "0")
            if namelen < 0 or namelen > len(body):
                raise SystemExit(f"{path} has a truncated BSD archive name {name!r}")
            name = body[:namelen].split(b"\0", 1)[0].decode("ascii", "replace").strip()
            body = body[namelen:]
        elif name == "//":
            # GNU extended filename table. Recognize this before stripping '/'.
            longnames = body
            continue
        elif name in {"/", "/SYM64/"}:
            # GNU symbol table.
            continue
        elif name.startswith("/") and name[1:].isdigit():
            name = _gnu_long_name(longnames, int(name[1:]), path)
        else:
            # Ordinary GNU names are stored as "name/" or "name".
            name = name.rstrip("/")
        if name in _INDEX_NAMES or name.startswith("__.SYMDEF"):
            continue
        if not name:
            continue
        members.append((pathlib.Path(name).name, body))
    return members


def write_ar(path: pathlib.Path, members: list[tuple[str, bytes]]) -> None:
    longnames = bytearray()
    encoded: list[tuple[str, bytes]] = []
    for name, body in members:
        if len(name) > 15:
            idx = len(longnames)
            longnames += name.encode("ascii") + b"/\n"
            encoded.append((f"/{idx}", body))
        else:
            encoded.append((name, body))
    out = bytearray(b"!<arch>\n")
    entries = encoded
    if longnames:
        entries = [("//", bytes(longnames))] + encoded
    for name, body in entries:
        header = (
            f"{name:<16}{0:<12}{0:<6}{0:<6}{0o100644:<8}{len(body):<10}`\n"
        ).encode("ascii")
        if len(header) != 60:
            raise SystemExit(f"bad ar header for {name}: {header!r}")
        out += header
        out += body
        if len(body) % 2 == 1:
            out += b"\n"
    path.write_bytes(out)


def write_darwin_archive(path: pathlib.Path, members: list[tuple[str, bytes]]) -> None:
    # Apple's libtool writes a BSD archive that ld64 can link. Unique names keep
    # duplicate members such as two repack.o files.
    tmp = tempfile.mkdtemp(prefix="stt-merge-")
    try:
        objects: list[str] = []
        for index, (name, body) in enumerate(members):
            filename = f"{index:04d}_{pathlib.Path(name).name}"
            if not filename.endswith(".o"):
                filename += ".o"
            object_path = pathlib.Path(tmp) / filename
            object_path.write_bytes(body)
            objects.append(str(object_path))
        subprocess.check_call(["libtool", "-static", "-o", str(path), *objects])
    finally:
        shutil.rmtree(tmp)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("output")
    parser.add_argument("archives", nargs="+")
    args = parser.parse_args()
    members: list[tuple[str, bytes]] = []
    for archive in args.archives:
        members.extend(read_ar(pathlib.Path(archive)))
    if not members:
        raise SystemExit("no object files found in the input archives")
    output = pathlib.Path(args.output)
    if sys.platform == "darwin":
        write_darwin_archive(output, members)
    else:
        write_ar(output, members)
        subprocess.check_call(["ranlib", str(output)])
    return 0


if __name__ == "__main__":
    sys.exit(main())
