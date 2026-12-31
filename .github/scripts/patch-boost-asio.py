"""Apply the qBittorrent shutdown patch to verified Boost 1.91.0 source."""
import argparse
import hashlib
from pathlib import Path

UNPATCHED = "4e6df639193d0c93d2a9b3e2ead005824a6a3c921d1382c3ce72e5ce959e6a48"
PATCHED = "092f4d7cb9378703f1b853df0feabee9b169bcd25ae3e7025de08f0171d3e65b"


def apply(boost_root, patch_path):
    header = boost_root / "boost/asio/detail/impl/select_reactor.ipp"
    raw = header.read_bytes()
    canonical = raw.replace(b"\r\n", b"\n")
    digest = hashlib.sha256(canonical).hexdigest()
    if digest == PATCHED:
        print("Verified Boost.Asio shutdown patch already applied.")
        return
    if digest != UNPATCHED:
        raise ValueError(f"Unexpected Boost.Asio header; normalized SHA-256: {digest}")

    lines = patch_path.read_bytes().replace(b"\r\n", b"\n").splitlines()
    hunks = [i for i, line in enumerate(lines) if line.startswith(b"@@ ")]
    if len(hunks) != 1:
        raise ValueError("Expected one Boost.Asio patch hunk")
    hunk = lines[hunks[0] + 1:]
    if any(not line.startswith((b" ", b"-", b"+")) for line in hunk):
        raise ValueError("Unexpected line in Boost.Asio patch hunk")
    before = b"\n".join(line[1:] for line in hunk if not line.startswith(b"+")) + b"\n"
    after = b"\n".join(line[1:] for line in hunk if not line.startswith(b"-")) + b"\n"
    if canonical.count(before) != 1:
        raise ValueError("Boost.Asio patch hunk must match exactly once")
    updated = canonical.replace(before, after, 1)
    if hashlib.sha256(updated).hexdigest() != PATCHED:
        raise ValueError("Patched Boost.Asio header does not match qBittorrent")
    if b"\r\n" in raw:
        updated = updated.replace(b"\n", b"\r\n")
    header.write_bytes(updated)
    print("Applied and verified the qBittorrent Boost.Asio shutdown patch.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("boost_root", type=Path)
    parser.add_argument("patch_path", type=Path)
    args = parser.parse_args()
    apply(args.boost_root, args.patch_path)
