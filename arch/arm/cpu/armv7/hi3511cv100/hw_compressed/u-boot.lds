
OUTPUT_FORMAT("elf32-littlearm", "elf32-littlearm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)
SECTIONS
{
	. = 0x48700000;
	__image_copy_start =.;
	. = ALIGN(4);
	.text :
	{
	__text_start = .;
		start.o (.text*)
#ifndef CONFIG_MINI_BOOT
		uart.o (.text*)
#endif
		*(.text*)
	}
	__text_end = .;

	. = ALIGN(4);
	.rodata : { *(SORT_BY_ALIGNMENT(SORT_BY_NAME(.rodata*))) }

	. = ALIGN(4);
	.data : { *(.data) }

	. = ALIGN(4);
	__image_copy_end =.;
	__bss_start = .;
	.bss : { *(.bss) }
	__bss_end = .;
	. = ALIGN(4);
	.image : { *(.image) }
	_end = .;
}
