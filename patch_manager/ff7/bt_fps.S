/* Final Fantasy VII (SCUS-94163): the battle's pictures between its 3D
 * frames (bt_build.c). In the core's patch memory (bt_fps.ld), a group of
 * the battle module's (BATTLE.X) words, each a jal, or a jr $ra made a j,
 * of the battle's own code sent here. Every register the game can see is the game's own when
 * its routine runs and when the game goes on: $ra, which the site's jal
 * has just set to the site's return address, is the only one used before
 * the others are kept (bt_regs), and it is that address again on return.
 * The game's routines run on the game's own stack, this code's C on a
 * stack of patch memory; the word the game's routine keeps its return
 * address in below the game's stack is put back to the site's. */
#include "ff_addr.h"
	.set noreorder
	.set noat

	.section .text.entry,"ax",@progbits

/* the frame's wait: in place of jal VSync at 0x800D8AA0 (International
 * 0x800D8A98), back to the instruction after it (FA_B_WAIT_RET) */
	.globl bt_entry_wait
bt_entry_wait:
	j	bt_wait
	nop
/* before a draw of the 3D build, in place of its jal: the stage
 * (0x800B8440), an actor's skeleton and parts (0x800BA460 party,
 * 0x800BA530 enemies), an actor's shadow (0x800BA490, 0x800BA558) */
	.globl bt_entry_stage
bt_entry_stage:
	j	bt_pre0
	nop
	.globl bt_entry_actor_p
bt_entry_actor_p:
	j	bt_pre1
	nop
	.globl bt_entry_actor_e
bt_entry_actor_e:
	j	bt_pre2
	nop
	.globl bt_entry_shadow_p
bt_entry_shadow_p:
	j	bt_pre3
	nop
	.globl bt_entry_shadow_e
bt_entry_shadow_e:
	j	bt_pre4
	nop
/* after it, in place of the routine's own jr $ra (its delay slot a nop):
 * the stage 0x800BA114, the actor 0x800BACE4, the shadow 0x800BB2A0 */
	.globl bt_entry_post_stage
bt_entry_post_stage:
	j	bt_post0
	nop
	.globl bt_entry_post_actor
bt_entry_post_actor:
	j	bt_post1
	nop
	.globl bt_entry_post_shadow
bt_entry_post_shadow:
	j	bt_post2
	nop
/* an actor's RotMatrix in its draw: the root's (0x800BA758) and each
 * bone's (0x800BA7E4) */
	.globl bt_entry_rot_root
bt_entry_rot_root:
	j	bt_pre5
	nop
	.globl bt_entry_rot_bone
bt_entry_rot_bone:
	j	bt_pre6
	nop
/* the parts draw's return (0x800D32AC, jr $ra, move $v0,$a3 in its delay
 * slot) */
	.globl bt_entry_post_emit
bt_entry_post_emit:
	j	bt_post4
	nop
/* in it, where a model's faces begin, its registers set up (0x800D2AAC,
 * lui $at, the ori after it in the jump's delay slot) */
	.globl bt_entry_emit
bt_entry_emit:
	j	bt_emit0
	nop

	.text
#define VSYNC    FA_VSYNC
/* struct bt_state's first words (bt_build.c) */
#define BT_BUILD 36
#define BT_WSP   40

/* All registers but $ra (and $zero) into bt_regs[n], hi/lo at 32/33,
 * base $ra */
#define KEEP_ALL \
	lui	$ra, %hi(bt_regs); \
	addiu	$ra, $ra, %lo(bt_regs); \
	sw	$at, 4($ra); sw $v0, 8($ra); sw $v1, 12($ra); \
	sw	$a0, 16($ra); sw $a1, 20($ra); sw $a2, 24($ra); sw $a3, 28($ra); \
	sw	$t0, 32($ra); sw $t1, 36($ra); sw $t2, 40($ra); sw $t3, 44($ra); \
	sw	$t4, 48($ra); sw $t5, 52($ra); sw $t6, 56($ra); sw $t7, 60($ra); \
	sw	$s0, 64($ra); sw $s1, 68($ra); sw $s2, 72($ra); sw $s3, 76($ra); \
	sw	$s4, 80($ra); sw $s5, 84($ra); sw $s6, 88($ra); sw $s7, 92($ra); \
	sw	$t8, 96($ra); sw $t9, 100($ra); sw $k0, 104($ra); sw $k1, 108($ra); \
	sw	$gp, 112($ra); sw $sp, 116($ra); sw $fp, 120($ra); \
	mfhi	$t0; sw $t0, 128($ra); mflo $t0; sw $t0, 132($ra)

