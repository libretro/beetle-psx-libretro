/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/* TODO:
	Note to self: Emulating the SPU at more timing accuracy than sample, and emulating the whole SPU RAM write port FIFO thing and hypothetical periodic FIFO commit to
	SPU RAM(maybe every 32 CPU cycles, with exceptions?) will likely necessitate a much more timing-accurate CPU core, and emulation of the SPU delay register(or at least the
	effects of the standard value written to it), to avoid game glitches.  Probably more trouble than it's worth....

	SPU IRQ emulation isn't totally correct, behavior is kind of complex; run more tests on PS1.

	Test reverb upsampler on the real thing.

	[DONE] Reverb now processes in the pattern of L,R,L,R,L,R: Left on odd 44100Hz cycles, Right on the following even cycle (one cycle later, so its
   downsample window includes the most recent input sample), per no$psx ("spends one 44100h cycle on left calculations, and the next 44100h cycle on
   right calculations"). Both channels of a 22050Hz step share ReverbCur, which advances once per step after the Right calculation.

	Reverb saturation: psx-spx documents clamping only on values written to the reverb buffer plus the *8000h
   multiply scaling, both of which this code already does. jsgroth's CoffeePSX (crates/ps1-core/src/spu/reverb.rs)
   additionally clamps several intermediates to signed 16bit (the input sum, the reflection inner term before the
   *vIIR multiply, the 4-tap comb-bank sum, each all-pass write, the final output), but those extra clamps are
   CoffeePSX's own inference and are NOT documented. The hardware-validated MiSTer FPGA core (Robert Peip,
   rtl/spu.vhd) instead matches THIS code's decomposition (IIR_INPUT/IIR_A-B + IIASM, with an unclamped int32 ACC
   folded into MDA/MDB/IVB) across all three overflow discriminators. A rewrite to the CoffeePSX/psx-spx formula
   was tried and reverted as a likely regression -- do NOT re-attempt it without a real-hardware capture; the
   audible difference is confined to overflow/loud-tail cases.

	See if sample flag & 0x8 does anything weird, like suppressing the program-readable block end flag setting.

	Determine the actual purpose of global register 0x2C(is it REALLY an address multiplier?  And if so, does it affect the reverb offsets too?)

	For ADSR and volume sweep, should the divider be reset to 0 on &0x8000 == true, or should the upper bit be cleared?

	[RESOLVED] Shift applies to the 4-bit nibble only, not to all stages: the nibble is expanded to 16bit (<<12)
   and right-shifted by the block 'shift', then the IIR filter prediction is added (fixed /64) and the sum clamped
   to 16bit -- the accumulated/filtered value is never shifted. Matches psx-spx (which defers SPU ADPCM shift/filter
   to CD-XA: "expanded to 16bit by left-shifting by 12, then right-shifted by 'shift'"), jsgroth's CoffeePSX, and the
   MiSTer FPGA core (rtl/spu.vhd); SPU_RunDecoder() already does this. One illegal-input corner (shift>12) differs
   from psx-spx -- see the note at that branch in SPU_RunDecoder().

	On the real thing, there's some kind of weirdness with ADSR when you voice on when attack_rate(raw) = 0x7F; the envelope level register is repeatedly
	reset to 0, which you can see by manual writes to the envelope level register.  Normally in the attack phase when attack_rate = 0x7F, enveloping is 		effectively stuck/paused such that the value you write is sticky and won't be replaced or reset.  Note that after you voice on, you can write a new 		attack_rate < 0x7F, and enveloping will work "normally" again shortly afterwards.  You can even write an attack_rate of 0x7F at that point to pause 		enveloping 		clocking.  I doubt any games rely on this, but it's something to keep in mind if we ever need greater insight as to how the SPU 	functions at a low-level in 		order to emulate it at cycle granularity rather than sample granularity, and it may not be a bad idea to 		investigate this oddity further and emulate it in 		the future regardless.

	Voice 1 and 3 waveform output writes to SPURAM might not be correct(noted due to problems reading this area of SPU RAM on the real thing
	based on my expectations of how this should work).
*/

/*
 Notes:

	All addresses(for 16-bit access, at least) within the SPU address space appear to be fully read/write as if they were RAM, though
	values at some addresses(like the envelope current value) will be "overwritten" by the sound processing at certain times.

	32-bit and 8-bit reads act as if it were RAM(not tested with all addresses, but a few, assuming the rest are the same), but 8-bit writes
	to odd addresses appear to be ignored, and 8-bit writes to even addresses are treated as 16-bit writes(most likely, but, need to code custom assembly to
	fully test the upper 8 bits).  NOTE: the preceding information doesn't necessarily cover accesses with side effects, they still need to be tested; and it
	of course covers reads/writes from the point of view of software running on the CPU.

	It doesn't appear to be possible to enable FM on the first channel/voice(channel/voice 0).

	Lower bit of channel start address appears to be masked out to 0(such that ADPCM block decoding is always 8 16-bit units, 16 bytes, aligned), as far as
	block-decoding and flag-set program-readable loop address go.
*/

/*
 Update() isn't called on Read and Writes for performance reasons, it's called with sufficient granularity from the event
 system, though this will obviously need to change if we ever emulate the SPU with better precision than per-sample(pair).
*/

#include <stdint.h>

#include "../mednafen-types.h"
#include "../state.h"
#include "../state_helpers.h"

#include <libretro.h>

#include "irq.h"
#include "cdc.h"
#include "spu.h"
#include "psx_events.h"

#if defined(__SSE2__)
#include <emmintrin.h>
#define SPU_REVERB_SSE2 1
#elif defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define SPU_REVERB_NEON 1
#endif

uint32_t IntermediateBufferPos;
int16_t IntermediateBuffer[4096][2];

extern uint8_t spu_samples;

