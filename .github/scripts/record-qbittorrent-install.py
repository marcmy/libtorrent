"""Record the Windows libtorrent artifact compatibility contract."""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path

MANIFEST = "libtorrent-ci.json"
CONFIG = "windows-x64-msvc-relwithdebinfo-cxx20-static-md-cfg-webtorrent-no-deprecated-v1"


def normalized_header_sha256(path):
    return hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def compatibility(args):
    get = os.environ.get
    sdk = get("WindowsSDKVersion", "").strip("\\/")
    msvc = get("VCToolsVersion", "").strip("\\/")
    if not re.fullmatch(r"[0-9a-f]{40}", args.commit) or not re.fullmatch(
        r"[0-9a-f]{40}", args.vcpkg
    ):
        raise ValueError("Expected exact libtorrent and vcpkg commits")
    if not sdk or not msvc or args.triplet != "x64-windows-static-md-release":
        raise ValueError("Missing or incompatible Windows toolchain")
    return {
        "schema": 1,
        "commit": args.commit,
        "vcpkg": args.vcpkg,
        "triplet": args.triplet,
        "config": CONFIG,
        "msvc": msvc,
        "sdk": sdk,
        "boost_version_header": normalized_header_sha256(args.boost / "boost/version.hpp"),
        "asio_reactor": normalized_header_sha256(args.boost / "boost/asio/detail/impl/select_reactor.ipp"),
    }


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--commit", required=True)
    p.add_argument("--vcpkg", required=True)
    p.add_argument("--triplet", required=True)
    p.add_argument("--boost", required=True, type=Path)
    p.add_argument("--install", required=True, type=Path)
    args = p.parse_args()
    (args.install / MANIFEST).write_text(
        json.dumps(compatibility(args), sort_keys=True), encoding="utf-8"
    )


if __name__ == "__main__":
    main()
