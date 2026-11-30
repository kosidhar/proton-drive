#!/usr/bin/env python3
"""Verify 32-bit CPIO newc (070701/070702) file modes from stdin for rpm-ostree (#552).

RPMTAG_FILEMODES in an RPM header is 16-bit and silently truncates upper bits like
Go's fs.ModeDir (0x80000000), which rpm-ostree rejects with "invalid bits in mode".
Reading the CPIO payload directly checks the full 32-bit c_mode of every entry.
"""

import sys

ALLOWED_MODES = {0o40755, 0o100644, 0o100755, 0o120777}
NEWC_MAGICS = (b"070701", b"070702")


def read_exact(stream, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = stream.read(n - len(buf))
        if not chunk:
            raise EOFError(f"unexpected EOF reading CPIO stream (wanted {n} bytes, got {len(buf)})")
        buf.extend(chunk)
    return bytes(buf)


def skip_exact(stream, n: int) -> None:
    remaining = n
    while remaining > 0:
        chunk = stream.read(min(remaining, 65536))
        if not chunk:
            raise EOFError(f"unexpected EOF skipping {n} bytes in CPIO stream")
        remaining -= len(chunk)


def pad4(n: int) -> int:
    return (4 - (n % 4)) % 4


def check_stream(stream) -> int:
    entries = 0
    bad = []
    saw_trailer = False

    while True:
        header = read_exact(stream, 110)
        magic = header[:6]
        if magic not in NEWC_MAGICS:
            print(f"cpio: unexpected header magic {magic!r}", file=sys.stderr)
            return 1
        mode = int(header[14:22], 16)
        filesize = int(header[54:62], 16)
        namesize = int(header[94:102], 16)
        if namesize == 0:
            print("cpio: entry with empty name", file=sys.stderr)
            return 1
        name_raw = read_exact(stream, namesize)
        skip_exact(stream, pad4(110 + namesize))
        name = name_raw.rstrip(b"\0").decode("utf-8", errors="replace")
        skip_exact(stream, filesize + pad4(filesize))

        if name == "TRAILER!!!":
            saw_trailer = True
            break

        entries += 1
        if mode not in ALLOWED_MODES:
            bad.append((mode, name))

    if not saw_trailer:
        print("cpio: missing TRAILER!!!", file=sys.stderr)
        return 1
    if entries == 0:
        print("cpio: archive contains no entries", file=sys.stderr)
        return 1
    for mode, name in bad:
        print(f"cpio-bad: invalid 32-bit CPIO mode 0x{mode:08x} (0o{mode:o}) for {name} (rpm-ostree rejects stray mode bits)")
    if bad:
        return 1
    print(f"cpio-ok: {entries}")
    return 0


def main() -> int:
    try:
        return check_stream(sys.stdin.buffer)
    except (EOFError, ValueError) as exc:
        print(f"cpio: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
