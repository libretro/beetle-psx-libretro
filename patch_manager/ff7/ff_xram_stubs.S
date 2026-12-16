/* Entry points the game's code is pointed at.
 *
 * read: in place of the first word of the game's read (0x80033E34, a0
 * the position on the disc, a1 the length, a2 where it goes, a3 what to
 * call when it is there). Where the module the read brings is kept, the
 * read is left undone and 0 goes back as the read's own 0; where it has
 * something to call, it is posted as ever and then done at once; else
 * the read as ever.
 *
 * unpack: in place of the first word of the game's unpack (0x80015CA0,
 * a0 the file, a1 where it goes). Where what it would write is kept, it
 * is copied there and cleared after as the unpack does; else the unpack
 * as ever, and what it wrote is kept.
 *
 * stream: in place of the call that sets the unpacker of a read that
 * unpacks as it comes going (0x80033EB8).
 *
 * dirread, dirsync: in place of libcd's CdRead in its read of a
 * directory sector (0x80040530) and of the CdReadSync after it
 * (0x8004053C).
 *
 * Where code comes back to. The game's unpack and its unpacker take
 * frames, and are called from here, so a savestate can hold a return
 * into this code; patch code itself costs the console no time and never
 * holds one. A state from an earlier core has that core's code under
 * it, and this one is written over it, so every place a call from here
 * comes back to stays where it was: xr_unpack's at 0x808FF0E0 since the
 * first version (gen_xram.py checks), and those after it are only ever
 * added to. The entries are the first two words of the code, as they
 * always were; the others are named to the core by their place. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl ff_xram_entry_read
ff_xram_entry_read:
	j	xr_read
	nop
	.globl ff_xram_entry_unpack
ff_xram_entry_unpack:
	j	xr_unpack
	nop

	.text

/* the word after the one written over, in each, and the game's routines
 * called from here. A PAL disc's kernel has them elsewhere, and so do the
 * two Japanese releases' (ff7/README.md 4.12, 12.2) */
#ifdef FF_XRAM_PAL
#define READ_NEXT   0x80033E40
#define UNPACK_NEXT 0x80015CC0
#define STREAM_INIT 0x80034D08
#define STREAM_STEP 0x80034D38
#define CDREAD      0x80041C1C
#define CDREADSYNC  0x80041D24
#define SWIRL_STEP  0x800140C0
#define STREAM_SEEK 0x800347A8
#elif defined(FF_XRAM_JP)
#define READ_NEXT   0x80033C40
#define UNPACK_NEXT 0x80015BFC
#define STREAM_INIT 0x80034B34
#define STREAM_STEP 0x80034B64
#define CDREAD      0x80041AD8
#define CDREADSYNC  0x80041BE0
#define SWIRL_STEP  0x80013FF4
#define STREAM_SEEK 0x800345BC
#elif defined(FF_XRAM_INT)
#define READ_NEXT   0x80033DAC
#define UNPACK_NEXT 0x80015C80
#define STREAM_INIT 0x80034C74
#define STREAM_STEP 0x80034CA4
#define CDREAD      0x80041B60
#define CDREADSYNC  0x80041C68
#define SWIRL_STEP  0x80014080
#define STREAM_SEEK 0x80034714
#else
#define READ_NEXT   0x80033E38
#define UNPACK_NEXT 0x80015CA4
#define STREAM_INIT 0x80034D2C
#define STREAM_STEP 0x80034D5C
#define CDREAD      0x80041D28
#define CDREADSYNC  0x80041E30
#define SWIRL_STEP  0x800140A4
#define STREAM_SEEK 0x800347B4
#endif
/* the battle's (BATTLE.X, the same in every region but the first
 * Japanese release) */
#ifdef FF_XRAM_JP
#define BATTLE_LAST 0x800B877C
#else
#define BATTLE_LAST 0x800B7FDC
#endif
/* the words that were written over */
#define READ_FRAME   -0x20
#define UNPACK_FRAME -0x28

