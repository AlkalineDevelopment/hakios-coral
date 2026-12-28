ENTRY(image_start)
SECTIONS {
    . = 0;
    .text : { KEEP(*(.head)) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    . = ALIGN(16);
    bss_start = .;
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
    . = ALIGN(16);
    bss_end = .;
    . += 64K;
    stack_top = .;
    /* Keep stack_top and bss_end within ADR range. The DSU driver
       initializes its own aligned scratch before any DMA submission. */
    .ufs_pool (NOLOAD) : { *(.ufs_pool) }
    . = ALIGN(4096);
    .payload : { KEEP(*(.payload)) }
    image_end = .;
    ASSERT(image_end <= 64M, "Image exceeds ABL staging budget")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.llvm_addrsig) }
}
