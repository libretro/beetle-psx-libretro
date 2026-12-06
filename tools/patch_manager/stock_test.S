/* The Patch Manager test's BIOS program for the console's own time (see
 * stock_program in patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL stock_test.S -o t.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start t.o -o t.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text t.elf t.bin
 * With no interrupt taken, root counter 1 counting horizontal blanks and
 * root counter 2 the system clock in eighths, it waits for each vertical
 * blank's interrupt flag and then counts it at 0x400, stores the
 * horizontal blanks since the one before at 0x404 and their sum at
 * 0x40c, the eighths (as the counter has them, 16 bits) at 0x408 and
 * their sum at 0x410, counts at 0x414 the times GPUSTAT's field bit (13)
 * was not what it was a field before, and writes the word at 0x420, if
 * any, to GP1 (the display mode). */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	sw	$zero, 0x1074($t0)
	ori	$v0, $zero, 0x0100
	sw	$v0, 0x1114($t0)
	ori	$v0, $zero, 0x0200
	sw	$v0, 0x1124($t0)
	move	$s0, $zero
	move	$s1, $zero
	move	$s2, $zero
	move	$s3, $zero
	move	$s4, $zero
	move	$s5, $zero
	move	$s6, $zero
	move	$s7, $zero
wait:	lw	$v0, 0x1070($t0)
	nop
	andi	$v0, $v0, 1
	beqz	$v0, wait
	nop
	lw	$a0, 0x1110($t0)
	lw	$a1, 0x1120($t0)
	lw	$a2, 0x1814($t0)
	addiu	$v0, $zero, -2
	sw	$v0, 0x1070($t0)
	subu	$v0, $a0, $s0
	andi	$v0, $v0, 0xffff
	move	$s0, $a0
	addu	$s2, $s2, $v0
	sw	$v0, 0x404($t2)
	sw	$s2, 0x40c($t2)
	subu	$v0, $a1, $s1
	andi	$v0, $v0, 0xffff
	move	$s1, $a1
	addu	$s3, $s3, $v0
	sw	$v0, 0x408($t2)
	sw	$s3, 0x410($t2)
	srl	$a2, $a2, 13
	andi	$a2, $a2, 1
	beq	$a2, $s5, same
	move	$s5, $a2
	addiu	$s6, $s6, 1
same:	sw	$s6, 0x414($t2)
	lw	$v0, 0x420($t2)
	nop
	beqz	$v0, count
	nop
	sw	$v0, 0x1814($t0)
count:
	addiu	$s4, $s4, 1
	b	wait
	sw	$s4, 0x400($t2)
