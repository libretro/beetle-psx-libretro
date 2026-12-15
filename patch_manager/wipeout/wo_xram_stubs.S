/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them (gen_xram.py checks).
 *
 * hit_*: in place of the call of the position of a read's first sector
 * (0x80046e40, a0 the sector, a1 where the position goes). With the read
 * in the cache it is copied and the game goes on after its wait for the
 * read; else the position as ever, and the game seeks and reads.
 *
 * fill_*: in place of a wait for the read (0x80071d48): the wait as
 * ever, and where it sees the read finished (0) the sectors read go into
 * the cache.
 *
 * expand: in place of the call of the game's LZSS (0x80046b9c, a0 the
 * stream, a1 where it goes): wo_xram_expand, with the window where the
 * game's routine keeps it, the 8 KiB below the caller's stack. */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl wo_xram_entry_hit_file
wo_xram_entry_hit_file:
	j	hit_file
	nop
	.globl wo_xram_entry_hit_dir
wo_xram_entry_hit_dir:
	j	hit_dir
	nop
	.globl wo_xram_entry_hit_dir_next
wo_xram_entry_hit_dir_next:
	j	hit_dir_next
	nop
	.globl wo_xram_entry_fill_file
wo_xram_entry_fill_file:
	j	fill_file
	nop
	.globl wo_xram_entry_fill_dir
wo_xram_entry_fill_dir:
	j	fill_dir
	nop
	.globl wo_xram_entry_expand
wo_xram_entry_expand:
	j	expand
	nop
	/* in place of the start-up's two positions */
	.globl wo_xram_entry_hit_pvd
wo_xram_entry_hit_pvd:
	j	hit_pvd
	nop
	.globl wo_xram_entry_hit_ptab
wo_xram_entry_hit_ptab:
	j	hit_ptab
	nop
	/* in place of the drawing of "LOADING" */
	.globl wo_xram_entry_text
wo_xram_entry_text:
	j	text
	nop
	/* in place of the putting up of the screen before a race */
	.globl wo_xram_entry_venue
wo_xram_entry_venue:
	j	venue
	nop
	.globl wo_xram_entry_venue_file
wo_xram_entry_venue_file:
	j	venue_file
	nop

	.text

/* the position as ever */
#define CDINTTOPOS 0x80046e40
#define CDREADSYNC 0x80071d48
/* the directory reads' buffer and size */
#define DIRBUF     0x800e53e8
#define DIRSECTORS 4
/* the open files: 16 bytes each, the next sector at 12 */
#define FD_NEXT    0x800bdf78

/* A hit: what the read wants is copied (wo_xram_get, a0 the sector, a1
 * the count, a2 the buffer, 1 on a hit) and the game goes on after its
 * wait for the read; a miss: the position as ever, a0 and a1 as given */
/* iso_read: s2 sectors into s3; after its wait, where the file's next
 * sector goes on by the count */
hit_file:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	move	$a1, $s2
	jal	wo_xram_get
	move	$a2, $s3
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	beqz	$v0, 1f
	nop
	lui	$ra, %hi(0x80047ce8)
	addiu	$ra, $ra, %lo(0x80047ce8)
	jr	$ra
	addiu	$sp, $sp, 32
1:	lw	$ra, 16($sp)
	j	CDINTTOPOS
	addiu	$sp, $sp, 32
/* the directory search's first read: four sectors into the directory's
 * buffer; after the wait, where the directory is looked at */
hit_dir:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	li	$a1, DIRSECTORS
	lui	$a2, %hi(DIRBUF)
	jal	wo_xram_get
	addiu	$a2, $a2, %lo(DIRBUF)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	beqz	$v0, 1f
	nop
	lui	$ra, %hi(0x80047594)
	addiu	$ra, $ra, %lo(0x80047594)
	jr	$ra
	addiu	$sp, $sp, 32
1:	lw	$ra, 16($sp)
	j	CDINTTOPOS
	addiu	$sp, $sp, 32
/* and its next read */
hit_dir_next:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	li	$a1, DIRSECTORS
	lui	$a2, %hi(DIRBUF)
	jal	wo_xram_get
	addiu	$a2, $a2, %lo(DIRBUF)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	beqz	$v0, 1f
	nop
	lui	$ra, %hi(0x8004771c)
	addiu	$ra, $ra, %lo(0x8004771c)
	jr	$ra
	addiu	$sp, $sp, 32
1:	lw	$ra, 16($sp)
	j	CDINTTOPOS
	addiu	$sp, $sp, 32

