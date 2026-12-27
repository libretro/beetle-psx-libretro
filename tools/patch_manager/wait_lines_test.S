/* The Patch Manager test's BIOS program for waits at
 * PATCH_MANAGER_IDLE_PORT (wait_lines_program in patch_manager_test.c holds
 * it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL wait_lines_test.S -o w.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start w.o -o w.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text w.elf w.bin
 * Has root counter 1 count the display's lines, then waits 400 times at the
 * port until the counter has changed. The most lines one wait took go to
 * 0x500, those of all to 0x504; 0x408 = 1. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t3, 0x8000
	ori	$t2, $zero, 0x100
	sw	$t2, 0x1114($t0)
	move	$s4, $zero
	move	$s5, $zero
	ori	$s2, $zero, 400
	lw	$s0, 0x1110($t0)
	nop
1:	sw	$zero, 0x2060($t0)
	lw	$v1, 0x1110($t0)
	nop
	beq	$v1, $s0, 1b
	subu	$v0, $v1, $s0
	andi	$v0, $v0, 0xffff
	addu	$s5, $s5, $v0
	sltu	$at, $s4, $v0
	beqz	$at, 2f
	move	$s0, $v1
	move	$s4, $v0
2:	addiu	$s2, $s2, -1
	bnez	$s2, 1b
	nop
	sw	$s4, 0x500($t3)
	sw	$s5, 0x504($t3)
	ori	$t2, $zero, 1
	sw	$t2, 0x408($t3)
here:	b	here
	nop
