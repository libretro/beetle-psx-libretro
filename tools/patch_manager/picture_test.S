/* The Patch Manager test's BIOS program for the pictures a patch has the
 * core present (see picture_program in patch_manager_test.c, which holds
 * it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL picture_test.S -o p.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 -e start p.o -o p.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text p.elf p.bin
 * A 320x240 display at (0,0), filled red; the buffer below it, at
 * (0,240), filled green. With no interrupt taken it counts each vertical
 * blank at 0x400, sets the display mode again (the core takes a mode for
 * the game's once it has been set a number of times) and then takes the
 * word at 0x420, if any, as what to do:
 *   1   three pictures (as many as the word at 0x434 says, if any),
 *       each a SAVE of the buffer at (0,240) in slot k, a
 *       fill of it (blue, green k * 8) and a SHOW at the present read
 *       from the port + the word at 0x428 + k
 *   2   with 1: each picture also writes outside its rectangle - a fill,
 *       an upload, a copy and a rectangle drawn in a drawing area set
 *       elsewhere
 *   4   with 1: the pictures after the first are not shown (the next
 *       SAVE, and the section's end, drop them)
 *   8   with 1: the fills alone, with no SAVE and no SHOW (what the
 *       drawing itself takes, for timing)
 *   16  the checking mode on, and its count read at the end
 *   64  with 1: each picture also gets a shaded triangle, drawn with the
 *       drawing area and offset set to its buffer, and a copy of a part
 *       of it elsewhere in the buffer
 *   128 no section and no slots: the picture numbered by the word at
 *       0x430, with its triangle, is drawn by the game's own lane in the
 *       buffer at (0,240), where the slots' pictures are drawn, and the
 *       display is moved there
 *   256 with 1: slot 1 is dropped once the three are scheduled
 *   1024 with 1: the pictures are started and nothing more - no drawing,
 *       no SHOW
 *   4096 with 64 or 128: each picture's triangle also gets a thousand
 *       semi-transparent rectangles over the fill, in the drawing's
 *       blending mode of adding
 *   2048 the pictures' rectangle, and the display, are at (16,244):
 *       not on the overlay's tiles of 32x8
 *   8192 with 1: the pictures' rectangle has 160 rows, the display's
 *       other 80 are VRAM's own
 *   16384 with 64: each picture's triangle lies half a line lower
 *   32768 with 64: each picture is drawn half a line higher, by a layer's
 *       number in its drawing offset, and has a tile whose lower side is
 *       the drawing area's
 *   65536 with 32768: a line and a half higher, and the tile's lower side
 *       is a line past the area's
 *   512 the display is the buffer at (0,240) and the pictures are drawn
 *       in the one at (0,0); an op without it puts the display back
 * after the loop at 0x42c has turned so many times. With no word at 0x420
 * the four entries at the program's third word on are looked at: {the
 * vertical blank's number, what, the word for 0x428, the word for 0x430},
 * for a host that cannot write the console's RAM. Before it the game's
 * own lane gets work that outlasts the section (a copy and two fills),
 * and everything is done in a free section opened with 2. Afterwards:
 *   0x440 the port's read, 0x444 the SAVEs' results (a bit each, the
 *   first highest), 0x448 the SHOWs', 0x44c the result of a SAVE of a
 *   rectangle outside VRAM, 0x450 the checking mode's count, 0x454 the
 *   system clock's count across the section, 0x458 the DROP's result;
 *   0x424 is counted up. */
	.set noreorder
	.set noat
	.text
	.globl start
start:
	b	main
	nop
auto:	.word	0, 0, 0, 0
	.word	0, 0, 0, 0
	.word	0, 0, 0, 0
	.word	0, 0, 0, 0
main:
	lui	$t0, 0x1f80
	lui	$t2, 0x8000
	lui	$t3, 0x8080
	sw	$zero, 0x1074($t0)
	sw	$zero, 0x1124($t0)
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
	li	$v0, 0xe1000000
	sw	$v0, 0x1810($t0)
	li	$v0, 0xe3000000
	sw	$v0, 0x1810($t0)
	li	$v0, 0xe403bd3f
	sw	$v0, 0x1810($t0)
	li	$v0, 0xe5000000
	sw	$v0, 0x1810($t0)
	li	$v0, 0x02000080
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	li	$s6, 0x00f00140
	sw	$s6, 0x1810($t0)
	li	$v0, 0x02008000
	sw	$v0, 0x1810($t0)
	lui	$s7, 0x00f0
	sw	$s7, 0x1810($t0)
	sw	$s6, 0x1810($t0)
	move	$t8, $zero
