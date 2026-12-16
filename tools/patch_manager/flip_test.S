/* The Patch Manager test's BIOS program for a display moved in the
 * console's vertical blank (see flip_program in patch_manager_test.c,
 * which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL flip_test.S -o f.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start f.o -o f.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text f.elf f.bin
 * A 320x240 display at (0,0), filled red; the buffer below it, at
 * (0,240), filled green. With no interrupt taken and root counter 1
 * counting horizontal blanks, it waits for each vertical blank's interrupt
 * flag, then for 16 horizontal blanks (lines 256 to 263 and 0 to 8 of the
 * display range 16 to 256: still the vertical blank), counts the field at
 * 0x400, sets the display mode again (the core takes a mode for the
 * game's once it has been set a number of times; the word at 0x420 if
 * any, else NTSC 320x240) and moves the display to the other buffer.
 * With the word at 0x424 set it then draws into the buffer it has just
 * stopped showing, as a game draws its next picture: fills it blue, and
 * 120 lines on fills it with its own colour again. */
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
	sw	$zero, 0x1814($t0)
	li	$v0, 0x08000001
	sw	$v0, 0x1814($t0)
	li	$v0, 0x05000000
	sw	$v0, 0x1814($t0)
	li	$v0, 0x06c60260
	sw	$v0, 0x1814($t0)
	li	$v0, 0x07040010
	sw	$v0, 0x1814($t0)
	li	$v0, 0x03000000
	sw	$v0, 0x1814($t0)
	li	$v0, 0x020000ff
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	li	$v0, 0x00f00140
	sw	$v0, 0x1810($t0)
	li	$v0, 0x0200ff00
	sw	$v0, 0x1810($t0)
	lui	$v1, 0x00f0
	sw	$v1, 0x1810($t0)
	li	$v0, 0x00f00140
	sw	$v0, 0x1810($t0)
	move	$s0, $zero
	move	$s1, $zero
	lui	$s2, 0x0500
loop:	lw	$v0, 0x1070($t0)
	nop
	andi	$v0, $v0, 1
	beqz	$v0, loop
	nop
	addiu	$v0, $zero, -2
	sw	$v0, 0x1070($t0)
	lw	$a0, 0x1110($t0)
	nop
lines:	lw	$v0, 0x1110($t0)
	nop
	subu	$v0, $v0, $a0
	andi	$v0, $v0, 0xffff
	sltiu	$v0, $v0, 16
	bnez	$v0, lines
	nop
	addiu	$s1, $s1, 1
	sw	$s1, 0x400($t2)
	lw	$v0, 0x420($t2)
	nop
	bnez	$v0, mode
	nop
	li	$v0, 0x08000001
mode:	sw	$v0, 0x1814($t0)
	xori	$s0, $s0, 0xf0
	sll	$v0, $s0, 10
	or	$v0, $v0, $s2
	sw	$v0, 0x1814($t0)
	lw	$v0, 0x424($t2)
	nop
	beqz	$v0, loop
	nop
	/* the buffer no longer shown: blue, then its colour again */
	xori	$a1, $s0, 0xf0
	sll	$v1, $a1, 16
	lui	$a2, 0x00f0
	ori	$a2, $a2, 0x0140
	lui	$v0, 0x02ff
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	sw	$a2, 0x1810($t0)
	lw	$a0, 0x1110($t0)
	nop
later:	lw	$v0, 0x1110($t0)
	nop
	subu	$v0, $v0, $a0
	andi	$v0, $v0, 0xffff
	sltiu	$v0, $v0, 120
	bnez	$v0, later
	nop
	lui	$v0, 0x0200
	bnez	$a1, own
	ori	$v0, $v0, 0xff00
	lui	$v0, 0x0200
	ori	$v0, $v0, 0x00ff
own:	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	b	loop
	sw	$a2, 0x1810($t0)