static const int16_t FIR_Table[256][4] =
{
 { (int16_t)0x12c7, (int16_t)0x59b3, (int16_t)0x1307, (int16_t)0xffff },
 { (int16_t)0x1288, (int16_t)0x59b2, (int16_t)0x1347, (int16_t)0xffff },
 { (int16_t)0x1249, (int16_t)0x59b0, (int16_t)0x1388, (int16_t)0xffff },
 { (int16_t)0x120b, (int16_t)0x59ad, (int16_t)0x13c9, (int16_t)0xffff },
 { (int16_t)0x11cd, (int16_t)0x59a9, (int16_t)0x140b, (int16_t)0xffff },
 { (int16_t)0x118f, (int16_t)0x59a4, (int16_t)0x144d, (int16_t)0xffff },
 { (int16_t)0x1153, (int16_t)0x599e, (int16_t)0x1490, (int16_t)0xffff },
 { (int16_t)0x1116, (int16_t)0x5997, (int16_t)0x14d4, (int16_t)0xffff },
 { (int16_t)0x10db, (int16_t)0x598f, (int16_t)0x1517, (int16_t)0xffff },
 { (int16_t)0x109f, (int16_t)0x5986, (int16_t)0x155c, (int16_t)0xffff },
 { (int16_t)0x1065, (int16_t)0x597c, (int16_t)0x15a0, (int16_t)0xffff },
 { (int16_t)0x102a, (int16_t)0x5971, (int16_t)0x15e6, (int16_t)0xffff },
 { (int16_t)0x0ff1, (int16_t)0x5965, (int16_t)0x162c, (int16_t)0xffff },
 { (int16_t)0x0fb7, (int16_t)0x5958, (int16_t)0x1672, (int16_t)0xffff },
 { (int16_t)0x0f7f, (int16_t)0x5949, (int16_t)0x16b9, (int16_t)0xffff },
 { (int16_t)0x0f46, (int16_t)0x593a, (int16_t)0x1700, (int16_t)0xffff },
 { (int16_t)0x0f0f, (int16_t)0x592a, (int16_t)0x1747, (int16_t)0x0000 },
 { (int16_t)0x0ed7, (int16_t)0x5919, (int16_t)0x1790, (int16_t)0x0000 },
 { (int16_t)0x0ea1, (int16_t)0x5907, (int16_t)0x17d8, (int16_t)0x0000 },
 { (int16_t)0x0e6b, (int16_t)0x58f4, (int16_t)0x1821, (int16_t)0x0000 },
 { (int16_t)0x0e35, (int16_t)0x58e0, (int16_t)0x186b, (int16_t)0x0000 },
 { (int16_t)0x0e00, (int16_t)0x58cb, (int16_t)0x18b5, (int16_t)0x0000 },
 { (int16_t)0x0dcb, (int16_t)0x58b5, (int16_t)0x1900, (int16_t)0x0000 },
 { (int16_t)0x0d97, (int16_t)0x589e, (int16_t)0x194b, (int16_t)0x0001 },
 { (int16_t)0x0d63, (int16_t)0x5886, (int16_t)0x1996, (int16_t)0x0001 },
 { (int16_t)0x0d30, (int16_t)0x586d, (int16_t)0x19e2, (int16_t)0x0001 },
 { (int16_t)0x0cfd, (int16_t)0x5853, (int16_t)0x1a2e, (int16_t)0x0001 },
 { (int16_t)0x0ccb, (int16_t)0x5838, (int16_t)0x1a7b, (int16_t)0x0002 },
 { (int16_t)0x0c99, (int16_t)0x581c, (int16_t)0x1ac8, (int16_t)0x0002 },
 { (int16_t)0x0c68, (int16_t)0x57ff, (int16_t)0x1b16, (int16_t)0x0002 },
 { (int16_t)0x0c38, (int16_t)0x57e2, (int16_t)0x1b64, (int16_t)0x0003 },
 { (int16_t)0x0c07, (int16_t)0x57c3, (int16_t)0x1bb3, (int16_t)0x0003 },
 { (int16_t)0x0bd8, (int16_t)0x57a3, (int16_t)0x1c02, (int16_t)0x0003 },
 { (int16_t)0x0ba9, (int16_t)0x5782, (int16_t)0x1c51, (int16_t)0x0004 },
 { (int16_t)0x0b7a, (int16_t)0x5761, (int16_t)0x1ca1, (int16_t)0x0004 },
 { (int16_t)0x0b4c, (int16_t)0x573e, (int16_t)0x1cf1, (int16_t)0x0005 },
 { (int16_t)0x0b1e, (int16_t)0x571b, (int16_t)0x1d42, (int16_t)0x0005 },
 { (int16_t)0x0af1, (int16_t)0x56f6, (int16_t)0x1d93, (int16_t)0x0006 },
 { (int16_t)0x0ac4, (int16_t)0x56d1, (int16_t)0x1de5, (int16_t)0x0007 },
 { (int16_t)0x0a98, (int16_t)0x56ab, (int16_t)0x1e37, (int16_t)0x0007 },
 { (int16_t)0x0a6c, (int16_t)0x5684, (int16_t)0x1e89, (int16_t)0x0008 },
 { (int16_t)0x0a40, (int16_t)0x565b, (int16_t)0x1edc, (int16_t)0x0009 },
 { (int16_t)0x0a16, (int16_t)0x5632, (int16_t)0x1f2f, (int16_t)0x0009 },
 { (int16_t)0x09eb, (int16_t)0x5609, (int16_t)0x1f82, (int16_t)0x000a },
 { (int16_t)0x09c1, (int16_t)0x55de, (int16_t)0x1fd6, (int16_t)0x000b },
 { (int16_t)0x0998, (int16_t)0x55b2, (int16_t)0x202a, (int16_t)0x000c },
 { (int16_t)0x096f, (int16_t)0x5585, (int16_t)0x207f, (int16_t)0x000d },
 { (int16_t)0x0946, (int16_t)0x5558, (int16_t)0x20d4, (int16_t)0x000e },
 { (int16_t)0x091e, (int16_t)0x5529, (int16_t)0x2129, (int16_t)0x000f },
 { (int16_t)0x08f7, (int16_t)0x54fa, (int16_t)0x217f, (int16_t)0x0010 },
 { (int16_t)0x08d0, (int16_t)0x54ca, (int16_t)0x21d5, (int16_t)0x0011 },
 { (int16_t)0x08a9, (int16_t)0x5499, (int16_t)0x222c, (int16_t)0x0012 },
 { (int16_t)0x0883, (int16_t)0x5467, (int16_t)0x2282, (int16_t)0x0013 },
 { (int16_t)0x085d, (int16_t)0x5434, (int16_t)0x22da, (int16_t)0x0015 },
 { (int16_t)0x0838, (int16_t)0x5401, (int16_t)0x2331, (int16_t)0x0016 },
 { (int16_t)0x0813, (int16_t)0x53cc, (int16_t)0x2389, (int16_t)0x0018 },
 { (int16_t)0x07ef, (int16_t)0x5397, (int16_t)0x23e1, (int16_t)0x0019 },
 { (int16_t)0x07cb, (int16_t)0x5361, (int16_t)0x2439, (int16_t)0x001b },
 { (int16_t)0x07a7, (int16_t)0x532a, (int16_t)0x2492, (int16_t)0x001c },
 { (int16_t)0x0784, (int16_t)0x52f3, (int16_t)0x24eb, (int16_t)0x001e },
 { (int16_t)0x0762, (int16_t)0x52ba, (int16_t)0x2545, (int16_t)0x0020 },
 { (int16_t)0x0740, (int16_t)0x5281, (int16_t)0x259e, (int16_t)0x0021 },
 { (int16_t)0x071e, (int16_t)0x5247, (int16_t)0x25f8, (int16_t)0x0023 },
 { (int16_t)0x06fd, (int16_t)0x520c, (int16_t)0x2653, (int16_t)0x0025 },
 { (int16_t)0x06dc, (int16_t)0x51d0, (int16_t)0x26ad, (int16_t)0x0027 },
 { (int16_t)0x06bb, (int16_t)0x5194, (int16_t)0x2708, (int16_t)0x0029 },
 { (int16_t)0x069b, (int16_t)0x5156, (int16_t)0x2763, (int16_t)0x002c },
 { (int16_t)0x067c, (int16_t)0x5118, (int16_t)0x27be, (int16_t)0x002e },
 { (int16_t)0x065c, (int16_t)0x50da, (int16_t)0x281a, (int16_t)0x0030 },
 { (int16_t)0x063e, (int16_t)0x509a, (int16_t)0x2876, (int16_t)0x0033 },
 { (int16_t)0x061f, (int16_t)0x505a, (int16_t)0x28d2, (int16_t)0x0035 },
 { (int16_t)0x0601, (int16_t)0x5019, (int16_t)0x292e, (int16_t)0x0038 },
 { (int16_t)0x05e4, (int16_t)0x4fd7, (int16_t)0x298b, (int16_t)0x003a },
 { (int16_t)0x05c7, (int16_t)0x4f95, (int16_t)0x29e7, (int16_t)0x003d },
 { (int16_t)0x05aa, (int16_t)0x4f52, (int16_t)0x2a44, (int16_t)0x0040 },
 { (int16_t)0x058e, (int16_t)0x4f0e, (int16_t)0x2aa1, (int16_t)0x0043 },
 { (int16_t)0x0572, (int16_t)0x4ec9, (int16_t)0x2aff, (int16_t)0x0046 },
 { (int16_t)0x0556, (int16_t)0x4e84, (int16_t)0x2b5c, (int16_t)0x0049 },
 { (int16_t)0x053b, (int16_t)0x4e3e, (int16_t)0x2bba, (int16_t)0x004d },
 { (int16_t)0x0520, (int16_t)0x4df7, (int16_t)0x2c18, (int16_t)0x0050 },
 { (int16_t)0x0506, (int16_t)0x4db0, (int16_t)0x2c76, (int16_t)0x0054 },
 { (int16_t)0x04ec, (int16_t)0x4d68, (int16_t)0x2cd4, (int16_t)0x0057 },
 { (int16_t)0x04d2, (int16_t)0x4d20, (int16_t)0x2d33, (int16_t)0x005b },
 { (int16_t)0x04b9, (int16_t)0x4cd7, (int16_t)0x2d91, (int16_t)0x005f },
 { (int16_t)0x04a0, (int16_t)0x4c8d, (int16_t)0x2df0, (int16_t)0x0063 },
 { (int16_t)0x0488, (int16_t)0x4c42, (int16_t)0x2e4f, (int16_t)0x0067 },
 { (int16_t)0x0470, (int16_t)0x4bf7, (int16_t)0x2eae, (int16_t)0x006b },
 { (int16_t)0x0458, (int16_t)0x4bac, (int16_t)0x2f0d, (int16_t)0x006f },
 { (int16_t)0x0441, (int16_t)0x4b5f, (int16_t)0x2f6c, (int16_t)0x0074 },
 { (int16_t)0x042a, (int16_t)0x4b13, (int16_t)0x2fcc, (int16_t)0x0078 },
 { (int16_t)0x0413, (int16_t)0x4ac5, (int16_t)0x302b, (int16_t)0x007d },
 { (int16_t)0x03fc, (int16_t)0x4a77, (int16_t)0x308b, (int16_t)0x0082 },
 { (int16_t)0x03e7, (int16_t)0x4a29, (int16_t)0x30ea, (int16_t)0x0087 },
 { (int16_t)0x03d1, (int16_t)0x49d9, (int16_t)0x314a, (int16_t)0x008c },
 { (int16_t)0x03bc, (int16_t)0x498a, (int16_t)0x31aa, (int16_t)0x0091 },
 { (int16_t)0x03a7, (int16_t)0x493a, (int16_t)0x3209, (int16_t)0x0096 },
 { (int16_t)0x0392, (int16_t)0x48e9, (int16_t)0x3269, (int16_t)0x009c },
 { (int16_t)0x037e, (int16_t)0x4898, (int16_t)0x32c9, (int16_t)0x00a1 },
 { (int16_t)0x036a, (int16_t)0x4846, (int16_t)0x3329, (int16_t)0x00a7 },
 { (int16_t)0x0356, (int16_t)0x47f4, (int16_t)0x3389, (int16_t)0x00ad },
 { (int16_t)0x0343, (int16_t)0x47a1, (int16_t)0x33e9, (int16_t)0x00b3 },
 { (int16_t)0x0330, (int16_t)0x474e, (int16_t)0x3449, (int16_t)0x00ba },
 { (int16_t)0x031d, (int16_t)0x46fa, (int16_t)0x34a9, (int16_t)0x00c0 },
 { (int16_t)0x030b, (int16_t)0x46a6, (int16_t)0x3509, (int16_t)0x00c7 },
 { (int16_t)0x02f9, (int16_t)0x4651, (int16_t)0x3569, (int16_t)0x00cd },
 { (int16_t)0x02e7, (int16_t)0x45fc, (int16_t)0x35c9, (int16_t)0x00d4 },
 { (int16_t)0x02d6, (int16_t)0x45a6, (int16_t)0x3629, (int16_t)0x00db },
 { (int16_t)0x02c4, (int16_t)0x4550, (int16_t)0x3689, (int16_t)0x00e3 },
 { (int16_t)0x02b4, (int16_t)0x44fa, (int16_t)0x36e8, (int16_t)0x00ea },
 { (int16_t)0x02a3, (int16_t)0x44a3, (int16_t)0x3748, (int16_t)0x00f2 },
 { (int16_t)0x0293, (int16_t)0x444c, (int16_t)0x37a8, (int16_t)0x00fa },
 { (int16_t)0x0283, (int16_t)0x43f4, (int16_t)0x3807, (int16_t)0x0101 },
 { (int16_t)0x0273, (int16_t)0x439c, (int16_t)0x3867, (int16_t)0x010a },
 { (int16_t)0x0264, (int16_t)0x4344, (int16_t)0x38c6, (int16_t)0x0112 },
 { (int16_t)0x0255, (int16_t)0x42eb, (int16_t)0x3926, (int16_t)0x011b },
 { (int16_t)0x0246, (int16_t)0x4292, (int16_t)0x3985, (int16_t)0x0123 },
 { (int16_t)0x0237, (int16_t)0x4239, (int16_t)0x39e4, (int16_t)0x012c },
 { (int16_t)0x0229, (int16_t)0x41df, (int16_t)0x3a43, (int16_t)0x0135 },
 { (int16_t)0x021b, (int16_t)0x4185, (int16_t)0x3aa2, (int16_t)0x013f },
 { (int16_t)0x020d, (int16_t)0x412a, (int16_t)0x3b00, (int16_t)0x0148 },
 { (int16_t)0x0200, (int16_t)0x40d0, (int16_t)0x3b5f, (int16_t)0x0152 },
 { (int16_t)0x01f2, (int16_t)0x4074, (int16_t)0x3bbd, (int16_t)0x015c },
 { (int16_t)0x01e5, (int16_t)0x4019, (int16_t)0x3c1b, (int16_t)0x0166 },
 { (int16_t)0x01d9, (int16_t)0x3fbd, (int16_t)0x3c79, (int16_t)0x0171 },
 { (int16_t)0x01cc, (int16_t)0x3f62, (int16_t)0x3cd7, (int16_t)0x017b },
 { (int16_t)0x01c0, (int16_t)0x3f05, (int16_t)0x3d35, (int16_t)0x0186 },
 { (int16_t)0x01b4, (int16_t)0x3ea9, (int16_t)0x3d92, (int16_t)0x0191 },
 { (int16_t)0x01a8, (int16_t)0x3e4c, (int16_t)0x3def, (int16_t)0x019c },
 { (int16_t)0x019c, (int16_t)0x3def, (int16_t)0x3e4c, (int16_t)0x01a8 },
 { (int16_t)0x0191, (int16_t)0x3d92, (int16_t)0x3ea9, (int16_t)0x01b4 },
 { (int16_t)0x0186, (int16_t)0x3d35, (int16_t)0x3f05, (int16_t)0x01c0 },
 { (int16_t)0x017b, (int16_t)0x3cd7, (int16_t)0x3f62, (int16_t)0x01cc },
 { (int16_t)0x0171, (int16_t)0x3c79, (int16_t)0x3fbd, (int16_t)0x01d9 },
 { (int16_t)0x0166, (int16_t)0x3c1b, (int16_t)0x4019, (int16_t)0x01e5 },
 { (int16_t)0x015c, (int16_t)0x3bbd, (int16_t)0x4074, (int16_t)0x01f2 },
 { (int16_t)0x0152, (int16_t)0x3b5f, (int16_t)0x40d0, (int16_t)0x0200 },
 { (int16_t)0x0148, (int16_t)0x3b00, (int16_t)0x412a, (int16_t)0x020d },
 { (int16_t)0x013f, (int16_t)0x3aa2, (int16_t)0x4185, (int16_t)0x021b },
 { (int16_t)0x0135, (int16_t)0x3a43, (int16_t)0x41df, (int16_t)0x0229 },
 { (int16_t)0x012c, (int16_t)0x39e4, (int16_t)0x4239, (int16_t)0x0237 },
 { (int16_t)0x0123, (int16_t)0x3985, (int16_t)0x4292, (int16_t)0x0246 },
 { (int16_t)0x011b, (int16_t)0x3926, (int16_t)0x42eb, (int16_t)0x0255 },
 { (int16_t)0x0112, (int16_t)0x38c6, (int16_t)0x4344, (int16_t)0x0264 },
 { (int16_t)0x010a, (int16_t)0x3867, (int16_t)0x439c, (int16_t)0x0273 },
 { (int16_t)0x0101, (int16_t)0x3807, (int16_t)0x43f4, (int16_t)0x0283 },
 { (int16_t)0x00fa, (int16_t)0x37a8, (int16_t)0x444c, (int16_t)0x0293 },
 { (int16_t)0x00f2, (int16_t)0x3748, (int16_t)0x44a3, (int16_t)0x02a3 },
 { (int16_t)0x00ea, (int16_t)0x36e8, (int16_t)0x44fa, (int16_t)0x02b4 },
 { (int16_t)0x00e3, (int16_t)0x3689, (int16_t)0x4550, (int16_t)0x02c4 },
 { (int16_t)0x00db, (int16_t)0x3629, (int16_t)0x45a6, (int16_t)0x02d6 },
 { (int16_t)0x00d4, (int16_t)0x35c9, (int16_t)0x45fc, (int16_t)0x02e7 },
 { (int16_t)0x00cd, (int16_t)0x3569, (int16_t)0x4651, (int16_t)0x02f9 },
 { (int16_t)0x00c7, (int16_t)0x3509, (int16_t)0x46a6, (int16_t)0x030b },
 { (int16_t)0x00c0, (int16_t)0x34a9, (int16_t)0x46fa, (int16_t)0x031d },
 { (int16_t)0x00ba, (int16_t)0x3449, (int16_t)0x474e, (int16_t)0x0330 },
 { (int16_t)0x00b3, (int16_t)0x33e9, (int16_t)0x47a1, (int16_t)0x0343 },
 { (int16_t)0x00ad, (int16_t)0x3389, (int16_t)0x47f4, (int16_t)0x0356 },
 { (int16_t)0x00a7, (int16_t)0x3329, (int16_t)0x4846, (int16_t)0x036a },
 { (int16_t)0x00a1, (int16_t)0x32c9, (int16_t)0x4898, (int16_t)0x037e },
 { (int16_t)0x009c, (int16_t)0x3269, (int16_t)0x48e9, (int16_t)0x0392 },
 { (int16_t)0x0096, (int16_t)0x3209, (int16_t)0x493a, (int16_t)0x03a7 },
 { (int16_t)0x0091, (int16_t)0x31aa, (int16_t)0x498a, (int16_t)0x03bc },
 { (int16_t)0x008c, (int16_t)0x314a, (int16_t)0x49d9, (int16_t)0x03d1 },
 { (int16_t)0x0087, (int16_t)0x30ea, (int16_t)0x4a29, (int16_t)0x03e7 },
 { (int16_t)0x0082, (int16_t)0x308b, (int16_t)0x4a77, (int16_t)0x03fc },
 { (int16_t)0x007d, (int16_t)0x302b, (int16_t)0x4ac5, (int16_t)0x0413 },
 { (int16_t)0x0078, (int16_t)0x2fcc, (int16_t)0x4b13, (int16_t)0x042a },
 { (int16_t)0x0074, (int16_t)0x2f6c, (int16_t)0x4b5f, (int16_t)0x0441 },
 { (int16_t)0x006f, (int16_t)0x2f0d, (int16_t)0x4bac, (int16_t)0x0458 },
 { (int16_t)0x006b, (int16_t)0x2eae, (int16_t)0x4bf7, (int16_t)0x0470 },
 { (int16_t)0x0067, (int16_t)0x2e4f, (int16_t)0x4c42, (int16_t)0x0488 },
 { (int16_t)0x0063, (int16_t)0x2df0, (int16_t)0x4c8d, (int16_t)0x04a0 },
 { (int16_t)0x005f, (int16_t)0x2d91, (int16_t)0x4cd7, (int16_t)0x04b9 },
 { (int16_t)0x005b, (int16_t)0x2d33, (int16_t)0x4d20, (int16_t)0x04d2 },
 { (int16_t)0x0057, (int16_t)0x2cd4, (int16_t)0x4d68, (int16_t)0x04ec },
 { (int16_t)0x0054, (int16_t)0x2c76, (int16_t)0x4db0, (int16_t)0x0506 },
 { (int16_t)0x0050, (int16_t)0x2c18, (int16_t)0x4df7, (int16_t)0x0520 },
 { (int16_t)0x004d, (int16_t)0x2bba, (int16_t)0x4e3e, (int16_t)0x053b },
 { (int16_t)0x0049, (int16_t)0x2b5c, (int16_t)0x4e84, (int16_t)0x0556 },
 { (int16_t)0x0046, (int16_t)0x2aff, (int16_t)0x4ec9, (int16_t)0x0572 },
 { (int16_t)0x0043, (int16_t)0x2aa1, (int16_t)0x4f0e, (int16_t)0x058e },
 { (int16_t)0x0040, (int16_t)0x2a44, (int16_t)0x4f52, (int16_t)0x05aa },
 { (int16_t)0x003d, (int16_t)0x29e7, (int16_t)0x4f95, (int16_t)0x05c7 },
 { (int16_t)0x003a, (int16_t)0x298b, (int16_t)0x4fd7, (int16_t)0x05e4 },
 { (int16_t)0x0038, (int16_t)0x292e, (int16_t)0x5019, (int16_t)0x0601 },
 { (int16_t)0x0035, (int16_t)0x28d2, (int16_t)0x505a, (int16_t)0x061f },
 { (int16_t)0x0033, (int16_t)0x2876, (int16_t)0x509a, (int16_t)0x063e },
 { (int16_t)0x0030, (int16_t)0x281a, (int16_t)0x50da, (int16_t)0x065c },
 { (int16_t)0x002e, (int16_t)0x27be, (int16_t)0x5118, (int16_t)0x067c },
 { (int16_t)0x002c, (int16_t)0x2763, (int16_t)0x5156, (int16_t)0x069b },
 { (int16_t)0x0029, (int16_t)0x2708, (int16_t)0x5194, (int16_t)0x06bb },
 { (int16_t)0x0027, (int16_t)0x26ad, (int16_t)0x51d0, (int16_t)0x06dc },
 { (int16_t)0x0025, (int16_t)0x2653, (int16_t)0x520c, (int16_t)0x06fd },
 { (int16_t)0x0023, (int16_t)0x25f8, (int16_t)0x5247, (int16_t)0x071e },
 { (int16_t)0x0021, (int16_t)0x259e, (int16_t)0x5281, (int16_t)0x0740 },
 { (int16_t)0x0020, (int16_t)0x2545, (int16_t)0x52ba, (int16_t)0x0762 },
 { (int16_t)0x001e, (int16_t)0x24eb, (int16_t)0x52f3, (int16_t)0x0784 },
 { (int16_t)0x001c, (int16_t)0x2492, (int16_t)0x532a, (int16_t)0x07a7 },
 { (int16_t)0x001b, (int16_t)0x2439, (int16_t)0x5361, (int16_t)0x07cb },
 { (int16_t)0x0019, (int16_t)0x23e1, (int16_t)0x5397, (int16_t)0x07ef },
 { (int16_t)0x0018, (int16_t)0x2389, (int16_t)0x53cc, (int16_t)0x0813 },
 { (int16_t)0x0016, (int16_t)0x2331, (int16_t)0x5401, (int16_t)0x0838 },
 { (int16_t)0x0015, (int16_t)0x22da, (int16_t)0x5434, (int16_t)0x085d },
 { (int16_t)0x0013, (int16_t)0x2282, (int16_t)0x5467, (int16_t)0x0883 },
 { (int16_t)0x0012, (int16_t)0x222c, (int16_t)0x5499, (int16_t)0x08a9 },
 { (int16_t)0x0011, (int16_t)0x21d5, (int16_t)0x54ca, (int16_t)0x08d0 },
 { (int16_t)0x0010, (int16_t)0x217f, (int16_t)0x54fa, (int16_t)0x08f7 },
 { (int16_t)0x000f, (int16_t)0x2129, (int16_t)0x5529, (int16_t)0x091e },
 { (int16_t)0x000e, (int16_t)0x20d4, (int16_t)0x5558, (int16_t)0x0946 },
 { (int16_t)0x000d, (int16_t)0x207f, (int16_t)0x5585, (int16_t)0x096f },
 { (int16_t)0x000c, (int16_t)0x202a, (int16_t)0x55b2, (int16_t)0x0998 },
 { (int16_t)0x000b, (int16_t)0x1fd6, (int16_t)0x55de, (int16_t)0x09c1 },
 { (int16_t)0x000a, (int16_t)0x1f82, (int16_t)0x5609, (int16_t)0x09eb },
 { (int16_t)0x0009, (int16_t)0x1f2f, (int16_t)0x5632, (int16_t)0x0a16 },
 { (int16_t)0x0009, (int16_t)0x1edc, (int16_t)0x565b, (int16_t)0x0a40 },
 { (int16_t)0x0008, (int16_t)0x1e89, (int16_t)0x5684, (int16_t)0x0a6c },
 { (int16_t)0x0007, (int16_t)0x1e37, (int16_t)0x56ab, (int16_t)0x0a98 },
 { (int16_t)0x0007, (int16_t)0x1de5, (int16_t)0x56d1, (int16_t)0x0ac4 },
 { (int16_t)0x0006, (int16_t)0x1d93, (int16_t)0x56f6, (int16_t)0x0af1 },
 { (int16_t)0x0005, (int16_t)0x1d42, (int16_t)0x571b, (int16_t)0x0b1e },
 { (int16_t)0x0005, (int16_t)0x1cf1, (int16_t)0x573e, (int16_t)0x0b4c },
 { (int16_t)0x0004, (int16_t)0x1ca1, (int16_t)0x5761, (int16_t)0x0b7a },
 { (int16_t)0x0004, (int16_t)0x1c51, (int16_t)0x5782, (int16_t)0x0ba9 },
 { (int16_t)0x0003, (int16_t)0x1c02, (int16_t)0x57a3, (int16_t)0x0bd8 },
 { (int16_t)0x0003, (int16_t)0x1bb3, (int16_t)0x57c3, (int16_t)0x0c07 },
 { (int16_t)0x0003, (int16_t)0x1b64, (int16_t)0x57e2, (int16_t)0x0c38 },
 { (int16_t)0x0002, (int16_t)0x1b16, (int16_t)0x57ff, (int16_t)0x0c68 },
 { (int16_t)0x0002, (int16_t)0x1ac8, (int16_t)0x581c, (int16_t)0x0c99 },
 { (int16_t)0x0002, (int16_t)0x1a7b, (int16_t)0x5838, (int16_t)0x0ccb },
 { (int16_t)0x0001, (int16_t)0x1a2e, (int16_t)0x5853, (int16_t)0x0cfd },
 { (int16_t)0x0001, (int16_t)0x19e2, (int16_t)0x586d, (int16_t)0x0d30 },
 { (int16_t)0x0001, (int16_t)0x1996, (int16_t)0x5886, (int16_t)0x0d63 },
 { (int16_t)0x0001, (int16_t)0x194b, (int16_t)0x589e, (int16_t)0x0d97 },
 { (int16_t)0x0000, (int16_t)0x1900, (int16_t)0x58b5, (int16_t)0x0dcb },
 { (int16_t)0x0000, (int16_t)0x18b5, (int16_t)0x58cb, (int16_t)0x0e00 },
 { (int16_t)0x0000, (int16_t)0x186b, (int16_t)0x58e0, (int16_t)0x0e35 },
 { (int16_t)0x0000, (int16_t)0x1821, (int16_t)0x58f4, (int16_t)0x0e6b },
 { (int16_t)0x0000, (int16_t)0x17d8, (int16_t)0x5907, (int16_t)0x0ea1 },
 { (int16_t)0x0000, (int16_t)0x1790, (int16_t)0x5919, (int16_t)0x0ed7 },
 { (int16_t)0x0000, (int16_t)0x1747, (int16_t)0x592a, (int16_t)0x0f0f },
 { (int16_t)0xffff, (int16_t)0x1700, (int16_t)0x593a, (int16_t)0x0f46 },
 { (int16_t)0xffff, (int16_t)0x16b9, (int16_t)0x5949, (int16_t)0x0f7f },
 { (int16_t)0xffff, (int16_t)0x1672, (int16_t)0x5958, (int16_t)0x0fb7 },
 { (int16_t)0xffff, (int16_t)0x162c, (int16_t)0x5965, (int16_t)0x0ff1 },
 { (int16_t)0xffff, (int16_t)0x15e6, (int16_t)0x5971, (int16_t)0x102a },
 { (int16_t)0xffff, (int16_t)0x15a0, (int16_t)0x597c, (int16_t)0x1065 },
 { (int16_t)0xffff, (int16_t)0x155c, (int16_t)0x5986, (int16_t)0x109f },
 { (int16_t)0xffff, (int16_t)0x1517, (int16_t)0x598f, (int16_t)0x10db },
 { (int16_t)0xffff, (int16_t)0x14d4, (int16_t)0x5997, (int16_t)0x1116 },
 { (int16_t)0xffff, (int16_t)0x1490, (int16_t)0x599e, (int16_t)0x1153 },
 { (int16_t)0xffff, (int16_t)0x144d, (int16_t)0x59a4, (int16_t)0x118f },
 { (int16_t)0xffff, (int16_t)0x140b, (int16_t)0x59a9, (int16_t)0x11cd },
 { (int16_t)0xffff, (int16_t)0x13c9, (int16_t)0x59ad, (int16_t)0x120b },
 { (int16_t)0xffff, (int16_t)0x1388, (int16_t)0x59b0, (int16_t)0x1249 },
 { (int16_t)0xffff, (int16_t)0x1347, (int16_t)0x59b2, (int16_t)0x1288 },
 { (int16_t)0xffff, (int16_t)0x1307, (int16_t)0x59b3, (int16_t)0x12c7 },
};