/* where the first version had its read: nothing comes back to it, and
 * it holds the stream's stub and room to keep xr_unpack where it was */
	.globl ff_xram_entry_stream
ff_xram_entry_stream:
	j	xr_stream
	nop
	.globl ff_xram_entry_dirread
ff_xram_entry_dirread:
	j	xr_dirread
	nop
	.globl ff_xram_entry_dirsync
ff_xram_entry_dirsync:
	j	xr_dirsync
	nop
	/* in place of the battle's last call before it waits for the
	 * swirl into it to end (0x800B3188, jal 0x800B7FDC) */
	.globl ff_xram_entry_bwait
ff_xram_entry_bwait:
	j	xr_bwait
	nop
	/* in place of the vertical blank's call of a step of the swirl
	 * (0x800115BC) */
	.globl ff_xram_entry_swirl
ff_xram_entry_swirl:
	j	xr_swirl
	nop
	.org	0x5C

	.globl xr_unpack
xr_unpack:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	ff_xram_serve
	sw	$a1, 24($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, 2f
	nop
	/* the unpack as ever, by the word that was written over and the
	 * one after it, then the module it wrote kept */
	lui	$t0, %hi(UNPACK_NEXT)
	addiu	$t0, $t0, %lo(UNPACK_NEXT)
	jalr	$t0
	addiu	$sp, $sp, UNPACK_FRAME
	lw	$a1, 24($sp)
	lw	$a0, 20($sp)
	jal	ff_xram_keep
	nop
	lw	$a0, 20($sp)
	nop
	/* the unpack gives back the file it was given */
2:	move	$v0, $a0
	lw	$ra, 16($sp)
	addiu	$sp, $sp, 32
	jr	$ra
	nop

xr_read:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	sw	$a2, 28($sp)
	sw	$a3, 12($sp)
	jal	ff_xram_read
	move	$a3, $a3
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	lw	$a2, 28($sp)
	lw	$a3, 12($sp)
	li	$t1, 2
	beq	$v0, $t1, 3f
	nop
	bnez	$v0, 1f
	nop
	/* the read as ever */
	lui	$t0, %hi(READ_NEXT)
	addiu	$t0, $t0, %lo(READ_NEXT)
	addiu	$sp, $sp, 32
	jr	$t0
	addiu	$sp, $sp, READ_FRAME
	/* kept: the read left undone, 0 as the read gives back */
1:	addiu	$sp, $sp, 32
	jr	$ra
	move	$v0, $zero
	/* with something to call when it is there: posted as ever, by the
	 * word written over and the rest of the read, then done at once */
3:	lui	$t0, %hi(READ_NEXT)
	addiu	$t0, $t0, %lo(READ_NEXT)
	jalr	$t0
	addiu	$sp, $sp, READ_FRAME
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	jal	ff_xram_done
	lw	$a2, 28($sp)
	lw	$ra, 16($sp)
	addiu	$sp, $sp, 32
	jr	$ra
	move	$v0, $zero

/* the unpacker set going as the game does, then each nine sectors of the
 * read the core brings handed to it here, until it wants no more */
xr_stream:
	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	sw	$s0, 20($sp)
	lui	$t0, %hi(STREAM_INIT)
	addiu	$t0, $t0, %lo(STREAM_INIT)
	jalr	$t0
	li	$s0, 1
6:	jal	ff_xram_chunk
	move	$a0, $s0
	beqz	$v0, 7f
	move	$s0, $zero
	lui	$t0, %hi(STREAM_STEP)
	addiu	$t0, $t0, %lo(STREAM_STEP)
	jalr	$t0
	nop
	jal	ff_xram_stepped
	move	$a0, $v0
	bnez	$v0, 6b
	nop
7:	lw	$ra, 16($sp)
	lw	$s0, 20($sp)
	addiu	$sp, $sp, 24
	jr	$ra
	nop

/* CdRead(sectors, dest, mode) with libcd's routine's stack in place: its
 * position is at 0x10 of that stack, 32 above ours. Where the core will
 * not bring the sectors, libcd's own CdRead, which returns where this
 * call would have */
xr_dirread:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	jal	ff_xram_dirread
	addiu	$a2, $sp, 48
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, 4f
	addiu	$sp, $sp, 32
	lui	$t0, %hi(CDREAD)
	addiu	$t0, $t0, %lo(CDREAD)
	jr	$t0
	li	$a2, 0x80
	/* CdRead's own answer for a read it started */
4:	jr	$ra
	li	$v0, 1

/* none to come after a read the core did; else libcd's own CdReadSync,
 * which returns where this call would have */
xr_dirsync:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	ff_xram_dirsync
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, 5f
	addiu	$sp, $sp, 32
	lui	$t0, %hi(CDREADSYNC)
	addiu	$t0, $t0, %lo(CDREADSYNC)
	jr	$t0
	nop
5:	jr	$ra
	move	$v0, $zero

/* the battle says it waits for the swirl (its files all in), and makes
 * the call it was going to, which returns where this one would have */
xr_bwait:
	lui	$t0, %hi(ff_xram + 52)
	li	$t1, 1
	sw	$t1, %lo(ff_xram + 52)($t0)
	lui	$t0, %hi(BATTLE_LAST)
	addiu	$t0, $t0, %lo(BATTLE_LAST)
	jr	$t0
	nop

/* the swirl's steps left out where they can be, then the step as ever,
 * which returns where this call would have */
xr_swirl:
	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	jal	ff_xram_swirl
	nop
	lw	$ra, 16($sp)
	lui	$t0, %hi(SWIRL_STEP)
	addiu	$t0, $t0, %lo(SWIRL_STEP)
	jr	$t0
	addiu	$sp, $sp, 24

/* The loader's step of a read that unpacks as it comes, before its first
 * sectors (state 0xB, in place of its handler STREAM_SEEK in the loader's
 * table): each nine sectors the core brings handed to the game's
 * unpacker, until it wants no more. The read has been posted and the
 * game has gone on to its next wait, as it does while the drive seeks:
 * what the game does with a buffer the read will write over is done
 * before the bytes come, as with the drive (ff_xram_seek: the step is
 * left for a later wait until the drive would be there). Where the core
 * will not
 * bring them, the handler as ever, from where the read stands. The
 * unpacker takes frames and comes back here, so this is the last code
 * of the file: whatever is added goes after it */
	.globl ff_xram_entry_step
ff_xram_entry_step:
	addiu	$sp, $sp, -24
	sw	$ra, 16($sp)
	sw	$s0, 20($sp)
	jal	ff_xram_seek
	li	$s0, 1
	beqz	$v0, 7f
	nop
8:	jal	ff_xram_chunk
	move	$a0, $s0
	beqz	$v0, 9f
	move	$s0, $zero
	lui	$t0, %hi(STREAM_STEP)
	addiu	$t0, $t0, %lo(STREAM_STEP)
	jalr	$t0
	nop
	jal	ff_xram_stepped
	move	$a0, $v0
	bnez	$v0, 8b
	nop
7:	lw	$ra, 16($sp)
	lw	$s0, 20($sp)
	jr	$ra
	addiu	$sp, $sp, 24
9:	lw	$ra, 16($sp)
	lw	$s0, 20($sp)
	addiu	$sp, $sp, 24
	lui	$t0, %hi(STREAM_SEEK)
	addiu	$t0, $t0, %lo(STREAM_SEEK)
	jr	$t0
	nop

/* In place of the call in the game's post of a read that unpacks as it
 * comes (0x80033EB8), which a core before ff_xram_entry_step pointed at
 * xr_stream: the game's own call, so that a state from such a core has
 * its read posted as the game posts it */
	.globl ff_xram_entry_post
ff_xram_entry_post:
	lui	$t0, %hi(STREAM_INIT)
	addiu	$t0, $t0, %lo(STREAM_INIT)
	jr	$t0
	nop