/* The wait as ever, a0 and a1 as given; where it sees the read finished
 * (0) the read into the cache (wo_xram_put: a0 the sector, a1 the count,
 * a2 the buffer) */
/* iso_read: the file's next sector (its descriptor less one in s1, as
 * the game keeps it here), s2 sectors in s3 */
fill_file:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	jal	CDREADSYNC
	nop
	bnez	$v0, 2f
	sw	$v0, 20($sp)
	sll	$a0, $s1, 4
	lui	$at, %hi(FD_NEXT)
	addu	$at, $at, $a0
	lw	$a0, %lo(FD_NEXT)($at)
	move	$a1, $s2
	jal	wo_xram_put
	move	$a2, $s3
2:	lw	$ra, 16($sp)
	lw	$v0, 20($sp)
	jr	$ra
	addiu	$sp, $sp, 32
/* the directory reads: four sectors at s0 */
fill_dir:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	jal	CDREADSYNC
	nop
	bnez	$v0, 2f
	sw	$v0, 20($sp)
	move	$a0, $s0
	li	$a1, DIRSECTORS
	lui	$a2, %hi(DIRBUF)
	jal	wo_xram_put
	addiu	$a2, $a2, %lo(DIRBUF)
2:	lw	$ra, 16($sp)
	lw	$v0, 20($sp)
	jr	$ra
	addiu	$sp, $sp, 32
/* the window at sp - 0x2000 as the game's; this frame below it */
expand:
	addiu	$sp, $sp, -0x2018
	sw	$ra, 16($sp)
	jal	wo_xram_expand
	addiu	$a2, $sp, 0x18
	lw	$ra, 16($sp)
	nop
	jr	$ra
	addiu	$sp, $sp, 0x2018

/* ---- the CD start-up (0x80046f14) and the "LOADING" before it */
#define DRAWTEXT   0x800375fc
/* where the start-up keeps the path table it reads */
#define PTABBUF    0x8007e67c

/* the volume descriptor: one sector to 16 of the start-up's stack;
 * after its wait, where the descriptor is looked at */
hit_pvd:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	li	$a1, 1
	jal	wo_xram_get
	addiu	$a2, $sp, 48
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	beqz	$v0, 1f
	nop
	lui	$ra, %hi(0x80047084)
	addiu	$ra, $ra, %lo(0x80047084)
	jr	$ra
	addiu	$sp, $sp, 32
1:	lw	$ra, 16($sp)
	j	CDINTTOPOS
	addiu	$sp, $sp, 32
/* the path table: s1 bytes of whole sectors to where the start-up keeps
 * it; after its wait */
hit_ptab:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	srl	$a1, $s1, 11
	lui	$a2, %hi(PTABBUF)
	lw	$a2, %lo(PTABBUF)($a2)
	jal	wo_xram_get
	nop
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	beqz	$v0, 1f
	nop
	lui	$ra, %hi(0x80047174)
	addiu	$ra, $ra, %lo(0x80047174)
	jr	$ra
	addiu	$sp, $sp, 32
1:	lw	$ra, 16($sp)
	j	CDINTTOPOS
	addiu	$sp, $sp, 32
/* "LOADING": not drawn while the core reads the image, else the game's
 * own drawing of it, a0 to a2 as given */
text:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	sw	$a1, 24($sp)
	jal	wo_xram_quiet
	sw	$a2, 28($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	lw	$a2, 28($sp)
	bnez	$v0, 9f
	addiu	$sp, $sp, 32
	j	DRAWTEXT
	nop
9:	jr	$ra
	nop

/* The screen before a race (0x8005c1e0, a0 its picture's name), which
 * the game puts up for something to look at while the drive loads the
 * track: not put up while the core reads the image, else as ever */
#define VENUE      0x8005c1e0
venue:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	wo_xram_quiet
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, 9f
	addiu	$sp, $sp, 32
	j	VENUE
	nop
9:	jr	$ra
	nop
/* and the call before it (0x8004c318, a0 the picture's name, a1 1) */
#define VENUEFILE  0x8004c318
venue_file:
	addiu	$sp, $sp, -32
	sw	$ra, 16($sp)
	sw	$a0, 20($sp)
	jal	wo_xram_quiet
	sw	$a1, 24($sp)
	lw	$ra, 16($sp)
	lw	$a0, 20($sp)
	lw	$a1, 24($sp)
	bnez	$v0, 9f
	addiu	$sp, $sp, 32
	j	VENUEFILE
	nop
9:	jr	$ra
	nop
