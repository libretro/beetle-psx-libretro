# OpenBIOS

`openbios.bin` is the standard BIOS image shipped in PCSX-Redux
Windows x64 development build **30495.20261107.24**, published on 2026-11-07.
The package and source revisions are recorded below.

- [PCSX-Redux downloads](https://distrib.app/pub/org/pcsx-redux/project/dev-win-x64)
- [Exact package](https://distrib.app/storage/assets/d72/365/553/34322f517473127d239bc174f5b3ebe45049773e10471a36c77b457/pcsx-redux-nightly-30495.20261107.24-x64.zip)
- PCSX-Redux source: `bb359c5149280bce32b2aa379bb0204a1d5e676a`
- OpenBIOS/Nugget source pinned by that build: `8a116567ad5202c53161266eaa2b9cc80460c689`
- Upstream `openbios.bin` SHA-256: `3b8bbf9bc67dfcb503116df0e56be977b8ae3d1ab2dc9dc31dcf59c175436a71`

`openbios.bin` here is that image with two patches.

`drain_dma.s`: the boot sequence waits for the shell's last GPU DMA transfer before
`initCDRom` disables the GPU channel in DPCR. Without it the transfer
stays pending and a game's first `GPU_cw` waits until it times out (a
black screen with Skip BIOS off, e.g. Spyro the Dragon). The patch is
48 bytes of the image's zero padding at `0x60000` and the call at
`0x7f04` (`jal 0xbfc03168` becomes `jal 0xbfc60000`).

SetRCnt (B0h:02h): flag bit 0 asks for the system clock, and without it
the counter is to count what its own source gives, pixels or lines. That
build has it the wrong way round, so a program that asked for an
interrupt every 312 lines got one every 312 cycles. The delay slot at
`0x24bf4` (`nop` becomes `xori v0,v0,0x100`) turns the bit over, as the
source has it since.

Undoing these gives the upstream image back (`tools/openbios/run.sh` checks
this).

- Patched `openbios.bin` SHA-256: `c436d615c93cbff18580d95bb7464d0f36b57acb43d3d9d80ed1fd80629b192c`

`openbios.bin.h` is the image as one zstd frame (`tools/openbios/pack.c`),
which the core decodes straight into the BIOS ROM. Regenerate it after
replacing the binary:

```sh
sh deps/openbios/convert.sh
```

OpenBIOS is distributed under the MIT license in `LICENSE.txt`.
