
OUTPUT_FORMAT("elf64-x86-64")
ENTRY(_start)

PHDRS
{
    limine_requests PT_LOAD;
    text PT_LOAD;
    rodata PT_LOAD;
    data PT_LOAD;
}

/* Limine-only build: the whole kernel must live in the higher half (no
   lower-half PT_LOADs — Limine refuses those). The kernel's physical image
   (p_paddr) is kept below 4 GiB via AT() purely as a sanity guard; Limine
   maps everything at the VMAs below and ignores p_paddr. */
KERN_VMA = 0xffffffff80000000;
KERN_PHYS = 0x200000;

SECTIONS
{
    . = KERN_VMA;

    .limine_requests : AT(KERN_PHYS) {
        KEEP(*(.limine_requests_start))
        KEEP(*(.limine_requests))
        KEEP(*(.limine_requests_end))
    } :limine_requests

    . = ALIGN(0x200000);
    .text : {
        *(.text .text.*)
    } :text

    . = ALIGN(0x200000);
    .rodata : {
        *(.rodata .rodata.*)
        *(.lrodata .lrodata.*)
    } :rodata

    . = ALIGN(0x200000);
    .data : {
        *(.data .data.*)
        *(.ldata .ldata.*)
    } :data

    . = ALIGN(0x200000);
    .bss : {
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