/* All of them back but $at, base $at; the caller loads $at last */
#define PUT_ALL \
	lui	$at, %hi(bt_regs); \
	addiu	$at, $at, %lo(bt_regs); \
	lw	$t0, 128($at); nop; mthi $t0; lw $t0, 132($at); nop; mtlo $t0; \
	lw	$v0, 8($at); lw $v1, 12($at); \
	lw	$a0, 16($at); lw $a1, 20($at); lw $a2, 24($at); lw $a3, 28($at); \
	lw	$t0, 32($at); lw $t1, 36($at); lw $t2, 40($at); lw $t3, 44($at); \
	lw	$t4, 48($at); lw $t5, 52($at); lw $t6, 56($at); lw $t7, 60($at); \
	lw	$s0, 64($at); lw $s1, 68($at); lw $s2, 72($at); lw $s3, 76($at); \
	lw	$s4, 80($at); lw $s5, 84($at); lw $s6, 88($at); lw $s7, 92($at); \
	lw	$t8, 96($at); lw $t9, 100($at); lw $k0, 104($at); lw $k1, 108($at); \
	lw	$gp, 112($at); lw $sp, 116($at); lw $fp, 120($at)

/* The game's $gp: the library's small data, the same everywhere in the
 * battle; the hooks of the draws use it as their base and set it back */
/* the parts draw past its last face */
#define FA_B_EMIT_DONE (FA_B_EMIT_SKIP + 0x5a4)
#define GP_HI (FA_GP >> 16)
#define GP_LO (FA_GP & 0xffff)

#define KEEP_HILO ; mfhi $t0; sw $t0, 128($gp); mflo $t0; sw $t0, 132($gp)
#define PUT_HILO lw $t0, 128($gp); nop; mthi $t0; lw $t0, 132($gp); nop; mtlo $t0;
/* All registers but $gp (and $zero) into bt_regs2[n], hi/lo at 32/33 */
#define KEEP_GP \
	lui	$gp, %hi(bt_regs2); \
	addiu	$gp, $gp, %lo(bt_regs2); \
	sw	$at, 4($gp); sw $v0, 8($gp); sw $v1, 12($gp); \
	sw	$a0, 16($gp); sw $a1, 20($gp); sw $a2, 24($gp); sw $a3, 28($gp); \
	sw	$t0, 32($gp); sw $t1, 36($gp); sw $t2, 40($gp); sw $t3, 44($gp); \
	sw	$t4, 48($gp); sw $t5, 52($gp); sw $t6, 56($gp); sw $t7, 60($gp); \
	sw	$s0, 64($gp); sw $s1, 68($gp); sw $s2, 72($gp); sw $s3, 76($gp); \
	sw	$s4, 80($gp); sw $s5, 84($gp); sw $s6, 88($gp); sw $s7, 92($gp); \
	sw	$t8, 96($gp); sw $t9, 100($gp); sw $k0, 104($gp); sw $k1, 108($gp); \
	sw	$sp, 116($gp); sw $fp, 120($gp); sw $ra, 124($gp) \
	KEEP_HILO

