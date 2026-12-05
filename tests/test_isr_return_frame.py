#!/usr/bin/env python3
"""Regression guard for the normalized x86_64 exception return frame."""
from pathlib import Path

asm = Path("arch/x86_64/core/interrupt_handlers.asm").read_text()
start = asm.index("isr_common:")
end = asm.index("spurious_handler:", start)
body = asm[start:end]
needle = "    pop rbx\n    pop rax\n    ; All exception stubs normalize the stack"
assert needle in body, "exception common path must restore GPRs before frame cleanup"
assert "    add rsp, 16\n    iretq" in body, "must discard vector and error code before iretq"
assert "    add rsp, 16\n    iretq" not in asm[end:asm.index("irq0_handler:", end)], "spurious handler must keep its standalone iretq"
print("ISR exception return-frame regression: PASS")
