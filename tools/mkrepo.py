#!/usr/bin/env python3
"""Build a flat HTTP-served Pinex PMP repository from .pmp archives.

Usage: python3 tools/mkrepo.py REPO_DIR package1.pmp [package2.pmp ...]
Creates REPO_DIR/index and REPO_DIR/packages/*.pmp. The index format is:
name|version|arch|relative-path|depends|sha256
"""
from __future__ import annotations
import hashlib
import shutil
import sys
from pathlib import Path


def align4(n: int) -> int:
    return (n + 3) & ~3


def read_manifest(package: Path) -> dict[str, str]:
    data = package.read_bytes()
    off = 0
    found = None
    while off + 110 <= len(data):
        hdr = data[off:off + 110]
        if hdr[:6] != b"070701":
            raise ValueError(f"{package}: invalid cpio newc header at {off}")
        try:
            size = int(hdr[54:62], 16)
            namesz = int(hdr[94:102], 16)
        except ValueError as exc:
            raise ValueError(f"{package}: malformed cpio header") from exc
        if namesz < 1 or off + 110 + namesz > len(data):
            raise ValueError(f"{package}: invalid cpio filename length")
        off += 110
        name = data[off:off + namesz].rstrip(b"\0").decode("utf-8", "strict")
        off = align4(off + namesz)
        if off + size > len(data):
            raise ValueError(f"{package}: payload exceeds archive")
        payload = data[off:off + size]
        off = align4(off + size)
        if name == "PMP/MANIFEST":
            found = payload.decode("utf-8", "strict")
            break
        if name == "TRAILER!!!":
            break
    if found is None:
        raise ValueError(f"{package}: PMP/MANIFEST not found")
    manifest: dict[str, str] = {}
    for raw in found.splitlines():
        if not raw or raw.lstrip().startswith("#") or "=" not in raw:
            continue
        key, value = raw.split("=", 1)
        manifest[key.strip()] = value.strip()
    if manifest.get("format") != "PMP1":
        raise ValueError(f"{package}: unsupported package format")
    for key in ("name", "version", "arch"):
        if not manifest.get(key):
            raise ValueError(f"{package}: missing {key} in manifest")
    return manifest


def safe_component(value: str) -> bool:
    return bool(value) and all(c.isalnum() or c in "._+-" for c in value) and value not in {".", ".."}


def main(argv: list[str]) -> int:
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    repo = Path(argv[1])
    package_paths = [Path(a).resolve() for a in argv[2:]]
    packages_dir = repo / "packages"
    packages_dir.mkdir(parents=True, exist_ok=True)
    rows: list[tuple[str, str, str, str, str, str]] = []
    for source in package_paths:
        manifest = read_manifest(source)
        name, version, arch = (manifest[k] for k in ("name", "version", "arch"))
        if not safe_component(name) or not safe_component(version) or not safe_component(arch):
            raise SystemExit(f"unsafe package identity in {source}")
        filename = f"{name}-{version}-{arch}.pmp"
        destination = packages_dir / filename
        shutil.copyfile(source, destination)
        digest = hashlib.sha256(destination.read_bytes()).hexdigest()
        depends = manifest.get("depends", "") or "-"
        if "|" in depends or "\n" in depends:
            raise SystemExit(f"unsupported dependency syntax in {source}")
        rows.append((name, version, arch, f"packages/{filename}", depends, digest))
    rows.sort(key=lambda row: (row[0], row[1]))
    index = "".join("|".join(row) + "\n" for row in rows)
    (repo / "index").write_text(index, encoding="utf-8", newline="\n")
    print(f"[PMP] repository: {repo} ({len(rows)} package versions)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
