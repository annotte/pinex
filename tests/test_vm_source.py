#!/usr/bin/env python3
"""Guard the important COW/lazy mmap wiring against accidental regressions."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
paging_h = (root / "arch/x86_64/core/paging.h").read_text()
paging_c = (root / "arch/x86_64/core/paging.c").read_text()
syscall = (root / "kernel/core/syscall.c").read_text()
process = (root / "kernel/core/process.c").read_text()
timer = (root / "arch/x86_64/drivers/system/timer.c").read_text()
user_copy = (root / "kernel/core/user_copy.c").read_text()
vmtest = (root / "userspace/bin/vmtest.c").read_text()

assert "#define PAGE_COW" in paging_h
assert "int paging_handle_cow_fault" in paging_c
assert "phys_page_refcount(old_phys)" in paging_c
assert "phys_free_page(old_phys)" in paging_c
assert "phys_ref_page(phys)" in syscall
assert "| PAGE_COW" in syscall and "~PAGE_WRITE" in syscall
assert "MAP_ANONYMOUS) && (flags & MAP_PRIVATE) && fd < 0" in syscall
assert "r->lazy" in process and "phys_alloc_page()" in process
assert "mapped & PAGE_ADDR_MASK" in process
assert "vm_range_available(cur, addr, length)" in syscall
assert "mapped & PAGE_ADDR_MASK" in syscall
assert "paging_handle_cow_fault(cur->pml4, fault_addr)" in timer
assert "process_resolve_user_page_fault(fault_addr, error_code)" in timer
assert "paging_handle_cow_fault(cr3, dst)" in user_copy
assert "u64 original_entry = entry;" in syscall
assert "phys_free_page(phys);" in syscall and "*src_pte = original_entry;" in syscall
assert "if (!pdpt) return;" in paging_c and "if (!pd) return;" in paging_c
assert "mem[2048]" in vmtest, "guest test must cover a lazy page inherited across fork"
assert "single-reference COW promotion failed" in vmtest
print("COW + demand-paging source regression: PASS")
