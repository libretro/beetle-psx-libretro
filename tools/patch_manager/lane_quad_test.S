/* The Patch Manager test's BIOS program for a quad the game is half way
 * through when free work draws (see lane_quad_program in
 * patch_manager_test.c, which holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL lane_quad_test.S -o q.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start q.o -o q.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text q.elf q.bin
 *
 * Clears (0,0) 256x64, waits for the word at 0x400, sends the first six
 * words of a red shaded quad at (0,0)-(32,32) and gives the GPU time to
 * draw its first triangle; opens a free section, draws a green shaded
 * quad at (128,0)-(160,32) whole, closes it; then sends the red quad's
 * last two words. Reads back the pixels at (28,28) (the red quad's second
 * triangle), (100,24) (between the quads) and (150,10) (the green quad)
 * into 0x500, 0x504 and 0x508; 0x418 = 1. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	sw	$zero, 0x1074($t0)
	sw	$zero, 0x1814($t0)
	/* drawing settings: all of VRAM, no offset */
	lui	$v0, 0xe100
	ori	$v0, $v0, 0x0400
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe300
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe407
	ori	$v0, $v0, 0xffff
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe500
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe600
	sw	$v0, 0x1810($t0)
	/* (0,0) 256x64 black */
	lui	$v0, 0x0200
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	lui	$v0, 0x0040
	ori	$v0, $v0, 0x0100
	sw	$v0, 0x1810($t0)
wait:	lw	$v0, 0x400($t2)
	nop
	beqz	$v0, wait
	nop
	/* the game's quad: its first triangle */
	lui	$v1, 0x3800
	ori	$v1, $v1, 0x00ff
	sw	$v1, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	ori	$v1, $zero, 0x00ff
	sw	$v1, 0x1810($t0)
	ori	$v0, $zero, 0x0020
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	lui	$v0, 0x0020
	sw	$v0, 0x1810($t0)
	ori	$a0, $zero, 4000
draw:	bnez	$a0, draw
	addiu	$a0, $a0, -1
	/* free work: a whole quad */
	ori	$v0, $zero, 1
	sw	$v0, 0x2068($t0)
	lui	$v1, 0x3800
	ori	$v1, $v1, 0xff00
	sw	$v1, 0x1810($t0)
	ori	$v0, $zero, 0x0080
	sw	$v0, 0x1810($t0)
	ori	$v1, $zero, 0xff00
	sw	$v1, 0x1810($t0)
	ori	$v0, $zero, 0x00a0
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	lui	$v0, 0x0020
	ori	$v0, $v0, 0x0080
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	lui	$v0, 0x0020
	ori	$v0, $v0, 0x00a0
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x2068($t0)
	/* the game's quad: its last vertex */
	ori	$v1, $zero, 0x00ff
	sw	$v1, 0x1810($t0)
	lui	$v0, 0x0020
	ori	$v0, $v0, 0x0020
	sw	$v0, 0x1810($t0)
	ori	$a0, $zero, 4000
done:	bnez	$a0, done
	addiu	$a0, $a0, -1
	/* the three pixels */
	lui	$a1, 0x001c
	jal	pixel
	ori	$a1, $a1, 0x001c
	sw	$v0, 0x500($t2)
	lui	$a1, 0x0018
	jal	pixel
	ori	$a1, $a1, 0x0064
	sw	$v0, 0x504($t2)
	lui	$a1, 0x000a
	jal	pixel
	ori	$a1, $a1, 0x0096
	sw	$v0, 0x508($t2)
	ori	$v0, $zero, 1
	sw	$v0, 0x418($t2)
idle:	b	idle
	nop

/* the pixel at $a1 (x | y << 16), by a VRAM-to-CPU copy */
pixel:	lui	$v0, 0x0100
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xc000
	sw	$v0, 0x1810($t0)
	sw	$a1, 0x1810($t0)
	lui	$v0, 0x0001
	ori	$v0, $v0, 0x0002
	sw	$v0, 0x1810($t0)
	lw	$v0, 0x1810($t0)
	jr	$ra
	andi	$v0, $v0, 0xffff
