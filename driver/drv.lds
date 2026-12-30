OUTPUT_FORMAT(pei-i386)
ENTRY("_drvEntry")
SECTIONS
{
  . = SIZEOF_HEADERS;
  . = ALIGN(__section_alignment__);
  .text __image_base__ + ( __section_alignment__ < 0x1000 ? . : __section_alignment__ ) :
  { *(.text) *(.text$*) *(.rdata) *(.rdata$*) }
  .data ALIGN(__section_alignment__) : { *(.data) *(.data$*) }
  .bss ALIGN(__section_alignment__) : { *(.bss) *(.bss$*) *(COMMON) }
  /DISCARD/ : { *(.debug*) *(.drectve) *(.edata) *(.eh_frame) *(.comment) *(.note*) }
  .idata ALIGN(__section_alignment__) :
  {
    SORT(*)(.idata$2) SORT(*)(.idata$3)
    LONG (0); LONG (0); LONG (0); LONG (0); LONG (0);
    SORT(*)(.idata$4) SORT(*)(.idata$5) SORT(*)(.idata$6) SORT(*)(.idata$7)
  }
  .reloc ALIGN(__section_alignment__) : { *(.reloc) }
}
