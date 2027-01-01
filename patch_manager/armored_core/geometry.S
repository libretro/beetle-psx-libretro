#include "addresses.h"

	.set noreorder
	.section .text.entry,"ax",@progbits

/* Capture the block being projected, including the delayed draw list.
 * Each matrix bank is relative to the same, unscaled camera. */
	.macro block name, matrix, offset, object, target
	.globl ac_\name
ac_\name:
	lui	$t0, %hi(AC_MAP_STATE)
	addiu	$t1, \matrix, -\offset
	sw	\object, %lo(AC_MAP_STATE)($t0)
	j	\target
	sw	$t1, %lo(AC_MAP_STATE + 4)($t0)
	.endm

	block near, $a0, 0xd0, $s1, 0x80027c44
	block far, $a0, 0x50, $s1, 0x80027c44

/* Enter at the original calls, with their delay slots completed. In
 * the first list v1 still holds the block. In the other list a1 now
 * holds its flags, but s1 still points to the same record. The distance
 * from the return address to each callee is the same in all overlays. */
	.macro queued name, object, displacement
	.globl ac_\name
ac_\name:
	.ifc \object,$t3
	lw	$t3, 4($s1)
	.endif
	lui	$t0, %hi(AC_MAP_STATE)
	addiu	$t1, $s3, -0x50
	addiu	$t2, $ra, \displacement
	sw	\object, %lo(AC_MAP_STATE)($t0)
	jr	$t2
	sw	$t1, %lo(AC_MAP_STATE + 4)($t0)
	.endm

	queued list, $v1, (0x5b1d0 - 0x5b0f0)
	queued distant, $t3, (0x6308c - 0x63b40)
	queued lit, $t3, (0x63be8 - 0x63b5c)