/*
 * SPU module state. Previously held inside a heap-allocated PS_SPU
 * class instance pointed to by `PSX_SPU`; now plain file-scope
 * statics. Init zeroes the state, Kill is a no-op - no heap, no
 * leak surface, no failure path for allocation.
 *
 * The register block is the only awkward shape: hardware exposes
 * a 0x100-entry uint16 array but with various named sub-regions
 * overlapping it (Voice regs, global regs with named SPUStatus,
 * reverb regs with named coefficient fields). The `s` field name 
 * is short for "structured" - just a tag to navigate the union.
 */
typedef union
{
   uint16_t Regs[0x100];
   struct
   {
      uint16_t VoiceRegs[0xC0];
      union
      {
         uint16_t GlobalRegs[0x20];
         struct
         {
            uint16_t _Global0[0x17];
            uint16_t SPUStatus;
            uint16_t _Global1[0x08];
         } s;
      } global;
      union
      {
         uint16_t ReverbRegs[0x20];
         struct
         {
            uint16_t FB_SRC_A;
            uint16_t FB_SRC_B;
            int16_t IIR_ALPHA;
            int16_t ACC_COEF_A;
            int16_t ACC_COEF_B;
            int16_t ACC_COEF_C;
            int16_t ACC_COEF_D;
            int16_t IIR_COEF;
            int16_t FB_ALPHA;
            int16_t FB_X;
            uint16_t IIR_DEST_A[2];
            uint16_t ACC_SRC_A[2];
            uint16_t ACC_SRC_B[2];
            uint16_t IIR_SRC_A[2];
            uint16_t IIR_DEST_B[2];
            uint16_t ACC_SRC_C[2];
            uint16_t ACC_SRC_D[2];
            uint16_t IIR_SRC_B[2];
            uint16_t MIX_DEST_A[2];
            uint16_t MIX_DEST_B[2];
            int16_t IN_COEF[2];
         } s;
      } reverb;
   } s;
} SPU_RegBlock;

static SPU_Voice Voices[24];

static uint32_t NoiseDivider;
static uint32_t NoiseCounter;
static uint16_t LFSR;

static uint32_t FM_Mode;
static uint32_t Noise_Mode;
static uint32_t Reverb_Mode;

static uint32_t ReverbWA;

static SPU_Sweep GlobalSweep[2];	/* Doesn't affect reverb volume! */

static int32_t ReverbVol[2];

static int32_t CDVol[2];
static int32_t ExternVol[2];

static uint32_t IRQAddr;

static uint32_t RWAddr;

static uint16_t SPUControl;

extern bool psx_spu_silent_voice_opt;

static uint32_t VoiceOn;
/* Voices the silent-voice skip passed: nothing runs for them, so they stay
 * as they are until a register write, a state or power changes them */
static uint32_t SilentVoices;
/* What a sample does to a voice's envelope: the same from one to the next
 * while its phase and level are (level: 16 bits, or ENV_STEP_NONE where the
 * rates may have changed since) */
#define ENV_STEP_NONE 0x10000u
static struct
{
   uint32_t level;
   uint32_t phase;
   int32_t  increment;
   uint32_t divinco;
   uint16_t uoflow_reset;
   bool     still;         /* the level stays whatever is added to it */
} EnvStep[24];
static uint32_t VoiceOff;

static uint32_t BlockEnd;

static uint32_t CWA;

static SPU_RegBlock regs;

static uint16_t AuxRegs[0x10];

static int16_t RDSB[2][128];	/* [40] */
static int16_t RUSB[2][64];
/* Zero samples written in a row to each ring, up to its length: a ring
 * of zeros resamples to zero, so its filter is skipped (silence, reverb
 * off).  Not state: 0 only ever means "compute". */
static uint8_t RDSB_Zero[2], RUSB_Zero[2];
static int32_t RvbResPos;

static uint32_t ReverbCur;

static bool IRQAsserted;

static int32_t clock_divider;

static uint16_t SPURAM[524288 / sizeof(uint16_t)];

/* Forward declarations for SPU_Sweep operations; defined further down. */
static INLINE void SPU_Sweep_Power(SPU_Sweep *sweep);
static INLINE void SPU_Sweep_WriteControl(SPU_Sweep *sweep, uint16_t value);
static INLINE int16_t SPU_Sweep_ReadVolume(SPU_Sweep *sweep);
static INLINE void SPU_Sweep_WriteVolume(SPU_Sweep *sweep, int16_t value);
static void SPU_Sweep_Clock(SPU_Sweep *sweep);

static void SPU_ForgetEnvelopes(void)
{
   unsigned i;
   for(i = 0; i < 24; i++)
      EnvStep[i].level = ENV_STEP_NONE;
}

/* Forward declarations for the static reverb helpers. */

  void SPU_Power(void)
{
   int i;
   clock_divider = 768;
   SilentVoices  = 0;
   SPU_ForgetEnvelopes();

   memset(SPURAM, 0, sizeof(SPURAM));

   for(i = 0; i < 24; i++)
   {
      memset(Voices[i].DecodeBuffer, 0, sizeof(Voices[i].DecodeBuffer));
      Voices[i].DecodeM2 = 0;
      Voices[i].DecodeM1 = 0;

      Voices[i].DecodePlayDelay = 0;
      Voices[i].DecodeWritePos = 0;
      Voices[i].DecodeReadPos = 0;
      Voices[i].DecodeAvail = 0;

      Voices[i].DecodeShift = 0;
      Voices[i].DecodeWeight = 0;
      Voices[i].DecodeFlags = 0;

      Voices[i].IgnoreSampLA = false;

      SPU_Sweep_Power(&Voices[i].Sweep[0]);
      SPU_Sweep_Power(&Voices[i].Sweep[1]);

      Voices[i].Pitch = 0;
      Voices[i].CurPhase = 0;

      Voices[i].StartAddr = 0;

      Voices[i].CurAddr = 0;

      Voices[i].ADSRControl = 0;

      Voices[i].LoopAddr = 0;

      Voices[i].PreLRSample = 0;

      memset(&Voices[i].ADSR, 0, sizeof(SPU_ADSR));
   }

   SPU_Sweep_Power(&GlobalSweep[0]);
   SPU_Sweep_Power(&GlobalSweep[1]);

   NoiseDivider = 0;
   NoiseCounter = 0;
   LFSR = 0;

   FM_Mode = 0;
   Noise_Mode = 0;
   Reverb_Mode = 0;
   ReverbWA = 0;

   ReverbVol[0] = ReverbVol[1] = 0;

   CDVol[0] = CDVol[1] = 0;

   ExternVol[0] = ExternVol[1] = 0;

   IRQAddr = 0;

   RWAddr = 0;

   SPUControl = 0;

   VoiceOn = 0;
   VoiceOff = 0;

   BlockEnd = 0;

   CWA = 0;

   memset(&regs, 0, sizeof(regs));
   memset(AuxRegs, 0, sizeof(AuxRegs));
   memset(RDSB, 0, sizeof(RDSB));
   memset(RUSB, 0, sizeof(RUSB));
   RDSB_Zero[0] = RDSB_Zero[1] = RUSB_Zero[0] = RUSB_Zero[1] = 0;
   RvbResPos = 0;

   ReverbCur = ReverbWA;

   IRQAsserted = false;
}

static INLINE void CalcVCDelta(const uint8_t zs, uint8_t speed, bool log_mode, bool dec_mode, bool inv_increment, int16_t Current, int *increment, int *divinco)
{
   *increment = (7 - (speed & 0x3));

   if(inv_increment)
      *increment = ~*increment;

   *divinco = 32768;

   if(speed < 0x2C)
      *increment = (unsigned)*increment << ((0x2F - speed) >> 2);

   if(speed >= 0x30)
      *divinco >>= (speed - 0x2C) >> 2;

   if(log_mode)
   {
      if(dec_mode)	/* Log decrement mode */
         *increment = (Current * *increment) >> 15;
      else			/* Log increment mode */
      {
         if((Current & 0x7FFF) >= 0x6000)
         {
            if(speed < 0x28)
               *increment >>= 2;
            else if(speed >= 0x2C)
               *divinco >>= 2;
            else	/* 0x28 ... 0x2B */
            {
               *increment >>= 1;
               *divinco >>= 1;
            }
         }
      }
   } /* end if(log_mode) */

   if(*divinco == 0 && speed < zs) /*0x7F) */
      *divinco = 1;
}


static INLINE void SPU_Sweep_Power(SPU_Sweep *sweep)
{
   sweep->Control = 0;
   sweep->Current = 0;
   sweep->Divider = 0;
}

static INLINE void SPU_Sweep_WriteControl(SPU_Sweep *sweep, uint16_t value)
{
   sweep->Control = value;
}

static INLINE int16_t SPU_Sweep_ReadVolume(SPU_Sweep *sweep)
{
   return((int16_t)sweep->Current);
}

static void SPU_Sweep_Clock(SPU_Sweep *sweep)
{
   const bool log_mode = (bool)(sweep->Control & 0x4000);
   const bool dec_mode = (bool)(sweep->Control & 0x2000);
   const bool inv_mode = (bool)(sweep->Control & 0x1000);
   const bool inv_increment = (dec_mode ^ inv_mode) | (dec_mode & log_mode);
   const uint16_t vc_cv_xor = (inv_mode & !(dec_mode & log_mode)) ? 0xFFFF : 0x0000;
   const uint16_t TestInvert = inv_mode ? 0xFFFF : 0x0000;
   int increment;
   int divinco;

   CalcVCDelta(0x7F, sweep->Control & 0x7F, log_mode, dec_mode, inv_increment, (int16_t)(sweep->Current ^ vc_cv_xor), &increment, &divinco);

   if((dec_mode & !(inv_mode & log_mode)) && ((sweep->Current & 0x8000) == (inv_mode ? 0x0000 : 0x8000) || (sweep->Current == 0)))
   {
      /* Not sure if this condition should stop the Divider adding or force the increment value to 0. */
      sweep->Current = 0;
   }
   else
   {
      sweep->Divider += divinco;

      if(sweep->Divider & 0x8000)
      {
         sweep->Divider = 0;

         if(dec_mode || ((sweep->Current ^ TestInvert) != 0x7FFF))
         {
            uint16_t PrevCurrent = sweep->Current;
            sweep->Current = sweep->Current + increment;

            if(!dec_mode && ((sweep->Current ^ PrevCurrent) & 0x8000) && ((sweep->Current ^ TestInvert) & 0x8000))
               sweep->Current = 0x7FFF ^ TestInvert;
         }
      }
   }
}

static INLINE void SPU_Sweep_WriteVolume(SPU_Sweep *sweep, int16_t value)
{
   sweep->Current = value;
}


/* The word at CurAddr into the buffer: 4 samples */
static INLINE void SPU_DecodeWord(SPU_Voice *voice)
{
   /* 5 through 0xF appear to be 0 on the real thing. */
   static const int32_t Weights[16][2] =
   {
      /* s-1    s-2 */
      {   0,    0 },
      {  60,    0 },
      { 115,  -52 },
      {  98,  -55 },
      { 122,  -60 },
   };
   const int32_t weight_m1 = Weights[voice->DecodeWeight][0];
   const int32_t weight_m2 = Weights[voice->DecodeWeight][1];
   uint16_t CV;
   unsigned shift;
   uint32_t coded;
   int i;
   int16_t *tb = &voice->DecodeBuffer[voice->DecodeWritePos];
   int32_t m1 = voice->DecodeM1;
   int32_t m2 = voice->DecodeM2;

   CV = SPURAM[voice->CurAddr];
   shift = voice->DecodeShift;

   /* shift > 12 is an illegal/reserved value that no real encoder emits (shift is 0..12, usually
    * 0..9). psx-spx documents 13..15 as "same as shift=9", and both jsgroth's CoffeePSX and the
    * MiSTer FPGA core (rtl/spu.vhd) follow that. We instead clamp to 8 and mask each nibble down to
    * its sign bit (CV &= 0x8888), which produces entirely different values for this corner. The mask
    * is too specific to be a guess and is likely a hardware observation (psx-spx itself only states
    * SPU ADPCM shift/filter is "reportedly same as CD-XA"). Kept deliberately: do NOT "correct" this
    * toward the documented "=9" without a real-hardware capture. */
   if(MDFN_UNLIKELY(shift > 12))
   {
      shift = 8;
      CV &= 0x8888;
   }

   coded = (uint32_t)CV << 12;

   for(i = 0; i < 4; i++)
   {
      int32_t sample = (int16_t)(coded & 0xF000) >> shift;

      /* (a bit more until the two are summed: nugget,
       * tests/spu/adpcm-decode) */
      sample += (((m2 * weight_m2) >> 5) + ((m1 * weight_m1) >> 5)) >> 1;

      /* Saturate to signed 16-bit. The decoded sample is fed
       * back into the M1/M2 history for the next nibble's
       * IIR-style filter, so the clamp bounds those stored
       * values to int16 range too (matching PS1 silicon
       * behaviour where the ADPCM unit operates on 16-bit
       * intermediates). Hardly any sample is out of that range:
       * as a branch that is not taken, the next one, which is
       * made from this, does not wait for the comparison. */
      if(MDFN_UNLIKELY(sample != (int16_t)sample))
         sample = sample < 0 ? -32768 : 32767;

      tb[i] = sample;
      m2 = m1;
      m1 = sample;
      coded >>= 4;
   }
   /* (the first are there again past the last: SPU_Interpolate) */
   if(!voice->DecodeWritePos)
      memcpy(&tb[0x20], tb, 4 * sizeof(tb[0]));
   voice->DecodeM1 = m1;
   voice->DecodeM2 = m2;
   voice->DecodeWritePos = (voice->DecodeWritePos + 4) & 0x1F;
   voice->DecodeAvail += 4;
   voice->CurAddr = (voice->CurAddr + 1) & 0x3FFFF;
}

