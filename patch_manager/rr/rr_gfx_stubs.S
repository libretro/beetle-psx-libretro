/* Entry points the game's code is pointed at, eight bytes each in the
 * order the core's table of writes has them (gen_gfx.py checks it) */
	.set noreorder
	.set noat
	.section .text.entry,"ax",@progbits

	.globl rr_gfx_entry_cells
rr_gfx_entry_cells:
	j	rr_gfx_cells
	nop
/* the far colour's call: where it returns to says which passes it follows */
	.globl rr_gfx_entry_more
rr_gfx_entry_more:
	j	rr_gfx_more
	move	$a3, $ra