loop:
wait:	lw	$v0, 0x1070($t0)
	nop
	andi	$v0, $v0, 1
	beqz	$v0, wait
	nop
	addiu	$v0, $zero, -2
	sw	$v0, 0x1070($t0)
	addiu	$t8, $t8, 1
	sw	$t8, 0x400($t2)
	li	$v0, 0x08000001
	sw	$v0, 0x1814($t0)
	lw	$s0, 0x420($t2)
	nop
	bnez	$s0, go
	nop
	lui	$a1, 0xbfc0
	ori	$a1, $a1, 8
	ori	$a2, $zero, 4
tab:	lw	$v0, 0($a1)
	nop
	bne	$v0, $t8, tabn
	nop
	lw	$s0, 4($a1)
	lw	$v0, 8($a1)
	lw	$v1, 12($a1)
	sw	$v0, 0x428($t2)
	b	go
	sw	$v1, 0x430($t2)
tabn:	addiu	$a2, $a2, -1
	bnez	$a2, tab
	addiu	$a1, $a1, 16
	b	loop
	nop
go:	sw	$zero, 0x420($t2)
	lui	$s7, 0x00f0
	lui	$v1, 0x0500
	andi	$v0, $s0, 0x200
	beqz	$v0, noswap
	nop
	move	$s7, $zero
noswap:	andi	$v0, $s0, 0x280
	beqz	$v0, nodisp
	nop
	li	$v1, 0x0503c000
nodisp:	andi	$v0, $s0, 0x800
	beqz	$v0, nodisp2
	nop
	li	$s7, 0x00f40010
	li	$v1, 0x0503d010
nodisp2:	sw	$v1, 0x1814($t0)
	lw	$v0, 0x42c($t2)
	nop
dly:	bnez	$v0, dly
	addiu	$v0, $v0, -1
	andi	$v0, $s0, 0x80
	beqz	$v0, work
	nop
	lw	$a1, 0x430($t2)
	jal	scene
	ori	$a2, $zero, 240
	b	done
	nop
work:
	/* the game's own work: a copy of 256x128 and two fills behind it */
	lui	$v0, 0x8000
	sw	$v0, 0x1810($t0)
	li	$v0, 0x00000280
	sw	$v0, 0x1810($t0)
	li	$v0, 0x01000280
	sw	$v0, 0x1810($t0)
	li	$v0, 0x00800100
	sw	$v0, 0x1810($t0)
	li	$v0, 0x02112233
	sw	$v0, 0x1810($t0)
	li	$v0, 0x000002c0
	sw	$v0, 0x1810($t0)
	li	$v1, 0x00100010
	sw	$v1, 0x1810($t0)
	li	$v0, 0x02445566
	sw	$v0, 0x1810($t0)
	li	$v0, 0x000002d0
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	lw	$s1, 0x1120($t0)
	ori	$v0, $zero, 2
	sw	$v0, 0x2068($t0)
	addiu	$a0, $t3, 0x100
	move	$s4, $zero
	move	$s5, $zero
	move	$t9, $zero
	move	$t7, $zero
	move	$t6, $zero
	andi	$v0, $s0, 16
	beqz	$v0, nochk
	nop
	ori	$v0, $zero, 4
	sw	$v0, 0x100($t3)
	ori	$v0, $zero, 1
	sw	$v0, 0x104($t3)
	sw	$a0, 0x2064($t0)
nochk:	lw	$s2, 0x2064($t0)
	andi	$v0, $s0, 1
	beqz	$v0, noslot
	nop
	/* a rectangle that leaves VRAM is refused */
	ori	$v0, $zero, 1
	sw	$v0, 0x100($t3)
	ori	$v0, $zero, 1000
	sw	$v0, 0x104($t3)
	li	$v0, 0x000a0064
	sw	$v0, 0x108($t3)
	ori	$v0, $zero, 7
	sw	$v0, 0x10c($t3)
	sw	$a0, 0x2064($t0)
	lw	$t7, 0x10c($t3)
	lw	$t5, 0x434($t2)
	nop
	bnez	$t5, count
	nop
	ori	$t5, $zero, 3
count:	move	$s3, $zero
pic:	sll	$v1, $s3, 8
	ori	$v1, $v1, 1
	sw	$v1, 0x100($t3)
	sw	$s7, 0x104($t3)
	andi	$v0, $s0, 0x2000
	beqz	$v0, whole
	sw	$s6, 0x108($t3)
	li	$v0, 0x00a00140
	sw	$v0, 0x108($t3)