/* Take care not to trigger SPU IRQ for the next block before its decoding start. */
static void SPU_RunDecoder(SPU_Voice *voice, const uint32_t control)
{
   if(voice->DecodeAvail >= 11)
   {
      if(control & 0x40)
      {
         unsigned test_addr = (voice->CurAddr - 1) & 0x3FFFF;
         if(IRQAddr == test_addr || IRQAddr == (test_addr & 0x3FFF8))
         {
            IRQAsserted = true;
            IRQ_Assert(IRQ_SPU, IRQAsserted);
         }
      }
      return;
   }

   if((voice->CurAddr & 0x7) == 0)
   {
      /* Handle delayed flags from the previously-decoded block.
       *
       * NOTE: The timing of setting the BlockEnd bit here, and forcing ADSR envelope volume to 0, is a bit late.  (And I'm not sure if it should be done once
       * per decoded block, or more than once, but that's probably not something games would rely on, but we should test it anyway).
       *
       * Correctish timing can be achieved by moving this block of code up above voice->DecodeAvail >= 11, and sticking it inside an: if(voice->DecodeAvail <= 12),
       * though more tests are needed on the ADPCM decoding process as a whole before we should actually make such a change.  Additionally, we'd probably
       * have to separate the CurAddr = LoopAddr logic, so we don't generate spurious early SPU IRQs. */
      if(voice->DecodeFlags & 0x1)
      {
         voice->CurAddr = voice->LoopAddr & ~0x7;

         BlockEnd |= 1 << (voice - Voices);

         if(!(voice->DecodeFlags & 0x2))	/* Force enveloping to 0 if not "looping".  TODO: Should we reset the ADSR divider counter too? */
         {
            if(!(Noise_Mode & (1 << (voice - Voices))))
            {
               voice->ADSR.Phase = ADSR_RELEASE;
               voice->ADSR.EnvLevel = 0;
            }
         }
      }
   }

   if(control & 0x40)
   {
      unsigned test_addr = voice->CurAddr & 0x3FFFF;
      if(IRQAddr == test_addr || IRQAddr == (test_addr & 0x3FFF8))
      {
         IRQAsserted = true;
         IRQ_Assert(IRQ_SPU, IRQAsserted);
      }
   }

   if((voice->CurAddr & 0x7) == 0)
   {
      const uint16_t CV = SPURAM[voice->CurAddr];
      voice->DecodeShift = CV & 0xF;
      voice->DecodeWeight = (CV >> 4) & 0xF;
      voice->DecodeFlags = (CV >> 8) & 0xFF;

      if(voice->DecodeFlags & 0x4)
      {
         if(!voice->IgnoreSampLA)
            voice->LoopAddr = voice->CurAddr;
      }
      voice->CurAddr = (voice->CurAddr + 1) & 0x3FFFF;
   }

   /* Don't else this block; we need to ALWAYS decode 4 samples per call to SPU_RunDecoder() if DecodeAvail < 11, or else sample playback
    * at higher rates will fail horribly. */
   SPU_DecodeWord(voice);
}

static void SPU_CacheEnvelope(SPU_Voice *voice)
{
   uint32_t   raw    = voice->ADSRControl;
   SPU_ADSR *ADSR    = &voice->ADSR;
   int32_t     Sl    = (raw >> 0) & 0x0F;
   int32_t     Dr    = (raw >> 4) & 0x0F;
   int32_t     Ar    = (raw >> 8) & 0x7F;

   int32_t     Rr    = (raw >> 16) & 0x1F;
   int32_t     Sr    = (raw >> 22) & 0x7F;

   ADSR->AttackExp   = (bool)(raw & (1u << 15));
   ADSR->ReleaseExp  = (bool)(raw & (1u << 21));
   ADSR->SustainExp  = (bool)(raw & (1u << 31));
   ADSR->SustainDec  = (bool)(raw & (1u << 30));

   ADSR->AttackRate  = Ar;
   ADSR->DecayRate   = Dr << 2;
   ADSR->SustainRate = Sr;
   ADSR->ReleaseRate = Rr << 2;

   ADSR->SustainLevel = (Sl + 1) << 11;

   EnvStep[voice - Voices].level = ENV_STEP_NONE;
}

static void SPU_ResetEnvelope(SPU_Voice *voice)
{
   SPU_ADSR *ADSR = &voice->ADSR;

   ADSR->EnvLevel = 0;
   ADSR->Divider = 0;
   ADSR->Phase = ADSR_ATTACK;
}

static void SPU_ReleaseEnvelope(SPU_Voice *voice)
{
   SPU_ADSR *ADSR = &voice->ADSR;

   ADSR->Divider = 0;
   ADSR->Phase = ADSR_RELEASE;
}


static void SPU_FindEnvelopeStep(SPU_ADSR *ADSR, unsigned n)
{
   /* Defensively initialize - assert(0) in the default case below
    * is a no-op under -DNDEBUG, so without these initializers the
    * fall-through path would read uninitialized values. */
   int    increment    = 0;
   int    divinco      = 0;
   int16_t  uoflow_reset = 0;

   if(ADSR->Phase == ADSR_ATTACK && ADSR->EnvLevel == 0x7FFF)
      ADSR->Phase++;

   switch(ADSR->Phase)
   {
      default: assert(0);
               break;

      case ADSR_ATTACK:
               CalcVCDelta(0x7F, ADSR->AttackRate, ADSR->AttackExp, false, false, (int16_t)ADSR->EnvLevel, &increment, &divinco);
               uoflow_reset = 0x7FFF;
               break;

      case ADSR_DECAY:
               CalcVCDelta(0x1F << 2, ADSR->DecayRate, true, true, true, (int16_t)ADSR->EnvLevel, &increment, &divinco);
               uoflow_reset = 0;
               break;

      case ADSR_SUSTAIN:
               CalcVCDelta(0x7F, ADSR->SustainRate, ADSR->SustainExp, ADSR->SustainDec, ADSR->SustainDec, (int16_t)ADSR->EnvLevel, &increment, &divinco);
               uoflow_reset = ADSR->SustainDec ? 0 : 0x7FFF;
               break;

      case ADSR_RELEASE:
               CalcVCDelta(0x1F << 2, ADSR->ReleaseRate, ADSR->ReleaseExp, true, true, (int16_t)ADSR->EnvLevel, &increment, &divinco);
               uoflow_reset = 0;
               break;
   }

   EnvStep[n].level        = ADSR->EnvLevel;
   EnvStep[n].phase        = ADSR->Phase;
   EnvStep[n].increment    = increment;
   EnvStep[n].divinco      = (uint32_t)divinco;
   EnvStep[n].uoflow_reset = (uint16_t)uoflow_reset;

   /* A sustained note at its loudest, or one that has died away */
   {
      uint16_t next = (uint16_t)(ADSR->EnvLevel + increment);
      if(next & 0x8000)
         next = (uint16_t)uoflow_reset;
      EnvStep[n].still = next == (uint16_t)ADSR->EnvLevel
         && (ADSR->Phase == ADSR_SUSTAIN || ADSR->Phase == ADSR_RELEASE);
   }
}

/* The divider after n samples in which the level stays */
static INLINE uint32_t SPU_DividerAfter(uint32_t divider, const uint32_t step,
      uint32_t n)
{
   uint32_t first;

   if(divider + n * step <= 0x7FFF)
      return divider + n * step;
   first = (0x7FFF - divider) / step + 1;       /* 0 from there */
   return (n - first) % (0x7FFF / step + 1) * step;
}

static INLINE void SPU_RunEnvelope(SPU_Voice *voice, const unsigned n)
{
   SPU_ADSR *ADSR = &voice->ADSR;

   if(EnvStep[n].level != ADSR->EnvLevel || EnvStep[n].phase != ADSR->Phase)
      SPU_FindEnvelopeStep(ADSR, n);

   ADSR->Divider += EnvStep[n].divinco;
   if(ADSR->Divider & 0x8000)
   {
      const uint16_t prev_level = ADSR->EnvLevel;

      ADSR->Divider = 0;
      ADSR->EnvLevel += EnvStep[n].increment;

      if(ADSR->Phase == ADSR_ATTACK)
      {
         /* If previous the upper bit was 0, but now it's 1, handle overflow. */
         if(((prev_level ^ ADSR->EnvLevel) & ADSR->EnvLevel) & 0x8000)
            ADSR->EnvLevel = EnvStep[n].uoflow_reset;
      }
      else
      {
         if(ADSR->EnvLevel & 0x8000)
            ADSR->EnvLevel = EnvStep[n].uoflow_reset;
      }
      if(ADSR->Phase == ADSR_DECAY && (uint16_t)ADSR->EnvLevel < ADSR->SustainLevel)
         ADSR->Phase++;
   }
}

/* Each product is rounded down to one bit more than the result (nugget,
 * tests/spu/adpcm-decode). The buffer's first samples follow its last, so
 * the four are in a row from any place. */
static INLINE int32_t SPU_Interpolate(const int16_t *buf, const uint32_t pos,
      const uint32_t phase)
{
   const int16_t *fir = FIR_Table[phase >> 4];

#if defined(SPU_REVERB_SSE2)
   const __m128i in = _mm_loadl_epi64((const __m128i*)&buf[pos]);
   const __m128i by = _mm_loadl_epi64((const __m128i*)fir);
   __m128i v = _mm_srai_epi32(_mm_unpacklo_epi16(_mm_mullo_epi16(in, by),
            _mm_mulhi_epi16(in, by)), 14);
   v = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0xEE));
   v = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x55));
   return _mm_cvtsi128_si32(v) >> 1;
#elif defined(SPU_REVERB_NEON)
   const int32x4_t v = vshrq_n_s32(vmull_s16(vld1_s16(&buf[pos]), vld1_s16(fir)), 14);
   const int32x2_t h = vadd_s32(vget_low_s32(v), vget_high_s32(v));
   return vget_lane_s32(vpadd_s32(h, h), 0) >> 1;
#else
   return (((buf[pos] * fir[0]) >> 14)
         + ((buf[pos + 1] * fir[1]) >> 14)
         + ((buf[pos + 2] * fir[2]) >> 14)
         + ((buf[pos + 3] * fir[3]) >> 14)) >> 1;
#endif
}

#if defined(SPU_REVERB_SSE2)
#define SPU_TWO_AT_ONCE
/* Two samples' at once */
static INLINE void SPU_InterpolateTwo(const int16_t *buf, const uint32_t pos,
      const uint32_t phase, const uint32_t pos2, const uint32_t phase2,
      int32_t *first, int32_t *second)
{
   const __m128i in = _mm_unpacklo_epi64(
         _mm_loadl_epi64((const __m128i*)&buf[pos]),
         _mm_loadl_epi64((const __m128i*)&buf[pos2]));
   const __m128i by = _mm_unpacklo_epi64(
         _mm_loadl_epi64((const __m128i*)FIR_Table[phase >> 4]),
         _mm_loadl_epi64((const __m128i*)FIR_Table[phase2 >> 4]));
   const __m128i lo = _mm_mullo_epi16(in, by);
   const __m128i hi = _mm_mulhi_epi16(in, by);
   const __m128i a  = _mm_srai_epi32(_mm_unpacklo_epi16(lo, hi), 14);
   const __m128i b  = _mm_srai_epi32(_mm_unpackhi_epi16(lo, hi), 14);
   __m128i v        = _mm_add_epi32(_mm_unpacklo_epi64(a, b),
         _mm_unpackhi_epi64(a, b));
   v                = _mm_add_epi32(v, _mm_srli_epi64(v, 32));
   *first           = _mm_cvtsi128_si32(v) >> 1;
   *second          = _mm_cvtsi128_si32(_mm_unpackhi_epi64(v, v)) >> 1;
}
#elif defined(SPU_REVERB_NEON)
#define SPU_TWO_AT_ONCE
static INLINE void SPU_InterpolateTwo(const int16_t *buf, const uint32_t pos,
      const uint32_t phase, const uint32_t pos2, const uint32_t phase2,
      int32_t *first, int32_t *second)
{
   const int32x4_t a = vshrq_n_s32(vmull_s16(vld1_s16(&buf[pos]),
            vld1_s16(FIR_Table[phase >> 4])), 14);
   const int32x4_t b = vshrq_n_s32(vmull_s16(vld1_s16(&buf[pos2]),
            vld1_s16(FIR_Table[phase2 >> 4])), 14);
   const int32x2_t v = vpadd_s32(
         vadd_s32(vget_low_s32(a), vget_high_s32(a)),
         vadd_s32(vget_low_s32(b), vget_high_s32(b)));
   *first            = vget_lane_s32(v, 0) >> 1;
   *second           = vget_lane_s32(v, 1) >> 1;
}
#endif

static INLINE void SPU_CheckIRQAddr(uint32_t addr)
{
   if(SPUControl & 0x40)
   {
      if(IRQAddr != addr)
         return;

      IRQAsserted = true;
      IRQ_Assert(IRQ_SPU, IRQAsserted);
   }
}

static INLINE void SPU_WriteSPURAM(uint32_t addr, uint16_t value)
{
   SPU_CheckIRQAddr(addr);

   SPURAM[addr] = value;
}

static INLINE uint16_t SPU_ReadSPURAM(uint32_t addr)
{
   SPU_CheckIRQAddr(addr);
   return(SPURAM[addr]);
}

static INLINE int16_t ReverbSat(int32_t samp)
{
 if(samp > 32767)
  samp = 32767;
 else if(samp < -32768)
  samp = -32768;

 return(samp);
}

#define REVERB_NEG(samp) (((samp) == -32768) ? 0x7FFF : -(samp))

static INLINE uint32_t SPU_Get_Reverb_Offset(uint32_t in_offset, uint32_t cur, uint32_t wa)
{
 uint32_t offset = cur + (in_offset & 0x3FFFF);

 offset += wa & (0u - ((offset >> 18) & 1));
 offset &= 0x3FFFF;

 return(offset);
}

/* These are called only from the comb-filter body (SPU_RunReverbChannel), 14
 * times per channel step. The step's ReverbCur and ReverbWA, and whether the
 * SPU's interrupt and the writes are on, come from there: they stay in
 * registers, as no write to SPU RAM can change them. */
static INLINE int16_t SPU_RD_RVB(uint16_t raw_offs, int32_t extra_offs,
      uint32_t cur, uint32_t wa, const bool irq)
{
   const uint32_t addr = SPU_Get_Reverb_Offset((raw_offs << 2) + extra_offs, cur, wa);

   if(irq)
      SPU_CheckIRQAddr(addr);
   return SPURAM[addr];
}

static INLINE void SPU_WR_RVB(uint16_t raw_offs, int16_t sample,
      uint32_t cur, uint32_t wa, const bool irq, const bool wr)
{
   if(wr)
   {
      const uint32_t addr = SPU_Get_Reverb_Offset(raw_offs << 2, cur, wa);

      if(irq)
         SPU_CheckIRQAddr(addr);
      SPURAM[addr] = sample;
   }
}

/* The reverb resamplers are 20-tap int16xint16->int32 dot products, which map
 * cleanly onto a SIMD multiply-add reduction. The SIMD paths are bit-exact with
 * the scalar fallback (verified by fuzzing over the full int16 range): the sum
 * of |coefficient| times the maximum sample magnitude stays below INT32_MAX, so
 * no partial sum can overflow regardless of accumulation order, and integer
 * addition is associative absent overflow. The shift and saturation tail is kept
 * scalar so rounding/clamping is identical to the original. */

/* Zeroes optimized out; middle removed too(it's 16384) */
#if !defined(SPU_REVERB_SSE2) && !defined(SPU_REVERB_NEON)
static const int16_t ResampTable[20] =
{
 -1, 2, -10, 35, -103, 266, -616, 1332, -2960, 10246, 10246, -2960, 1332, -616, 266, -103, 35, -10, 2, -1,
};
#endif

#if defined(SPU_REVERB_SSE2) || defined(SPU_REVERB_NEON)
/* Zero-padded coefficient tables for the SIMD dot products. The 2244 table is
 * ResampTable padded to a multiple of 8 with zeroes. The 4422 table places each
 * coefficient at the even index of the sample it multiplies (src[i*2]) with
 * zeroes between, and folds the 0x4000 (16384) middle tap into the otherwise
 * unused odd index 19, so a single contiguous dot product reproduces both the
 * stride-2 sum and the middle tap of the scalar Reverb4422. */
static const int16_t ResampTable_2244[24] = {
 -1, 2, -10, 35, -103, 266, -616, 1332, -2960, 10246, 10246, -2960, 1332, -616, 266, -103, 35, -10, 2, -1, 0, 0, 0, 0
};
static const int16_t ResampTable_4422[40] = {
 -1, 0, 2, 0, -10, 0, 35, 0, -103, 0, 266, 0, -616, 0, 1332, 0, -2960, 0, 10246, 16384, 10246, 0, -2960, 0, 1332, 0, -616, 0, 266, 0, -103, 0, 35, 0, -10, 0, 2, 0, -1, 0
};
#endif

#if defined(SPU_REVERB_NEON)
static INLINE int32_t spu_reverb_neon_hadd(int32x4_t v)
{
   int32x2_t s = vadd_s32(vget_low_s32(v), vget_high_s32(v));
   s = vpadd_s32(s, s);
   return vget_lane_s32(s, 0);
}
#define SPU_REVERB_NEON_MAC8(acc, sp, cp) \
   do { \
      int16x8_t s_ = vld1q_s16(sp); \
      int16x8_t c_ = vld1q_s16(cp); \
      acc = vmlal_s16(acc, vget_low_s16(s_),  vget_low_s16(c_)); \
      acc = vmlal_s16(acc, vget_high_s16(s_), vget_high_s16(c_)); \
   } while (0)
#endif

static INLINE int32_t Reverb4422(const int16_t *src)
{
   int32_t out; /* 32-bits is adequate (it won't overflow). */
#if defined(SPU_REVERB_SSE2)
   __m128i acc = _mm_setzero_si128();
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src +  0)), _mm_loadu_si128((const __m128i*)(ResampTable_4422 +  0))));
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src +  8)), _mm_loadu_si128((const __m128i*)(ResampTable_4422 +  8))));
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src + 16)), _mm_loadu_si128((const __m128i*)(ResampTable_4422 + 16))));
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src + 24)), _mm_loadu_si128((const __m128i*)(ResampTable_4422 + 24))));
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src + 32)), _mm_loadu_si128((const __m128i*)(ResampTable_4422 + 32))));
   acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(1, 0, 3, 2)));
   acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(2, 3, 0, 1)));
   out = _mm_cvtsi128_si32(acc);