#define PUT_GP \
	lui	$gp, %hi(bt_regs2); \
	addiu	$gp, $gp, %lo(bt_regs2); \
	PUT_HILO \
	lw	$at, 4($gp); lw $v0, 8($gp); lw $v1, 12($gp); \
	lw	$a0, 16($gp); lw $a1, 20($gp); lw $a2, 24($gp); lw $a3, 28($gp); \
	lw	$t0, 32($gp); lw $t1, 36($gp); lw $t2, 40($gp); lw $t3, 44($gp); \
	lw	$t4, 48($gp); lw $t5, 52($gp); lw $t6, 56($gp); lw $t7, 60($gp); \
	lw	$s0, 64($gp); lw $s1, 68($gp); lw $s2, 72($gp); lw $s3, 76($gp); \
	lw	$s4, 80($gp); lw $s5, 84($gp); lw $s6, 88($gp); lw $s7, 92($gp); \
	lw	$t8, 96($gp); lw $t9, 100($gp); lw $k0, 104($gp); lw $k1, 108($gp); \
	lw	$sp, 116($gp); lw $fp, 120($gp); lw $ra, 124($gp); \
	lui	$gp, GP_HI; \
	ori	$gp, $gp, GP_LO

/* In a build the draws are the pictures': the hooks that have nothing to
 * keep of them, or only a bone's turn to put, leave by l at once. With $gp
 * alone, whose upper half is set again on the way */
#define IN_BUILD(l) \
	lui	$gp, %hi(bt_face_on); \
	lw	$gp, %lo(bt_face_on)($gp); \
	nop; \
	bnez	$gp, l; \
	lui	$gp, GP_HI

/* Before a draw: bt_pre(n), then the game's routine with every register
 * as the site's jal left it ($ra the site's return address): it returns
 * to the game */
#define PRE(n, fn) \
bt_pre##n: \
	KEEP_GP; \
	lui	$sp, %hi(bt_stack); \
	addiu	$sp, $sp, %lo(bt_stack); \
	jal	bt_pre; \
	ori	$a0, $zero, n; \
	PUT_GP; \
	j	fn; \
	nop

/* After it, at its return: bt_post(kind), then the return */
#define POST(k) \
bt_post##k: \
	IN_BUILD(9f); \
	KEEP_GP; \
	lui	$sp, %hi(bt_stack); \
	addiu	$sp, $sp, %lo(bt_stack); \
	jal	bt_post; \
	ori	$a0, $zero, k; \
	PUT_GP; \
9:	jr	$ra; \
	ori	$gp, $gp, GP_LO

PRE(0, FA_B_FN_STAGE)
PRE(1, FA_B_FN_ACTOR)
PRE(2, FA_B_FN_ACTOR)
PRE(3, FA_B_FN_SHADOW)
PRE(4, FA_B_FN_SHADOW)
POST(4)

/* Where the parts draw begins a model's faces: bt_emit(), then the
 * address the site's two words put into $at */
bt_emit0:
	/* in a build the core draws them (PATCH_MANAGER_FACES_PORT), if it
	 * can: the routine goes on where it is done with them. $v0, $v1 and
	 * the $t registers hold nothing here */
	lui	$t0, %hi(bt_face_on)
	lw	$t1, %lo(bt_face_on)($t0)
	addiu	$t0, $t0, %lo(bt_face_req)
	beqz	$t1, 1f
	ori	$t1, $zero, 1
	sw	$t1, 0($t0)
	sw	$a0, 4($t0)
	sw	$a1, 8($t0)
	sw	$a2, 12($t0)
	sw	$a3, 16($t0)
	sw	$s0, 20($t0)
	sw	$s1, 24($t0)
	sw	$s2, 28($t0)
	sw	$s3, 32($t0)
	sw	$s4, 36($t0)
	sw	$s5, 40($t0)
	sw	$s6, 44($t0)
	sw	$s7, 48($t0)
	sw	$fp, 52($t0)
	lui	$t2, 0x1f80
	sw	$t0, 0x208c($t2)
	lw	$t1, 0($t0)
	lui	$at, (FA_B_EMIT_SKIP >> 16)
	bgez	$t1, 2f
	lw	$a3, 16($t0)
	lw	$s7, 48($t0)
	j	FA_B_EMIT_DONE
	lw	$fp, 52($t0)
2:	j	FA_B_EMIT_RET
	ori	$at, $at, (FA_B_EMIT_SKIP & 0xffff)
