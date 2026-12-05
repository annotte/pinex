OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

PHDRS
{
    text    PT_LOAD FLAGS(5);
    data    PT_LOAD FLAGS(6);
    interp  PT_INTERP;
    dynamic PT_DYNAMIC;
}

SECTIONS
{
    /* ИСПРАВЛЕНИЕ: Переместить userspace на высокий адрес (совместимо со стеком) */
    . = 0x400000 + SIZEOF_HEADERS;

    .interp : {
        *(.interp)
    } :interp :text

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

    .dynamic : {
        *(.dynamic)
    } :dynamic :data

    .got : {
        *(.got .got.*)
    } :data

    .got.plt : {
        *(.got.plt)
    } :data

    .data : {
        *(.data .data.*)
        *(.gnu.linkonce.d*)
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

    .plt : {
        *(.plt)
        *(.plt.*)
    } :text

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
        *(.note .note.*)
    }
}
