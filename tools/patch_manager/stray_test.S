/* The Patch Manager test's BIOS program for a load of the game's own in the
 * patch memory window (see stray_program in patch_manager_test.c, which
 * holds it assembled):
 *   mipsel-linux-gnu-as -mips1 -EL stray_test.S -o s.o
 *   mipsel-linux-gnu-ld -EL -Ttext=0xbfc00000 s.o -o s.elf
 *   mipsel-linux-gnu-objcopy -O binary -j .text s.elf s.bin
 *
 * As FF7's kernel does, it loads a byte at 0x00807568, between two reads
 * of root counter 2 on the system clock. Words in RAM it leaves:
 *   0x400 the counter's clocks over the load
 *   0x404 the byte
 *   0x408 1 once done */
	.set noreorder
	.set noat
	.text
start:
	lui	$s3, 0x1f80
	lui	$s2, 0x8000
	lui	$s1, 0x0080
/* counter 2: free running on the system clock */
	sw	$zero, 0x1124($s3)
	lw	$t0, 0x1120($s3)
	nop
	lbu	$t1, 0x7568($s1)
	nop
	lw	$t2, 0x1120($s3)
	nop
	subu	$t2, $t2, $t0
	andi	$t2, $t2, 0xffff
	sw	$t2, 0x400($s2)
	sw	$t1, 0x404($s2)
	ori	$t3, $zero, 1
	sw	$t3, 0x408($s2)
done:	b	done
	nop
