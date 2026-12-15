/* Ridge Racer Turbo Mode Bonus Disc (USA), SLUS-90049: RR60/RIDGE.EXE,
 * Namco's Turbo Mode: the addresses its Fast I/O uses (rr_fio.c,
 * rr_fio_sites.S). Plain numbers: the C code and the assembly both
 * include it (build.sh) */
#ifndef RR_RR_SLUS90049_RR60_H
#define RR_RR_SLUS90049_RR60_H

/* libcd's CdRead and CdReadSync */
#define RRA_CDREAD           0x80057ef0
#define RRA_CDREADSYNC       0x8005808c

/* Its game played while it loads keeps its own length (a loop of 901
 * ticks after the start-up's loads, 0x80040B10), which the drive's loads
 * fit in: nothing of Fast I/O's to answer there */
#define RRA_GAL              0x00000000

/* Patch memory: after RR30's Fast I/O, which is never in memory with it */
#define RRA_FIO_BASE         0x80848000

/* Each call of CdRead Fast I/O takes (rr_fio_sites.S), with where the
 * call finds the CdlFILE (or the CdlLOC) it gave CdControl(CdlSetloc):
 * an offset on its stack, or a register. In the order of the core's
 * writes: the start-up's first load (0x8003FF14), its five loads made a
 * step a frame with the game played while it loads, the two of
 * 0x8004073C, the loaders 0x80040920 and 0x80040A64, and libcd's read of
 * a directory sector (0x800576FC, which CdSearchFile reads with) */
#ifdef __ASSEMBLER__
#define RRA_FIO_SITES \
	SITE_SP 64 ; \
	SITE_SP 16 ; \
	SITE_SP 40 ; \
	SITE_SP 88 ; \
	SITE_SP 112 ; \
	SITE_SP 136 ; \
	SITE_REG $s0 ; \
	SITE_REG $s0 ; \
	SITE_REG $s2 ; \
	SITE_REG $s0 ; \
	SITE_SP 16
#endif

#endif