#elif defined(SPU_REVERB_NEON)
   int32x4_t acc = vdupq_n_s32(0);
   SPU_REVERB_NEON_MAC8(acc, src +  0, ResampTable_4422 +  0);
   SPU_REVERB_NEON_MAC8(acc, src +  8, ResampTable_4422 +  8);
   SPU_REVERB_NEON_MAC8(acc, src + 16, ResampTable_4422 + 16);
   SPU_REVERB_NEON_MAC8(acc, src + 24, ResampTable_4422 + 24);
   SPU_REVERB_NEON_MAC8(acc, src + 32, ResampTable_4422 + 32);
   out = spu_reverb_neon_hadd(acc);
#else
   unsigned i;
   out = 0;
   for (i = 0; i < 20; i++)
      out += ResampTable[i] * src[i * 2];

   /* Middle non-zero. */
   out += 0x4000 * src[19];
#endif

   out >>= 15;

   /* Saturate to signed 16-bit before returning to the reverb
    * downsample/upsample chain. */
   if      (out < -32768) out = -32768;
   else if (out >  32767) out =  32767;

   return out;
}

static INLINE int32_t Reverb2244(const int16_t *src)
{
   int32_t out; /* 32-bits is adequate (it won't overflow). */
#if defined(SPU_REVERB_SSE2)
   __m128i acc = _mm_setzero_si128();
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src +  0)), _mm_loadu_si128((const __m128i*)(ResampTable_2244 +  0))));
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src +  8)), _mm_loadu_si128((const __m128i*)(ResampTable_2244 +  8))));
   acc = _mm_add_epi32(acc, _mm_madd_epi16(_mm_loadu_si128((const __m128i*)(src + 16)), _mm_loadu_si128((const __m128i*)(ResampTable_2244 + 16))));
   acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(1, 0, 3, 2)));
   acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(2, 3, 0, 1)));
   out = _mm_cvtsi128_si32(acc);
#elif defined(SPU_REVERB_NEON)
   int32x4_t acc = vdupq_n_s32(0);
   SPU_REVERB_NEON_MAC8(acc, src +  0, ResampTable_2244 +  0);
   SPU_REVERB_NEON_MAC8(acc, src +  8, ResampTable_2244 +  8);
   SPU_REVERB_NEON_MAC8(acc, src + 16, ResampTable_2244 + 16);
   out = spu_reverb_neon_hadd(acc);
#else
   unsigned i;
   out = 0;
   for (i = 0; i < 20; i++)
      out += ResampTable[i] * src[i];
#endif

   out >>= 14;

   /* Saturate to signed 16-bit. Same role as Reverb4422 above. */
   if      (out < -32768) out = -32768;
   else if (out >  32767) out =  32767;

   return out;
}

static int32_t IIASM(const int16_t alpha, const int16_t insamp)
{
   if(MDFN_UNLIKELY(alpha == -32768))
   {
      if(insamp == -32768)
         return 0;
      return insamp * -65536;
   }

   return insamp * (32768 - alpha);
}

/* The reverb comb filter's arithmetic, in the two halves between which it
 * writes to SPU RAM: what the first writes the second may read. */
static INLINE void SPU_ReverbIIR(const unsigned lr, const int32_t downsampled,
      const int16_t src_a, const int16_t src_b,
      const int16_t last_a, const int16_t last_b,
      int16_t *iir_a, int16_t *iir_b)
{
   const int16_t alpha = regs.s.reverb.s.IIR_ALPHA;
   const int32_t in    = (downsampled * regs.s.reverb.s.IN_COEF[lr]) >> 14;
   const int16_t input_a = ReverbSat((((src_a * regs.s.reverb.s.IIR_COEF) >> 14) + in) >> 1);
   const int16_t input_b = ReverbSat((((src_b * regs.s.reverb.s.IIR_COEF) >> 14) + in) >> 1);

   *iir_a = ReverbSat((((input_a * alpha) >> 14) + (IIASM(alpha, last_a) >> 14)) >> 1);
   *iir_b = ReverbSat((((input_b * alpha) >> 14) + (IIASM(alpha, last_b) >> 14)) >> 1);
}

/* (returns the channel's output) */
static INLINE int16_t SPU_ReverbMix(const int16_t acc_a, const int16_t acc_b,
      const int16_t acc_c, const int16_t acc_d,
      const int16_t fb_a, const int16_t fb_b,
      int16_t *mix_a, int16_t *mix_b)
{
   const int32_t acc = ((acc_a * regs.s.reverb.s.ACC_COEF_A) >> 14) +
      ((acc_b * regs.s.reverb.s.ACC_COEF_B) >> 14) +
      ((acc_c * regs.s.reverb.s.ACC_COEF_C) >> 14) +
      ((acc_d * regs.s.reverb.s.ACC_COEF_D) >> 14);
   const int16_t mda = ReverbSat((acc + ((fb_a * REVERB_NEG(regs.s.reverb.s.FB_ALPHA)) >> 14)) >> 1);
   const int16_t mdb = ReverbSat(fb_a + ((((mda * regs.s.reverb.s.FB_ALPHA) >> 14) + ((fb_b * REVERB_NEG(regs.s.reverb.s.FB_X)) >> 14)) >> 1));

   *mix_a = mda;
   *mix_b = mdb;
   return ReverbSat(fb_b + ((mdb * regs.s.reverb.s.FB_X) >> 15));
}

/* A channel's output into its upsample ring buffer, at RvbResPos pos */
static INLINE void SPU_ReverbOut(const unsigned lr, const uint32_t pos,
      const int16_t out)
{
   RUSB[lr][(pos >> 1) | 0x20] = RUSB[lr][pos >> 1] = out;
   RUSB_Zero[lr] = out ? 0 : (RUSB_Zero[lr] < 32 ? RUSB_Zero[lr] + 1 : 32);
}

/* Run the reverb comb-filter algorithm for a single channel (lr), given that
   channel's 22050Hz downsampled input sample. Writes the resulting wet sample
   into the channel's upsample ring buffer at the current RvbResPos. Reads and
   writes the reverb work area relative to the current ReverbCur, so the caller
   must keep ReverbCur fixed across the Left and Right calls of one 22050Hz step
   and advance it once afterwards. */
static INLINE void SPU_RunReverbChannel(unsigned lr, int32_t downsampled,
      const bool irq)
{
   const uint32_t cur = ReverbCur;
   const uint32_t wa  = ReverbWA;
   const bool     wr  = (SPUControl & 0x80) != 0;
   int16_t a, b;

   {
      const int16_t src_a  = SPU_RD_RVB(regs.s.reverb.s.IIR_SRC_A[lr ^ 0], 0, cur, wa, irq);
      const int16_t src_b  = SPU_RD_RVB(regs.s.reverb.s.IIR_SRC_B[lr ^ 1], 0, cur, wa, irq);
      const int16_t last_a = SPU_RD_RVB(regs.s.reverb.s.IIR_DEST_A[lr], -1, cur, wa, irq);
      const int16_t last_b = SPU_RD_RVB(regs.s.reverb.s.IIR_DEST_B[lr], -1, cur, wa, irq);
      SPU_ReverbIIR(lr, downsampled, src_a, src_b, last_a, last_b, &a, &b);
   }

   SPU_WR_RVB(regs.s.reverb.s.IIR_DEST_A[lr], a, cur, wa, irq, wr);
   SPU_WR_RVB(regs.s.reverb.s.IIR_DEST_B[lr], b, cur, wa, irq, wr);

   {
      const int16_t acc_a = SPU_RD_RVB(regs.s.reverb.s.ACC_SRC_A[lr], 0, cur, wa, irq);
      const int16_t acc_b = SPU_RD_RVB(regs.s.reverb.s.ACC_SRC_B[lr], 0, cur, wa, irq);
      const int16_t acc_c = SPU_RD_RVB(regs.s.reverb.s.ACC_SRC_C[lr], 0, cur, wa, irq);
      const int16_t acc_d = SPU_RD_RVB(regs.s.reverb.s.ACC_SRC_D[lr], 0, cur, wa, irq);
      const int16_t fb_a  = SPU_RD_RVB(regs.s.reverb.s.MIX_DEST_A[lr] - regs.s.reverb.s.FB_SRC_A, 0, cur, wa, irq);
      const int16_t fb_b  = SPU_RD_RVB(regs.s.reverb.s.MIX_DEST_B[lr] - regs.s.reverb.s.FB_SRC_B, 0, cur, wa, irq);
      const int16_t out   = SPU_ReverbMix(acc_a, acc_b, acc_c, acc_d, fb_a, fb_b, &a, &b);

      SPU_WR_RVB(regs.s.reverb.s.MIX_DEST_A[lr], a, cur, wa, irq, wr);
      SPU_WR_RVB(regs.s.reverb.s.MIX_DEST_B[lr], b, cur, wa, irq, wr);
      SPU_ReverbOut(lr, RvbResPos, out);
   }
}

/* Take care to thoroughly test the reverb resampling code when modifying anything that uses RvbResPos. */
static void SPU_RunReverb(const int32_t* in, int32_t* out)
{
   unsigned lr;
   int32_t upsampled[2];

   upsampled[0] = upsampled[1] = 0;

   /* The reverb input is sampled at 44100Hz for both channels, so feed both
      downsample ring buffers every cycle regardless of which channel is being
      processed this cycle. */
   for(lr = 0; lr < 2; lr++)
   {
      RDSB[lr][RvbResPos | 0x00] = in[lr];
      RDSB[lr][RvbResPos | 0x40] = in[lr];	/* So we don't have to &/bounds check in our MAC loop */
      RDSB_Zero[lr] = in[lr] ? 0 : (RDSB_Zero[lr] < 64 ? RDSB_Zero[lr] + 1 : 64);
   }

   /* The reverb engine spends one 44100Hz cycle on the Left calculation and the
      next on the Right (L,R,L,R,...), rather than doing both at 22050Hz. Left is
      processed on odd cycles; Right on the following even cycle, so the Right
      downsample window includes the most recent input sample (a one-cycle
      inter-channel offset, as on hardware). Both channels of a 22050Hz step
      share ReverbCur, which advances once per step, after the Right calculation. */
   if(RvbResPos & 1)
   {
      int32_t downsampled = RDSB_Zero[0] == 64 ? 0
         : Reverb4422(&RDSB[0][(RvbResPos - 38) & 0x3F]);
      if(SPUControl & 0x40)
         SPU_RunReverbChannel(0, downsampled, true);
      else
         SPU_RunReverbChannel(0, downsampled, false);
   }
   else
   {
      int32_t downsampled = RDSB_Zero[1] == 64 ? 0
         : Reverb4422(&RDSB[1][(RvbResPos - 38) & 0x3F]);
      if(SPUControl & 0x40)
         SPU_RunReverbChannel(1, downsampled, true);
      else
         SPU_RunReverbChannel(1, downsampled, false);

      ReverbCur = (ReverbCur + 1) & 0x3FFFF;
      if(!ReverbCur)
         ReverbCur = ReverbWA;
   }

   /* Upsample both channels back to 44100Hz every cycle. A channel runs the
      interpolating FIR on its own fresh cycle and a middle-tap hold on the
      other channel's cycle (Left fresh on odd, Right fresh on even). */
   {
      const int16_t *srcL = &RUSB[0][((RvbResPos >> 1) - 19) & 0x1F];
      const int16_t *srcR = &RUSB[1][((RvbResPos >> 1) - 19) & 0x1F];

      if(RvbResPos & 1)
      {
         upsampled[0] = RUSB_Zero[0] == 32 ? 0 : Reverb2244(srcL);
         upsampled[1] = srcR[9];		/* Reverb 2244 (Middle non-zero) */
      }
      else
      {
         upsampled[0] = srcL[9];		/* Reverb 2244 (Middle non-zero) */
         upsampled[1] = RUSB_Zero[1] == 32 ? 0 : Reverb2244(srcR);
      }
   }

   RvbResPos = (RvbResPos + 1) & 0x3F;

   out[0] = upsampled[0];
   out[1] = upsampled[1];
}


/* n samples of it, as SPU_RunReverb() runs them one by one, where no address
 * of its work area goes over the area's end on the way, the SPU's interrupt
 * is off and the reverb's writes are on (SPU_RowApart) */
static void SPU_RunReverbRow(const int16_t *const in[2], int32_t *const out[2],
      const uint32_t n)
{
   uint32_t pos  = RvbResPos;
   uint32_t at   = 0;                  /* ReverbCur's steps so far */
   uint32_t s;
   unsigned lr;
   struct
   {
      uint16_t *src_a, *src_b, *dest_a, *dest_b, *last_a, *last_b;
      uint16_t *acc_a, *acc_b, *acc_c, *acc_d, *fb_a, *fb_b, *mix_a, *mix_b;
   } ch[2];

#define SPU_RVB_PTR(offs) \
   (&SPURAM[SPU_Get_Reverb_Offset((uint32_t)(offs), ReverbCur, ReverbWA)])
   for(lr = 0; lr < 2; lr++)
   {
      ch[lr].src_a  = SPU_RVB_PTR(regs.s.reverb.s.IIR_SRC_A[lr] << 2);
      ch[lr].src_b  = SPU_RVB_PTR(regs.s.reverb.s.IIR_SRC_B[lr ^ 1] << 2);
      ch[lr].dest_a = SPU_RVB_PTR(regs.s.reverb.s.IIR_DEST_A[lr] << 2);
      ch[lr].dest_b = SPU_RVB_PTR(regs.s.reverb.s.IIR_DEST_B[lr] << 2);
      ch[lr].last_a = SPU_RVB_PTR((regs.s.reverb.s.IIR_DEST_A[lr] << 2) - 1);
      ch[lr].last_b = SPU_RVB_PTR((regs.s.reverb.s.IIR_DEST_B[lr] << 2) - 1);
      ch[lr].acc_a  = SPU_RVB_PTR(regs.s.reverb.s.ACC_SRC_A[lr] << 2);
      ch[lr].acc_b  = SPU_RVB_PTR(regs.s.reverb.s.ACC_SRC_B[lr] << 2);
      ch[lr].acc_c  = SPU_RVB_PTR(regs.s.reverb.s.ACC_SRC_C[lr] << 2);
      ch[lr].acc_d  = SPU_RVB_PTR(regs.s.reverb.s.ACC_SRC_D[lr] << 2);
      ch[lr].fb_a   = SPU_RVB_PTR((uint16_t)(regs.s.reverb.s.MIX_DEST_A[lr]
               - regs.s.reverb.s.FB_SRC_A) << 2);
      ch[lr].fb_b   = SPU_RVB_PTR((uint16_t)(regs.s.reverb.s.MIX_DEST_B[lr]
               - regs.s.reverb.s.FB_SRC_B) << 2);
      ch[lr].mix_a  = SPU_RVB_PTR(regs.s.reverb.s.MIX_DEST_A[lr] << 2);
      ch[lr].mix_b  = SPU_RVB_PTR(regs.s.reverb.s.MIX_DEST_B[lr] << 2);
   }
#undef SPU_RVB_PTR

   for(s = 0; s < n; s++)
   {
      const uint32_t half = ((pos >> 1) - 19) & 0x1F;
      int32_t downsampled;
      int16_t a, b, wet;

      for(lr = 0; lr < 2; lr++)
      {
         const int16_t sample = in[lr][s];
         RDSB[lr][pos]        = sample;
         RDSB[lr][pos | 0x40] = sample;
         RDSB_Zero[lr] = sample ? 0
            : (RDSB_Zero[lr] < 64 ? RDSB_Zero[lr] + 1 : 64);
      }

      lr          = (pos & 1) ^ 1;
      downsampled = RDSB_Zero[lr] == 64 ? 0
         : Reverb4422(&RDSB[lr][(pos - 38) & 0x3F]);

      SPU_ReverbIIR(lr, downsampled, (int16_t)ch[lr].src_a[at],
            (int16_t)ch[lr].src_b[at], (int16_t)ch[lr].last_a[at],
            (int16_t)ch[lr].last_b[at], &a, &b);
      ch[lr].dest_a[at] = a;
      ch[lr].dest_b[at] = b;
      wet = SPU_ReverbMix((int16_t)ch[lr].acc_a[at], (int16_t)ch[lr].acc_b[at],
            (int16_t)ch[lr].acc_c[at], (int16_t)ch[lr].acc_d[at],
            (int16_t)ch[lr].fb_a[at], (int16_t)ch[lr].fb_b[at], &a, &b);
      ch[lr].mix_a[at] = a;
      ch[lr].mix_b[at] = b;
      SPU_ReverbOut(lr, pos, wet);
      at += lr;

      /* (the other channel's: its middle tap) */
      out[lr][s]     = RUSB_Zero[lr] == 32 ? 0 : Reverb2244(&RUSB[lr][half]);
      out[lr ^ 1][s] = RUSB[lr ^ 1][half + 9];
      pos            = (pos + 1) & 0x3F;
   }
   RvbResPos  = pos;
   ReverbCur += at;
}

/* Where a channel that writes nothing reads: its accumulators' four and what
 * is fed back, from ReverbCur */
static void SPU_ReverbReads(const unsigned lr, uint32_t at[6])
{
   at[0] = (uint32_t)regs.s.reverb.s.ACC_SRC_A[lr] << 2;
   at[1] = (uint32_t)regs.s.reverb.s.ACC_SRC_B[lr] << 2;
   at[2] = (uint32_t)regs.s.reverb.s.ACC_SRC_C[lr] << 2;
   at[3] = (uint32_t)regs.s.reverb.s.ACC_SRC_D[lr] << 2;
   at[4] = (uint32_t)(uint16_t)(regs.s.reverb.s.MIX_DEST_A[lr]
         - regs.s.reverb.s.FB_SRC_A) << 2;
   at[5] = (uint32_t)(uint16_t)(regs.s.reverb.s.MIX_DEST_B[lr]
         - regs.s.reverb.s.FB_SRC_B) << 2;
}

