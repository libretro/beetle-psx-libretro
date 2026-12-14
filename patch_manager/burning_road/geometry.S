/* Burning Road, every version: Geometry Correction's whole faces.
 *
 * The track's routines draw a near face whole when its box on screen is
 * under 48 pixels both ways, and hand it to a divider otherwise: the
 * pieces hide the warp of a texture drawn without perspective. Where the
 * core draws textures in perspective (the param word's
 * PATCH_MANAGER_PARAM_PERSPECTIVE, which the core keeps up to date)
 * there is no warp to hide, and a face is drawn whole unless it has to
 * be split to be drawn at all:
 *
 * - its box is wider than 1023 or taller than 511, the most the GPU
 *   draws;
 * - its rightmost X is the GTE's limit, 1023: the corner is further out
 *   than its screen position says (the other three limits cannot be met
 *   by a face that got here: the routine has left out one wholly off
 *   the screen, and the box's size is under the GPU's);
 * - a corner is nearer than the GTE can project (its SZ is not over
 *   H / 2): the divider leaves out the pieces behind the camera.
 *
 * Without perspective the game's own test is made.
 *
 * The first of a routine's two tests (slti v0, v0, 48 with |width| in
 * $v0, then beqz to the split) becomes jal here and a nop. This returns
 * to the second test's beqz $v0 with $v0 the answer: not zero for
 * whole. $t0/$a3 are the box's least and most X, $a2/$v1 its least and
 * most Y; SZ1..3 are a triangle's corners and SZ0..3 a quad's (RTPT, and
 * RTPS for a fourth). $at is free between the game's instructions and
 * $ra between its calls. Built by generate.py, kept in patch memory. */
	.set noreorder
	.set noat

#define BR_GEOMETRY_NEAR(reg) \
	mfc2	$at, reg; \
	nop; \
	sltu	$at, $v0, $at

#define BR_GEOMETRY_WHOLE(name, QUAD) \
	.globl name; \
name: \
	lui	$at, %hi(BR_GEOMETRY_PARAM); \
	lw	$at, %lo(BR_GEOMETRY_PARAM)($at); \
	addiu	$ra, $ra, 0x14;		/* the second test's beqz */ \
	sll	$at, $at, 1;		/* bit 30 */ \
	bltz	$at, 2f; \
	slti	$at, $v0, 48; \
	/* the game's own two tests */ \
	beqz	$at, 9f; \
	subu	$v0, $a2, $v1; \
	bgez	$v0, 1f; \
	nop; \
	negu	$v0, $v0; \
1:	jr	$ra; \
	slti	$v0, $v0, 48; \
	/* in perspective */ \
2:	slti	$at, $v0, 1024; \
	beqz	$at, 9f; \
	subu	$v0, $a2, $v1; \
	bgez	$v0, 3f; \
	slti	$at, $a3, 1023; \
	negu	$v0, $v0; \
3:	beqz	$at, 9f; \
	slti	$v0, $v0, 512; \
	beqz	$v0, 9f; \
	cfc2	$v0, $26;		/* H */ \
	mfc2	$at, $17; \
	srl	$v0, $v0, 1; \
	sltu	$at, $v0, $at; \
	beqz	$at, 9f; \
	BR_GEOMETRY_NEAR($18); \
	beqz	$at, 9f; \
	BR_GEOMETRY_NEAR($19); \
	QUAD \
	jr	$ra; \
	move	$v0, $at; \
9:	jr	$ra; \
	move	$v0, $zero

#define BR_GEOMETRY_FOURTH \
	beqz	$at, 9f; \
	BR_GEOMETRY_NEAR($16);

	.text
BR_GEOMETRY_WHOLE(br_geometry_whole_triangle, )
BR_GEOMETRY_WHOLE(br_geometry_whole_quad, BR_GEOMETRY_FOURTH)
