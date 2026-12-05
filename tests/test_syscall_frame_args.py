#!/usr/bin/env python3
from pathlib import Path

src = Path("kernel/core/syscall.c").read_text()
assert "u64 arg4 = frame[9];" in src, "syscall6 arg4 must come from saved r10"
assert "u64 arg4 = frame[2];" not in src, "old rcx extraction would corrupt mmap flags"
print("syscall6 argument extraction regression: PASS (arg4 from r10)")
