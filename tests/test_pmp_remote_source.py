#!/usr/bin/env python3
"""Guard against a pointer-size regression in the remote-index receive buffer."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
src = (ROOT / "userspace/bin/pmp_remote.inc").read_text(encoding="utf-8")
required = "pmp_http_get(url, body, sizeof(pmp_remote_index_buffer), NULL, &n)"
assert required in src, "remote index GET must pass the full array capacity, not sizeof(pointer)"
assert "pmp_http_get(url, body, sizeof(body), NULL, &n)" not in src, "pointer-size bug regressed"
assert '"GET %s HTTP/1.0' in src, "expected HTTP/1.0 transport"
assert "package SHA-256 mismatch; download rejected" in src, "download digest guard missing"
print("pmp remote source regression: PASS")