/* The same with the reverb's writes off: what its input comes to is written
 * nowhere, so it is only kept, and each address is found for itself, as a
 * game that has no reverb leaves the work area a few words long. heard:
 * whether out is wanted */
static void SPU_RunReverbDryRow(const int16_t *const in[2],
      int32_t *const out[2], const uint32_t n, const bool heard)
{
   const uint32_t wa = ReverbWA;
   uint32_t pos      = RvbResPos;
   uint32_t cur      = ReverbCur;
   uint32_t at[2][6];
   uint32_t s;
   unsigned lr;

   SPU_ReverbReads(0, at[0]);
   SPU_ReverbReads(1, at[1]);

   for(s = 0; s < n; s++)
   {
      const uint32_t half = ((pos >> 1) - 19) & 0x1F;
      int16_t a, b;

      for(lr = 0; lr < 2; lr++)
      {
         const int16_t sample = in[lr][s];
         RDSB[lr][pos]        = sample;
         RDSB[lr][pos | 0x40] = sample;
         RDSB_Zero[lr] = sample ? 0
            : (RDSB_Zero[lr] < 64 ? RDSB_Zero[lr] + 1 : 64);
      }

      lr = (pos & 1) ^ 1;
#define SPU_RVB_IN(i) ((int16_t)SPURAM[SPU_Get_Reverb_Offset(at[lr][i], cur, wa)])
      SPU_ReverbOut(lr, pos, SPU_ReverbMix(SPU_RVB_IN(0), SPU_RVB_IN(1),
               SPU_RVB_IN(2), SPU_RVB_IN(3), SPU_RVB_IN(4), SPU_RVB_IN(5),
               &a, &b));
#undef SPU_RVB_IN
      if(lr)
      {
         cur = (cur + 1) & 0x3FFFF;
         if(!cur)
            cur = wa;
      }

      if(heard)
      {
         out[lr][s]     = RUSB_Zero[lr] == 32 ? 0
            : Reverb2244(&RUSB[lr][half]);
         out[lr ^ 1][s] = RUSB[lr ^ 1][half + 9];
      }
      pos = (pos + 1) & 0x3F;
   }
   RvbResPos = pos;
   ReverbCur = cur;
}

static INLINE void SPU_RunNoise(void)
{
   const unsigned rf = ((SPUControl >> 8) & 0x3F);
   uint32_t NoiseDividerInc = (2 << (rf >> 2));
   uint32_t NoiseCounterInc = 4 + (rf & 0x3);

   if(rf >= 0x3C)
   {
      NoiseDividerInc = 0x8000;
      NoiseCounterInc = 8;
   }

   NoiseDivider += NoiseDividerInc;

   if(NoiseDivider & 0x8000)
   {
      NoiseDivider = 0;

      NoiseCounter += NoiseCounterInc;

      if(NoiseCounter & 0x8)
      {
         NoiseCounter &= 0x7;
         LFSR = (LFSR << 1) | (((LFSR >> 15) ^ (LFSR >> 12) ^ (LFSR >> 11) ^ (LFSR >> 10) ^ 1) & 1);
      }
   }
}

bool SPU_IRQEnabled(void)
{
   return (SPUControl & 0x40) != 0;
}

/* A sample's end, from what its voices came to: the CD's sound, the reverb,
 * the volume */
static void SPU_FinishSample(int32_t accum[2], int32_t accum_fv[2])
{
   /* Output of reverb processing. */
   int32_t reverb[2];
   unsigned lr;

   reverb[0] = reverb[1] = 0;

   /* "Mute" control doesn't seem to affect CD audio(though CD audio reverb wasn't tested...)
    * TODO: If we add sub-sample timing accuracy, see if it's checked for every channel at different times, or just once. */
   if(!(SPUControl & 0x4000))
   {
      accum[0] = 0;
      accum[1] = 0;
      accum_fv[0] = 0;
      accum_fv[1] = 0;
   }

   /* Get CD-DA. CDC_GetCDAudioSample wraps the AudioBuffer
    * position/freq probe and the GetCDAudio() call; both
    * channels are guaranteed written, with values clamped to
    * -32768..32767 (the historical contract from
    * PS_CDC::GetCDAudio). */
   {
      int32_t cda_raw[2];
      int32_t cdav[2];
      unsigned i;

      CDC_GetCDAudioSample(cda_raw);

      SPU_WriteSPURAM(CWA | 0x000, cda_raw[0]);
      SPU_WriteSPURAM(CWA | 0x200, cda_raw[1]);

      for(i = 0; i < 2; i++)
         cdav[i] = (cda_raw[i] * CDVol[i]) >> 15;

      if(SPUControl & 0x0001)
      {
         accum[0] += cdav[0];
         accum[1] += cdav[1];

         if(SPUControl & 0x0004)	/* TODO: Test this bit(and see if it is really dependent on bit0) */
         {
            accum_fv[0] += cdav[0];
            accum_fv[1] += cdav[1];
         }
      }
   }

   CWA = (CWA + 1) & 0x1FF;

   SPU_RunNoise();

   /* Saturate accum_fv (the reverb-input accumulator) to
    * signed 16-bit before feeding it to the reverb block. PS1
    * silicon clamps at this stage because the reverb engine
    * works on int16 samples internally. */
   if      (accum_fv[0] < -32768) accum_fv[0] = -32768;
   else if (accum_fv[0] >  32767) accum_fv[0] =  32767;
   if      (accum_fv[1] < -32768) accum_fv[1] = -32768;
   else if (accum_fv[1] >  32767) accum_fv[1] =  32767;

   SPU_RunReverb(accum_fv, reverb);

   /* Final per-sample mix:
    *   1. Add reverb contribution scaled by ReverbVol.
    *   2. Saturate the dry+wet accumulator to signed 16-bit.
    *   3. Apply the global volume sweep, saturating the
    *      result again to signed 16-bit (this is the "final
    *      output sample" before the resampler-headroom 75%
    *      attenuation).
    *   4. Write the attenuated sample directly to
    *      IntermediateBuffer.
    *
    * The historical `int32 output[2]` scratch lived between
    * steps 3 and 4; folding the post-volume-sweep value
    * straight into the IntermediateBuffer expression
    * eliminates that round-trip. The IntermediateBufferPos
    * overflow guard now covers the volume-sweep step too -
    * previously only the buffer write was guarded and the
    * sweep + clamp ran every sample even when the result was
    * about to be discarded. SPU_Sweep_ReadVolume is pure
    * (returns sweep->Current), so skipping it on the buffer-
    * full path is behaviour-preserving. */
   for (lr = 0; lr < 2; lr++)
   {
      accum[lr] += ((reverb[lr] * ReverbVol[lr]) >> 15);
      /* Saturate post-reverb mix to signed 16-bit. */
      if      (accum[lr] < -32768) accum[lr] = -32768;
      else if (accum[lr] >  32767) accum[lr] =  32767;
   }

   if (IntermediateBufferPos < 4096) /* Overflow might occur in some debugger use cases. */
   {
      for (lr = 0; lr < 2; lr++)
      {
         int32_t out = (accum[lr] * SPU_Sweep_ReadVolume(&GlobalSweep[lr])) >> 15;
         /* Saturate final output sample to signed 16-bit. */
         if      (out < -32768) out = -32768;
         else if (out >  32767) out =  32767;
         /* 75% attenuation for resampling headroom. */
         IntermediateBuffer[IntermediateBufferPos][lr] = (out * 3 + 2) >> 2;
      }

      IntermediateBufferPos++;
   }

   /* Clock global sweep */
   for(lr = 0; lr < 2; lr++)
   {
      if((GlobalSweep[lr].Control & 0x8000))
         SPU_Sweep_Clock(&GlobalSweep[lr]);
      else
         GlobalSweep[lr].Current = (GlobalSweep[lr].Control & 0x7FFF) << 1;
   }
}

/* One sample, voice after voice */
static void SPU_RunSample(void)
{
   /* xxx[0] = left, xxx[1] = right */

   /* Accumulated sound output. */
   int32_t accum[2];

   /* Accumulated sound output for reverb input */
   int32_t accum_fv[2];

   uint32_t PhaseModCache;
   uint32_t silent, pending;
   /* Only the processor writes these, never the voices */
   const uint32_t control = SPUControl;
   const uint32_t noise   = Noise_Mode;
   const uint32_t reverb_on = Reverb_Mode;
   const uint32_t key_on  = VoiceOn;
   const uint32_t key_off = VoiceOff;
   int voice_num;

   accum[0]    = accum[1]    = 0;
   accum_fv[0] = accum_fv[1] = 0;
   /* The historical `int32 output[2]` scratch array is gone -
    * its only role was to carry per-sample post-volume-sweep
    * output between the volume-sweep step and the
    * IntermediateBuffer write, both of which now live in the
    * same fused expression below. Saved 8 bytes of stack and
    * one round-trip to that stack location per sample. */

   PhaseModCache = FM_Mode & ~ 1;
   silent = (psx_spu_silent_voice_opt && !(SPUControl & 0x40))
      ? SilentVoices : 0;
   /*
    **
    ** 0x1F801DAE Notes and Conjecture:
    **   -------------------------------------------------------------------------------------
    **   |   15   14 | 13 | 12 | 11 | 10  | 9  | 8 |  7 |  6  | 5    4    3    2    1    0   |
    **   |      ?    | *13| ?  | ba | *10 | wrr|rdr| df |  is |      c                       |
    **   -------------------------------------------------------------------------------------
    **
    **	c - Appears to be delayed copy of lower 6 bits from 0x1F801DAA.
    **
    **     is - Interrupt asserted out status. (apparently not instantaneous status though...)
    **
    **     df - Related to (c & 0x30) == 0x20 or (c & 0x30) == 0x30, at least.
    **          0 = DMA busy(FIFO not empty when in DMA write mode?)?
    **	    1 = DMA ready?  Something to do with the FIFO?
    **
    **     rdr - SPU_Read(DMA read?) Ready?
    **
    **     wrr - SPU_Write(DMA write?) Ready?
    **
    **     *10 - Unknown.  Some sort of (FIFO?) busy status?(BIOS tests for this bit in places)
    **
    **     ba - Alternates between 0 and 1, even when SPUControl bit15 is 0; might be related to CD audio and voice 1 and 3 writing to SPU RAM.
    **
    **     *13 - Unknown, was set to 1 when testing with an SPU delay system reg value of 0x200921E1(test result might not be reliable, re-run).
    */
   regs.s.global.s.SPUStatus = SPUControl & 0x3F;
   regs.s.global.s.SPUStatus |= IRQAsserted ? 0x40 : 0x00;

   if(regs.Regs[0xD6] == 0x4)	/* TODO: Investigate more(case 0x2C in global regs r/w handler) */
      regs.s.global.s.SPUStatus |= (CWA & 0x100) ? 0x800 : 0x000;

   /* The voices with something to do: all but the silent ones, and the
    * silent voices 1 and 3, whose capture buffers are still written,
    * in voice order */
   pending = (~silent & 0xFFFFFFu) | (silent & 0xAu);
   for(voice_num = 0; pending; voice_num++, pending >>= 1)
   {
      SPU_Voice *voice = &Voices[voice_num];
      int32_t voice_pvs;
      int l, r;
      int lr;

      if (!(pending & 1))
         continue;
      if (silent & (1U << voice_num))
      {
         SPU_WriteSPURAM(0x400 | ((voice_num >> 1) * 0x200) | CWA, 0);
         continue;
      }

      /* A voice whose envelope has fully released contributes zero
       * to every accumulator, so the decoder, the interpolation
       * FIR, the envelope and the sweeps can be skipped wholesale -
       * BUT only when skipping it produces no observable side effect.
       *
       * A released voice that is still decoding a *looping* sample
       * keeps reaching loop-end blocks, and each one re-asserts this
       * voice's ENDX/block-end status bit (SPU_RunSample, BlockEnd |=
       * 1 << voice).  Games poll ENDX to tell when a (possibly silent)
       * streaming/looping voice has wrapped, to sequence the next
       * chunk - e.g. "Shockwave Assault" hangs its in-game FMV /
       * level-load forever waiting on an ENDX that never comes if the
       * looping voice is skipped, with the last buffer looping as a
       * loud locked tone (issue #965).  So require the voice to be
       * non-looping (DecodeFlags bit1 clear): such a voice already
       * consumed its single end block and will not assert ENDX again,
       * making the skip truly inert.
       *
       * The skip is also disabled while the SPU IRQ is enabled,
       * because the decoder's address walk must keep testing against
       * the IRQ address. */
      if (voice->ADSR.EnvLevel == 0 &&
          voice->ADSR.Phase == ADSR_RELEASE &&
          psx_spu_silent_voice_opt &&
          !(voice->DecodeFlags & 0x2) &&
          !voice->DecodePlayDelay &&
          !(control & 0x40) &&
          !(key_on & (1U << voice_num)) &&
          !(noise & (1 << voice_num)))
      {
         voice->PreLRSample = 0;
         SilentVoices |= 1U << voice_num;
         if(voice_num == 1 || voice_num == 3)
            SPU_WriteSPURAM(0x400 | ((voice_num >> 1) * 0x200) | CWA, 0);
         continue;
      }

      SilentVoices &= ~(1U << voice_num);
      voice->PreLRSample = 0;


      if(voice->DecodePlayDelay)
      {
         voice->IgnoreSampLA = false;
      }

      /* Decode new samples if necessary. */
      if(voice->DecodeAvail < 11 || (control & 0x40))
         SPU_RunDecoder(voice, control);


      if(noise & (1 << voice_num))
         voice_pvs = (int16_t)LFSR;
      else
      {
         voice_pvs = SPU_Interpolate(voice->DecodeBuffer,
               voice->DecodeReadPos, voice->CurPhase & 0xFFF);
      }

      voice_pvs = (voice_pvs * (int16_t)voice->ADSR.EnvLevel) >> 15;
      voice->PreLRSample = voice_pvs;

      if(voice_num == 1 || voice_num == 3)
      {
         int index = voice_num >> 1;

         SPU_WriteSPURAM(0x400 | (index * 0x200) | CWA, voice_pvs);
      }


      l = (voice_pvs * SPU_Sweep_ReadVolume(&voice->Sweep[0])) >> 15;
      r = (voice_pvs * SPU_Sweep_ReadVolume(&voice->Sweep[1])) >> 15;

      accum[0] += l;
      accum[1] += r;

      if(reverb_on & (1 << voice_num))
      {
         accum_fv[0] += l;
         accum_fv[1] += r;
      }

      /* Run sweep */
      for(lr = 0; lr < 2; lr++)
      {
         if((voice->Sweep[lr].Control & 0x8000))
            SPU_Sweep_Clock(&voice->Sweep[lr]);
         else
            voice->Sweep[lr].Current = (voice->Sweep[lr].Control & 0x7FFF) << 1;
      }

      /* Increment stuff */
      if(!voice->DecodePlayDelay)
      {
         unsigned phase_inc;

         /* Run enveloping */
         SPU_RunEnvelope(voice, voice_num);

         if(PhaseModCache & (1 << voice_num))
         {
            /* This old formula: phase_inc = (voice->Pitch * ((voice - 1)->PreLRSample + 0x8000)) >> 15;
             * is incorrect, as it does not handle carrier pitches >= 0x8000 properly. */
            phase_inc = voice->Pitch + (((int16_t)voice->Pitch * ((voice - 1)->PreLRSample)) >> 15);
         }
         else
            phase_inc = voice->Pitch;

         if(phase_inc > 0x3FFF)
            phase_inc = 0x3FFF;

         {
            const uint32_t tmp_phase = voice->CurPhase + phase_inc;
            const unsigned used = tmp_phase >> 12;

            voice->CurPhase = tmp_phase & 0xFFF;
            voice->DecodeAvail -= used;
            voice->DecodeReadPos = (voice->DecodeReadPos + used) & 0x1F;
         }
      }
      else
         voice->DecodePlayDelay--;

      if(key_off & (1U << voice_num))
      {
         if(voice->ADSR.Phase != ADSR_RELEASE)
         {
            /* TODO/FIXME:
             *  To fix all the missing notes in "Dragon Ball GT: Final Bout" music, !voice->DecodePlayDelay instead of
             *  voice->DecodePlayDelay < 3 is necessary, but that would cause the length of time for which the voice off is
             *  effectively ignored to be too long by about half a sample(rough test measurement).  That, combined with current
             *  CPU and DMA emulation timing inaccuracies(execution generally too fast), creates a significant risk of regressions
             *  in other games, so be very conservative for now.
             *
             *  Also, voice on should be ignored during the delay as well, but comprehensive tests are needed before implementing that
             *  due to some effects that appear to occur repeatedly during the delay on a PS1 but are currently only emulated as
             *  performed when the voice on is processed(e.g. curaddr = startaddr).
             * */
            if(voice->DecodePlayDelay < 3)
            {
               SPU_ReleaseEnvelope(voice);
            }
         }
      }

      if(key_on & (1U << voice_num))
      {
         SPU_ResetEnvelope(voice);

         voice->DecodeFlags = 0;
         voice->DecodeWritePos = 0;
         voice->DecodeReadPos = 0;
         voice->DecodeAvail = 0;
         voice->DecodePlayDelay = 4;

         BlockEnd &= ~(1 << voice_num);

         /* Weight/filter previous value initialization: */
         voice->DecodeM2 = 0;
         voice->DecodeM1 = 0;

         voice->CurPhase = 0;
         voice->CurAddr = voice->StartAddr & ~0x7;
         voice->IgnoreSampLA = false;
      }

      if(!(control & 0x8000))
      {
         voice->ADSR.Phase = ADSR_RELEASE;
         voice->ADSR.EnvLevel = 0;
      }
   }

   VoiceOff = 0;
   VoiceOn = 0;

   SPU_FinishSample(accum, accum_fv);
}