whole:	sw	$zero, 0x10c($t3)
	andi	$v0, $s0, 8
	bnez	$v0, draw
	nop
	sw	$a0, 0x2064($t0)
draw:	lw	$v0, 0x10c($t3)
	sll	$s4, $s4, 1
	or	$s4, $s4, $v0
	andi	$v0, $s0, 0x400
	bnez	$v0, next
	nop
	move	$a1, $s3
	jal	scene
	srl	$a2, $s7, 16
	andi	$v0, $s0, 2
	beqz	$v0, noout
	nop
	li	$v0, 0x02ffffff
	sw	$v0, 0x1810($t0)
	ori	$v0, $zero, 0x200
	sw	$v0, 0x1810($t0)
	li	$v1, 0x00100010
	sw	$v1, 0x1810($t0)
	lui	$v0, 0xa000
	sw	$v0, 0x1810($t0)
	ori	$v0, $zero, 0x210
	sw	$v0, 0x1810($t0)
	li	$v0, 0x00010002
	sw	$v0, 0x1810($t0)
	li	$v0, 0x7fff7fff
	sw	$v0, 0x1810($t0)
	lui	$v0, 0x8000
	sw	$v0, 0x1810($t0)
	sw	$zero, 0x1810($t0)
	ori	$v0, $zero, 0x220
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	li	$v0, 0xe3000230
	sw	$v0, 0x1810($t0)
	li	$v0, 0xe4003e3f
	sw	$v0, 0x1810($t0)
	li	$v0, 0x60ffffff
	sw	$v0, 0x1810($t0)
	ori	$v0, $zero, 0x230
	sw	$v0, 0x1810($t0)
	sw	$v1, 0x1810($t0)
	li	$v0, 0xe3000000
	sw	$v0, 0x1810($t0)
	li	$v0, 0xe403bd3f
	sw	$v0, 0x1810($t0)
noout:	andi	$v0, $s0, 4
	beqz	$v0, show
	nop
	bnez	$s3, next
	nop
show:	sll	$v1, $s3, 8
	ori	$v1, $v1, 2
	sw	$v1, 0x100($t3)
	lw	$v0, 0x428($t2)
	li	$v1, 0x00ffffff
	and	$v1, $s2, $v1
	addu	$v1, $v1, $v0
	addu	$v1, $v1, $s3
	sw	$v1, 0x10c($t3)
	andi	$v0, $s0, 8
	bnez	$v0, shown
	nop
	sw	$a0, 0x2064($t0)
shown:	lw	$v0, 0x10c($t3)
	sll	$s5, $s5, 1
	or	$s5, $s5, $v0
next:	addiu	$s3, $s3, 1
	slt	$v0, $s3, $t5
	bnez	$v0, pic
	nop
	andi	$v0, $s0, 0x100
	beqz	$v0, noslot
	nop
	ori	$v0, $zero, 0x0103
	sw	$v0, 0x100($t3)
	sw	$zero, 0x10c($t3)
	sw	$a0, 0x2064($t0)
	lw	$t6, 0x10c($t3)
noslot:	andi	$v0, $s0, 16
	beqz	$v0, close
	nop
	ori	$v0, $zero, 4
	sw	$v0, 0x100($t3)
	sw	$zero, 0x104($t3)
	sw	$a0, 0x2064($t0)
	lw	$t9, 0x10c($t3)
close:	sw	$zero, 0x2068($t0)
	lw	$v0, 0x1120($t0)
	sw	$s2, 0x440($t2)
	subu	$v0, $v0, $s1
	andi	$v0, $v0, 0xffff
	sw	$v0, 0x454($t2)
	sw	$s4, 0x444($t2)
	sw	$s5, 0x448($t2)
	sw	$t7, 0x44c($t2)
	sw	$t9, 0x450($t2)
	sw	$t6, 0x458($t2)
done:	lw	$v0, 0x424($t2)
	nop
	addiu	$v0, $v0, 1
	b	loop
	sw	$v0, 0x424($t2)

/* Picture $a1 in the buffer whose first row is $a2: a fill (blue, green
 * $a1 * 0x40) and, for 64 and 128, a shaded triangle that moves with $a1 */
