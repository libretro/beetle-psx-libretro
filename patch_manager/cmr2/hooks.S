/* The original stack is in the 1 KiB scratchpad and the car's
 * hierarchy uses almost all of it. Give the view its own stack. */
#include "addresses.h"

	.section .text.entry,"ax"
	.set noreorder

#define TOP     0x8083
#define ENTRY   cmr2_wide
#define WRAP    wrap_wide
#define TARGET  CMR2_GAME(DRAW_VIEW)

	.globl ENTRY
ENTRY:
	lui     $t0, TOP
	sw      $sp, -4($t0)
	sw      $ra, -8($t0)
	jal     WRAP
	addiu   $sp, $t0, -32
	lui     $t0, TOP
	lw      $ra, -8($t0)
	lw      $sp, -4($t0)
	jr      $ra
	nop

	/* Give the renderer back its stack while the wrapper waits. */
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
