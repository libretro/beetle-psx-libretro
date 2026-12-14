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
 * Built by generate.py for each version (BR_FASTIO_BACK is the routine's
 * third word), kept in patch memory. */
	.set noreorder
	.set noat

#define BR_FASTIO_PORT 0x2078	/* of 0x1F800000 */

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
	/* the drive's own way: the two words written over, and on */
9:	addiu	$sp, $sp, -40
	j	BR_FASTIO_BACK
	sw	$s0, 24($sp)