/* The most samples run voice by voice */
#define SPU_ROW_MAX 32

/* What the voices of a row of samples come to, and what they share */
static struct
{
   int32_t accum[2][SPU_ROW_MAX];
   int32_t accum_fv[2][SPU_ROW_MAX];
   int32_t out[SPU_ROW_MAX];       /* the voice before's, for its pitch */
   int16_t lfsr[SPU_ROW_MAX];
} SPU_Row;

/* Whether [a, a + an) and [b, b + bn) have a word in common */
#define SPU_MEET(a, an, b, bn) ((a) < (b) + (bn) && (b) < (a) + (an))

/* Whether a row of n samples can be run a voice at a time: nothing one of
 * them writes to SPU RAM (the capture buffers, the reverb) is read by
 * another in the row, in the order they would have been in or not */
static bool SPU_RowApart(const uint32_t n, const uint32_t silent)
{
   uint32_t written[8 + 4], read[24], steps = n / 2 + 1;
   unsigned i, k, writes = 0, reads = 0;
   const uint32_t cur = ReverbCur, wa = ReverbWA;

   for(i = 0; i < 4; i++)
      written[writes++] = i * 0x200 + CWA;

   if(!(SPUControl & 0x80))
   {
      /* The reverb only reads (SPU_RunReverbDryRow), from anywhere but the
       * capture buffers */
      uint32_t from[2][6], at = cur;
      SPU_ReverbReads(0, from[0]);
      SPU_ReverbReads(1, from[1]);
      for(k = 0; k < steps; k++)
      {
         for(i = 0; i < 6; i++)
            if(SPU_Get_Reverb_Offset(from[0][i], at, wa) < 0x800
                  || SPU_Get_Reverb_Offset(from[1][i], at, wa) < 0x800)
               return false;
         at = (at + 1) & 0x3FFFF;
         if(!at)
            at = wa;
      }
   }
   else
   {
      if(cur + steps > 0x3FFFF)
         return false;

#define SPU_RVB_AT(list, count, offs) \
      do { \
         const uint32_t first_ = SPU_Get_Reverb_Offset((offs), cur, wa); \
         if(SPU_Get_Reverb_Offset((offs), cur + steps, wa) != first_ + steps) \
            return false; \
         list[count++] = first_; \
      } while(0)

      for(i = 0; i < 2; i++)
      {
         SPU_RVB_AT(read, reads, regs.s.reverb.s.IIR_SRC_A[i] << 2);
         SPU_RVB_AT(read, reads, regs.s.reverb.s.IIR_SRC_B[i] << 2);
         SPU_RVB_AT(read, reads, (regs.s.reverb.s.IIR_DEST_A[i] << 2) - 1);
         SPU_RVB_AT(read, reads, (regs.s.reverb.s.IIR_DEST_B[i] << 2) - 1);
         SPU_RVB_AT(read, reads, regs.s.reverb.s.ACC_SRC_A[i] << 2);
         SPU_RVB_AT(read, reads, regs.s.reverb.s.ACC_SRC_B[i] << 2);
         SPU_RVB_AT(read, reads, regs.s.reverb.s.ACC_SRC_C[i] << 2);
         SPU_RVB_AT(read, reads, regs.s.reverb.s.ACC_SRC_D[i] << 2);
         SPU_RVB_AT(read, reads, (uint16_t)(regs.s.reverb.s.MIX_DEST_A[i]
                  - regs.s.reverb.s.FB_SRC_A) << 2);
         SPU_RVB_AT(read, reads, (uint16_t)(regs.s.reverb.s.MIX_DEST_B[i]
                  - regs.s.reverb.s.FB_SRC_B) << 2);
      }
      for(i = 0; i < reads; i++)
         for(k = 0; k < 4; k++)
            if(SPU_MEET(read[i], steps + 1, written[k], n))
               return false;

      for(i = 0; i < 2; i++)
      {
         SPU_RVB_AT(written, writes, regs.s.reverb.s.IIR_DEST_A[i] << 2);
         SPU_RVB_AT(written, writes, regs.s.reverb.s.IIR_DEST_B[i] << 2);
         SPU_RVB_AT(written, writes, regs.s.reverb.s.MIX_DEST_A[i] << 2);
         SPU_RVB_AT(written, writes, regs.s.reverb.s.MIX_DEST_B[i] << 2);
      }
      /* (the reverb and the capture buffers in one place: whose is last) */
      for(i = 4; i < writes; i++)
         for(k = 0; k < 4; k++)
            if(SPU_MEET(written[i], steps + 1, written[k], n))
               return false;
#undef SPU_RVB_AT
   }

   for(i = 0; i < 24; i++)
   {
      /* A sample decodes a word at most, and a block's first with it */
      const uint32_t words = 2 * n + 2;
      const uint32_t at = Voices[i].CurAddr, loop = Voices[i].LoopAddr & ~7u;

      if(silent & (1U << i))
         continue;
      if(at + words > 0x40000 || loop + words > 0x40000)
         return false;
      for(k = 0; k < writes; k++)
      {
         const uint32_t len = k < 4 ? n : steps + 1;
         if(SPU_MEET(at, words, written[k], len)
               || SPU_MEET(loop, words, written[k], len))
            return false;
      }
   }
   return true;
}

/* The voice's output times its volume at each sample, added to what the
 * voices before came to */
static INLINE void SPU_MixRow(int32_t *accum, const int16_t *out,
      const int16_t *volume, const uint32_t n)
{
   uint32_t s;
   for(s = 0; s < n; s++)
      accum[s] += (out[s] * volume[s]) >> 15;
}

/* The same where the output does not fit 16 bits (an envelope below 0, which
 * a program has written, or a loud sample's overshoot) */
static void SPU_MixRowWide(int32_t *accum, const int32_t *out,
      const int16_t *volume, const uint32_t n)
{
   uint32_t s;
   for(s = 0; s < n; s++)
      accum[s] += (out[s] * volume[s]) >> 15;
}

/* The volumes of n samples, the sweep going on */
static void SPU_SweepRow(SPU_Sweep *sweep, int16_t *volume, const uint32_t n)
{
   uint32_t s;

   volume[0] = SPU_Sweep_ReadVolume(sweep);
   if(sweep->Control & 0x8000)
   {
      SPU_Sweep_Clock(sweep);
      for(s = 1; s < n; s++)
      {
         volume[s] = SPU_Sweep_ReadVolume(sweep);
         SPU_Sweep_Clock(sweep);
      }
   }
   else
   {
      sweep->Current = (sweep->Control & 0x7FFF) << 1;
      {
         const int16_t still = SPU_Sweep_ReadVolume(sweep);
         for(s = 1; s < n; s++)
            volume[s] = still;
      }
   }
}

/* n samples of a voice, as SPU_RunSample() runs them one by one, with the
 * SPU's interrupt off and no key pressed or let go: what the voice gives,
 * then its volumes. */
static void SPU_RunVoiceRow(const unsigned voice_num, const uint32_t n)
{
   SPU_Voice *voice    = &Voices[voice_num];
   SPU_ADSR *ADSR      = &voice->ADSR;
   const uint32_t bit  = 1U << voice_num;
   const uint32_t control = SPUControl;
   const bool noise    = (Noise_Mode & bit) != 0;
   const bool reverb   = (Reverb_Mode & bit) != 0;
   const bool modulated = (FM_Mode & ~1u & bit) != 0;
   const bool may_rest = psx_spu_silent_voice_opt && !noise;
   const int16_t *buf  = voice->DecodeBuffer;
   int32_t *out        = SPU_Row.out;
   int16_t narrow[SPU_ROW_MAX];
   int32_t wide        = 0;
   const uint32_t pitch = voice->Pitch > 0x3FFF ? 0x3FFF : voice->Pitch;
   uint32_t phase      = voice->CurPhase & 0xFFF;
   uint32_t avail      = voice->DecodeAvail;
   uint32_t pos        = voice->DecodeReadPos;
   uint32_t s          = 0;
   uint32_t live;
   unsigned lr;

   SilentVoices &= ~bit;

   while(s < n)
   {
      int32_t pvs;

      if(ADSR->EnvLevel == 0 && may_rest && ADSR->Phase == ADSR_RELEASE
            && !(voice->DecodeFlags & 0x2) && !voice->DecodePlayDelay)
      {
         SilentVoices |= bit;
         break;
      }

      if(voice->DecodePlayDelay)
         voice->IgnoreSampLA = false;

      if(avail < 11)
      {
         voice->DecodeAvail = avail;
         SPU_RunDecoder(voice, control);
         avail = voice->DecodeAvail;
      }

      /* The samples up to where the level changes or there is a word to
       * decode have nothing more to them */
      if(!voice->DecodePlayDelay && (control & 0x8000) && !noise && !modulated)
      {
         const int32_t level = (int16_t)ADSR->EnvLevel;
         uint32_t left = n - s, step;

         if(EnvStep[voice_num].level != ADSR->EnvLevel
               || EnvStep[voice_num].phase != ADSR->Phase)
            SPU_FindEnvelopeStep(ADSR, voice_num);
         step = EnvStep[voice_num].divinco;

         if(EnvStep[voice_num].still)
            ;
         else if(ADSR->Divider + step > 0x7FFF)
            left = 0;
         else if(ADSR->Divider + left * step > 0x7FFF)
            left = (0x7FFF - ADSR->Divider) / step;

         /* (the decoder has just let it fall silent: this is its last) */
         if(left > 1 && level == 0 && may_rest && ADSR->Phase == ADSR_RELEASE
               && !(voice->DecodeFlags & 0x2))
            left = 1;

         if(left)
         {
            const uint32_t first = s, end = s + left;
            do
            {
#ifdef SPU_TWO_AT_ONCE
               /* The next one too, if no word is decoded before it */
               const uint32_t next = phase + pitch;
               if(s + 1 < end && avail - (next >> 12) >= 11)
               {
                  const uint32_t pos2 = (pos + (next >> 12)) & 0x1F;
                  int32_t one, two;
                  SPU_InterpolateTwo(buf, pos, phase, pos2, next & 0xFFF,
                        &one, &two);
                  out[s++] = (one * level) >> 15;
                  avail   -= next >> 12;
                  pos      = pos2;
                  phase    = next & 0xFFF;
                  out[s++] = (two * level) >> 15;
               }
               else
#endif
               out[s++] = (SPU_Interpolate(buf, pos, phase) * level) >> 15;
               phase += pitch;
               avail -= phase >> 12;
               pos    = (pos + (phase >> 12)) & 0x1F;
               phase &= 0xFFF;

               if(avail < 11 && s < end)
               {
                  /* (a block's first word has more to it) */
                  if(!(voice->CurAddr & 7))
                     break;
                  SPU_DecodeWord(voice);
                  avail += 4;
               }
            } while(s < end);
            ADSR->Divider = SPU_DividerAfter(ADSR->Divider, step, s - first);
            continue;
         }
      }

      pvs = noise ? SPU_Row.lfsr[s] : SPU_Interpolate(buf, pos, phase);
      pvs = (pvs * (int16_t)ADSR->EnvLevel) >> 15;

      if(!voice->DecodePlayDelay)
      {
         unsigned phase_inc = voice->Pitch;

         SPU_RunEnvelope(voice, voice_num);

         /* (out has the voice before's still) */
         if(modulated)
            phase_inc += ((int16_t)voice->Pitch * out[s]) >> 15;
         if(phase_inc > 0x3FFF)
            phase_inc = 0x3FFF;

         phase += phase_inc;
         avail -= phase >> 12;
         pos    = (pos + (phase >> 12)) & 0x1F;
         phase &= 0xFFF;
      }
      else
         voice->DecodePlayDelay--;

      if(!(control & 0x8000))
      {
         ADSR->Phase    = ADSR_RELEASE;
         ADSR->EnvLevel = 0;
      }

      out[s++] = pvs;
   }

   live = s;
   for(; s < n; s++)
      out[s] = 0;

   voice->PreLRSample   = out[n - 1];
   voice->CurPhase      = phase;
   voice->DecodeAvail   = avail;
   voice->DecodeReadPos = pos;

   for(s = 0; s < n; s++)
   {
      narrow[s] = (int16_t)out[s];
      wide     |= narrow[s] ^ out[s];
   }

   if(voice_num == 1 || voice_num == 3)
      memcpy(&SPURAM[0x400 | ((voice_num >> 1) * 0x200) | CWA], narrow,
            n * sizeof(narrow[0]));

   if(!live)
      return;

   for(lr = 0; lr < 2; lr++)
   {
      SPU_Sweep *sweep = &voice->Sweep[lr];
      int16_t volume[SPU_ROW_MAX];

      SPU_SweepRow(sweep, volume, live);

      if(wide)
      {
         SPU_MixRowWide(SPU_Row.accum[lr], out, volume, live);
         if(reverb)
            SPU_MixRowWide(SPU_Row.accum_fv[lr], out, volume, live);
      }
      else
      {
         SPU_MixRow(SPU_Row.accum[lr], narrow, volume, live);
         if(reverb)
            SPU_MixRow(SPU_Row.accum_fv[lr], narrow, volume, live);
      }
   }
}

static INLINE int32_t SPU_Sat16(int32_t v)
{
   return v < -32768 ? -32768 : v > 32767 ? 32767 : v;
}

/* The row's end, as SPU_FinishSample() has it for a sample */
static void SPU_FinishRow(const uint32_t n)
{
   int16_t wet_in[2][SPU_ROW_MAX];
   int32_t wet[2][SPU_ROW_MAX];
   int16_t volume[SPU_ROW_MAX];
   const int16_t *in[2];
   int32_t *out[2];
   uint32_t s, room;
   unsigned lr;

   if(!(SPUControl & 0x4000))
   {
      memset(SPU_Row.accum, 0, sizeof(SPU_Row.accum));
      memset(SPU_Row.accum_fv, 0, sizeof(SPU_Row.accum_fv));
   }

   for(s = 0; s < n; s++)
   {
      int32_t cda_raw[2];

      CDC_GetCDAudioSample(cda_raw);

      for(lr = 0; lr < 2; lr++)
      {
         SPURAM[(lr * 0x200) | (CWA + s)] = cda_raw[lr];
         if((SPUControl & 0x0001) && cda_raw[lr])
         {
            const int32_t cdav = (cda_raw[lr] * CDVol[lr]) >> 15;
            SPU_Row.accum[lr][s] += cdav;
            if(SPUControl & 0x0004)
               SPU_Row.accum_fv[lr][s] += cdav;
         }
      }
   }
   CWA = (CWA + n) & 0x1FF;

   for(lr = 0; lr < 2; lr++)
   {
      for(s = 0; s < n; s++)
         wet_in[lr][s] = SPU_Sat16(SPU_Row.accum_fv[lr][s]);
      in[lr]  = wet_in[lr];
      out[lr] = wet[lr];
   }
   {
      const bool heard = ReverbVol[0] || ReverbVol[1];
      if(!heard)
         memset(wet, 0, sizeof(wet));
      if(SPUControl & 0x80)
         SPU_RunReverbRow(in, out, n);
      else
         SPU_RunReverbDryRow(in, out, n, heard);
   }

   room = IntermediateBufferPos < 4096 ? 4096 - IntermediateBufferPos : 0;
   if(room > n)
      room = n;
   for(lr = 0; lr < 2; lr++)
   {
      const int32_t level = ReverbVol[lr];
      SPU_SweepRow(&GlobalSweep[lr], volume, n);
      for(s = 0; s < room; s++)
      {
         const int32_t mix = SPU_Sat16(SPU_Row.accum[lr][s]
               + ((wet[lr][s] * level) >> 15));
         const int32_t v   = SPU_Sat16((mix * volume[s]) >> 15);
         IntermediateBuffer[IntermediateBufferPos + s][lr] = (v * 3 + 2) >> 2;
      }
   }
   IntermediateBufferPos += room;
}

/* n samples, a voice at a time */
static void SPU_RunRow(const uint32_t n, const uint32_t silent)
{
   uint32_t s;
   unsigned i;

   memset(SPU_Row.accum, 0, sizeof(SPU_Row.accum));
   memset(SPU_Row.accum_fv, 0, sizeof(SPU_Row.accum_fv));
   for(s = 0; s < n; s++)
   {
      SPU_Row.lfsr[s] = (int16_t)LFSR;
      SPU_RunNoise();
   }

   regs.s.global.s.SPUStatus = SPUControl & 0x3F;
   regs.s.global.s.SPUStatus |= IRQAsserted ? 0x40 : 0x00;
   if(regs.Regs[0xD6] == 0x4)
      regs.s.global.s.SPUStatus |= ((CWA + n - 1) & 0x100) ? 0x800 : 0x000;

   for(i = 0; i < 24; i++)
   {
      if(!(silent & (1U << i)))
      {
         SPU_RunVoiceRow(i, n);
         continue;
      }
      /* (what the next one's pitch would be moved by) */
      if((FM_Mode >> 1) & (1U << i))
         for(s = 0; s < n; s++)
            SPU_Row.out[s] = 0;
      if(i == 1 || i == 3)
         memset(&SPURAM[0x400 | ((i >> 1) * 0x200) | CWA], 0,
               n * sizeof(SPURAM[0]));
   }

   SPU_FinishRow(n);
}

