/* Burning Road, every version: Fast I/O.
 *
 * Everything the game loads after its start comes through one routine,
 * br_read_sectors(place, to, sectors) at BR_FASTIO_READ: it sets the
 * drive's mode, starts a read at the place (a CdlLOC: minute, second and
 * sector in BCD), takes each sector as the drive has it ready and pauses
 * the drive, and answers 1, or 0 where a sector did not come, for its
 * callers to ask again. Nothing is called back and nothing else runs
 * meanwhile: the game waits in it.
 *
 * Its first two words become a jump here and a nop. Where the core
 * would bring the sectors itself (PATCH_MANAGER_READ_PORT reads 1: the
 * disc is an image and this option is on) the four words of the request
 * are filled in and their address written to the port: the sectors are
 * in the game's memory when that write ends, and the routine's answer is
 * 1. Where it would not, or did not, the two words written over are made
 * here and the routine goes on as ever from its third.
 *
 * The drive is left as it was: the game sets the mode itself before each
 * thing it asks of the drive, here and for its music.
 *
 * br_fastio_stream, below, brings what is read in whole sectors past the
 * game's buffer.
 *
 * Built by generate.py for each version (BR_FASTIO_BACK is the routine's
 * third word), kept in patch memory. */
	.set noreorder
	.set noat

#define BR_FASTIO_PORT 0x2078	/* of 0x1F800000 */
#define BR_FASTIO_SPU_PORT 0x207c	/* PATCH_MANAGER_SPU_PORT */
#define BR_FASTIO_FREE_PORT 0x2068	/* PATCH_MANAGER_FREE_PORT */

/* $t1 from the BCD byte at offset($a0): tens times ten and units */
#define BR_FASTIO_BCD(offset) \
	lbu	$t1, offset($a0); \
	nop; \
	srl	$t2, $t1, 4; \
	andi	$t1, $t1, 15; \
	sll	$t3, $t2, 3; \
	addu	$t3, $t3, $t2; \
	addu	$t3, $t3, $t2; \
	addu	$t1, $t1, $t3

	.text
	.globl	br_fastio_read
br_fastio_read:
	lui	$t0, 0x1f80
	lw	$t4, BR_FASTIO_PORT($t0)
	blez	$a2, 9f			/* no sectors: the drive's own way */
	nop
	beqz	$t4, 9f
	nop
	/* the sector from the start of the disc: minutes to seconds to
	 * sectors, less the two seconds before the first */
	BR_FASTIO_BCD(0)
	sll	$t4, $t1, 6		/* minutes * 60 */
	sll	$t5, $t1, 2
	subu	$t4, $t4, $t5
	BR_FASTIO_BCD(1)
	addu	$t4, $t4, $t1		/* seconds */
	sll	$t5, $t4, 6		/* * 75 = * 64 + * 8 + * 2 + * 1 */
	sll	$t6, $t4, 3
	addu	$t5, $t5, $t6
	sll	$t6, $t4, 1
	addu	$t5, $t5, $t6
	addu	$t4, $t5, $t4
	BR_FASTIO_BCD(2)
	addu	$t4, $t4, $t1
	addiu	$t4, $t4, -150
	lui	$t5, %hi(BR_FASTIO_REQUEST)
	addiu	$t5, $t5, %lo(BR_FASTIO_REQUEST)
	sw	$t4, 0($t5)		/* the first sector */
	sll	$t6, $a2, 11
	sw	$t6, 4($t5)		/* the bytes */
	sw	$a1, 8($t5)		/* where they go */
	sw	$zero, 12($t5)		/* the answer */
	sw	$t5, BR_FASTIO_PORT($t0)
	lw	$v0, 12($t5)
	nop
	beqz	$v0, 9f
	nop
	jr	$ra
	li	$v0, 1
	/* the drive's own way: out of br_fastio_track's free section first
	 * (the drive's read waits for interrupts, which a section takes only
	 * at its close), the two words written over, and on */
9:	lui	$t2, %hi(BR_FASTIO_FREE_ON)
	lw	$t1, %lo(BR_FASTIO_FREE_ON)($t2)
	nop
	beqz	$t1, 7f
	nop
	sw	$zero, %lo(BR_FASTIO_FREE_ON)($t2)
	sw	$zero, BR_FASTIO_FREE_PORT($t0)
7:	addiu	$sp, $sp, -40
	j	BR_FASTIO_BACK
	sw	$s0, 24($sp)

