/* The Patch Manager test's BIOS program for a free section opened while
 * one is open (see nest_program in patch_manager_test.c, which holds it
 * assembled):
 *   mipsel-linux-gnu-as -mips1 -EL nest_test.S -o n.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start n.o -o n.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text n.elf n.bin
 * Waits for the word at 0x400, sets the RAM word at 0x600 to 0x12345678,
 * opens a section with 2, clears the word, opens one with 1 and closes
 * it, and stores the word at 0x600 as it is then at 0x500. Then it closes
 * the first section and stores the word at 0x504; 0x418 = 1. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	lui	$v0, 0x1234
	ori	$v0, $v0, 0x5678
	sw	$v0, 0x600($t2)
	ori	$t6, $zero, 2
	sw	$t6, 0x2068($t0)
	sw	$zero, 0x600($t2)
	ori	$t6, $zero, 1
	sw	$t6, 0x2068($t0)
	sw	$zero, 0x2068($t0)
	lw	$v0, 0x600($t2)
	nop
	sw	$v0, 0x500($t2)
	sw	$zero, 0x2068($t0)
	lw	$v0, 0x600($t2)
	nop
	sw	$v0, 0x504($t2)
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
halt:	b	halt
	nop