int32_t SPU_UpdateFromCDC(int32_t clocks)
{
   int32_t sample_clocks = 0;

   clock_divider -= clocks;

   while(clock_divider <= 0)
   {
      clock_divider += spu_samples*768;
      sample_clocks += spu_samples;
   }

   while(sample_clocks > 1)
   {
      const uint32_t silent = psx_spu_silent_voice_opt ? SilentVoices : 0;
      uint32_t n = sample_clocks < SPU_ROW_MAX ? sample_clocks : SPU_ROW_MAX;

      /* (to the end of the capture buffers at most) */
      if(n > 0x200 - CWA)
         n = 0x200 - CWA;
      if((SPUControl & 0x40) || VoiceOn || VoiceOff || n < 2
            || !SPU_RowApart(n, silent))
      {
         SPU_RunSample();
         n = 1;
      }
      else
         SPU_RunRow(n, silent);
      sample_clocks -= n;
   }
   if(sample_clocks > 0)
      SPU_RunSample();

   return clock_divider;
}

  void SPU_WriteDMA(uint32_t V)
{
   SPU_WriteSPURAM(RWAddr, V);
   RWAddr = (RWAddr + 1) & 0x3FFFF;

   SPU_WriteSPURAM(RWAddr, V >> 16);
   RWAddr = (RWAddr + 1) & 0x3FFFF;


   SPU_CheckIRQAddr(RWAddr);
}

  uint32_t SPU_ReadDMA(void)
{
   uint32_t ret = (uint16_t)SPU_ReadSPURAM(RWAddr);
   RWAddr = (RWAddr + 1) & 0x3FFFF;

   ret |= (uint32_t)(uint16_t)SPU_ReadSPURAM(RWAddr) << 16;
   RWAddr = (RWAddr + 1) & 0x3FFFF;

   SPU_CheckIRQAddr(RWAddr);


   return(ret);
}

/*
 * External API for the SPU module. The public functions
 * (SPU_Power / SPU_Write / SPU_Read / etc.) are defined directly
 * earlier in this file as plain free functions operating on the
 * file-scope state - no forwarder indirection.
 *
 * SPU_Init clears every piece of mutable state to a known-zero
 * value (matching what `new PS_SPU()` did historically: ctor
 * left everything as default-constructed POD plus zeroed the
 * IntermediateBuffer; Power then took it from there). SPU_Kill is
 * a no-op now that there's no heap allocation - retained as a
 * stable lifecycle hook so libretro.cpp's teardown sequence
 * doesn't change shape.
 */
void SPU_Init(void)
{
   SPU_ForgetEnvelopes();
   memset(Voices, 0, sizeof(Voices));
   memset(GlobalSweep, 0, sizeof(GlobalSweep));
   memset(&regs, 0, sizeof(regs));
   memset(AuxRegs, 0, sizeof(AuxRegs));
   memset(RDSB, 0, sizeof(RDSB));
   memset(RUSB, 0, sizeof(RUSB));
   RDSB_Zero[0] = RDSB_Zero[1] = RUSB_Zero[0] = RUSB_Zero[1] = 0;
   memset(SPURAM, 0, sizeof(SPURAM));
   NoiseDivider = 0;
   NoiseCounter = 0;
   LFSR = 0;
   FM_Mode = 0;
   Noise_Mode = 0;
   Reverb_Mode = 0;
   ReverbWA = 0;
   ReverbVol[0] = ReverbVol[1] = 0;
   CDVol[0] = CDVol[1] = 0;
   ExternVol[0] = ExternVol[1] = 0;
   IRQAddr = 0;
   RWAddr = 0;
   SPUControl = 0;
   VoiceOn = 0;
   VoiceOff = 0;
   BlockEnd = 0;
   CWA = 0;
   RvbResPos = 0;
   ReverbCur = 0;
   IRQAsserted = false;
   clock_divider = 0;

   IntermediateBufferPos = 0;
   memset(IntermediateBuffer, 0, sizeof(IntermediateBuffer));
}

  void SPU_Kill(void)
{
}

  void SPU_Write(int32_t timestamp, uint32_t A, uint16_t V)
{
   A &= 0x3FF;
   SilentVoices = 0;

   if(A >= 0x200)
   {
      if(A < 0x260)
      {
         SPU_Voice *voice = &Voices[(A - 0x200) >> 2];
         SPU_Sweep_WriteVolume(&voice->Sweep[(A & 2) >> 1], V);
      }
      else if(A < 0x280)
         AuxRegs[(A & 0x1F) >> 1] = V;

      return;
   }

   if(A < 0x180)
   {
      SPU_Voice *voice = &Voices[A >> 4];

      switch(A & 0xF)
      {
         case 0x00:
         case 0x02:
            SPU_Sweep_WriteControl(&voice->Sweep[(A & 2) >> 1], V);
            break;
         case 0x04:
            voice->Pitch = V;
            break;
         case 0x06:
            voice->StartAddr = (V << 2) & 0x3FFFF;
            break;
         case 0x08:
            voice->ADSRControl &= 0xFFFF0000;
            voice->ADSRControl |= V;
            SPU_CacheEnvelope(voice);
            break;
         case 0x0A:
            voice->ADSRControl &= 0x0000FFFF;
            voice->ADSRControl |= V << 16;
            SPU_CacheEnvelope(voice);
            break;
         case 0x0C:
            voice->ADSR.EnvLevel = V;
            break;
         case 0x0E:
            voice->LoopAddr = (V << 2) & 0x3FFFF;
            voice->IgnoreSampLA = true;
            break;
      }
   }
   else
   {
      switch(A & 0x7F)
      {
         case 0x00:
         case 0x02: SPU_Sweep_WriteControl(&GlobalSweep[(A & 2) >> 1], V);
                    break;

         case 0x04: ReverbVol[0] = (int16_t)V;
                    break;

         case 0x06: ReverbVol[1] = (int16_t)V;
                    break;

                    /* Voice ON and OFF: taken at the next sample. A write
                     * replaces what the last one left, as on the console,
                     * where a game's writes are a sample apart. With the
                     * CPU overclocked several may come within one sample,
                     * and each would undo the one before: a game keying
                     * its voices off one by one would leave all but the
                     * last playing. There each adds its voices, so every
                     * one the game asked for is taken at the next sample */
         case 0x08: if (!psx_overclock_factor)
                       VoiceOn &= 0xFFFF0000;
                    VoiceOn |= V << 0;
                    break;

         case 0x0a: if (!psx_overclock_factor)
                       VoiceOn &= 0x0000FFFF;
                    VoiceOn |= (V & 0xFF) << 16;
                    break;

         case 0x0c: if (!psx_overclock_factor)
                       VoiceOff &= 0xFFFF0000;
                    VoiceOff |= V << 0;
                    break;

         case 0x0e: if (!psx_overclock_factor)
                       VoiceOff &= 0x0000FFFF;
                    VoiceOff |= (V & 0xFF) << 16;
                    break;

         case 0x10: FM_Mode &= 0xFFFF0000;
                    FM_Mode |= V << 0;
                    break;

         case 0x12: FM_Mode &= 0x0000FFFF;
                    FM_Mode |= (V & 0xFF) << 16;
                    break;

         case 0x14: Noise_Mode &= 0xFFFF0000;
                    Noise_Mode |= V << 0;
                    break;

         case 0x16: Noise_Mode &= 0x0000FFFF;
                    Noise_Mode |= (V & 0xFF) << 16;
                    break;

         case 0x18: Reverb_Mode &= 0xFFFF0000;
                    Reverb_Mode |= V << 0;
                    break;

         case 0x1A: Reverb_Mode &= 0x0000FFFF;
                    Reverb_Mode |= (V & 0xFF) << 16;
                    break;

         case 0x1C: BlockEnd &= 0xFFFF0000;
                    BlockEnd |= V << 0;
                    break;

         case 0x1E: BlockEnd &= 0x0000FFFF;
                    BlockEnd |= V << 16;
                    break;

         case 0x22: ReverbWA = (V << 2) & 0x3FFFF;
                    ReverbCur = ReverbWA;
                    break;

         case 0x24:
                    IRQAddr = (V << 2) & 0x3FFFF;
                    SPU_CheckIRQAddr(RWAddr);
                    break;

         case 0x26:
                    RWAddr = (V << 2) & 0x3FFFF;	      
                    SPU_CheckIRQAddr(RWAddr);
                    break;

         case 0x28: SPU_WriteSPURAM(RWAddr, V);
                    RWAddr = (RWAddr + 1) & 0x3FFFF;
                    SPU_CheckIRQAddr(RWAddr);
                    break;

         case 0x2A: 

                    SPUControl = V;
                    if(!(V & 0x40))
                    {
                       IRQAsserted = false;
                       IRQ_Assert(IRQ_SPU, IRQAsserted);
                    }
                    else  /* any sample can make it */
                       PSX_EventLazy(PSX_EVENT_CDC, false, 0);
                    SPU_CheckIRQAddr(RWAddr);
                    break;

         case 0x2C: 
                    break;

         case 0x30: CDVol[0] = (int16_t)V;
                    break;

         case 0x32: CDVol[1] = (int16_t)V;
                    break;

         case 0x34: ExternVol[0] = (int16_t)V;
                    break;

         case 0x36: ExternVol[1] = (int16_t)V;
                    break;

         case 0x38:
         case 0x3A: SPU_Sweep_WriteVolume(&GlobalSweep[(A & 2) >> 1], V);
                    break;
      }
   }

   regs.Regs[(A & 0x1FF) >> 1] = V;
}

  uint16_t SPU_Read(int32_t timestamp, uint32_t A)
{
   A &= 0x3FF;

   if(A >= 0x200)
   {
      if(A < 0x260)
      {
         SPU_Voice *voice = &Voices[(A - 0x200) >> 2];
         return SPU_Sweep_ReadVolume(&voice->Sweep[(A & 2) >> 1]);
      }
      else if(A < 0x280)
         return(AuxRegs[(A & 0x1F) >> 1]);

      return(0xFFFF);
   }


   if(A < 0x180)
   {
      SPU_Voice *voice = &Voices[A >> 4];

      switch(A & 0xF)
      {
         case 0x0C:
            return(voice->ADSR.EnvLevel);
         case 0x0E:
            return(voice->LoopAddr >> 2);
      }
   }
   else
   {
      switch(A & 0x7F)
      {
         case 0x1C:
            return(BlockEnd);
         case 0x1E:
            return(BlockEnd >> 16);
         case 0x26:
            break;
         case 0x28:
            {
               uint16_t ret = SPU_ReadSPURAM(RWAddr);

               RWAddr = (RWAddr + 1) & 0x3FFFF;
               SPU_CheckIRQAddr(RWAddr);

               return (ret);
            }

         case 0x2a:
            return(SPUControl);

            /* FIXME: What is this used for? */
         case 0x3C:
            return(0);
         case 0x38:
         case 0x3A:
            return(SPU_Sweep_ReadVolume(&GlobalSweep[(A & 2) >> 1]));
      }
   }

   return(regs.Regs[(A & 0x1FF) >> 1]);
}

  int SPU_StateAction(StateMem *sm, int load, int data_only)
{
   static SFORMAT StateRegs[] =
   {
#define SFSWEEP(r) SFVAR((r).Control),	\
      SFVAR((r).Current),	\
      SFVAR((r).Divider)

#define SFVOICE(n) SFARRAY16(&Voices[n].DecodeBuffer[0], 0x20),	\
      SFVAR(Voices[n].DecodeM2),											\
      SFVAR(Voices[n].DecodeM1),											\
      SFVAR(Voices[n].DecodePlayDelay),										\
      SFVAR(Voices[n].DecodeWritePos),										\
      SFVAR(Voices[n].DecodeReadPos),										\
      SFVAR(Voices[n].DecodeAvail),										\
      SFVAR(Voices[n].DecodeShift),										\
      SFVAR(Voices[n].DecodeWeight),										\
      SFVAR(Voices[n].DecodeFlags),										\
      SFVAR(Voices[n].IgnoreSampLA),										\
      \
      SFSWEEP(Voices[n].Sweep[0]),											\
      SFSWEEP(Voices[n].Sweep[1]),											\
      \
      SFVAR(Voices[n].Pitch),											\
      SFVAR(Voices[n].CurPhase),											\
      \
      SFVAR(Voices[n].StartAddr),											\
      SFVAR(Voices[n].CurAddr),											\
      SFVAR(Voices[n].ADSRControl),										\
      SFVAR(Voices[n].LoopAddr),											\
      SFVAR(Voices[n].PreLRSample),										\
      \
      SFVAR(Voices[n].ADSR.EnvLevel),										\
      SFVAR(Voices[n].ADSR.Divider),										\
      SFVAR(Voices[n].ADSR.Phase),											\
      \
      SFVAR(Voices[n].ADSR.AttackExp),										\
      SFVAR(Voices[n].ADSR.SustainExp),										\
      SFVAR(Voices[n].ADSR.SustainDec),										\
      SFVAR(Voices[n].ADSR.ReleaseExp),										\
      \
      SFVAR(Voices[n].ADSR.AttackRate),										\
      SFVAR(Voices[n].ADSR.DecayRate),										\
      SFVAR(Voices[n].ADSR.SustainRate),										\
      SFVAR(Voices[n].ADSR.ReleaseRate),										\
      \
      SFVAR(Voices[n].ADSR.SustainLevel)

      SFVOICE(0),
      SFVOICE(1),
      SFVOICE(2),
      SFVOICE(3),
      SFVOICE(4),
      SFVOICE(5),
      SFVOICE(6),
      SFVOICE(7),
      SFVOICE(8),
      SFVOICE(9),
      SFVOICE(10),
      SFVOICE(11),
      SFVOICE(12),
      SFVOICE(13),
      SFVOICE(14),
      SFVOICE(15),
      SFVOICE(16),
      SFVOICE(17),
      SFVOICE(18),
      SFVOICE(19),
      SFVOICE(20),
      SFVOICE(21),
      SFVOICE(22),
      SFVOICE(23),
#undef SFVOICE

      SFVAR(NoiseDivider),
      SFVAR(NoiseCounter),
      SFVAR(LFSR),

      SFVAR(FM_Mode),
      SFVAR(Noise_Mode),
      SFVAR(Reverb_Mode),

      SFVAR(ReverbWA),

      SFSWEEP(GlobalSweep[0]),
      SFSWEEP(GlobalSweep[1]),

      SFARRAY32(ReverbVol, sizeof(ReverbVol) / sizeof(ReverbVol[0])),

      SFARRAY32(CDVol, sizeof(CDVol) / sizeof(CDVol[0])),
      SFARRAY32(ExternVol, sizeof(ExternVol) / sizeof(ExternVol[0])),

      SFVAR(IRQAddr),

      SFVAR(RWAddr),

      SFVAR(SPUControl),

      SFVAR(VoiceOn),
      SFVAR(VoiceOff),

      SFVAR(BlockEnd),

      SFVAR(CWA),

      SFARRAY16(regs.Regs, sizeof(regs.Regs) / sizeof(regs.Regs[0])),
      SFARRAY16(AuxRegs, sizeof(AuxRegs) / sizeof(AuxRegs[0])),

      SFARRAY16(&RDSB[0][0], sizeof(RDSB) / sizeof(RDSB[0][0])),
      SFVAR(RvbResPos),

      SFARRAY16(&RUSB[0][0], sizeof(RUSB) / sizeof(RUSB[0][0])),

      SFVAR(ReverbCur),
      SFVAR(IRQAsserted),

      SFVAR(clock_divider),

      SFARRAY16(SPURAM, 524288 / sizeof(uint16_t)),
      SFEND
   };
#undef SFSWEEP
   int ret = 1;

   ret &= MDFNSS_StateAction(sm, load, data_only, StateRegs, "SPU");

   if(load)
   {
      unsigned i;
      SilentVoices = 0;
      SPU_ForgetEnvelopes();
      RDSB_Zero[0] = RDSB_Zero[1] = RUSB_Zero[0] = RUSB_Zero[1] = 0;
      for(i = 0; i < 24; i++)
      {
         Voices[i].DecodeReadPos &= 0x1F;
         Voices[i].DecodeWritePos &= 0x1F;
         memcpy(&Voices[i].DecodeBuffer[0x20], &Voices[i].DecodeBuffer[0],
               4 * sizeof(Voices[i].DecodeBuffer[0]));
         Voices[i].CurAddr &= 0x3FFFF;
         Voices[i].StartAddr &= 0x3FFFF;
         Voices[i].LoopAddr &= 0x3FFFF;
      }

      if(clock_divider <= 0 || clock_divider > spu_samples*768)
         clock_divider = spu_samples*768;

      RWAddr &= 0x3FFFF;
      CWA &= 0x1FF;

      ReverbWA &= 0x3FFFF;
      ReverbCur &= 0x3FFFF;

      RvbResPos &= 0x3F;

      IRQ_Assert(IRQ_SPU, IRQAsserted);
   }

   return(ret);
}
