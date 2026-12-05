OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

PHDRS
{
    text    PT_LOAD FLAGS(5);
    data    PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0x400000 + SIZEOF_HEADERS;

    .text : {
        *(.text .text.*)
        *(.gnu.linkonce.t*)
    } :text

    . = ALIGN(0x1000);

    .rodata : {
        *(.rodata .rodata.*)
        *(.gnu.linkonce.r*)
    } :text

    . = ALIGN(0x1000);

    .data : {
        *(.data .data.*)
        *(.gnu.linkonce.d*)
    } :data

    .got : {
        *(.got)
        *(.got.*)
    } :data

    .got.plt : {
        *(.got.plt)
    } :data

    .bss : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        __bss_end = .;
    } :data

    . = ALIGN(0x1000);

    .init_array : {
        __init_array_start = .;
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    } :data

    .fini_array : {
        __fini_array_start = .;
        KEEP(*(SORT(.fini_array.*)))
        KEEP(*(.fini_array))
        __fini_array_end = .;
    } :data

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
        *(.note .note.*)
        *(.interp)
        *(.dynamic)
        *(.plt*)
        *(.gnu.hash)
        *(.dynsym)
        *(.dynstr)
        *(.rela*)
    }
}
