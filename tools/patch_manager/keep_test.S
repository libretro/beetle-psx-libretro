/* The Patch Manager test's BIOS program for a free section that keeps the
 * console's RAM, the GTE and the scratchpad (PATCH_MANAGER_FREE_PORT 2; see keep_program in
 * patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL keep_test.S -o k.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start k.o -o k.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text k.elf k.bin
 * Waits for the word at 0x400, sets GTE control register 0 and data
 * register 9, the scratchpad's first word and the RAM word at 0x600, opens
 * a section with the word at 0x404 (1 or 2), changes all four, closes it,
 * and stores what they are then at 0x500, 0x504, 0x508, 0x50c;
 * 0x418 = 1. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	/* the GTE on */
	mfc0	$v0, $12
	lui	$at, 0x4000
	or	$v0, $v0, $at
	mtc0	$v0, $12
	nop
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	lui	$v0, 0x1234
	ori	$v0, $v0, 0x5678
	ctc2	$v0, $0
	ori	$v1, $zero, 0x0abc
	mtc2	$v1, $9
	sw	$v0, 0($t0)
	sw	$v0, 0x600($t2)
	lw	$t6, 0x404($t2)
	nop
	sw	$t6, 0x2068($t0)
	ctc2	$zero, $0
	mtc2	$zero, $9
	sw	$zero, 0($t0)
	sw	$zero, 0x600($t2)
	sw	$zero, 0x2068($t0)
	cfc2	$v0, $0
	mfc2	$v1, $9
	sw	$v0, 0x500($t2)
	sw	$v1, 0x504($t2)
	lw	$v0, 0($t0)
	nop
	sw	$v0, 0x508($t2)
	lw	$v0, 0x600($t2)
	nop
	sw	$v0, 0x50c($t2)
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
halt:	b	halt
	nop
