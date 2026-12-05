PHDRS
{
  text PT_LOAD FLAGS(7);
}
SECTIONS
{
  . = 0x400000 + SIZEOF_HEADERS;
  .text : { *(.text) } :text
  .rodata : { *(.rodata) } :text
  /DISCARD/ : { *(*) }
}
