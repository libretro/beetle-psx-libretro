/* The Patch Manager test's BIOS program for a fault in a free section
 * (see fault_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL fault_test.S -o x.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start x.o -o x.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text x.elf x.bin
 * Puts an exception handler at 0x80000080 that, like the BIOS's fatal
 * error, never returns: it reads root counter 2 (the system clock), spins
 * 1000 turns, reads it again, stores both at 0x510 and 0x514 and Cause at
 * 0x518, then 0x418 = 1, closes the section (a core that left it open
 * would freeze here, the test with it) and waits for ever. The program waits for the
 * word at 0x400, stores 0xDEAD at 0x600, opens a section that keeps RAM
 * (PATCH_MANAGER_FREE_PORT 2), stores 0x1234 at 0x600 and then a word at
 * an odd address: an address error, in the section. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t2, 0x8000
	la	$t0, handler
	la	$t1, handler_end
	or	$t3, $t2, $zero
1:	lw	$t4, 0($t0)
	addiu	$t0, $t0, 4
	sw	$t4, 0x80($t3)
	bne	$t0, $t1, 1b
	addiu	$t3, $t3, 4
	mtc0	$zero, $12
	nop
	lui	$t0, 0x1f80
	sw	$zero, 0x1124($t0)
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	ori	$v0, $zero, 0xdead
	sw	$v0, 0x600($t2)
	ori	$v0, $zero, 2
	sw	$v0, 0x2068($t0)
	ori	$v0, $zero, 0x1234
	sw	$v0, 0x600($t2)
	sw	$v0, 0x602($t2)
2:	b	2b
	nop

handler:
	lui	$t2, 0x8000
	lui	$t0, 0x1f80
	lw	$t3, 0x1120($t0)
	ori	$t5, $zero, 1000
3:	addiu	$t5, $t5, -1
	bne	$t5, $zero, 3b
	nop
	lw	$t4, 0x1120($t0)
	mfc0	$t5, $13
	sw	$t3, 0x510($t2)
	sw	$t4, 0x514($t2)
	sw	$t5, 0x518($t2)
	ori	$t6, $zero, 1
	sw	$t6, 0x418($t2)
	sw	$zero, 0x2068($t0)
4:	b	4b
	nop
handler_end:
