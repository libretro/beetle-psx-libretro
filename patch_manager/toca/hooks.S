/* The game draws on the scratchpad. Each nested wrapper borrows
 * a separate stack and gives the game back its own for every call. */
#include "race.h"
	.section .text.entry,"ax"
	.set noreorder

	.macro enter top, function
	lui     $t0, \top
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	jal     \function
	addiu   $sp, $t0, -80
	lui     $t0, \top
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
	.endm

#ifdef ROAD
	/* The delay slot supplies the track matrix. The two saved
	 * arguments of the track draw are its camera and its view. */
	.globl toca_road
toca_road:
	move    $a1, $s1
	move    $a2, $s5
	enter   0x8086, track_origin
	j       0x800a16bc
	move    $a0, $s0

	/* The road and ground writers have just linked a triangle. Keep
	 * t1 at its end unless clipping emitted more triangles. If the
	 * request is declined, tail-call the game's own splitter. */
	.org 0x30
	lui     $s0, 0x8081
	lui     $s1, 0x1f80
	sw      $v1, -0x3fc0($s0)      /* 0x8080c040, vertex array */
	sw      $gp, -0x3fbc($s0)      /* packed indices */
	sw      $zero, -0x3fb8($s0)
	sw      $t1, 0x2094($s1)
	lw      $s1, -0x3fb8($s0)
	nop
	bnez    $s1, 1f
	nop
	j       0x8009b7bc
	nop
1:
	jr      $ra
	move    $t1, $s1
	/* The game sorts on twice the average depth. With two corners
	 * behind the eye, a visible triangle can fall below its first
	 * bucket. Let the clipper decide, keeping the bucket in range.
	 * The delay slot and both return offsets match in both loops. */
	.org 0x68
	slt     $s1, $s0, $s5
	beqz    $s1, 2f
	lui     $s1, 0x8081
	lw      $s1, -0x3fc4($s1)      /* valid track matrix */
	beqz    $s0, 3f
	nop
	beqz    $s1, 3f
	nop
	move    $s0, $s5
2:
	jr      $ra
	sub     $s1, $s0, $s6
3:
	addiu   $ra, $ra, 0x1cc       /* next face */
	jr      $ra
	nop

	/* The skid pass saves the caller's camera (s2) on entry. */
	.org 0xa0
	lw      $a1, 0x60($sp)
	move    $a2, $s1
	enter   0x8086, mark_origin
	j       0x800a16bc
	move    $a0, $s0
#elif defined(FPS)
	.globl toca_fps
toca_fps:
	/* Preserve all four arguments for the game's own picture. */
	lui     $t0, 0x8084
	sw      $a0, -36($t0)
	sw      $a1, -40($t0)
	sw      $a2, -44($t0)
	sw      $a3, -48($t0)
	enter   0x8084, between
	lw      $a0, -36($t0)
	lw      $a1, -40($t0)
	lw      $a2, -44($t0)
	j       DRAW
	lw      $a3, -48($t0)

	.org 0x60
	lui     $t0, 0x1f80
	lw      $t1, 0x2064($t0)
	lui     $t0, 0x8083
	j       PUTDISP
	sw      $t1, (TOCA_FLIP_OFFSET - 0x4000)($t0)

	/* The regular path returns to the flip. During an extra draw,
	 * return to the caller of the instrument pass instead. */
	.org 0x80
	lui     $t0, 0x8084
	lw      $t1, -20($t0)
	nop
	beqz    $t1, 1f
	nop
	move    $ra, $t1
1:	j       0x800358bc
	nop

	.globl redraw
redraw:
	lui     $t0, 0x8084
	sw      $sp, -12($t0)
	sw      $ra, -16($t0)
	lw      $sp, -4($t0)
	jal     DRAW
	nop
	jal     0x8002e05c
	move    $a0, $zero
	/* The tail of the race draw includes the lights on the grid.
	 * Give it the same local space and preserve its saved registers.
	 * Its last call above leads back here, before the wait. */
	addiu   $sp, $sp, -0x50
	sw      $s0, 0x38($sp)
	sw      $s1, 0x3c($sp)
	sw      $s2, 0x40($sp)
	sw      $s3, 0x44($sp)
	lui     $t0, 0x8084
	la      $t1, resume
	j       0x800363e4
	sw      $t1, -20($t0)
resume:
	lui     $t0, 0x8084
	sw      $zero, -20($t0)
	lw      $s0, 0x38($sp)
	lw      $s1, 0x3c($sp)
	lw      $s2, 0x40($sp)
	lw      $s3, 0x44($sp)
	lw      $ra, -16($t0)
	lw      $sp, -12($t0)
	jr      $ra
	nop

	/* Rebuild presentation only. The resumed instructions both
	 * overwrite v0 before its first use. */
	.org 0x120
	lui     $sp, 0x8084
	addiu   $sp, $sp, -256
	jal     restore
	addiu   $sp, $sp, -16
	addiu   $sp, $sp, 16
	lw      $v0, 128($sp)
	lw      $v1, 132($sp)
	mtlo    $v0
	mthi    $v1
	.set noat
	lw      $at, 4($sp)
	.set at
	lw      $v1, 12($sp)
	lw      $a0, 16($sp)
	lw      $a1, 20($sp)
	lw      $a2, 24($sp)
	lw      $a3, 28($sp)
	lw      $t0, 32($sp)
	lw      $t1, 36($sp)
	lw      $t2, 40($sp)
	lw      $t3, 44($sp)
	lw      $t4, 48($sp)
	lw      $t5, 52($sp)
	lw      $t6, 56($sp)
	lw      $t7, 60($sp)
	lw      $t8, 96($sp)
	lw      $t9, 100($sp)
	lw      $ra, 124($sp)
	lw      $v0, 0($sp)
	lw      $sp, 116($sp)
	jr      $v0
	nop
#else
#ifdef WIDE
#define TOP 0x8083
#define ENTRY toca_wide
#define TARGET VIEW
#else
#define TOP 0x8082
#define ENTRY toca_distance
#define TARGET TRACK
#endif
	.globl ENTRY
ENTRY:
	enter   TOP, wrap
	jr      $ra
	nop

	.globl original
original:
	lui     $t0, TOP
	sw      $sp, -12($t0)
	sw      $ra, -16($t0)
	lw      $sp, -4($t0)
	jal     TARGET
	nop
	lui     $t0, TOP
	lw      $ra, -16($t0)
	lw      $sp, -12($t0)
	jr      $ra
	nop

#ifdef WIDE
	.org 0x60
	enter   TOP, hud
	j       FLIP
	nop
	.org 0x90
	j       hud
	nop

	/* Only the cabin's child meshes can need wider ends. */
	.org 0xa0
	lui     $t0, %hi(rr_ws)
	lw      $t0, %lo(rr_ws)($t0)
	lw      $t1, 0x10($s0)
	beqz    $t0, 1f
	nop
	bnez    $t1, 1f
	nop
	lui     $t0, 0x8085
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	sw      $a1, -12($t0)
	sw      $a2, -16($t0)
	sw      $a3, -20($t0)
	move    $a1, $s0
	jal     cabin
	addiu   $sp, $t0, -48
	lui     $t0, 0x8085
	lw      $sp, -4($t0)
	lw      $ra, -8($t0)
	lw      $a1, -12($t0)
	lw      $a2, -16($t0)
	lw      $a3, -20($t0)
	move    $a0, $v0
1:	j       0x8009a340
	nop
#else
	/* The original low half of each address runs in the jump's
	 * delay slot. Replace the complete pointer before its first use. */
	.macro list offset, reg, resume
	.org \offset
	lui     \reg, 0x8081
	lw      \reg, -0x3ffc(\reg)
	nop
	beqz    \reg, 1f
	lui     \reg, 0x800e
	lui     \reg, 0x8084
1:	j       \resume
	addiu   \reg, \reg, 0x738
	.endm
	list 0x60,  $v1, 0x80075e04
	list 0x80,  $t2, 0x80075e28
	list 0xa0,  $a3, 0x80075f98
	list 0xc0,  $s2, 0x800783a4
	list 0xe0,  $s2, 0x80078494
	list 0x100, $s0, 0x800786b4
	.org 0x120
	lui     $v0, 0x8081
	lw      $v0, -0x3ffc($v0)
	nop
	beqz    $v0, 1f
	lw      $v0, 0x544($gp)
	j       0x80075f84
	sltiu   $v0, $v0, 128
1:	j       0x80075f80
	nop

	/* The game's mesh sort rejects OTZ >= 32767, then halves the
	 * average for its table. Undo the far part of the GTE's depth
	 * mapping before that shift. A stock draw keeps its own test. */
	.macro depth offset, stock, resume
	.org \offset
	mfc2    $s2, $7
	lui     $s1, 0x8081
	lw      $s1, -0x3ffc($s1)
	nop
	beqz    $s1, 2f
	ori     $s1, $zero, 0x8000
	subu    $s1, $s2, $s1
	bltz    $s1, 1f
	sll     $s1, $s1, 1
	addu    $s2, $s2, $s1
1:	j       \resume
	sra     $s2, $s2, 1
2:	j       \stock
	nop
	.endm
	depth 0x150, 0x8009a4b4, 0x8009a4c0
	depth 0x190, 0x8009a7e0, 0x8009a7ec
#endif
#endif
