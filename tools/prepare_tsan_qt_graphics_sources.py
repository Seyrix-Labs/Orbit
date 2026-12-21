#!/usr/bin/env python3
"""Fetch and verify the Qt 6.12.1 graphics module source archives."""

import hashlib
from pathlib import Path
import sys
import tempfile
import urllib.request
import xml.etree.ElementTree as ET


BASE = "https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/"
ARCHIVES = (
    "qtdeclarative-everywhere-src-6.12.1.tar.xz",
    "qtshadertools-everywhere-src-6.12.1.tar.xz",
    "qtwayland-everywhere-src-6.12.1.tar.xz",
)


def download(url: str, destination: Path) -> None:
    request = urllib.request.Request(url, headers={"User-Agent": "Orbit-TSan-validation"})
    with urllib.request.urlopen(request, timeout=30) as response, destination.open("wb") as out:
        while chunk := response.read(1024 * 1024):
            out.write(chunk)


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while chunk := source.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def official_sha256(metadata: Path) -> str:
    root = ET.parse(metadata).getroot()
    for item in root.iter():
        if item.tag.rsplit("}", 1)[-1] == "hash" and item.attrib.get("type") == "sha-256":
            if item.text:
                return item.text.strip().lower()
    raise ValueError(f"Qt metadata has no SHA-256: {metadata}")


def stage(directory: Path, archive_name: str) -> None:
    metadata = directory / f"{archive_name}.meta4"
    archive = directory / archive_name
    if not metadata.exists():
        with tempfile.NamedTemporaryFile(dir=directory, delete=False) as temporary:
            metadata_tmp = Path(temporary.name)
        try:
            download(BASE + archive_name + ".meta4", metadata_tmp)
            metadata_tmp.replace(metadata)
        finally:
            metadata_tmp.unlink(missing_ok=True)

    expected = official_sha256(metadata)
    if not archive.exists() or sha256(archive) != expected:
        with tempfile.NamedTemporaryFile(dir=directory, delete=False) as temporary:
            archive_tmp = Path(temporary.name)
        try:
            download(BASE + archive_name, archive_tmp)
            actual = sha256(archive_tmp)
            if actual != expected:
                raise ValueError(f"SHA-256 mismatch for {archive_name}: {actual} != {expected}")
            archive_tmp.replace(archive)
        finally:
            archive_tmp.unlink(missing_ok=True)
    print(f"{archive_name}: SHA-256 {expected} verified against Qt Metalink")


def main() -> int:
    if len(sys.argv) > 2:
        print(f"usage: {sys.argv[0]} [DOWNLOAD_DIRECTORY]", file=sys.stderr)
        return 2
    directory = Path(sys.argv[1] if len(sys.argv) == 2 else "build/tsan-qt/download")
    directory.mkdir(parents=True, exist_ok=True)
    try:
        for archive in ARCHIVES:
            stage(directory, archive)
    except (OSError, ValueError, ET.ParseError) as error:
        print(f"source staging failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