/* The game reads FILE.DAT as one stream through a 64 KiB buffer of its
 * own: stream_read(to, bytes) fills the buffer 32 sectors at a time
 * with br_read_sectors and copies out of it, a byte at a time. Where
 * the buffer is used up the stream stands at a whole sector
 * (BR_FASTIO_LBA), and that is where the routine begins a fill: its two
 * words there (BR_FASTIO_STREAM_W0 and _W1, loading the buffer's size)
 * become a jump here and a nop.
 *
 * With $s2 the bytes still wanted and $s3 where they go, the whole
 * sectors among them are brought straight to where they go, past the
 * buffer and its copy, and the routine's own counts moved on as its
 * copy moves them: the sector the stream stands at, the bytes left of
 * the file (BR_FASTIO_LEFT) and the stream's place (BR_FASTIO_PLACE).
 * The buffer is left used up, so the routine's loop (BR_FASTIO_STREAM_ON,
 * its bnez $s2 with addu $s3, $s3, $s0 after it) fills it for what is
 * left over, less than a sector. Where there is no whole sector to
 * bring, where they go is not a whole word's address (the port takes
 * none), or the core would not or did not, the two words are made here
 * and the fill goes on as ever. */
	.globl	br_fastio_stream
br_fastio_stream:
	srl	$t1, $s2, 11		/* whole sectors wanted */
	beqz	$t1, 8f
	andi	$t2, $s3, 3
	bnez	$t2, 8f
	lui	$t0, 0x1f80
	lw	$t4, BR_FASTIO_PORT($t0)
	lui	$t5, %hi(BR_FASTIO_REQUEST)
	beqz	$t4, 8f
	addiu	$t5, $t5, %lo(BR_FASTIO_REQUEST)
	lui	$t6, %hi(BR_FASTIO_LBA)
	lw	$t7, %lo(BR_FASTIO_LBA)($t6)
	sll	$t2, $t1, 11		/* their bytes */
	sw	$t7, 0($t5)
	sw	$t2, 4($t5)
	sw	$s3, 8($t5)
	sw	$zero, 12($t5)
	sw	$t5, BR_FASTIO_PORT($t0)
	lw	$v0, 12($t5)
	nop
	beqz	$v0, 8f
	addu	$t7, $t7, $t1
	sw	$t7, %lo(BR_FASTIO_LBA)($t6)
	lui	$t6, %hi(BR_FASTIO_LEFT)
	lw	$t7, %lo(BR_FASTIO_LEFT)($t6)
	lui	$t4, %hi(BR_FASTIO_PLACE)
	lw	$t3, %lo(BR_FASTIO_PLACE)($t4)
	subu	$t7, $t7, $t2
	sw	$t7, %lo(BR_FASTIO_LEFT)($t6)
	addu	$t3, $t3, $t2
	sw	$t3, %lo(BR_FASTIO_PLACE)($t4)
	subu	$s2, $s2, $t2
	addu	$s3, $s3, $t2
	j	BR_FASTIO_STREAM_ON
	move	$s0, $zero
	/* the fill's own way: the two words written over, and on */
8:	.word	BR_FASTIO_STREAM_W0
	j	BR_FASTIO_STREAM_BACK
	.word	BR_FASTIO_STREAM_W1

/* What still comes through the buffer (less than a sector at a file's
 * end, and what is read a little at a time) the game copies out with
 * copy(from, to, bytes), a byte at a time; a second caller copies a
 * block it has just made room for. Its first two words become a jump
 * here and a nop: the same bytes go, upwards as before, sixteen at a
 * time and then four at a time where both ends are whole words'
 * addresses, and the rest a byte at a time. */
	.globl	br_fastio_copy
br_fastio_copy:
	beqz	$a2, 4f
	or	$t0, $a0, $a1
	andi	$t0, $t0, 3
	bnez	$t0, 3f
	srl	$t1, $a2, 4		/* sixteens */
	beqz	$t1, 2f
	andi	$t0, $a2, 15
1:	lw	$t2, 0($a0)
	lw	$t3, 4($a0)
	lw	$t4, 8($a0)
	lw	$t5, 12($a0)
	addiu	$a0, $a0, 16
	addiu	$t1, $t1, -1
	sw	$t2, 0($a1)
	sw	$t3, 4($a1)
	sw	$t4, 8($a1)
	sw	$t5, 12($a1)
	bnez	$t1, 1b
	addiu	$a1, $a1, 16
	move	$a2, $t0