scene:	sll	$v0, $a1, 11
	lui	$v1, 0x02f8
	or	$v0, $v0, $v1
	sw	$v0, 0x1810($t0)
	sw	$s7, 0x1810($t0)
	sw	$s6, 0x1810($t0)
	andi	$v0, $s0, 0xc0
	beqz	$v0, scened
	nop
	sll	$v0, $a2, 10
	lui	$v1, 0xe300
	or	$v1, $v1, $v0
	sw	$v1, 0x1810($t0)
	addiu	$v1, $a2, 239
	sll	$v1, $v1, 10
	ori	$v1, $v1, 319
	lui	$at, 0xe400
	or	$v1, $v1, $at
	sw	$v1, 0x1810($t0)
	sll	$v0, $a2, 11
	lui	$v1, 0xe500
	or	$v1, $v1, $v0
	sw	$v1, 0x1810($t0)
	andi	$v0, $s0, 0x4000
	beqz	$v0, whole_line
	nop
	ori	$v0, $zero, 5
	sw	$v0, 0x100($t3)
	lui	$v0, 0x0800
	sw	$v0, 0x104($t3)
	sw	$a0, 0x2064($t0)
whole_line:	andi	$v0, $s0, 0x8000
	beqz	$v0, no_layer
	nop
	ori	$v0, $zero, 0x105
	sw	$v0, 0x100($t3)
	lui	$v0, 0xf800
	lui	$k0, 0x0010
	srl	$at, $s0, 16
	beqz	$at, half_line
	nop
	lui	$v0, 0xe800
	lui	$k0, 0x0011
half_line:	ori	$k0, $k0, 0x0010
	sw	$v0, 0x104($t3)
	sw	$a0, 0x2064($t0)
	sll	$v0, $a2, 11
	lui	$v1, 0xe540
	or	$v1, $v1, $v0
	sw	$v1, 0x1810($t0)
	li	$v0, 0x600000ff
	sw	$v0, 0x1810($t0)
	li	$v0, 0x00e000c8
	sw	$v0, 0x1810($t0)
	sw	$k0, 0x1810($t0)
no_layer:	li	$v0, 0x300000ff
	sw	$v0, 0x1810($t0)
	sll	$v1, $a1, 4
	addiu	$v1, $v1, 20
	lui	$at, 0x0014
	or	$v1, $v1, $at
	sw	$v1, 0x1810($t0)
	li	$v0, 0x0000ff00
	sw	$v0, 0x1810($t0)
	sll	$v1, $a1, 20
	li	$at, 0x003c012c
	addu	$v1, $v1, $at
	sw	$v1, 0x1810($t0)
	li	$v0, 0x00ff0000
	sw	$v0, 0x1810($t0)
	li	$v0, 0x00dc0064
	sw	$v0, 0x1810($t0)
	andi	$v0, $s0, 0x1000
	beqz	$v0, noblend
	nop
	li	$v0, 0xe1000020
	sw	$v0, 0x1810($t0)
	li	$k0, 1024
blend:	lw	$v0, 0x1814($t0)
	lui	$v1, 0x0400
	and	$v0, $v0, $v1
	beqz	$v0, blend
	nop
	li	$v0, 0x62404040
	sw	$v0, 0x1810($t0)
	sll	$v1, $k0, 2
	addu	$v1, $v1, $k0
	andi	$v1, $v1, 0xff
	sll	$k1, $k0, 1
	addu	$k1, $k1, $k0
	andi	$k1, $k1, 0x7f
	sll	$k1, $k1, 16
	or	$v1, $v1, $k1
	sw	$v1, 0x1810($t0)
	li	$v0, 0x00100010
	sw	$v0, 0x1810($t0)
	addiu	$k0, $k0, -1
	bnez	$k0, blend
	nop
	li	$v0, 0xe1000000
	sw	$v0, 0x1810($t0)
noblend:	li	$v0, 0xe403bd3f
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe300
	sw	$v0, 0x1810($t0)
	lui	$v0, 0xe500
	sw	$v0, 0x1810($t0)
	/* a copy of what the triangle drew, within the buffer */
	lui	$v0, 0x8000
	sw	$v0, 0x1810($t0)
	addiu	$v1, $a2, 90
	sll	$v1, $v1, 16
	ori	$v1, $v1, 130
	sw	$v1, 0x1810($t0)
	addiu	$v1, $a2, 150
	sll	$v1, $v1, 16
	ori	$v1, $v1, 250
	sw	$v1, 0x1810($t0)
	li	$v0, 0x00100010
	sw	$v0, 0x1810($t0)
scened:	jr	$ra
	nop
