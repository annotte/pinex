#!/usr/bin/env python3
import hashlib
import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def run(*args):
    subprocess.run([str(a) for a in args], check=True, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

def main():
    with tempfile.TemporaryDirectory(prefix="pinex-pmp-test-") as td:
        base = Path(td)
        src = base / "hello.txt"
        src.write_text("PMP repository fixture\n", encoding="utf-8")
        package = base / "sample-1.2.0.pmp"
        run("python3", ROOT / "tools/mkpmp.py", package,
            "sample", "1.2.0", "x86_64", "sample package", "libfoo>=1.0.0", f"{src}=/usr/share/sample.txt")
        repo = base / "repo"
        run("python3", ROOT / "tools/mkrepo.py", repo, package)
        index = (repo / "index").read_text(encoding="utf-8").strip()
        fields = index.split("|")
        assert len(fields) == 6, fields
        assert fields[0:3] == ["sample", "1.2.0", "x86_64"], fields
        assert fields[3] == "packages/sample-1.2.0-x86_64.pmp", fields
        assert fields[4] == "libfoo>=1.0.0", fields
        cached = repo / fields[3]
        assert hashlib.sha256(cached.read_bytes()).hexdigest() == fields[5]
    print("pmp repository generator regression: PASS")

if __name__ == "__main__":
    main()