2:	srl	$t1, $a2, 2		/* fours */
	beqz	$t1, 3f
	andi	$a2, $a2, 3
5:	lw	$t2, 0($a0)
	addiu	$a0, $a0, 4
	addiu	$t1, $t1, -1
	sw	$t2, 0($a1)
	bnez	$t1, 5b
	addiu	$a1, $a1, 4
3:	beqz	$a2, 4f
	nop
6:	lbu	$t2, 0($a0)
	addiu	$a0, $a0, 1
	addiu	$a2, $a2, -1
	sb	$t2, 0($a1)
	bnez	$a2, 6b
	addiu	$a1, $a1, 1
4:	jr	$ra
	nop

/* Before a load the game brings its loading screen up out of black:
 * 0xfe of darkness, less 16 at each vertical blank, a picture drawn and
 * waited for each time. The instruction that sets the 0xfe (ori $v0,
 * $zero, 0xfe, the routine's $ra saved before it) becomes a call here:
 * where the core brings the sectors itself the load is over before the
 * picture would be up, and the darkness begins at 1, which is one
 * picture and no wait; where it does not (a real disc), at 0xfe as
 * ever. The lui $at after the call runs before this does: $at is kept. */
	.globl	br_fastio_fade
br_fastio_fade:
	lui	$t0, 0x1f80
	lw	$t0, BR_FASTIO_PORT($t0)
	li	$v0, 0xfe
	beqz	$t0, 1f
	nop
	li	$v0, 1
1:	jr	$ra
	nop

/* The game stops its music with a CdlPause through CdControlB
 * (BR_FASTIO_CD_CONTROL_B), which waits for the drive's second answer,
 * the one that says the drive has stopped: before a race's load, 20 of
 * the core's frames at 120 a second, nothing done meanwhile. Its call
 * in the one routine that pauses the music becomes a call here: where
 * the core brings the sectors itself (no read for the load goes to the
 * drive), the pause goes through CdControl (BR_FASTIO_CD_CONTROL), which
 * waits for the first answer only; where it does not (a real disc),
 * through CdControlB as ever. The next command the game sends waits
 * for the pause to end first: CdControl and CdControlB both begin with
 * libcd's wait for the command before. Same arguments, same answer. */
	.globl	br_fastio_pause
br_fastio_pause:
	lui	$t0, 0x1f80
	lw	$t0, BR_FASTIO_PORT($t0)
	nop
	beqz	$t0, 1f
	nop
	j	BR_FASTIO_CD_CONTROL
	nop
1:	j	BR_FASTIO_CD_CONTROL_B
	nop

/* A race's sounds go to the SPU bank by bank (USA 0x8002dfac): each read
 * from the disc (through br_fastio_read), its sounds put in the SPU's
 * RAM one by one through libspu's SpuWrite (BR_FASTIO_SPU_WRITE), by DMA
 * at 47 of the processor's cycles a word, and a wait for the transfer to
 * end after each: 30 of the core's frames at 120 a second for a race.
 * The call of SpuWrite becomes a call here, with SpuWrite's arguments
 * (where the sound is, its bytes). Where the core brings the sectors
 * itself, the same bytes go to the same place in the SPU's RAM through
 * PATCH_MANAGER_SPU_PORT: from the transfer address libspu keeps
 * (BR_FASTIO_SPU_ADDR, set by the SpuSetTransferStartAddr before) and,
 * by libspu's transfer mode (BR_FASTIO_SPU_MODE, 0 for DMA), the word
 * the sound starts in and whole blocks of 64 bytes as the DMA takes
 * them, or the bytes asked for through the data port. Then SpuWrite's
 * answer (the bytes, at most 0x7f000 as it makes them) and back past
 * the wait for the transfer (BR_FASTIO_SPU_ON). Where it does not (a
 * real disc), or the core refuses, SpuWrite as ever. */
	.globl	br_fastio_spu
br_fastio_spu:
	lui	$t0, 0x1f80
	lw	$t1, BR_FASTIO_PORT($t0)
	nop
	beqz	$t1, 9f
	nop
	lui	$t2, 0x7
	ori	$t2, $t2, 0xf000
	sltu	$t3, $t2, $a1
	beqz	$t3, 1f
	nop
	move	$a1, $t2