1:	KEEP_GP
	lui	$sp, %hi(bt_stack)
	addiu	$sp, $sp, %lo(bt_stack)
	jal	bt_emit
	nop
	PUT_GP
	lui	$at, (FA_B_EMIT_SKIP >> 16)
	j	FA_B_EMIT_RET
	ori	$at, $at, (FA_B_EMIT_SKIP & 0xffff)

/* Before a RotMatrix: in a build, bt_rot_put($a0, $a1) and no more. Its
 * callers are C, which keeps nothing over the call but $s0..$fp and $sp */
bt_pre5:
bt_pre6:
	IN_BUILD(1f)
	KEEP_GP
	lui	$sp, %hi(bt_stack)
	addiu	$sp, $sp, %lo(bt_stack)
	jal	bt_rot_keep
	nop
	PUT_GP
	j	FA_ROTMATRIX
	nop
1:	ori	$gp, $gp, GP_LO
	lui	$t0, %hi(bt_stack)
	addiu	$t0, $t0, %lo(bt_stack)
	sw	$sp, -4($t0)
	sw	$ra, -8($t0)
	sw	$a0, -12($t0)
	sw	$a1, -16($t0)
	jal	bt_rot_put
	addiu	$sp, $t0, -32
	lw	$a1, 16($sp)
	lw	$a0, 20($sp)
	lw	$ra, 24($sp)
	lw	$sp, 28($sp)
	j	FA_ROTMATRIX
	nop

POST(0)
POST(1)
POST(2)

/* The frame's wait, after its DrawSync and before its VSync: the frame's
 * pictures between built in a section that puts the RAM, the scratchpad
 * and the GTE back at its close (bt_build, on patch memory's stack below
 * the hooks', which the redraws' hooks take while it runs), then
 * the game's VSync as the site called it */
bt_wait:
	KEEP_ALL
	lui	$t0, %hi(bt)
	sw	$sp, %lo(bt + BT_WSP)($t0)
	lui	$sp, %hi(bt_build_stack)
	addiu	$sp, $sp, %lo(bt_build_stack)
	lw	$t1, %lo(bt + BT_BUILD)($t0)
	nop
	beqz	$t1, 9f
	ori	$t1, $zero, 2
	lui	$t2, 0x1f80
	sw	$t1, 0x2068($t2)	/* PATCH_MANAGER_FREE_PORT: open, 2 */
	jal	bt_build
	nop
	lui	$t2, 0x1f80
	beqz	$v0, 2f
	lui	$t1, %hi(bt_present)
	addiu	$t1, $t1, %lo(bt_present)
	sw	$t1, 0x2090($t2)	/* PATCH_MANAGER_LATER_PORT */
2:	sw	$zero, 0x2068($t2)	/* close: the RAM as the wait found it */
9:	PUT_ALL
	lui	$ra, (FA_B_WAIT_RET >> 16)
	ori	$ra, $ra, (FA_B_WAIT_RET & 0xffff)
	j	VSYNC
	lw	$at, 4($at)

/* The start of a present while pictures are left (PATCH_MANAGER_LATER_PORT,
 * which keeps the game's registers and has the section open): on the
 * build's stack */
bt_present:
	lui	$sp, %hi(bt_build_stack)
	jal	bt_later
	addiu	$sp, $sp, %lo(bt_build_stack)
	lui	$t2, 0x1f80
	sw	$v0, 0x2090($t2)
1:	b	1b
	nop

/* From bt_build.c: the game's routine bt.fn with $a0..$a3 at the stack
 * pointer bt.gsp (one a draw had in the build) */
#define BT_FN    20
#define BT_CSP   24
#define BT_CRA   28
#define BT_GSP   32
	.globl bt_game_call
bt_game_call:
	lui	$t0, %hi(bt)
	sw	$ra, %lo(bt + BT_CRA)($t0)
	sw	$sp, %lo(bt + BT_CSP)($t0)
	lw	$t9, %lo(bt + BT_FN)($t0)
	lw	$sp, %lo(bt + BT_GSP)($t0)
	jalr	$t9
	nop
	lui	$t0, %hi(bt)
	lw	$sp, %lo(bt + BT_CSP)($t0)
	lw	$ra, %lo(bt + BT_CRA)($t0)
	nop
	jr	$ra
	nop
