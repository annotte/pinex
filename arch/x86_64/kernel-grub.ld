

OUTPUT_FORMAT("elf64-x86-64")
ENTRY(boot32_start)

PHDRS
{
    boot PT_LOAD;
    boot32data PT_LOAD;
    limine_requests PT_LOAD;
    text PT_LOAD;
    data PT_LOAD;
}

/* Kernel VMA base, physical load base and the 2 MiB alignment that the
   multiboot2 32-bit stub's 2 MiB-page mapping relies on. VMA offset from
   MB2_KERN_VMA must equal LMA offset from MB2_KERN_PHYS. */
MB2_KERN_VMA  = 0xffffffff80000000;
MB2_KERN_PHYS = 0x200000;

/* Physical home of the stub's page tables / stack (VMA == LMA == phys).
   Must sit above the 64 MiB kernel heap at 0x100000 and above the kernel
   image (phys end ~0x8900000). */
MB2_TABLES_PHYS = 0x9000000;

SECTIONS
{
    /* ---- multiboot2 32-bit stub, loaded (LMA == VMA) at 0x100000 ---- */
    . = 0x100000;
    .mb2 : {
        KEEP(*(.mb2))
    } :boot
    .boot32 : {
        *(.boot32)
    } :boot
    . = ALIGN(CONSTANT(MAXPAGESIZE));

    /* ---- stub page tables / stack, out of the heap's way ---- */
    . = MB2_TABLES_PHYS;
    .boot32_data : AT(MB2_TABLES_PHYS) {
        boot32_data_start = .;
        *(.boot32_data)
        boot32_data_end = .;
    } :boot32data
    . = ALIGN(CONSTANT(MAXPAGESIZE));

    /* ---- kernel, linked at higher half, loaded at low physical ---- */
    . = MB2_KERN_VMA;
    .limine_requests : AT(MB2_KERN_PHYS) {
        KEEP(*(.limine_requests_start))
        KEEP(*(.limine_requests))
        KEEP(*(.limine_requests_end))
    } :limine_requests

    . = ALIGN(0x200000);
    .text : AT(MB2_KERN_PHYS + (ADDR(.text) - MB2_KERN_VMA)) {
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.lrodata .lrodata.*)
    } :text

    . = ALIGN(0x200000);
    .data : AT(MB2_KERN_PHYS + (ADDR(.data) - MB2_KERN_VMA)) {
        *(.data .data.*)
        *(.ldata .ldata.*)
    } :data

    . = ALIGN(0x200000);
    .bss : AT(MB2_KERN_PHYS + (ADDR(.bss) - MB2_KERN_VMA)) {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        *(.lbss .lbss.*)
        __bss_end = .;
    } :data

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
        *(.note .note.*)
        *(.debug*)
    }
}