1:	move	$t4, $a0
	move	$t5, $a1
	lui	$t3, %hi(BR_FASTIO_SPU_MODE)
	lw	$t3, %lo(BR_FASTIO_SPU_MODE)($t3)
	nop
	bnez	$t3, 2f
	nop
	li	$t6, -4
	and	$t4, $t4, $t6
	addiu	$t5, $t5, 63
	li	$t6, -64
	and	$t5, $t5, $t6
2:	lui	$t6, %hi(BR_FASTIO_SPU_REQUEST)
	addiu	$t6, $t6, %lo(BR_FASTIO_SPU_REQUEST)
	lui	$t7, %hi(BR_FASTIO_SPU_ADDR)
	lhu	$t7, %lo(BR_FASTIO_SPU_ADDR)($t7)
	sw	$t4, 4($t6)
	sw	$t7, 0($t6)
	sw	$t5, 8($t6)
	sw	$zero, 12($t6)
	sw	$t6, BR_FASTIO_SPU_PORT($t0)
	lw	$t7, 12($t6)
	nop
	beqz	$t7, 9f
	nop
	move	$v0, $a1
	lui	$ra, %hi(BR_FASTIO_SPU_ON)
	addiu	$ra, $ra, %lo(BR_FASTIO_SPU_ON)
	jr	$ra
	nop
9:	j	BR_FASTIO_SPU_WRITE
	nop

/* Each 4-bit texture page of a race the game reads (32 KiB) and then
 * undoes its scrambling, every word xor 0x12345678, in a loop of its
 * own (BR_FASTIO_XOR, 8192 turns of eight instructions: a fifth of what
 * was left of the load). Its call becomes a call here: where the core
 * brings the sectors itself the same loop runs in the patch's code,
 * which takes none of the console's time, and leaves what the game's
 * leaves ($v0 0, $v1 8192, $a1 the key, $a0 past the page); where it
 * does not, the game's loop as ever. */
	.globl	br_fastio_xor
br_fastio_xor:
	lui	$t0, 0x1f80
	lw	$t1, BR_FASTIO_PORT($t0)
	nop
	beqz	$t1, 9f
	lui	$a1, 0x1234
	ori	$a1, $a1, 0x5678
	li	$t1, 8192
1:	lw	$v0, 0($a0)
	addiu	$t1, $t1, -1
	xor	$v0, $v0, $a1
	sw	$v0, 0($a0)
	bnez	$t1, 1b
	addiu	$a0, $a0, 4
	li	$v1, 8192
	jr	$ra
	move	$v0, $zero
9:	j	BR_FASTIO_XOR
	nop

/* A race's track is set up from FILE.DAT by one routine
 * (BR_FASTIO_TRACK): it reads its parts through the stream and works
 * out what the race needs from them with the GTE, a sixth of what was
 * left of the load, nothing drawn, nothing sent to the SPU and nothing
 * waited for while the core brings the sectors. Its three calls (one a
 * course) become calls here: where the core brings the sectors itself
 * it runs in a free section (PATCH_MANAGER_FREE_PORT), the console's
 * clock standing still, and its answer is passed back; where it does
 * not, as ever. Should a read in it go to the drive after all (the core
 * refusing it), br_fastio_read closes the section before it does
 * (BR_FASTIO_FREE_ON says it is open). */
	.globl	br_fastio_track
br_fastio_track:
	lui	$t0, 0x1f80
	lw	$t1, BR_FASTIO_PORT($t0)
	nop
	beqz	$t1, 9f
	nop
	addiu	$sp, $sp, -8
	sw	$ra, 0($sp)
	lui	$t2, %hi(BR_FASTIO_FREE_ON)
	li	$t1, 1
	sw	$t1, %lo(BR_FASTIO_FREE_ON)($t2)
	jal	BR_FASTIO_TRACK
	sw	$t1, BR_FASTIO_FREE_PORT($t0)
	lui	$t0, 0x1f80
	lui	$t2, %hi(BR_FASTIO_FREE_ON)
	lw	$t1, %lo(BR_FASTIO_FREE_ON)($t2)
	nop
	beqz	$t1, 1f
	nop
	sw	$zero, %lo(BR_FASTIO_FREE_ON)($t2)
	sw	$zero, BR_FASTIO_FREE_PORT($t0)
1:	lw	$ra, 0($sp)
	nop				/* the load's delay */
	jr	$ra
	addiu	$sp, $sp, 8
9:	j	BR_FASTIO_TRACK
	nop
