# Final Fantasy VII's Patch Manager patches

This directory holds the Patch Manager's code for Final Fantasy VII
(USA), discs 1 to 3: FPS Unlock for the field, the battle, the world map
and six minigames. This file collects what is known about the work: how
the patch is keyed, laid out, built and verified, what each group of
sites does and why, what the game does that the patches depend on, what
the core had to learn for them, and what is open. It is written for a
maintainer who has not seen the notes it comes from. What each patch does
for the user, and the rules every patch follows, are in patch_manager.c,
patch_manager.h and the repository's Patch Manager rules (the top-level
guidelines file).

The directory was called scus94163 before it was renamed ff7. Old commit
messages and notes say patch_manager/scus94163/.

## How to read the claims

Every finding carries one of these marks where it matters.

| Mark | Meaning |
|------|---------|
| (verified) | measured or proven in a run the notes describe, on the build named or on the tree this file describes |
| (estimate) | a size, cost or schedule worked out or guessed, not measured |
| (design) | a design that was written down, not built, or built and not gated |
| (unverified) | a claim the notes make without a run behind it, or that the code contradicts |
| (open) | a known defect or missing piece |

Where the notes and the code disagreed, the code was taken. Hashes are the
commits of this repository's master as of 2026-12-14 (base d2c98d1a) unless
the text says a hash belongs to a work tree that was rebased since: a few
notes cite the hash a commit had before it was rebased onto master, and
those are marked "(pre-rebase)". Addresses are the USA executable's
(SCUS_941.63) and the USA modules' unless a region section says otherwise.
Addresses written 0x8xxxxxxx are KSEG0 virtual, 0x00xxxxxx physical.

## Contents

1. [What is in the tree](#1-what-is-in-the-tree)
2. [What the patch does: settings, keying, memory, ports](#2-what-the-patch-does)
   - 2.1 Settings and values
   - 2.2 How the patch is keyed and put in
   - 2.3 Patch memory map
   - 2.4 Ports: IDLE, PICTURE, FREE
   - 2.5 Picture slots
   - 2.6 Stock time
   - 2.7 Code that costs the console no time
3. [Directory layout and how the guest code is built](#3-directory-layout-and-build)
4. [The game: what the patches depend on](#4-the-game)
   - 4.1 Disc, executable, modules, module loading
   - 4.2 Kernel, VSync, vertical blank, clocks
   - 4.3 Field-to-battle swirl
   - 4.4 Field engine
   - 4.5 Script opcodes: time-bearing survey
   - 4.6 Battle engine
   - 4.7 World map engine
   - 4.8 Minigame modules
   - 4.9 Resident memory: what was proven free and what was not
   - 4.10 Sound driver
   - 4.11 Discs 2 and 3
   - 4.12 Fast I/O and Expansion RAM Enhancements: loading
5. [Field group](#5-field-group)
6. [Battle group](#6-battle-group)
7. [World map group](#7-world-map-group)
8. [Minigames](#8-minigames)
   - 8.1 Shared code block
   - 8.2 G-bike (MINI/HIGHWAY.BIN)
   - 8.3 Chocobo race (MINI/CHOCOBO.BIN)
   - 8.4 Snowboard (MINI/SNOBO.BIN)
   - 8.5 Fort Condor (MINI/CONDOR.BIN)
   - 8.6 Roller coaster (MINI/JET.BIN)
   - 8.7 Submarine (MINI/SUBMAR.BIN)
9. [Core-side findings and fixes anyone touching this must know](#9-core-side-findings)
10. [Verification methods](#10-verification-methods)
11. [Waste in the game's own code and Code Optimizations](#11-waste-and-code-optimizations)
12. [Regions: PAL, Japan, International](#12-regions)
13. ["Unlocked FPS Type": Interpolated and Real](#13-unlocked-fps-type)
14. [Known limitations and open items](#14-known-limitations-and-open-items)
15. [History: the designs that were tried and left](#15-history)
16. [Appendix: address tables](#16-appendix-address-tables)

## 1. What is in the tree

| Part | State in this tree | Commit | Notes |
|------|--------------------|--------|-------|
| Kernel | no sites at all | | the game keeps the console's time (2.6); only the patch's own words are written |
| Field | FPS Unlock, pictures between ticks | 83a925d0 | not for scenes with a movie behind the field (they stay at the game's own pictures) |
| Battle | FPS Unlock, pictures between 3D frames | d90298e4 | effects are paired and moved; see 6 |
| World map | FPS Unlock, pictures between ticks | a03ff85f | |
| G-bike | FPS Unlock | ac04ae67 | |
| Chocobo race | FPS Unlock | 420371ec | |
| Snowboard | FPS Unlock | 6c747c27 | |
| Fort Condor | FPS Unlock | de9a61c5 | |
| Roller coaster (MINI/JET.BIN) | FPS Unlock, USA and PAL | | (8.6) |
| Submarine (MINI/SUBMAR.BIN) | FPS Unlock, USA, PAL, International and Japan | | (8.7, 12.5) |
| Swirl into battle | FPS Unlock, USA, PAL, International and Japan | | (4.3) |
| Menus: the main menu and all its screens, the shop, the names, the party, the save screen, the results after a fight | FPS Unlock, USA, PAL, International and Japan | | (5.7) |
| The opening's credits over the title, the names and the stars at the end of the game | FPS Unlock, USA, PAL, International and Japan (no stars) | | (5.8) |
| Movies and movie-backed field scenes | nothing | | (4.4) |
| Code Optimizations | the game's waits passed by the interpreter, every release | | (11) |
| Unlocked FPS Type | Real for the field and the world map, every release: logic at the console's fields (60; 50 on a PAL disc) at every setting, with a picture between each two at the 120s and one every two thirds of a tick at 90; every other group is Interpolated | 3d1fb157, c9a4043f | `ff_real.c`; design in 13 |
| PAL (SCES-00867, 10867, 20867) | FPS Unlock for the field, the battle, the world map and the six minigames; Fast I/O; Expansion RAM Enhancements | 7e903e98, 50c6b9ad, 8dbcd36e, 9112fc27 | (12) |
| Japan (SLPS-00700, 00701, 00702) | FPS Unlock for the field, the battle, the world map and the six minigames (Interpolated); Fast I/O; Expansion RAM Enhancements | | (12.3, 12.5) |
| International (SLPS-01057, 01058, 01059) | FPS Unlock for the field, the battle, the world map and the six minigames (Interpolated); Fast I/O; Expansion RAM Enhancements | | (12.3, 12.4) |
| Fast I/O | on by default, USA, PAL and the two Japanese releases | b647f741 | (4.12) |
| Expansion RAM Enhancements | with 'Enable 8 MB RAM', USA, PAL and the two Japanese releases | e788c51d, 9112fc27 | (4.12) |
| Graphics Enhancements | the world map's land drawn out to the horizon, USA, PAL and the two Japanese releases | | (7.3) |

The game has four options of its own, "FPS Unlock", "Graphics
Enhancements", "Fast I/O" and "Expansion RAM Enhancements", on the three USA discs (SCUS-94163, SCUS-94164,
SCUS-94165) and the three PAL discs (SCES-00867, SCES-10867,
SCES-20867), and the core's "Unlocked FPS Type" beside the USA discs'
FPS Unlock. The related core changes the patch
stands on, which are in the core and not in this directory, are listed in 9
with their hashes.

## 2. What the patch does

### 2.1 Settings and values

The option key is patch_scus94163_fps (with the core's option prefix,
beetle_psx_ for the software build and beetle_psx_hw_ for the hardware
one: a run of the game that passes the wrong one leaves every option at
its default and proves nothing). The game's other options,
patch_scus94163_xram and patch_scus94163_fastio, are in 4.12, and
patch_scus94163_gfx is in 7.3. The FPS values:

| Value | Label | param word (presents in two fields) | Rate given to the frontend |
|-------|-------|--------------------------------------|----------------------------|
| off | Off | | the console's own |
| 59.83 | 59.83fps | 2 | `fields` and `millihertz` both 0: the console's own rate; one present a field |
| 60 | 60fps | 2 | 60000 mHz |
| 90 | 90fps (PAL: 75fps) | 3 | 90000 mHz (PAL: 75000); `presents` 3 in `present_fields` 2 |
| 119.65 | 119.65fps | 4 | `fields` 120 (twice the console's own rate) |
| 119.88 | 119.88fps | 4 | 119880 mHz |
| 120 | 120fps | 4 | 120000 mHz |

- The game's patch code reads its setting from the first word of its state
  (ff[0], at 0x80800000, written by the core): the presents in two fields of
  the console, 2, 3 or 4. Every group's code reads the same word.
- `presents` and `present_fields` are left 0 in the table but at 90: the
  core takes the nearest half of rate over console rate (2/2 at 59.83 and
  60, 4/2 at 119.65, 119.88, 120); 90 names its 3 in 2.
- 59.83 and 60 run the field and the others at their stock rate too, but with
  one picture between two ticks of two fields: every picture is new. This
  was an explicit requirement: only Off is the game as the console draws it
  (verified, field: 237 of 240 frames new at 59.83 and at 60 in a scene with
  rain; the three misses are the first tick, which has no "before").
- 90: at three presents in two fields a flip on an odd field falls in the
  middle of a present. The core shows such a present whole with the
  picture it began with (gpu_update.h: the display start latched at the
  present's start holds to its end, the blank or not; stock lane, flip
  cases at 90), and the builders place a flip at the first present that
  begins at or after its field and count the presents after it
  (ff_between.h; tools/patch_manager/ff_between_test.c). Verified, USA disc
  on the interpreter and on lightrec, 240 console fields against Off (RAM
  on lightrec compared at a run's end, which is not a fixed point of the
  frame there either: 8 to 27 words of counters): the game's own
  pictures all shown and game RAM equal but for the patch's sites on the
  chocobo race, the world map, the submarine, Fort Condor and the coaster;
  new pictures 355/360 (chocobo), 357/360 (world map), 270/360 (submarine),
  359/360 (Fort Condor, coaster). The field (a walk into the swirl, up
  held): the probe (10.3) is the same at 59.83, 90 and 120 at all 75 tick
  logic ends, and 120 without the input differs at all 75. Its game RAM
  taken at the end of a run differs from Off's (590 words): a run's end is
  not a fixed point of the game's frame (2.6), so that comparison does not
  hold for it. 26 of Off's 126 pictures do not recur at 90 and 120: the
  swirl's, half drawn (4.3).
- Settings are patched in with the game running: a reset, a savestate
  from another setting and a change while the game runs are the same case.
  Nothing of the patch is kept outside the emulated machine. No earlier
  version of the FF7 patch shipped, so there is no older patch state to
  migrate (verified by listing every state on disk when the field patch
  was cut: only one held an in-RAM patch of an abandoned layout).

### 2.2 How the patch is keyed and put in

- The patch is found by the disc's serial from SYSTEM.CNF
  (patch_manager_find, called at load in libretro.c): SCUS-94163,
  SCUS-94164, SCUS-94165 all point at scus94163_patches. The serial is read
  once at load; the game's own disc swap through the disk control keeps
  it, because the three executables are the same (4.11). A session started
  on disc 2 or 3 finds the patch (verified).
- The patch's flags: PATCH_MANAGER_STOCK_TIME. It has no words of its own
  (num_writes 0): a patch of groups alone counts as "in" and is put in
  through the in-place branch (code and setting). Its state is
  FF_FPS_STATE_WORDS = 16 words at 0x80800000, its code at 0x80800040
  (FF_FPS_CODE).
- Patch ready condition: FF_KERNEL_READY = {0x80051568, 0xFFFFFFFF}, the
  kernel's vertical blank count. The count is 0 in the executable image
  and counts only once the kernel's main has run past its start-up clear
  (0x80062e0c..0x8009fe94). Nothing of the patch is written before it
  holds, nothing is rewritten while it does not, and Off still takes
  everything out. A group written before the clear would be wiped by it
  (this is how Ridge Racer Revolution's boot hang happened); the low half
  of the count wraps to 0 once in 65536 fields, which costs one skipped
  repair frame (harmless).
- Seven groups, each a set of site words (a `jal` or a `jr` the patch
  turns into a jump into its code) with the original word kept for each
  site; a group has code of its own (or none: the field's, whose code is the
  patch's) and no ready condition ({0,0}). A group is put in while its words
  are the part's own (it has just been loaded), left alone while they are
  another part's, and taken out with the patch. The modules are loaded over
  each other at 0x800a0000, so which group is in follows which module is
  loaded; the check is the words themselves, not the module word.

  | Group | Module | Sites | Code |
  |-------|--------|-------|------|
  | build | FIELD.BIN | 10 | none (the patch's own code, ff_fps_code) |
  | battle | BATTLE.X | 17 | bt_fps_code at 0x80880000 |
  | gbike | MINI/HIGHWAY.BIN | 6 | mg_code at 0x80860000 |
  | chocobo | MINI/CHOCOBO.BIN | 4 | mg_code |
  | snowboard | MINI/SNOBO.BIN | 2 | mg_code |
  | condor | MINI/CONDOR.BIN | 2 | mg_code |
  | world | WORLD/WORLD.BIN | 4 | wm_code at 0x80840000 |

  The six minigames share one code block (mg_code); a module's words are in
  while it is loaded.
- The rule for a site (patch_manager.h, hook rule; verified by a leak
  found in the battle): a word that leads into the patch's code replaces a
  control transfer of the game's (jal, j, jr), never another instruction.
  The jump leaves the game's time as it was, because the patch's code is
  free (2.7) and the transfer it replaces is executed as before. A site on
  the first word of a routine (the battle's parts-draw entry `sw $s0,-4($sp)`
  was tried) made the game lose that instruction's console time on every
  call and the game's RAM differed from stock by exactly the words that
  routine's callers wrote; the entry hook was removed and the return
  (`jr $ra` made `j`) kept.
- Registers: every entry takes the place of a call. The game's registers
  are kept in patch memory using only `$ra` (the site's `jal` has just set
  it) or `$gp`, the C runs on a stack in patch memory, and every register
  but `$zero`, `$sp`, `$ra` and hi/lo is put back before the game's routine
  is entered or returned to. Routines of the game that are called from
  patch code run on the game's own stack: they read words below `$sp` they
  never wrote, and those must be the game's, not the patch's earlier
  leftovers (verified: with the patch's stack the second and third
  in-between drew the player's model as one huge polygon, the window without
  its background, and wrote VRAM in the other draw area).
- While the battle's pictures are built (bt_face_on) the hooks of the draws
  keep no registers: those with nothing to do return at once, with `$gp`
  alone, and the one before a bone's RotMatrix keeps `$a0`, `$a1`, `$sp` and
  `$ra`. Its callers are C and the section's close puts back the rest.
- Registers the game keeps in `$k0/$k1`: the kernel's exception handler
  leaves them changed after a syscall the section's game routines make. The
  hook must not return to the game with them: the next interrupt saves
  `$k1` into the thread's save area (TCB at 0x8000e294, `$k1` at
  0x8000e308) and the game never writes it again, so one word of RAM
  differed for good (verified: found and fixed in the field's ff_logic).

### 2.3 Patch memory map

Patch memory is 2 MiB at physical 0x00800000 (0x80800000 cached, 0xA0800000
uncached, no mirrors), mapped only while a Patch Manager game is loaded
(PATCH_MANAGER_MEM_BASE/_SIZE). All patch code, state, pools and lists live
there. The game's RAM is written only at site words, and a unit lane check
holds a patch in patch memory to that. The core's side is in 9.1.

| Range | Owner | Contents |
|-------|-------|----------|
| 0x80800000..0x8080003F | field | state `ff` (16 words; ff[0] = presents in two fields) |
| 0x80800040..0x80807FFF | field | code (limit 0x80808000, asserted by the linker script) |
| 0x8080F000.. | field | fb_regs: the registers the game's logic left, kept while the builder runs |
| 0x8080F200..0x8080FFFF | the way out, the swirl, the menus | ff_blank_regs, ff_blank_req, ff_menu_last, ff_credits, the stack (top 0x8080FFF0) (4.3, 5.6, 5.7) |
| 0x8080C000..0x8080DFFF | the menus | ff_menu_pair: the two lists, packet by packet (5.7) |
| 0x80810000.. | field | fb: the builder's state (struct ff_build: two ticks' sets, bone pools, the rain, the probe) |
| 0x80828000..0x8082FFFF | field | stack 1 (top 0x80830000) |
| 0x80830000..0x80837FFF | field | stack 2 (top 0x80838000) |
| 0x80838000.. | test builds only | FF_PIC_EMULATE pictures; stash at 0x808ce000: overlaps the battle's range, never in a shipped build |
| 0x80820000..0x8083FFFF | battle, while it runs | the pictures' packets where the frame's pool has no room past its own (`BT_ALT`): the field's stacks and the test bench's range, none of them used in a battle |
| 0x80840000..0x8084BFFF | world map | code (limit 0x8084C000) |
| 0x8084E000..0x8084E2FF | world map | kept registers (wm_regs, wm_game_sp, wm_call_*, wm_redraw_flag, wm_env_word, wm_regs2 at 0x8084E200) |
| 0x80850000.. | world map | state (wm_state); stack tops 0x8085E000 and 0x80860000 |
| 0x80860000..0x8086BDFF | minigames | mg_code (limit 0x8086BE00) |
| 0x8086BE00..0x8086BEFF | minigames | mg_regs; mg_game_sp 0x8086BF00, mg_call_fn/sp/ra 0x8086BF04/08/0C |
| 0x8086C000.. | minigames | the running module's state: mg_gb, mg_ch, mg_sb, mg_cd all at 0x8086C000 (a module at a time; each has its own magic word); limit 0x8087E000 for the G-bike's |
| 0x80880000.. | battle | code (limit 0x8088B000); bt_regs 0x8088B000, bt_regs2 0x8088B100 (34 words each); state bt at 0x8088B200; stack top 0x808FF000 |
| 0x80810100..0x8081FFFF, 0x8086C040..0x8087BF3F, 0x80850040..0x8085803F | battle, while it runs | two frames' model faces (`bt_face_at`, 16 bytes each, 5104 a frame): the work areas of the field, the minigames and the world map, whose magic words (0x80810024, 0x8086C000, 0x80850000) are put to 0 every frame, so that each begins anew |
| 0x80858040..0x8085C133 | battle, while it runs | frame k-1's struct where its list is still to be drawn (`BT_BEFORE`) |
| 0x8085C140..0x8085FFFF | battle, while it runs | faces only frame k-1 shows (`BT_GONE`) |
| 0x8087C000..0x8087C7FF | battle, while it runs | two frames' rain (`BT_RAIN`) |
| 0x808FF000..0x808FFFFF | loading | state `ff_xram` (16 words; ff_xram[0] is the patch's own setting, written by the core every picture, and the four from ff_xram[4] are a request to the core for a stretch of the disc) then code (limit 0x80900000, asserted by the linker script) |
| 0x80900000..0x80900FFF | world map, Graphics Enhancements | code (limit 0x80900800), the request at 0x80900800, the setting at 0x809008F0, kept registers at 0x80900900, stack top 0x80901000 |
| 0x80901000..0x809FEFFF | world map, Graphics Enhancements | the land's packets, 0x7F000 bytes for each of the game's two frames |

- The ranges are claimed in coordination: field 0x80800000..0x8083FFFF;
  world map 0x80840000..0x8085FFFF; minigames 0x80860000..0x8087FFFF;
  battle 0x80880000..0x808FFFFF; the world map's land 0x80900000 and up.
  Anything at 0x80A00000 or above is not patch memory. Lightrec has the
  length for itself (LIGHTREC_PATCH_MEM_SIZE); cpu.c does not compile
  where the two are not the same.
- The battle's state (`struct bt_state`) ends about 0x400 bytes below
  0x808f9000, where a typedef check holds it: the ways of the bones
  (`bt_ways`, 6) are in the memory of the pairing's lists, which are done
  with before the first picture.
- A savestate keeps patch memory as the optional sections PMEM (extent, 4
  KiB rounded, from the top) and PMEMD; a state of the minigames' blocks
  carries 0xc9000..0xe4000 bytes (their blocks being high). The state sizes
  are in 9.1.
- FF7's kernel loads the byte at physical 0x00807568 (a table at 0x7568
  indexed past the end of the RAM it covers; routine 0x80015f04 reads it
  with lbu 0x7568+(a0>>4), a0 = 0x08000000). Upstream answers 0 at no
  cost, so the core charges patch memory's loads nothing and the patch
  keeps that byte at 0 (PATCH_MANAGER_MEM_GAME_LOAD). The patch never
  writes there (verified in 14 scenes: the byte is 0 at Off and at 120).

### 2.4 Ports

All act only while a disc with patches is loaded. The numbers below are
the final ones; the notes' earlier trees used others (see 15).

| Address | Name | Use by FF7 |
|---------|------|------------|
| 0x1F802060 | PATCH_MANAGER_IDLE_PORT | the patch's own waits write a word each turn: the CPU idles to the next event. The patch's code waits in no loop of its own in the shipped design except the bounded ones in the builders |
| 0x1F802064 | PATCH_MANAGER_PICTURE_PORT | the picture slots (2.5) |
| 0x1F802068 | PATCH_MANAGER_FREE_PORT | free sections: 1 open, 0 close, 2 open and put back RAM, scratchpad and GTE at the close, 3 put them back now and leave the section open (2.7) |
| 0x1F80206C | PATCH_MANAGER_GEOMETRY_PORT | not used |
| 0x1F802070 | PATCH_MANAGER_GEOMETRY_SCALE_PORT | not used |
| 0x1F802078 | PATCH_MANAGER_READ_PORT | Fast I/O's reads from the disc image (4.12) |
| 0x1F802080 | PATCH_MANAGER_UNPACK_PORT | Fast I/O's unpacking on the host: the modules' gzip, the streamed files' LZSS (4.12) |
| 0x1F802088 | PATCH_MANAGER_TERRAIN_PORT | the world map's land drawn far out on the host (7.3) |
| 0x1F802084 | PATCH_MANAGER_CHAIN_PORT | the battle's walks of its ordering tables on the host: frame k's draws taken out, the other packets found, the pictures' packets spliced into frame k's entries, the tables they are drawn into cleared (6.3) |
| 0x1F802090 | PATCH_MANAGER_LATER_PORT | the battle's pictures between left for the presents to come: the routine the core runs at each one's start (6.1) |
| 0x1F80208C | PATCH_MANAGER_FACES_PORT | in the battle's pictures, the faces of a model turned and put into the table on the host, in the place of the parts draw's loops (0x800D2AB4 to 0x800D3274): patch_manager/patch_manager_faces.c. Not done with PGXP's "memory + CPU": the game's loops run then (6.3) |

Idle loops of the game's own are not part of this tree's FF7 patch (11).

### 2.5 Picture slots

The core presents pictures the patch makes: in a free section the patch has
the game's own routines draw a picture in the game's own buffer, and the
core keeps it in a slot and shows it at the present the patch names. VRAM is
left as it was.

- A write to 0x1F802064 is the address (RAM or patch memory) of four
  words: op | slot << 8, x | y << 16, w | h << 16, present. The last is
  written back: 1 done, 0 refused.
  - SAVE (1) starts a picture in slot 0..15 over the rectangle; what is
    there is kept aside; anything else the free lane writes in VRAM
    meanwhile is kept aside too.
  - SHOW (2) ends it: the rectangle becomes the slot's picture, at the
    renderer's resolution, VRAM is put back, the slot is scheduled for the
    present with that number (low 24 bits). The present the running frame
    shows may be named. A slot that holds a picture and is not being drawn is
    scheduled again by a SHOW.
  - PART (5): what is drawn from here on in the picture lies x and y, in
    4096ths of a pixel, signed, further than its places say; a hardware
    renderer only, to its own pixels. With slot 1 to 3 it is for what comes
    after a drawing offset (E5h) with that number in bits 22 and 23. A sprite's
    side at the edge of the drawing area, or past it, is not moved inside
    it then: the game has no tile there.
  - DROP (3), CHECK (4: x = 1 on, 0 off; every picture then compares all of
    VRAM after it with VRAM before; the answer is the pictures that left a
    difference and, shifted by 16, the refused requests).
- A read gives the number of the present the running frame shows (bits
  0..23), the presents P (24..27) in F of the console's fields (28..31) of
  the setting. Presents are counted from the port's first use.
- At its present the slot's picture replaces the display's, its first pixel
  at the display's first pixel (slot row = vram_y - DisplayFB_YStart). A line
  the slot does not cover whole, and a 24-bit display, are the display's.
  480i takes the slot rows of the field being scanned.
- **The slot's rectangle must cover the scanned width.** The field's display
  range shows 350 VRAM pixels; a 320-wide slot is never used. All FF7
  builders save 368 x 240 (FB_PIC_W 368) at x 0, at y 0 or 232 (the display
  area holding the drawing area) (verified).
- **A builder whose next tick's logic ends before its pictures are shown
  must not take their slots.** Every builder but the battle's takes the
  slot of the present a picture is for, (flip + k) & 7 (FF_SLOT,
  ff_between.h): a slot comes round again eight presents later. With one
  bank every picture was rescheduled before its present and nothing was
  shown (verified). Two banks taken in turn by tick, (k & 3) | (builds &
  1) << 2, were not enough at 90: with one-field ticks only every other
  tick has a picture between, those all fell in one bank, and a picture
  on show a third of a field into the next field lost its slot to the
  next one when the game's logic ended early in that field (the coaster
  on lightrec: 23 pictures between shown as the game's next; verified,
  and modelled in tools/patch_manager/ff_between_test.c). The
  battle makes up to 16 slots' worth (BT_SLOTS 16; 16 slots instead of 8
  because with the build before the wait about 5 of the previous frame's
  7 pictures are still scheduled at 120).
- **A builder's present base is the rate's it was found at.** The base is
  the least (present - FF_PRESENT_IN(field)) seen, so it can only move
  down; one found at 120 is less than the right one at 90 or 59.83. A
  base is kept only at the rate it was found at (FF_RATE, FF_BASE_STANDS,
  ff_between.h): with the setting changed from 120, or a state saved at
  120 loaded at another, the battle's pictures were all for presents long
  gone and none was shown (a battle state from 120: 0 pictures at 59.83
  and 90, 102 and 170 after; verified, and modelled in
  tools/patch_manager/ff_between_test.c).
- The pictures' pixels are in a pool of 20. A new one goes over the ones there
  longest of those that are neither on show, to come nor held (`pm_pic_room`):
  a frame's own is made first and shown last, and by age alone it was lost
  where a build is two frames ahead. For the same reason the battle takes the
  slot gone by longest (`bt_slot`).
- A refused SAVE (a renderer with no slots) ends the tick's builds: no
  in-betweens, the game's own pictures stand.
- Renderers: the software renderer keeps pictures in an overlay (the free
  lane draws into overlay tiles; one copy per picture; VRAM never written);
  OpenGL shows a slot as wide as the display at least; Vulkan keeps one no
  smaller than the display and refuses SHOW otherwise and on a 24-bit
  display. A savestate made with a hardware renderer, and every netplay
  state, has the slots without their pixels. A slot a savestate could not bring back shows the picture
  shown last (a hold of at most n-1 presents, once after a load).
- A SHOW can ask for a hold (bits 24..27 of its present's word): for so
  many presents after its own the slot's picture is shown where none is
  scheduled. Where a slot is held, the newest picture of the last 15
  presents is the one shown, held itself or not: what is on show does not go
  back to a picture before it. The same where one to be held is still to come
  (within 15 presents): the console's own display is at that frame, or past
  it. A picture on show whose slot is taken stays until another is due. Chosen where the present's picture
  is (`pm_pic_select`), so for every renderer; saved with the slot.
- Cost (software renderer, measured on the overlay commit): at 8x, three
  pictures cost about 8.7 ms against 16.2 ms before the overlay; at 1x the
  three cost about 1 ms (verified).
- PGXP: a free-lane picture's vertices are matched at their RAM address at
  draw time, which holds the last picture built, so in-between pictures fall
  back to native vertex precision (verified limit, not a defect of one
  game). Patch memory has a PGXP shadow of its own (7ba4acdc) so a patch's
  vertices built there keep their value.

### 2.6 Stock time

PATCH_MANAGER_STOCK_TIME: the game keeps the console's own time at every
setting. Its code, its vertical blanks, the root counters' blanks, GPUSTAT's
field bit, the sound, the CD and every device run exactly as on the console.
Only the pictures the core presents come at the setting's rate: the machine
GPU's clock is the console's x P/F, a stock GPU shadow counts lines and
fields on the console's clock and drives IRQ_VBLANK, the timers' hblank/
vblank and GPUSTAT bits 31 and 13, and a machine vertical blank ends a
retro_run. The frontend is told the setting's rate and the matching sound
rate (44100 x rate x F / (console x P): 120 on a 59.826 console is 44228
Hz). The game sees 59.826 vertical blanks a second whatever the setting.

- Consequences for the guest code: no VSync wrapper, no vertical blank
  callback gate, no field/vblank count split, no CPU or GPU floor
  (cpu_percent, gpu_shift are 0 for every value). The patch writes no kernel
  words at all. The game's loop, its waits and its present are the game's.
  The patch's work is free (2.7) and invisible to the game.
- With the patch Off or the game not in the patch's reach the paths are the
  console's own plain paths (05292235: a core with every patch off runs the
  plain paths, zero host cost without a Patch Manager disc).
- Measured exactness (verified): a stock-time patch at 59.83 and the game
  with no patch are bit-identical in game RAM at every console field in 15
  scenes (field with rain, field with water, the debug room, the world map,
  the airship, the swirl into battle, a movie, the chocobo race, the
  coaster, Fort Condor, the basketball minigame, a CD load, the wire phase,
  a minigame menu, disc 2), 120 console fields each, no exclusions, on the
  interpreter and on lightrec (baseline gate). With no stock time (the older
  designs with their own vertical blank) 60, 90, 119.65, 119.88 and 120
  diverged from the first field because the vertical blank and the hblank
  counter ran at the rate and the sound driver's tempo reads HCOUNT: that
  is why stock time exists.
- The comparison "stock time at 90 or 120 against 59.83" cannot use a
  lockstep that ends a run at each console vblank: above 60 a retro_run is
  not a console field (2 to 3 runs a field). Use a guest probe at a fixed
  game instruction (10).
- The one thing that is not exact at 90 and 120 on the older design and was
  fixed in the core: see 9.4.

### 2.7 Code that costs the console no time

- The patch's code is a free range of the CPU (patch_manager_free_ranges,
  recomputed each frame): an instruction fetched from it takes no fetch
  cycles, goes through no I-cache and its cycles are taken back at its end.
  Time passes in a range only through the idle port and while the CPU is
  halted for DMA. Entering a range snapshots the load-delay absorb state,
  ReadFudge and the GTE and mul/div completion times; leaving restores
  them. On the interpreter and on lightrec (lightrec compiles a free
  range's code at no cost, 3f0c23d8).
- Work the patch does by calling the game's own routines (DrawOTag,
  the scene builders) is outside any range, so it runs in a free section
  (port 0x1F802068): no CPU time, no interrupt taken (one that arrives is
  taken at the close), the GPU and DMA channels 2 and 6 on a lane of their
  own that draws at once with unlimited time, the game's lane (FIFO, a
  command half sent, DrawTimeAvail, GPUREAD, the DMA direction, the texture
  and CLUT caches) set aside and put back exactly. Mode 2 puts RAM,
  scratchpad and GTE back at the close; mode 3 puts them back at once and
  keeps the section open (so a builder returns to the logic's end between
  pictures with no interrupt between them). A section opened inside another
  is part of it.
- A section must not wait for an interrupt (VSync, CD): time passes only
  through the idle port and the interrupt that would end the wait is held.
  The builders' DrawSync(0) is the library's own and waits only for the free
  lane, which is idle: it returns at once (9.6).
- Cost of mode 2 on the interpreter with write tracking: about 10-12 us per
  use for 13 pages; lightrec copies and compares all RAM, about 0.33 ms per
  use (verified).
- Device reads from free code are made at the section's frozen time, not
  the bus's cost earlier (a read at frozen time T brings a device to T+k
  otherwise and a following update at an event time inside (T, T+k) had a
  negative span) (fix in the core, see 9.4). Device writes from free code
  are not shadowed: a section runs only game routines that draw.

## 3. Directory layout and build

| File | Role |
|------|------|
| ff_fps.S | field entry stubs: ff_entry_logic, ff_entry_model, ff_entry_load (8 bytes apart, in this order), the game-call trampoline, register keeping |
| ff_build.c | the field builder (in-betweens), C89 |
| ff_fps.ld | field link script: state 0x80800000, code 0x80800040 (assert < 0x80808000), fb_regs 0x8080F000, fb 0x80810000, stacks 0x80830000 and 0x80838000 (tops) |
| ff_fps_code.h | generated: FF_FPS_STATE, FF_FPS_STATE_WORDS (16), FF_FPS_CODE, the word array |
| bt_fps.S, bt_build.c, bt_fps.ld, bt_fps_code.h | the battle's stubs, builder, link script (code 0x80880000, limit 0x8088B000; state 0x8088B200; stack top 0x808FF000) and generated block (BT_FPS_CODE, BT_FPS_STATE) |
| mg_fps.S, mg_gbike.c, mg_choco.c, mg_snow.c, mg_condor.c, mg_jet.c, mg_sub.c, mg.ld, mg_code.h | the six minigames' stubs and builders, one shared link script (code 0x80860000, limit 0x80868000, state 0x8086C000 for each module) and generated block (MG_CODE, MG_GB_STATE, MG_CH_STATE, MG_SB_STATE, MG_CD_STATE, MG_JT_STATE, MG_SM_STATE) |
| wm_fps.S, wm_build.c, wm.ld, wm_code.h | the world map's (code 0x80840000, limit 0x8084C000; state 0x80850000) |
| wm_gfx.S, wm_gfx.c, wm_gfx.ld, wm_gfx_code.h | the world map's Graphics Enhancements (code 0x80900000, 7.3); the drawing is the core's, patch_manager/patch_manager_terrain.c |
| ff_view.h | a scene's view along a line, to parts of a pixel (tools/patch_manager/ff_view_test.c) |
| ff_between.h | what every builder of pictures between shares: the present a flip is seen from, the presents after it, the words taken whole (tools/patch_manager/ff_between_test.c) |
| ff_magic.h | the word each builder's state is known by: a new one with every change to that state |
| ff_bones.h | a model's bones between two ticks': how each goes, found once a tick, and a picture's made from it (tools/patch_manager/ff_bones_test.c) |
| bt_way.h | a battle model's bone from frame to frame: its way, found once a frame, and where it is in a picture (tools/patch_manager/bt_way_test.c) |
| ff_blank.c | what the vertical blank's callback draws by itself: the way out of a scene and off the world map between its fields (5.6), the swirl into a fight between its steps (4.3), the menus between their fields (5.7); linked with the field's |
| ff_windows.h | the message windows between the ticks, for the field's builder and the world map's (5.3) |
| build.sh | builds the field and the battle: ff_fps.S + ff_build.c to ff_fps_code.h (gen.py), bt_fps.S + bt_build.c to bt_fps_code.h (gen_bt.py) |
| build_mg.sh | the minigames: needs build.sh run first (it reads FF_FPS_STATE from ff_fps_code.h); gen_mg.py |
| build_wm.sh | the world map; gen_wm.py, gen_gfx.py |
| gen.py, gen_bt.py, gen_mg.py, gen_wm.py | read the linked image, check the entry symbols sit 8 bytes apart in the listed order and that the code is whole words, print the header |

The headers are checked in; the tree builds nothing of the guest at
compile time. A change to a .c, .S or .ld is followed by the matching build
script and the header's commit.

Build requirements: a MIPS cross toolchain (Debian gcc-mipsel-linux-gnu;
the scripts use `MIPS_CC`, `MIPS_LD`, `MIPS_OBJCOPY`, `MIPS_NM` if set),
python3. Flags: `-EL -mips1 -msoft-float -mno-abicalls -fno-pic -G0
-mno-check-zero-division -ffreestanding -nostdlib -fno-builtin
-fno-asynchronous-unwind-tables -O2 -ffunction-sections -fdata-sections
-std=c89 -pedantic -Wall -Wextra -Werror`. The link scripts discard .data and
.bss (an ASSERT checks their size is 0): the guest code has no statics that
need initialising; all state is at the fixed addresses of the map in 2.3.

Test builds: `FF_BUILD_FLAGS` takes FF_PIC_EMULATE (pictures kept in patch
memory by the guest instead of slots, for a core without them), FB_PROBE
(the logic-end digest of 10), FB_CHECK, FB_EMPTY, FB_OFF; `MG_BUILD_FLAGS`
takes MG_PROBE and MG_TEST_FRAC; `WM_BUILD_FLAGS` takes WM_TEST_FRAC. The
headers in the tree are built with none of them. The generated word counts
(rough, counted from the arrays) are about 1.5k words for the field, 5.5k
for the battle, 4.8k for the minigames and 1.5k for the world map (estimate).

Constants that matter in ff_build.c: FB_ACTORS 32, FB_MODELS 16, FB_MAGIC
"FFB5", FB_GAP 8, FB_PIC_W 368, and the cut limits in 5.2.

## 4. The game

### 4.1 Disc, executable, modules, module loading

- BOOT = cdrom:\SCUS_941.63;1 (disc 1), text 0x80010000..0x80070800, entry
  0x800110c0, stack 0x801fff00. The game runs one module at a time. The
  main loop switches on the u16 at 0x8009c560: 1 field, 2 battle, 3 world
  map, 6..14 the minigames. Modules are gzip-packed on disc and unpacked at
  0x800a0000.
- A module's file is an eight byte header, the unpacked length and the
  length to clear after it, then one gzip member (deflate, no flags) that
  inflates to exactly the unpacked length. The three that matter:

  | File | LBA | On the disc | Unpacked | Cleared after |
  |------|-----|-------------|----------|---------------|
  | FIELD/FIELD.BIN | 55000 | 85,435 | 264,008 (0x40748) | 212,444 |
  | BATTLE/BATTLE.X | 17699 | 130,322 | 342,188 (0x538AC) | 475,608 |
  | WORLD/WORLD.BIN | — | 66,715 | 164,032 (0x280C0) | 320,596 |

- The kernel's three calls a module load is made of:

  | Address | What it is | Arguments |
  |---------|------------|-----------|
  | 0x80033E34 | read a file from the disc; posts command 3 to the CD loader's queue (0x80033CB8) and gives back 0 | a0 the first sector, a1 the length in bytes, a2 where it goes, a3 what to call when it is there (0 for none) |
  | 0x80034B44 | one step of the CD loader's state machine; gives back the state (0x80071A60), 0 when there is nothing left to do, so the `bnez` loops around it end at once when no read was posted | — |
  | 0x80015CA0 | unpack a module: inflate (0x80017108, the gzip header checked at its head, the deflate tables at 0x80048E44 and 0x80048EC4) then clear `header[1] >> 2` words from `dest + (header[0] & ~3)` | a0 the file with its header, a1 where it goes |

- The module load sites are 0x80011358 and 0x800118F8 (the main loop, from
  the buffer at 0x80180000 or 0x801C0000 by turns) and 0x80014680 (the
  battle's loader 0x80014658, which reads through 0x80014578 into
  0x801B0000, waits at 0x800145BC and unpacks). None of them asks whether
  the module is already there: **every random encounter reads BATTLE.X's
  130,322 bytes and inflates them into 342,188 at 0x800A0000, and the
  return to the field reads FIELD.BIN's 85,435 and inflates them into
  264,008** (traced in the emulator: 4.12).
- The kernel's vertical-blank callback (0x8001155c) switches on the s16
  at 0x80095dd4: 1 the field/menu callback (0x8001146c), 2 the battle
  (0x800d8d78), 3 the swirl (0x800140a4), 4 0x80022b5c. The play time at
  0x8009d26c gains 0x444 per vertical blank (carry into the seconds word
  0x8009d264).
- A battle is asked for by byte 0x8009abf5 = 2 and the formation in the
  halfword 0x8009abf6 (& 0x3ff). A minigame is asked for by 0x8009abf5 =
  0x0c with byte 0x8009ace6 picking the module.

### 4.2 Kernel, VSync, vertical blank, clocks

- VSync = 0x8003cedc; the vertical blank count 0x80051568; VSYNC_LAST
  0x800504a8; HCOUNT pointer 0x800504a0; GPUSTAT pointer 0x8005049c; the
  library queue words 0x80062d04/08.
- The library's VSync(n) busy-waits (n > 1: until n fields since the last
  call; 0 returns the line count; 1 the next vertical blank; negative the
  count). It is the game's idle loop: 29.6 % of a field draw frame's CPU and
  88 % of a world idle frame (11). The patch does not shorten it (stock
  time).
- The CD loader's state machine at 0x80034b44 (state 0x80071a60, handlers
  0x8004a634) polls CdSync and counts the polls at 0x800698ec: an idle write
  there is not exact, so it is left alone.

### 4.3 Field-to-battle swirl

80 steps = 160 vertical blanks (156 fields measured, depending on the
frame's start), 30 Hz steps, a feedback warp of 70 POLY_FT4 quads: step
counter 0x8019da9c, buffer toggle 0x8019da94, quads 0x8019c000 / 0x8019caf4,
screen grid 0x8019d8ac. The routine (0x800140a4, from the callback, mode 3)
counts the fields and works at the even ones: it draws the 10 by 7 squares of
the picture before it (copied to (0,8), 320x224) over the one buffer there is,
half of each (every fifth step a quarter on top), turned and enlarged a little;
from step 0x2f on the colour goes down as well. The buffer is on show while it
is drawn, so Off's pictures are often part of one step and part of the next.

FPS Unlock has the first two words of the routine (a group of its own; Fast I/O
has the call of it, 0x800115bc). At each odd field `ff_swirl` (ff_blank.c)
makes the pictures of the next two fields in the core's slots: the same squares
over the picture shown, with the corners and the colour the part of the way
from none of the step to all of it that the present is. The last one is the
step whole, the same to the pixel as what the game then draws under it. The
step, its lists and its time stay the game's.
- The software renderer has 32 levels of a colour. Where the swirl only goes
  dark, at its end, a part of a step can be less than one of them and the
  picture the same as the one before.
- In ff7scenes a fight is asked for of a scene: at 120 every present has a
  picture of its own, and one in four is one of Off's.

### 4.4 Field engine

- Loop 0x800a2314 (body 0x800a25bc..0x800a2d30). The tick is the wait
  VSync(2) at 0x800a2a68: the field runs at 30 Hz. With a movie behind the
  field (word 0x80114488 != 0; MOVIE_BG 0x8009a060) the wait is VSync(3)
  (20 Hz): the patch does not touch those scenes, because the movie is
  decoded by MDEC into the draw area and no clean copy of it exists for
  an in-between to be drawn over.
- Tick order (verified by tracing a scene; addresses are call sites):
  1. script interpreter 0x800ba65c
  2. pad to direction 0x800a4430, 0x800a496c
  3. 0x800a424c (twice), 0x800a4bec
  4. encounter check 0x800a14d8 (writes the callback mode at 0x80095dd4)
  5. movement and animation 0x800a65a4..0x800a8274, calling the keyframe
     steppers 0x800a4094 (12 sites) and 0x800a4134 (4 sites), 0x800aa32c
     (5), 0x800a6418 (3), 0x800a8df4 (2)
  6. 0x800aa180
  7. end of the logic 0x800a8304 (the patch hooks the call at 0x800A297C)
  8. scene build 0x800aab24 (models, 0x800ae23c ModelDraw called at 0x800aafb8
     and 0x800aafe8), then the field's draws, the windows (0x800138ec)
  9. the waits 0x800a2a10, 0x800a2a30, 0x800a2a68 and the present
- Frame structs: FRAME(i) = 0x800e4df0 + i * 0x1789c, buffer index u16
  0x80075dec; DRAWENV(i) 0x8007eaac + i * 0x5c; DISPENV(i) 0x8007eb68 + i *
  0x14. Each frame struct has six drawing environments at f + 0x4198 + j *
  0x40; word [2] of an environment carries its scroll (x = 320 - sx, y = 232
  - sy in the upper area, + 232 in the lower area). Scroll words: 0x80071a48/4a
  (the first layers), 0x80071a4c/4e and 0x80071a50/52 (the two that can move
  by themselves): where the view's right and lower edges are on the layer.
  BgDraw (0x800a364c) puts a tile that is out of the view there on by the
  layer's width and height, which is how such a layer goes round: its
  place is kept in 1/16 px at *0x800716c4 + 0x20 and + 0x24, x and y, its
  width and height at + 0x18 and + 0x1c.
- Present: PutDispEnv 0x800444ac, PutDrawEnv 0x800443b0, ClearImage
  0x80043f6c, DrawOTag 0x8004433c, LoadImage 0x80044000 (also MoveImage).
- Draw routines the builder replays: BgDraw 0x800a364c, ModelsDraw
  0x800aab24, FieldDraw1 0x800ab728 (steps the rain: not run for
  in-betweens), FieldDraw2 0x800ab5e8 (draws the rain), FieldDraw3
  0x800abfe8, WindowsDraw 0x800138ec.
- Actor table: 0x80074eb0, stride 0x84, count s16 at 0x8009ac1c (at most
  32). Fields: +0, +4, +8 position (20.12 fixed point), +0x2c, +0x34, +0x3a,
  +0x40 model offsets, +0x52 animation number, +0x56 animation frame (s16, 4
  fractional bits; a walk adds 0x10 per tick), the byte at 0x80074edf the
  animation phase, bytes 0x80074edd/ede the keyframe indices.
- Models: the list at *0x8007e770; model structs at *(*0x8004a62c + 4) + idx
  * 0x24: byte +2 is the bone count, the word at +0x20 the bone matrix array,
  0x20 bytes per bone (3x3 s16 matrix + translation). Skeleton evaluation
  0x800aee24; the sin/cos table at 0x800df120 (256 entries, 8-bit angles).
- Rain: 64 drops at 0x800e42d8 (0x18 bytes each), stepped by 0x800ab728,
  drawn by 0x800ab5e8.
- Fade: halfwords from 0x8009ac40, stepped and drawn by 0x800138ec: the
  kind, the level, the speed, the colour drawn (3), from (3), to (3). Kinds
  1, 2 and 5 to 10 step the level by the speed (one begun sets it a step
  before its start). Kinds 0x0b (added) and 0x0c (taken away) go from one
  colour to the other in as many ticks as the speed says, the level the
  ticks done. Kind 3 is the way out of a scene, a level every two fields
  after the field's loop is left.
- Windows: four records of 0x30 from 0x80083274, a record's state the
  word at +0x2c (0x800832a0 for the first); the words after the fourth
  are not windows. +0 the text, +4 the place, +8 the size, +0xc the size
  drawn, +0x10 how far the text is moved, halfwords from +4 on. Drawn by
  0x8001f1bc (the records, how many, the table's entry, the frame), called
  at 0x800ba770 and on the world map at 0x800b86ac, the packets from
  0x80077f64: 0x3400 bytes a frame, 0x3000 on both Japanese releases.
- What the logic asks the main loop with: at 0x8009abf4 (0x28 before the
  actors' count), byte +1 the kind (1 another scene, 2 a battle, 0x0C a
  minigame), halfword +2 the scene or formation, the word at +4 the place
  there. The scene now: u16 0x8009a05c.
- Per-actor texture uploads (LoadImage at 0x800B1D38, 0x800B1D88,
  0x800B1E04) are skipped while the builder runs; so are the uploads at
  0x800AC8B8, 0x800AD824, 0x800ADA6C, 0x800CDACC, 0x800CDBD4 (the same call,
  made once for the tick, is not repeated for an in-between).
- The CD streaming of the field: the notes' trace of the traced frames
  found no CD streaming inside 0x800aab24 (a correction to an earlier note
  of a "per-tick sector budget there"); a streaming audit is part of the
  Real design (13), not the shipped patch (unverified).

### 4.5 Script opcodes: the time-bearing survey

Dispatch table 0x800e0228 (256 words), handlers 0x800c0b54..0x800d4780
(0x800c0b54 is the shared stub for the unused ones). WAIT (0x24) is at
0x800c0c18, with a u16 counter per entity at 0x800716dc[entity]. About 45
opcodes carry time, in these groups (survey by reading the handlers, not
all run):

| Group | Opcodes | Meaning |
|-------|---------|---------|
| A | WAIT 0x24, STTIM 0x8C, the window/message family (0x40, 0x41, 0x48, 0x4B.., 0x8A, 0x82, 0x83, 0x8B), IFKEY* 0x84..0x86 | waits and timers |
| B | MOVE 0xA8, 0xA9, 0xAA, 0xAD, JUMP 0xC0, SLIDR 0xC6, 0xD7, OFST 0xC3/0xC4, turns 0xAB/0xB4/0xB5/0xDE, MSPED 0xB2, 0xB3, 0xC2 | movement |
| C | 0xA2, 0xA3, 0xAE, 0xAF/0xBA, 0xB0/0xBB, 0xB1/0xBC, 0xDC, 0xDD, 0xAC, ASPED 0xBD | animation |
| D | 0x21..0x23, 0x26..0x28, SCRLx 0x2F, FADE 0x2B/0x2C, 0x29, 0x2A, SHAKE, 0x80, 0x81, BG* 0xE0..0xE4, palette 0xE5..0xEF | screen |
| E | 0xF0..0xF6, 0xDA, 0xFC | sound and music (issued at the stock boundary) |
| F | 0xF8..0xFB | movie (fall back) |
| G | 0x30..0x32 | battle and encounter (the step counter is distance-keyed) |
| H | all others | not time-bearing |

About 15 routines would have to become sub-steppable for a Real mode
(13).

### 4.6 Battle engine

Module BATTLE.X at 0x800a0000. Frame function 0x800b7fdc; the 3D build
0x800b8438; the wait 0x800d8a88: DrawSync(0), then VSync(u8 at 0x800f19a4 =
4 fields normally, 2 in the intro), then the flip of the buffer pointer at
0x801517c0 and the index at 0x800f8368. The swirl's wait `while
(*0x80095dd4)` is at 0x800b3190.
- Two buffer structs at 0x800faff4 and +0x40f4: DRAWENV +0, DISPENV +0x5c,
  main table +0x70, chain head +0x40e0. Pools 0x80168000 and 0x80184000
  (0x1c000 each), pool pointer 0x80163c74.
- The callback (mode 2) 0x800d8d78 runs every field. A stock 3D picture is
  shown 5 fields after its wait ends.
- Actors: party 0x800ba40c, enemies 0x800ba4c8; per actor the animation
  step 0x800c1908 (logic) then 0x800ba598 (skeleton and draw); shadows
  0x800bb030; the stage 0x800b9568 (root 0x800f8158, camera matrix 0x800fa63c;
  the camera is computed last, 0x800bb75c); the parts draw 0x800d29d4 with
  its return 0x800d32ac.
- Skeleton root 0x80151a24 + i * 0xb9c; bone j at root + (j + 1) * 0x34
  (matrix 0x20 bytes, angles s16 x 3 at +0x20, translation at +0x28, parent
  at +0x30). Actor block 0x800f83e0 + slot * 0x68 (+0x28 MP, +0x2c HP u32).
  Shadow structs 0x800fa6e0 + actor * 0x40. RNG word 0x800d3544.
- Rates: the 3D is at 15 Hz, the camera at 30, the menu at 60.

### 4.7 World map engine

WORLD.BIN (module word 3). The wait is at 0x800A1664 `VSync(s4 - (s4 ==
1))`; the frame step word 0x8011650c is 2 (30 Hz always).
- Frames W_FRAME(i) = 0x800c84f4 + i * 0x4074 (DRAWENV +0, DISPENV +0x5c, OT
  +0x70, primitive buffer pointer +0x4070); the index 0x800d05e8; the
  primitive cursor 0x800d05e0.
- Entities: 11 x 0xe0 at 0x80109d74. Camera words 0x800e5698..0x800e56a8 and
  0x800e56cc..0x800e56d8; heading 0x800e560c; follow height 0x80116508.
- Draw entry points, in call order: W_FrameStart 0x800a1370, W_Pos
  0x800aa0e0, W_Sky0 0x800af3a4, W_PrevPos 0x800aa170, W_Terrain 0x800a71e8,
  W_Terrain2 0x800a7e9c, W_Sky1 0x800ae638, W_Sky2 0x800aea48 (clouds
  accumulator 0x8010ae44, last heading 0x8010ae48), SetGeom 0x8003b6dc,
  W_Models 0x800ab570 (ModelDraw 0x800c08a8). Present W_Present 0x800a141c.
- Animated textures: loop 0x800a1588, table 0x800d75f0 (count at
  0x800d75ec): 22 entries of 8x32 tiles at x 384..447, y 256..351, 4 or 8
  frames, each held for 10, 15, 20 or 25 fields; phase = (field count /
  speed) % frames, copied by MoveImage. They step at stock field times: an
  in-between needs a fractional phase.
- Skeleton evaluation 0x800c1490 (calls at 0x800B5FCC, 0x800B6058,
  0x800B6784). Terrain block list: 32 nodes of 0x18 bytes from 0x80109a38.

### 4.8 Minigame modules

Modules unpack at 0x800a0000 (the word at 0x8009c560):

| Word | Module | Entry | Rate |
|------|--------|-------|------|
| 6 | HIGHWAY.BIN (G-bike) | loop 0x800a0184..0x800a038c | see 8.2 |
| 7 | CHOCOBO.BIN (chocobo race; LBA 639) | 0x800a02d0 | 30 Hz |
| 8 | SNOBO.BIN (snowboard) | 0x800a0390 | 60 or 30 |
| 9 | CONDOR.BIN (Fort Condor) | 0x800b6b58 | 60 Hz |
| 10 | SUBMAR.BIN | 0x800a00bc | not patched |
| 11 | JET.BIN (coaster) | 0x800a0450 | 60 Hz, patched (8.6) |
| 14 | request byte 6 | | not looked at |

The module is picked from the byte 0x8009ace6 (0 gives 6, 1 gives 7,
and so on up to 6 giving 14); the basketball minigame and the Gold Saucer's
scripted scenes run as module 1 (field) and are the field's. The module
number of the G-bike (6) and the coaster (11) is the notes' by the
sequence above (estimate for the byte-to-module map beyond the
chocobo, snowboard and Fort Condor).

### 4.9 Resident memory: what was proven free and what was not

The first designs put their code in game RAM (0x801f1000 and nearby). That
is why patch memory exists. The facts found, which still decide what a
patch must not assume:
- Field data from field 0xaa reaches 0x801f9354.
- The coaster uses 0x801e8000..0x801fd0c4, so code kept at 0x801f1800 was
  overwritten there.
- Fort Condor's load uses 0x801e1c00..0x801f1680 as scratch.
- The music driver's stash copies (AKAO commands 0x10, 0x14, 0x15 at
  0x8002b1f8, 0x8002b2f8, 0x8002b3b4) copy to 0x80083580..0x80089580, and
  the stash copy at 0x8002afb8 copies 0xc00 words 0x80083580 to 0x80086580
  when the byte 0x8009a14e is non-zero: ranges 0x80088040.. and 0x800864c0..
  looked free and were not.
- The required proof for any game RAM range: enter the module from a field,
  check the range at every frame through the load, fill it with a pattern
  (0x5a000000 | address) and check the return to the field.
  All of it is moot for patch memory, which no game code can address (
  the game's RAM is written only at the site words).

### 4.10 Sound driver

The sound driver's tempo is driven by scanlines (0x80030234, VSync(1)
lines / 66): it reads HCOUNT. This is why the vertical blank and the hblank
counter must be the console's own at every setting (2.6).

### 4.11 Discs 2 and 3

SCUS_941.64 and SCUS_941.65 are byte-identical to SCUS_941.63 (md5
d33e837f...), and FIELD, WORLD, BATTLE and the MINI modules are identical on
all three discs (verified by extracting). One patch table serves the three
serials; a disc swap through the disk control keeps the patch.

### 4.12 Fast I/O and Expansion RAM Enhancements: loading

Two options, one piece of code. **Fast I/O** (patch_scus94163_fastio,
one value `enabled`, default on) owns the two words of the game and is
what the loading goes through: a file is read from the disc image in one
call instead of through the emulated drive. **Expansion RAM
Enhancements** (patch_scus94163_xram, one value `auto`, flag
PATCH_MANAGER_EXPANSION_RAM, so nothing unless the core's "Enable 8 MB
RAM" is on) is the list of what stays in the memory past 2 MiB, on top.
Only one patch may own a word of the game, so Fast I/O carries
PATCH_MANAGER_ON_WITH_RESIDENT: its words go in while the expansion RAM
option is on with its own setting off, and the setting it reads
(PATCH_MANAGER_PARAM_RESIDENT in its param word) says whether what is
loaded may be kept.

The code is patch_manager/ff7/ff_xram.c with ff_xram_stubs.S, in patch
memory at 0x808FF000 (2.3). The two words are both in the resident
kernel, so the patch has no groups and no ready word: the words they go
over name the kernel.

The game's loader. Every load goes through one loader in the kernel,
one command at a time: a post (0x80033CB8) waits for it to be idle and
sets the command (state word 0x80071A60), the position, the sectors, where
they go and what to call when they are there (0x80071A84); the loader's
step (0x80034B44, a table of handlers at 0x8004A634 by state) is run by
the game's own waits, never by an interrupt, and its end (state 0x10)
makes that call and goes idle. Two commands load files:

- **3, a read** (0x80033E34): the file's sectors into a buffer. Fast I/O
  takes it at the routine's first word: a module kept in the memory past
  2 MiB is served from there (Expansion RAM Enhancements), else the core
  brings the bytes and the read is left undone. The module's unpack that
  follows (0x80015CA0: an eight-byte header of the unpacked length and
  the length cleared after it, then a gzip member) is the core's: it
  inflates the member on the host into where the game's unpack writes,
  and the span after it is cleared as the game clears it; where the core
  will not, the game's own (`ff_xram_serve`). BATTLE.X's 130,322 bytes
  into 342,188 took the game 35 frames. A read with something to
  call is posted as ever, by the routine itself, and then done at once
  (`ff_xram_done`): its bytes from the core and the loader set to 0x11,
  from which its own end makes the call at the game's next wait. Serving
  one of these without the call was what took the first battle to a
  crash the first time this was tried; now the call is the loader's own.
- **0xB, a read that unpacks as it comes** (0x80033E74): the loader reads
  nine sectors at a time into a ring (0x800698F0) and hands each nine to
  the game's unpacker (0x80034D5C, set going by 0x80034D2C), which says
  whether it wants more; the place on the disc goes on at 0x800698E8 and
  the sectors still to come at 0x80071A6C. Every field's data and the
  battle's scene and models come this way, at about ten frames a nine
  through the drive. Fast I/O takes the loader's step for such a read
  before its first sectors (state 0xB, its handler 0x800347B4 in the
  table of steps at 0x8004A634; on the European disc 0x800347A8 at
  0x8004A52C): there the core unpacks the whole file on the host, from
  the image straight into where the game's unpacker writes (the
  unpacker's output word, 0x80034CF4; European 0x80034CD0), and the
  loader is left as its own nines would leave it: the last of them in the
  ring and the unpacker's input there, the sectors and the place gone on
  by nine a nine, and the state 0x11 (`xr_native_stream`). The files are
  LZSS behind a 32-bit count of their bytes, a 4 KiB window from 0xFEE, a
  reference to before the first byte writing a zero for each byte before
  it. Where the core will not, each nine comes from the core into the
  ring and the game's unpacker takes it as the loader hands it, until it
  wants no more. The step is left to the game's later waits for four
  fields after it first sees the read and then for as long as the game's
  GPU has work queued (libgpu's queue at 0x80062D04 and 0x80062D08 not
  equal, or the GPU's DMA running) (`ff_xram_seek`), as the drive's first
  sectors would leave it: the game goes on using a buffer a read it has
  posted unpacks into, and LoadImage reads its pixels from RAM when the
  GPU gets to it. The battle posts the
  next enemy file's read (CLOUD.LZS in the first fight) and uploads the
  effects' textures from SEFFECT.LZS, unpacked into the same buffer, a
  frame later; the drive's first sectors come about ten frames after.
  Taken in the post itself, at once, the next file was unpacked over
  them first, and the effects (the Machine Gun's flashes, every spell)
  were drawn from CLOUD.LZS's bytes: noise (verified, VRAM 640,256
  192x256: the bytes of CLOUD.LZS with it, of SEFFECT.LZS without; fixed
  as above, the effects drawn as with the drive). With the files unpacked
  at once the four fields were not enough: the effects' LoadImage ran
  five frames after SEFFECT.LZS was in, and CLOUD.LZS, unpacked in the
  same frame just before it, was drawn again; with the GPU's queue looked
  at it waits for it (verified, the same 640,256 192x256 as the drive's).
- Every unpack the core made from power-on to the first battle was the
  game's own to the byte, compared when the game's own unpacker ended
  with the core's answer left unwritten (verified, 11 streamed files and
  3 modules, with Expansion RAM Enhancements on and off; the one word
  that differs in BATTLE.X is the patch's own at 0x800B3188, written
  when the module comes in). The battle's files are all in 61 frames
  sooner than with the game's unpacker after the core's reads (CLOUD.LZS,
  the last, at frame 17,043 against 17,104, the same drive from power-on).

libcd's own reads. Looking a file up (CdSearchFile) reads the volume
descriptor, the path table and the directory through libcd's read of a
directory sector (0x800404F4), and the kernel reads the one sector of two
small files it has just looked up the same way (0x80034350,
MINT/DISKINFO.CNF at the start of every field; 0x80034F5C, MINT/MOVIE_ID.BIN
at boot). Each is a CdRead and a CdReadSync with the file's position at
0x10 of the routine's stack: Fast I/O takes the two calls, as Ridge Racer
Revolution's, and answers the CdReadSync once after a read the core did
(libcd, never told of it, would find the read before it past its time and
start that one again through the drive).

The swirl into a battle. The picture of the field broken up into a
battle is a step of the vertical blank's callback (0x8001155C, a switch
on the mode word 0x80095DD4): mode 3 calls 0x800140A4, which takes a
step (0x80013C9C) every second vertical blank, its count at 0x8019DA9C,
and clears the mode after step 79. The picture is the field's for steps
1 to 28 and black from step 29 on: 100 frames of black, which is the time
the drive takes to bring the battle in. The battle (BATTLE.X) loads its
files during the swirl and then waits for the mode word (0x800B3190) to
clear. With Fast I/O its files are in by step 26, and those 100 frames
are nothing. Fast I/O takes the battle's last call before that wait
(0x800B3188, `jal 0x800B7FDC`, a group, as the battle comes and goes),
where the battle says it waits, its files all in; and the vertical
blank's call of the step (0x800115BC), where, once the battle waits, the
core reads the image and the picture is black, the step about to be
taken is made the last. The battle comes up six frames after the screen
goes black instead of 100. The part of the swirl that is seen is the
game's, step for step; with the core not reading, all of it is. On the
European disc the mode word is 0x80095CA8, the callback's call
0x800115BC (`jal 0x800140C0`), the count and the battle's words the same.

What Fast I/O does **not** take from the drive:

- The boot module's reads (FIELD/ENDING.X at 0x800A0000 reads
  STARTUP/SCEAP.LZS on the USA disc, SCEEP2.LZS and WARNING.TIM on the
  European one): the module runs its read in the frames it is loaded in,
  before a group of words in it could be put in. Once, at boot.
- A disc that is a drive rather than an image (the frontend's play from
  a real disc): there is nothing to read from and the drive's pace is
  what is being emulated. The core refuses every request there, and the
  patch's code falls back to the drive by itself.
- Streamed sound and video, and the seeking, which never come through
  this call at all. The core's own "CD Loading Speed" still paces those,
  and with Fast I/O on it can stay at its native speed.

The core's side is PATCH_MANAGER_READ_PORT (patch_manager.h): the patch
writes the address of four words — the first sector, the bytes, where
they go and a word written back — and the core copies them from the
image straight into the console's RAM before the write ends. No time
passes and nothing is in flight, so a savestate can never land in the
middle of one. A read of the port gives 1 while the core would do it,
which is how the patch's code knows whether to ask.

PATCH_MANAGER_UNPACK_PORT is the unpacking's: the patch writes the
address of seven words (Fast I/O's state from ff_xram[4], as the read's):
the format (1 LZSS with its count, 2 gzip, with 0x80000000 for bytes on
the disc image from a sector), where the packed bytes are, how many there
are at most, where the unpacked ones go, how many may go there, and two
words written back, the bytes written and the packed bytes taken. The
core unpacks on the host (patch_manager/patch_manager_unpack.c; the
inflater is libretro-common's rinflate) and writes RAM only once the
whole file has unpacked into the room given: a refusal leaves RAM as it
was and the game's own unpack goes ahead. A read of the port gives the
formats as 1 << format. tools/patch_manager/pm_unpack_test.c has the
formats on the host, ff_xram_test.c the patch's use of them.

The code has 4 KiB (ff_xram.ld) and filled it with the unpacking at -O2:
ff_xram.c is built with -Os (build.sh), 0xE70 of 0xFC0 bytes.

The words written (USA; the European disc's in the table after it):

| Site | Original | Replaced by | What the stub does |
|------|----------|-------------|--------------------|
| 0x80033E34 | `addiu $sp, $sp, -0x20` | `j ff_xram_entry_read` | a read of a file that is kept is served from the memory past 2 MiB and left undone; one with something to call is posted as ever and done at once; else the core brings it, or the read as ever, by the word written over and the one after it |
| 0x80015CA0 | `addiu $sp, $sp, -0x28` | `j ff_xram_entry_unpack` | an unpack whose module is kept is a copy of it with the same clearing after; else the unpack as ever, and the module it wrote is kept |
| 0x80033EB8 | `jal 0x80034D2C` | `jal FF_XRAM_STREAM` | the unpacker set going, then every nine sectors from the core through it |
| 0x80040530, 0x800343AC, 0x80034F94 | `jal CdRead` (0x80041D28) | `jal FF_XRAM_DIRREAD` | the sectors from the core where it brings them, else libcd's own CdRead |
| 0x8004053C, 0x800343B8, 0x80034FA0 | `jal CdReadSync` (0x80041E30) | `jal FF_XRAM_DIRSYNC` | none to come, once, after a read the core did; else libcd's own |
| 0x800115BC | `jal 0x800140A4` (a step of the swirl) | `jal FF_XRAM_SWIRL` | the swirl's black steps left out once the battle waits with its files in |
| 0x800B3188 (battle, a group) | `jal 0x800B7FDC` | `jal FF_XRAM_BWAIT` | says the battle waits, then the call as ever |

Where code comes back to. The game's unpack, its unpacker, and a post
waiting for the loader take frames and are called from this code, so a
savestate can hold a return into it. A state from an earlier core has
that core's code under it and this one is written over it, so every
place a call comes back to stays where it was: xr_unpack's at
0x808FF0E0 since the first version (gen_xram.py refuses a build that
moves it), and the stubs after it are only ever added to. The first two
words of the code are the two first entries, as they always were; the
others are named to the core by their place (FF_XRAM_STREAM,
FF_XRAM_DIRREAD, FF_XRAM_DIRSYNC).

Each region's kernel has the two of them in its own place. They were
found by the words of the two routines, which are the same in every
build and matched once and only once in each (the read by its posting of
command 3 to the CD loader's queue, the unpack by its two header words
and the call of inflate eight bytes on):

| Region | Executable | Read | Unpack |
|--------|------------|------|--------|
| USA, discs 1 to 3 | SCUS_941.63/.64/.65 (byte-identical) | 0x80033E34 | 0x80015CA0 |
| Europe | SCES_008.67 | 0x80033E3C | 0x80015CBC |
| Japan | SLPS_007.00 | 0x80033C3C | 0x80015BF8 |
| Japan, International | SLPS_010.57 | 0x80033DA8 | 0x80015C7C |

The rest of the loader on the European disc, found by matching the USA
routines (each matched once and only once): the post 0x80033CC0, the
step 0x80034B20, the unpacker 0x80034D38 set going by 0x80034D08 (its
call at 0x80033EBC), CdRead 0x80041C1C, CdReadSync 0x80041D24,
CdIntToPos 0x8003E1C4; the state word 0x80071944, the sectors still to
come 0x80071950, the position 0x8007194C, the ring 0x800697F4, the
unpacker's input 0x80034CCC, and the place on the disc at 0x80062DA0,
which that build reaches through `$gp` (0x80062C10 + 400); libcd's
directory read 0x800403E8 (its calls at 0x80040424, 0x80040430) and the
kernel's two at 0x800343B0, 0x800343BC and 0x80034F70, 0x80034F7C.
ff_xram.c is built twice too (FF_XRAM_PAL).

The first word is `addiu $sp, $sp, -0x20` and `addiu $sp, $sp, -0x28` in
every one of them and the word after it `move $v0, $a0`, so only the two
addresses the stub jumps back to differ: ff_xram_stubs.S is built twice
(FF_XRAM_PAL) and the two codes differ in two words. Europe's discs 2 and
3 take disc 1's addresses, as its FPS Unlock already does; their
executables have not been read. The two Japanese releases have the rest
of the loader elsewhere too (12.3); ff_xram.c and ff_xram_stubs.S are
built once more for each (FF_XRAM_JP, FF_XRAM_INT).

What is kept lives in 0x80200000 onwards, the 6 MiB the game never
addresses (4.9): a head (its magic 0x46463758, the next free byte, and the
slot and buffer a read was served into), a directory of 16 slots of 8
words at 0x80200040, and the bytes from 0x80210000 to 0x80800000. A slot
holds the file's first sector and length, the bytes of the file as the
drive brings them, where it was unpacked, the unpacked bytes, and the
unpacked and cleared lengths. The three modules take 606,196 bytes of the
6 MiB; nothing else the game unpacks reaches the 64 KiB floor.

Three things this got wrong before it was right, all of them worth
keeping in mind for any patch of this shape:

- **The buffer a read goes into is not part of the file's name.** The game
  stages the same module in 0x80180000 or 0x801C0000 by turns, and reaches
  the field's file from two different call sites, so a key that included
  the buffer never matched the second time. The key is the file alone
  (its first sector and length); the unpack is served only when the buffer
  it reads from is the one this patch served the read into and the place
  it writes to is the place that module was unpacked to before.
- **A served read still puts the file's bytes in the buffer.** Leaving the
  buffer alone would be faster where the unpack is served too, but then
  anything else the game did with that buffer would read whatever was
  there. The file's own bytes are kept beside the unpacked ones for this,
  130,322 of them for the battle: a suppressed read leaves memory exactly
  as the drive would have. It is also what makes a savestate taken
  between a served read and its unpack safe when the option is off
  afterwards: the buffer holds the file, so the game's own unpack works
  from it.
- **The patch's state cannot sit on its own param word.** The Patch
  Manager writes a patch's setting to `param_address` whenever it differs,
  every picture, so the slot a read was served into was cleared between
  the read and the unpack that followed it. What the patch keeps between
  the two now lives in the memory past 2 MiB with the rest.
- **Nothing may touch the memory past 2 MiB until the setting says so.**
  Fast I/O works on a console of 2 MiB, where that memory is the game's
  own words, so every reach for what is kept — the reads that decide
  there is nothing kept included — is behind the setting. The host lane
  puts the game's own words there and checks that not one of them
  changes.

The copies cost the console no time: patch code is a free range of the
CPU (2.7), so a swap that is served ends in the game's own time at once
rather than in the hundreds of milliseconds a read and an inflate take.

Which files stay resident is a floor on the unpacked length (64 KiB)
rather than a list of their places on the disc, so the same code holds
for every region without a table per disc; the handover's per-game
resident list is the direction once the core's own "load from image" hook
exists, and this patch is the Expansion RAM half of it, which stands on
its own.

Measured, from power-on with the gate's driver (new game, mash confirm,
walk to the first battle and back), USA disc, 60 fps, frames from a
load's first read to its last:

| Load | Through the drive | Fast I/O |
|------|-------------------|----------|
| the executable's start (lookups, MINT) | 103 | 1 |
| title | about 200 | 22 |
| new game's first files | 175 | 9 |
| first field | 439 | 56 |
| into the first battle, the swirl's first step to the battle's first picture | 158 (the swirl's whole length; the drive's load fits inside it) | 62 |
| back to the field, its files | about 365 | about 105, all but 25 of it the battle's results screen (mode 4, 0x80022B5C), which waits for the player while the field is loaded behind it |

What is left is the game's own unpacking and its own waits. Every read
of the loader's two commands and every read through libcd's directory
read came from the image; the drive read only the BIOS's sectors, the
boot module's file, and the streamed sound. On the European disc, from
power-on to a field, a map change and a battle: every nine the core
brought into the ring is a nine the drive reads without Fast I/O, and
the field, the map and the battle came up.

Verified: the file's bytes and the unpacked bytes kept in the memory past
2 MiB are byte-identical to the files on the disc and to a reference
inflate of them (FIELD.BIN and BATTLE.X, both exact); in the emulator the
return from the first battle to the field serves both the read and the
unpack, where without the patch both happen in full; the host lane
tools/patch_manager/ff_xram_test.c covers the logic and fails on four
deliberate breakages of it.

## 5. Field group

Commit 83a925d0. Sites (10 words, group "build"):

| Site | Original | Replaced by | Entry |
|------|----------|-------------|-------|
| 0x800A297C | the call to the logic's end (jal 0x800a8304) | jal FF_LOGIC (0x0C02A0C1) | FF_FPS_CODE + 0x00 |
| 0x800AAFB8, 0x800AAFE8 | jal ModelDraw 0x800ae23c | jal FF_MODEL (0x0C02B88F) | + 0x08 |
| the LoadImage sites (0x800B1D38, 0x800B1D88, 0x800B1E04, and the others of 4.4) | 0x0C011000 (jal 0x80044000) | jal FF_LOAD | + 0x10 |

### 5.1 Mechanism

`ff_logic` is entered with every register the game's own. It calls the
game's logic end (0x800a8304), then builds in one free section opened with
mode 2:
1. it replays the tick's own drawing (the game's routines on the game's
   own stack, `ff_game_call`) and keeps the state t (actors, scroll, bones,
   rain, environment offsets, fades);
2. for k = 1 .. N - 1 (N = presents in two fields over 2 for the field's
   two-field tick, so 1 in-between at 59.83/60 and 3 at 120): it takes the
   op 3 (DROP) of the slot, lerps the actors, scroll, bones, rain drops,
   environment offsets and fades by k/N from t-1 to t, replays the drawing
   and the present without the flip, and SAVE/SHOW into the slot at the
   present flip + k;
3. it puts the registers back and returns to the game's return address
   0x800a2984 (set in the word below `$sp`).
The pictures are early (5.5): the tick's own picture is made here too,
in step 1, and shown at the tick's flip, where the game shows the tick
before's; the in-betweens are for the presents before that flip (flip - N
+ k), not after it. Without the library's queue found (5.5) the
in-betweens are for flip + k and the tick's own picture is the game's, a
tick later, as it was.

While building, the ModelDraw hook and the LoadImage hook do something
else: a word for each at ff_hooks (0x8080F100, set by fb_hooks) is 0
normally, and ff_on_model and ff_on_load go on to the game's ModelDraw and
LoadImage; while a build runs they go to ff_model and return 0, so models
are drawn with interpolated bones and uploads are skipped. The entries' own
words are never written: the recompiler drops all the code of patch memory
when one is, and was compiling all of it again twice a tick.

Pictures are 368 x 240 (FB_PIC_W 368) at x 0, y 0 or 232, in the slot of
the present each is for, its low three bits (2.5).

### 5.2 Cut limits (ff_build.c, ff_bones.h)

A value that moves more than its limit between two ticks is not lerped
(it is a cut, a teleport, a scene change): the in-between shows the later
value. But a step that goes on as the one before it did, to within
FF_ON_..., is no cut however long it is (someone who falls, a planet on its
way round).

| Constant | Value | Meaning |
|----------|-------|---------|
| FF_CUT_POS, FF_ON_POS | 64 << 12, 16 << 12 | an actor's position |
| FF_CUT_BONE, FF_ON_BONE | 256, 96 | a bone's place, which is seen from the view: with the actor's own in it (at 1024 someone put elsewhere slid there) |
| FF_CUT_SCROLL, FF_ON_SCROLL | 32, 16 | a scroll or a layer's offset in pixels |
| FF_CUT_DROP | 512 | a rain drop |
| FF_CUT_FADE | 0x40 | a fade step; the fade's own speed is none within one kind, another kind always is |

Where a bone of a model is turned more than 120 degrees in a tick, all of its
bones turned more than 60 are the tick's: with some of a body between and some
not it comes apart. If one has moved more than FF_CUT_POSE (48) too, all of
the model is the tick's: it is another pose. From 45 degrees on what is
between its two matrices is put back to its size each way (`ff_bone_right`, as the
battle's camera): halfway between two turned by 90 it is 0.7 of it across the
axis. The angle is told from the matrices whatever their size: models are
drawn at 0.07 to 7 times a matrix of ones, and with a limit for ones a small
or a large one's bones never moved between ticks.

Where a layer goes round, or the view cuts elsewhere, its pictures between
go on by the step before (`fb_slide_on`). An offset is 11 bits, signed: its
step is taken so. All three scroll words go with the offsets, or tiles are
missing at an edge.

### 5.3 What is interpolated and what is not

- Interpolated: actor positions and turn, model bones (the matrices, by
  re-evaluating from the lerped angle for the turn or lerping entries), the
  scroll of all layers, rain drops, environment offsets, fades (the level,
  or from colour to colour).
- The 2D background is tiles, put at whole pixels: a scroll between ticks
  is at one, and what that leaves out goes to the core with PART (2.5). Up to three layers have their own, by a number
  in bits 22 and 23 of the drawing offset their environment sets
  (`fb_layer_mark`). A hardware renderer above 1x has them there, the models
  with the layer they are drawn with; the software renderer, and any at 1x,
  at the whole pixel.
- Where the view is to parts of a pixel (`fb_view_now`, `fb_past`): the
  game puts it, before the tick's moves, at an actor's place cut to whole
  units, through the scene's camera, cut to whole pixels, kept within the
  scene's edges (0x800a4bec, 0x800a47f8). The place has 12 bits more, and
  the builder does the same with them. A script's move of it (0x800a496c:
  the kind, the actor and the state in the bytes at 0x8009ac11 to 13, from and
  to at FA_PAN, its steps) is so much of the way in so many steps, along
  a line (kinds 2 and 5) or a cosine (3 and 6), to an actor (1 to 3) or a
  point. The two layers that move by themselves add their factor of the view
  and their place in 16ths. The tick's own picture has what its whole pixels
  leave out too, so a slow scroll goes on every present and does not rest
  every other tick; with the software renderer a pixel's step comes when it is
  due. The game's whole pixels at each tick stay as they are: the follow cuts
  down, a script's move back to where it began. The
  GTE's quotient is 2 at the most, so nearer than half the distance of the
  picture, and behind the camera, a place is seen at twice its x and y; 100
  scenes have floor there (`ff_view_at`). The game cuts to whole units before,
  which near the camera is nearly five pixels at the most on any scene's
  floor; a view further from the game's is left at whole pixels.
- Three scenes (numbers 0xac, 0xad and 0x1b4) have a view that goes along a
  line from one corner to the other while it follows an actor (0x800a45d4;
  the byte at 0x14 of the layers' words, 1 or 2; a script's move is not kept
  to it): the place on it nearest the view. The game cuts twice there, so its
  whole pixels are up to 2.2 behind and not even: with the software renderer
  the ticks' own pictures stay there and only the ones between go on
  evenly. `ff_view_line` (ff_view.h; tools/patch_manager/ff_view_test.c).
- Field background flip-book animations (water, the hoop's blink) stay at
  the game's rate: a decision, not a defect.
- A scene with a movie behind the field is left to the game's own pictures
  (VSync(3) scenes).
- Message windows (ff_windows.h): the scripts open one in four ticks, a
  quarter of its size each (0x800d5a60), close it the same way (0x800d707c)
  and move its text up; its packets are in the tick's list, put there by the
  logic. In a picture between, where one of them is not as it was the tick
  before, its record is put part of the way, the tick's packets are taken out
  of the list (they are the ones in the windows' room of the frame) and the
  game's own drawing of the windows puts new ones in their place. One that
  has just closed is drawn from the tick before's record, down to 8 by 8, the
  least the game has. Its text going up is the text's; back down is another
  text's start, and is not gone through. The world map does the same with its
  one window.

### 5.4 Results (verified unless noted)

- Tick pictures pixel-identical to Off at 59.83 and 60 in 14 scenes.
- The probes (RAM digests at each tick's logic end) at 59.83 against 60, 90
  and 120: 0 differ in the rain and water scenes after the fixes; stock
  against stock controls 0; a negative control with different input differs.
- Motion: the field centroid's median step 1.24 px at 120 (95th percentile
  5.3) (verified on the scenes tried).
- Cost: field rain scene, callgrind, 5.36 G instructions Off against 12.08
  G at 120 for the same console time, x2.25; the patch's own guest code
  interpreted dominates. A battle-like x3..6 does not apply to the field.
- Savestates: save/load mid-run identical at 59.83 and 120 on both CPU
  cores (40 of 40 with the GPU thread off; with it on 28..35 of 40 until
  b7ff2f27, 9.3).

### 5.5 Early pictures

The game draws tick t's picture after flip t and shows it from flip t+1:
two fields after the logic that made the state. The builder has the state
at the end of tick t's logic, so it makes the tick's own picture there and
has the core show it at flip t, and the in-betweens (t-1 to t) at the
presents before it. Every picture is the same picture, two fields sooner
at 59.83, 60, 90 and the 120s; with the Real type's one-field ticks one
field sooner (its tick of a field at 60 gets its own picture early and no
in-between). The game's own drawing of the tick still happens, and is
what the display shows wherever no picture is scheduled.

- The tick's own picture must be the game's to the pixel. Its drawing is
  the game's own with its uploads let through (`fb.own`; the in-betweens
  skip them, as before), begun after the picture's SAVE so that the core
  puts VRAM back at its SHOW. And the uploads the logic asked for that the
  library has not done yet are done first (`fb_queued_loads`): the
  library queues an upload behind the drawing of the picture before,
  which is still going at the logic's end (in scene 0x75 four entries
  wait there at every tick), so VRAM does not have the tick's palettes
  yet. Without them the lamps of scenes that step a palette showed the
  step before (8 of 14 scenes had pictures that were not the game's).
- The library's queue: 64 entries of 0x60 bytes (the routine, two
  arguments, the first's copied words from +12), in at `FA_GPU_Q_IN`, out
  at the next word. Its address and the address of the routines' table
  (the upload's is the ninth) are read from the library's own code, by
  where LoadImage is: `lui/lw` at LoadImage + 0x2c, `lui/addiu` at
  LoadImage + 0x1c10 (NTSC-U: table pointer 0x80062bf8, queue
  0x8009ad40). Other instructions there: no early pictures. Checked on
  the NTSC-U disc only; the others have the same library by the notes'
  other addresses, their queues not seen.
- A tick with none before it (the first after a scene change, a menu, a
  gap) makes no early picture: its flip is not known well enough, and a
  picture a field early would be followed by the display's own, a tick
  behind.
- The tick's own picture is held (the SHOW's bits 24..27, 2.5) for the
  presents of one tick less one: if the next tick's pictures come late
  (the game longer at a tick) the display's own would be a tick behind
  it. A stall longer than that shows the display's own, one tick back,
  until the next tick's pictures.
- Where the loop is left (scene change, battle, menu) the game presents
  the last tick's picture at its flip itself; before this the picture
  after it was an in-between from before it, a step back of one present
  at every scene's exit at 60, which is gone. At a battle's start the
  game's own swirl shows its two buffers, the newer first: that step
  back is the game's and is there with FPS Unlock off.
- Measured: 21 scenes (walked, stood in) at 60, 90 and 120 on lightrec:
  the pictures are the tree before's, each 2, 3 and 4 presents sooner,
  but the first two after the state's load; two movie-backed scenes,
  where nothing is built, as before. A run with a scene's exit, the
  menu opened and closed and a walk begun again, at 60, 90 and 120 and
  with the Real type (lightrec): no picture of the game's shown after a
  later one. The Real
  type at 60 and 120: one field sooner, the same pictures. With PGXP
  (memory only) and 2x on the software renderer the same. A state saved
  mid-walk and loaded, in the run and in another: the same pictures.
  First new picture after the pad at 120, walking: present 3 with the
  type Interpolated (7 before), 1 with Real (3 before).
- Cost: the tick's own picture is one more drawn each tick. Interpreter,
  software renderer at 1x, walking: 40.9 M host instructions a run
  against 35.2 M at 60 (+16 %), 30.1 M against 27.2 M at 120 (+11 %).
  The game's own drawing of the tick, now seldom shown, is still done.
- The world map (`wm_build.c`) the same way. Its hook is at the present's
  wait, with the tick's table built and linked by the game: the tick's
  own picture is that table drawn as it is (`wm_own`: PutDrawEnv and
  DrawOTag from the table's entry 2500, the present's own second half;
  the present itself cannot be called a second time, its first half
  links the windows' chain into the table again and the list then leads
  back into itself: nothing drawn), with the animated textures at the
  field of the tick's flip, shown at the flip with a hold; the ones
  between are for the presents of the tick's own fields before it, and
  one whose present has gone by when the tick's work is done is left
  out (`wm.late`; no picture was missing in the runs below). Measured: walking, standing,
  the windows of the first entry, a walk into a place, an encounter with
  the Real type, at 60, 90, 120 and with the Real type at 60 and 120:
  the pictures are the tree before's, 2, 3 and 4 presents sooner (a
  field with the Real type), but the first. Cost, interpreter, walking:
  61.0 M host instructions a run against 54.4 M at 60 (+12 %), 50.4 M
  against 47.1 M at 120 (+7 %); the scene drawn again from the tick's
  state instead of the table as it is was +36 % and +21 %.
- The G-bike (`mg_gbike.c`) the same way as the world map: its hook is
  at the tick's VSync(2) with the tick's buffer built, and the tick's own
  picture is that buffer presented as the game presents it (`mg_picture`).
  Measured, riding and steering: at 60 and 90 the tree before's pictures
  2 and 3 presents sooner; cost 68.0 M host instructions a run against
  59.7 M at 60 (+14 %), 54.5 M against 50.3 M at 120 (+8 %).
- A present less at the 120s, where the tick's work ends too late. Early,
  a tick's first picture between is for the second present of the tick's
  first field. On the G-bike the tick's work is often not done by then,
  and that picture was left out every tick (three new pictures in four
  presents). From the first tick that happens at, all of the tick's
  pictures are a present later, evenly (`less`: the ones between at flip
  - N + 1 + k, the tick's own at flip + 1), until a tick with none before
  it: 3 presents sooner than the tree before in place of 4, every
  picture shown. The same rule in the field's and the world map's
  builders, where it was not met in the runs above.
- The submarine (`mg_sub.c`) the same way: the tick's own picture is the
  buffer its drawing part built, drawn as the loop draws it after the
  wait. Measured, steering: at 60 every picture of the game's two fields
  sooner. Where the game takes three fields to a tick there, the tree
  before showed the tick's picture, a picture between and the tick's
  picture again (a step back of one present, 6 in the run); now the
  tick's own, held, the one between, the next tick's own. Cost 74.0 M
  host instructions a run against 70.2 M at 60 (+5 %), 77.6 M against
  74.8 M at 120 (+4 %); the scene drawn again from the tick's state was
  +42 % and +23 %.
- The coaster (`mg_jet.c`), whose tick is one field: the game shows a
  tick's picture at the flip after its own, so early is one field
  sooner, not two. The tick's own picture is its buffer's two tables as
  built, drawn as the loop draws them after the wait, for the flip; at
  60 that is the only picture a tick makes. The pictures between are
  for the presents from the flip before to this one, so their number is
  that interval's (`last_flip`), not the count of presents after the
  flip: at 90 a field has two presents and the next one, and with the
  count after the flip every other tick's picture between was for a
  present gone by (108 different pictures in 160 presents; the tree
  before showed 134, now 160). The tick's own is held over the presents
  of its field. Measured, aiming, interpreter: at 60 every picture of
  the game's a field sooner (159 of 159), at 120 the tree before's
  pictures two presents sooner (298 of 300), no picture late and none
  refused at 59.83, 60, 90, 119.88 and 120, on lightrec too; the RAM
  after 300 fields the same as off but for the four site words at 60
  and 120. At 90 the pictures are not the tree before's (the ones
  between are other fractions) and were looked at as images only: no
  picture twice, none nearer the one two before than the one before.
  The run's time was within its noise of the tree before's.
- The chocobo race (`mg_choco.c`): at the wait the tick's buffer has
  the course and the models but not the head-up display, which the race
  draws after it. The tick's own picture is that buffer with the display
  drawn into it by the race's routine, the count one on (as the pictures
  between have it), presented as the race presents it; the section puts
  the buffer back. Measured in a race (the field's request, a bet placed
  with circle, Start), steering, interpreter: at 60 every picture of the
  game's two fields sooner (78 of 79; the one not is the first tick,
  which has none before it), at 90 the tree before's pictures 3 presents
  sooner, at 120 three (the `less` rule, from the first tick on); none
  late after that, none refused. The run's time +5 % at 60 and +2 % at
  120 by the clock.
- The snowboard (`mg_snow.c`) as the coaster: the buffer is whole at the
  wait, the tick's own picture is it drawn as the present draws it, and
  the pictures between are counted from the flip before (a tick is one
  field or two there). Measured riding down (up held from the start
  line), steering, interpreter, a field a tick throughout: at 60 every
  picture of the game's a field sooner (159 of 159), at 120 the tree
  before's pictures two presents sooner (298 of 300), a picture for
  every present at 90 (160 of 160); none late, none refused. A stretch
  of two fields a tick was not met in the run. The state's magic word is
  its own now ("MGN2"): it was the submarine's.
- Fort Condor (`mg_condor.c`). Its builder made no picture at all, in
  any screen, since it was written: it counts its areas' words before it
  builds, and the count it compared with (CD_WORDS, 0x1400) was not the
  areas' (0x1200), so at 120 each of the game's pictures was shown twice
  (321 builds, 0 pictures). With the count right the pictures between
  are made (320 in 321 ticks at 120), and the RAM after 200 fields is
  off's but for the two site words at 60, 90 and 120. Early as the
  coaster: at the wait the table the tick before built is whole, its
  picture is that table drawn as the present draws it, for the flip,
  and the pictures between are counted from the flip before. Measured
  with a unit set and the game started (gil given before the field's
  request, a fighter bought and set, Start the game), interpreter: at 60
  the game's pictures a field sooner (158 of 159 with the view moved
  each way), at 120 the pictures two presents sooner than with the count
  alone right; none late, none refused at 60, 90 and 120. The hand and
  the gauge at the left are moved in the wait itself (the picture the
  game draws after it has them a tick newer than its scene), so an early
  picture in which one of them moves has it where it was: a 4 by 2 pixel
  piece of the gauge once in 159 pictures, the hand a pixel off while it
  moves at the map's edge. They are shown no later than before, the
  scene a field sooner. By the clock the run is +4 % at 60 and +50 % at
  120 on the tree before, which built nothing there (8.5's figures for
  the pictures between are what the drawing again costs).
- The battle (`bt_build.c`). The builder already runs at the start of
  the frame's wait, with frame k and frame k-1 known, and the game shows
  frame k-1 at the flip after that wait and frame k a frame later. Early:
  frame k's own picture, its chain as built with the tables linked,
  drawn as the callback will draw it, for the flip, held over the
  frame's presents; the pictures between frame k-1 and frame k for the
  presents from the flip before to this one (their number that
  interval's). The own picture is made first: without it the game shows
  frame k-1 at the flip, and no picture between may have gone before
  that; a cut, a frame with none before it or no room for the draws
  again has the own picture alone, at a cut from the first of those
  presents. The battle's frame is long in the
  building, so the first present after the flip before has often gone
  by when the wait begins: `less` is here a count, the presents all of a
  frame's pictures are put later, the most a frame has needed since the
  last frame with none before it. Measured in the formation the lanes
  use, a command given and a target picked, 420 fields, the 3D's rows
  hashed at every present: at 60 every 3D frame of the game's 3 fields
  sooner on the interpreter (95 of 96) and 4 on lightrec; at 120 5
  presents and 6, against the tree before; no frame after a newer one;
  418 and 834 different pictures in 420 and 840 presents. By the clock
  the run is the tree before's.
  `less` goes down again: after eight frames in a row that needed less
  than it holds (BT_FIT) the pictures are a present sooner from then
  on, and that frame's first picture between, whose present the frame
  before's own picture has, is left out. Idle on the interpreter at 60,
  300 fields: the 24 first frames 4 fields sooner, one built late, 8 at
  3, the rest at 4 again (the tree before: 3 to the end); with the
  command and the target, 70 of 96 frames at 4 where 1 was, none after
  a newer one. On lightrec, which needed none, the pictures are the
  same present for present.
- The hands over the battle's 3D. The hand that points at a target is
  not the frame's: every field the callback draws it on the buffer on
  show, from a list of its own (two tables of two entries at 0x800F508C,
  the index at 0x800F1994 on the American disc), in three steps under
  drawing environments of their own: what was under the last hand put
  back from a place off screen, what is under this one kept there, the
  hand. A picture covers the 3D's rows, so the tree before showed the
  hand only at the presents that had no picture: one in four at 60, one
  in eight at 120. Now every picture has the hands in it, drawn after
  the chain from that list's packets: a sprite under an environment as
  wide as the 3D (not a hand's rectangle, not the place off screen),
  written to the GPU as words, not as the list (its last node is one the
  3D's chain links elsewhere). The list's place is read from the
  callback's code where it clears the table (`bt_hand_find`); where
  that is not found the battle has the schedule from before early and
  the game's own picture at the flip. Limit: the hand in a picture is
  the one of the field the pictures were made in, once a frame, so after
  the pad it moves 1 to 4 fields later than the game's own, which moves
  the field after (pressed at four fields in turn: the game 51, 52, 53,
  54, the pictures 52, 56, 56, 56 at 60). Chosen over showing the
  game's own pictures while a hand is up (the 3D a frame back each time
  one comes, 15 Hz while it stays) by the council, three to none. To
  have it the field after, the hand would have to be drawn on the
  pictures each field by the core.
  Not run: a hardware renderer on a real GPU (lavapipe only, as all of
  the pictures), the three other discs.
- The world map's fade out (a place walked into) at the 120s on the
  software renderer did not darken in order: every second present was a
  picture half drawn, darker than the one after it (mean brightness 20.4,
  9.4, 8.8, 2.8, 8.8, 2.8, 2.4 ...; 20.4, 8.8 x4, 2.4 x4, 0.5 x4 now, the
  game's own levels). The game draws each level of that fade a field at
  a time into both of its buffers, flipping the display every field, so
  the buffer a field showed is drawn into in the next. A present of the
  unlocked scan that begins a few lines before the console's vertical
  blank is the picture of the field that ended, and is scanned from the
  rows the core takes at that blank (gpu.c, `gpu_stock_snap_take`); none
  were taken while the scan was in its own blank, before its first line,
  so the whole present was scanned from the buffer as the game drew the
  next level into it. They are taken there now. Not the builders'
  pictures and not the early ones: the same with neither. A hardware
  renderer shows a present's picture at its end, the display then on the
  buffer the game finished: by the code it does not have this (not run).

### 5.6 The way out (ff_blank.c)

Out of a scene, and off the world map into a place, the loop is left and the
next module loads while the vertical blank's callback (0x8001146c, mode 1)
does the fade: the byte 0x80071a58 is which one (3: 34 levels by 0x10; else 18
by 0x20), the level the second halfword of the fade (0x8009ac42). Every field
it turns to the other frame, shows it, and darkens the one it does not show
once more (0x80013800 makes the packet). So the light went down every second
field, and the two frames, a tick apart, came in turn.

Its call of 0x80013800, at 0x800114bc in the program that stays (a group of
its own), goes to `ff_fade` first. There the pictures of the next field are
made, all from one frame, the one darkened at the even levels: into a slot
each, darkened by what it is short of the present's light, which goes down by
8 (16 for the shorter fade) a field, evenly over the field's presents. With the
library's queue not empty or the GPU at work for the loading there are none for
that field, and the display is the game's. The callback itself, the levels and
the time they take are as they were: the RAM differs in the word of the call
alone. On the three other releases the same code, the same place of the call
(ff_addr.h, FA_FADE_ON, FA_FADE_STEP).

The lanes ff7scenes and ff7world take a way out each at 120 and count the
presents to a step of the light: two, where the game has four.

### 5.7 The menus (ff_blank.c)

The main menu with its screens, the shop, the names, the party and the save
screen each draw a picture a field in a loop of their own, and the results
after a fight in the vertical blank's callback (mode 4). All are of one make:
two lists, two display environments with the two drawing environments right
before them. A turn shows the picture drawn last (PutDispEnv), sets the other
buffer up, has the list made last drawn in it, and makes the next. So at the
PutDispEnv the list of the picture coming on show and the one of the picture
after it are both whole.

That call is the site, in the kernel (two) and in each module (a group each);
`ff_menu` finds the menu by where the call goes back to (FA_MENUS, ff_addr.h).
It pairs the two lists packet by packet: a drawing is the same one where its
command and its texels are, looked for up to 48 on. Each present inside the
field then has the later list drawn with every pair's corners and colours part
of the way.
- A sprite that moves unlike the ones beside it (the hand that points) is
  somewhere else and not on its way: it stays until the game's own picture.
- Nothing moved: no picture. A quarter of the drawings with no pair: another
  screen, no picture either.
- When a present is comes from PICTURE_PHASE (0x1F802074), not from the count
  of the vertical blanks: these begin where a present does, where the present
  number can be the one ending or the one beginning, and the callback comes
  before the count and the loops after. The swirl and the way out ask the same.
- Every picture of Off's is on show at 60 and 120, in order, in each of them.
- The shop and the names fade in by little more than a level of the software
  renderer's 32 a field, so some of theirs come out the same.

### 5.8 The opening's credits and the end of the game (ff_blank.c)

FIELD/ENDING.X, in at 0x800a0000 from the logos to the "New Game" screen. Its
loop draws the title and the lettering that flies over it, 10 to 18 pieces, a
picture in two fields, with lists and environments as the menus' (5.7). It
turns the display first and makes the next list after. So there are two sites:
the turn (`ff_menu`, FA_CREDITS) notes where the presents are from there, and
the loop's DrawOTag (`ff_list`), early in the same tick, has the pictures made
between the list on show and the one that goes to the GPU. A tick is taken to
be as long as the last one. Every piece moves by itself, and alone.

The same module, asked for with 1 (the field's request byte 5), is the end of
the game: another list of steps (`0x800a5048` on the USA disc, that of the
opening at `0x800a3934`) for the same loop, so the same two sites have it.
- The names go up a line a tick, all as one. A place between two lines is
  one only above the console's resolution: the pictures say what is left of
  a packet's way with PART (2.5), and at 120 the names go a quarter of a line
  every present at 4x. At 1x, and with the software renderer, they stay at
  whole lines.
- The stars after them are 256 lines in two arrays, a star the same one in
  both, that a step of the list (0x1d) sends by itself: a third site
  (FA_STARS). SLPS-00700 has no stars. The display is 640 wide then, and
  so is the picture.
- The stars take the game over half a field, and at 120 the first present
  after the turn has begun by then. The pictures all come a present later
  from then on (`ff_credits.late`), the last in the place of the loop's own,
  so they stay evenly apart.
- The list waits (step 0x1b) for a place in the music of the scene before it:
  a request from any other scene stays there until that step is passed over.
- The disc change (FIELD/DSCHANGE.X) is a still picture whose light goes up
  or down every field: nothing to put between. The patch goes on with the disc
  put in.

The loop that darkens it all once a key is pressed, the logos' and the game
over screen's go down or up by less than one of the software renderer's 32
levels a tick: nothing to put between.

## 6. Battle group

Commit d90298e4. 18 site words in `scus94163_battle_writes`:

| Site | Original | Role | Entry (BT_FPS_CODE +) |
|------|----------|------|-----------------------|
| 0x800D8AA0 | 0x0C00F3B7 (jal VSync) | the wait: the build runs here | 0x00 |
| 0x800B8440 | 0x0C02E55A | the stage draw 0x800b9568 | 0x08 |
| 0x800BA460, 0x800BA530 | 0x0C02E966 | actor draw, party / enemy | 0x10, 0x18 |
| 0x800BA490, 0x800BA558 | 0x0C02EC0C | shadow draw, party / enemy | 0x20, 0x28 |
| 0x800BA114, 0x800BACE4, 0x800BB2A0 | 0x03E00008 (jr $ra) made j | posts of stage, actor, shadow | 0x30, 0x38, 0x40 |
| 0x800BA758 (root), 0x800BA7E4, 0x800BABE0, 0x800BAC30, 0x800BB794, 0x800C1430 (root rotations), 0x800BB10C (bones) | 0x0C00F087 (jal RotMatrix 0x8003c21c) | record the rotation words | 0x48 (root), 0x50 (bone) |
| 0x800D32AC | 0x03E00008 | post_emit, the parts draw's return | 0x58 |
| 0x800D2AAC (Japanese 0x800D2E88) | 0x3C01800D | bt_entry_emit, the parts draw where its faces begin; in a build the core draws them (PATCH_MANAGER_FACES_PORT) | 0x60 |

### 6.1 Design

The build runs at the wait AFTER the game's DrawSync(0) and before the game's
VSync (the stub tail-jumps into the game's VSync with `$ra` = 0x800D8AA8).
- The pictures between are not all made there. What is found once for all of
  them is, with the frame's own picture; then each picture is a piece of work
  of its own (`bt_pictures`): RAM as the wait found it, the tables linked and
  the record's edits put in again. Those the wait has presents for are left
  to them (`bt_later`, PATCH_MANAGER_LATER_PORT): the core runs them at each
  present's start, the game's registers, RAM and time as they were. A picture
  is made by the present before its own at the latest, and all by the field
  the wait ends at, or the present before where a field has less than two
  (`lt_end`), so the game's memory is the wait's for each. The pictures are the same, bit for bit, as made at once
  (checked at 59.83 to 120 on both CPU cores). A frame that draws off the
  screen (`bt_off_screen`), or the one after it, has them all made at once.
- The hooks record each draw: the pool range it wrote, `sp`, the camera, the
  bone and RotMatrix words.
- In one free section: unlink frame k's packets of the recorded draws; per
  in-between j, lerp the camera and the bones from k-1 to k, run the
  recorded draws again at their own `sp` into the other struct's tables,
  splice the new packets into k's entries, and present into the slot at
  flip + j.
- Effects' models (the parts draws) are put between face by face. As the
  draw returns the GTE still has its matrix, so every face of the model,
  shown or not, is turned again and kept with the packet it became
  (`bt_faces`; if the packets are not those of that walk, the call counts as
  not known). In between, a face goes from where it was in frame k-1 to
  where it is in frame k; one that only frame k-1 shows is drawn from a copy
  of its packet while it still faces the front, one that only frame k shows
  from when it does (`bt_lerp_models`). The most a frame has had is 4780
  faces (a summon), of 5104 there is room for.
  The game works out the depth of the faces it draws; the emit wrapper
  (`bt_emit`) that of all, so that such a face goes where it is in frame k.
  With none it went into the table's first entry, before all else: dark
  specks and hairlines over what a full screen of light covers (Bahamut,
  Kujata).
- What no model is known for (sparks, strips, rings, numbers) is made in the
  same order every frame, but for pieces that begin and end. So each frame's
  are taken by address, and where the two frames' lists are not in step they
  are aligned the cheapest way: a pair costs how unlike its two are, a piece
  that begins or ends a fixed price (`bt_align`). The chain's order is their
  depth's, another every frame. A pair that moves more than 96 px in any
  corner is a cut, all of the shape. Two things are the frame's own in every
  picture: a sheet (pieces with edges in common) more than a quarter of which
  is new or whose partners have no edge in common (`bt_sheets`), and a kind
  of which there are many more or fewer than before (`bt_kinds_new`: a second
  tunnel begun in the first). The packets of a parts call whose faces are not
  known are paired call by call, and lerped. The other packets of a frame (no recorded draw's: effects,
  numbers, cursors) are found in its own tables at its build, once linked,
  and kept in its record (`ol`, `oo`); the next frame pairs its own with
  those. By the next build the game has cleared that frame's tables, so
  walking them then found nothing and every such packet was new: a slash's
  arc and its sparks stepped at 15 fps. Mid-slash in the first battle: 9
  to 11 pairs a frame where there had been 1, and with the fraction held at
  0 (BT_TEST_FRAC, now test_frac in the builder's state) 19 % fewer pixels of the slash's area
  differ from the frame's own picture.
- The scratch struct's seven tables are cleared before the pictures'
  draws (`bt_clear`: every entry its cleared link, each table's end the
  link its chain leaves by), as the game's frame routine clears its own:
  the stage of some scenes (the cave with rain, formation 0x14) puts its
  packets among those already in an entry, and with the frame before's
  packets still there it linked into them, the splice found no entry for
  that and the whole picture was dropped.
- The pictures' packets go past frame k's in its pool where there is room
  for the draws again (a quarter more and 1 KiB); where there is not (a
  scene with three in the party and many packets: about 75 KiB used of
  the pool's 112 KiB, 73 KiB of it the draws') they go to patch memory at
  0x80820000 (`BT_ALT`, 128 KiB), which the GPU's DMA reads as it reads
  RAM.
- The entries a picture's packets went into are the scratch tables'
  entries whose head is one of its packets (the op HEADS of
  PATCH_MANAGER_CHAIN_PORT, the tables being cleared). They were found by
  walking the new packets by their lengths to where they lead out; an
  actor's packets in some scenes (formations 0x6D to 0x72, 0xB4 to 0xB9,
  0xE7, 0x21F, 0x279) lie with words between them that are no packet's,
  the walk read those as packets and about half the frames' pictures
  were dropped.
- With all of it, the formations that had no picture between the 3D's frames
  (64 of the first 85 the sweep ran) have one at nearly every present;
  the lane `ff7battle` (run.sh) runs formation 0x14 with three in the
  party at 120 (46 new pictures in 96 without them, 95 with them).
- A draw whose inputs equal frame k-1's is skipped (`bt_same`; 12.5 % of
  draws skipped in one state).
- A camera cut (a jump of the translation, or of an element of the turn by
  more than 1024) means no pictures between that frame (`bt_cut`); its own is
  on show for those presents too. A turn that goes on from the frame before's
  (each element's step that one's to within 1024) is no cut up to 2100, some
  30 degrees a frame: views swing round that fast in many spells, summons
  and limit breaks, and stood for a frame in the middle of it. Of 123,729
  frames of the abilities and 82 fights 919 were cuts; 111 of them were such
  turns, and none of the 111 another view.
- Nor is a turn about the axis of the one before it, by up to 65 degrees
  (`bt_turned`; another 78 or more of the 919): faster swings (Life, Bio,
  Typhon) and the frame in which a view that turned far at once comes to
  rest. Element by element a thing would be smaller between by up to 16 %,
  so the elements are made a turn's again, and of the camera's place and the
  world's middle the one that goes the less way is put between
  (`bt_camera_turned`).
- In both kinds of fast frame (`bt.fast`) what is on the picture goes far:
  the other packets' limits are four times as wide, and partners stay as the
  order and the picture gave them. Changed for nearer ones (`bt_pair_faces`)
  Typhon's tunnel of 240 pieces came apart.
- The camera's and every bone's in-betweens (angles and places) are eased
  (`FF_EASE`, ff_between.h): on the parabola through frames k-2, k-1 and
  k, so a steady movement goes evenly, a steady speeding up or slowing
  down carries from one frame's in-betweens to the next's with no jump,
  and a step in from the other way or none starts from rest; a step in
  past three times frame k's is taken as three times, so nothing goes
  past frame k's or back past frame k-1's. Without frame k-2 (the first
  frames, a cut from it, another actor or bone there) the in-betweens
  start from rest. The battle keeps three frames' records (`rec[3]`) for
  it. tools/patch_manager/ff_between_test.c checks the curve: the ends, no
  overshoot or turning back, a steady speed moving evenly, and at the
  3D's four and eight presents a frame the step's changes at the frames
  at most half the lerp's.
- The frame's build runs on patch memory's stack below the hooks'
  (`bt_build_stack`, bt_fps.ld): a redraw's hooks (bt_pre, the bones)
  start their own stack at `bt_stack` while the build's frames are live,
  and a build on the same stack had its frames overwritten by them; the
  linker script refuses a build stack that is not below.
- A pooled slot count of 16 (BT_SLOTS): with the build before the wait
  about 5 of the previous frame's 7 pictures are still scheduled at 120.

### 6.2 Rules the battle found

- A hook may only replace a control transfer (2.2). The parts-draw entry hook
  (replacing the first instruction of the routine) leaked the console time
  of that instruction on every call.
- The core's CAUSE.CE residue when an interrupt falls at a `j hook` against
  a `jr`: the core takes an interrupt at a patch's hook as it would without
  the hook (8e010e3f, after the CE work f3bb09e8 (pre-rebase)).
- A section's DrawOTag while the game's list is in flight garbles pictures
  (found on the G-bike, 8.2). The battle builds after the game's DrawSync(0)
  for this reason.
- The camera is computed last (0x800bb75c): the in-betweens cannot use the
  tick's camera before the stage's draw; the build records at the draw and
  replays after.

- An actor's draw reads more than its bones: the model's look (FA_B_LOOK +
  n * 0xb9c: size, tint, flags, parts) and its state (FA_B_STATE + n * 0x74).
  The game steps them once the actor is drawn (one that is beaten turns red
  and fades), so they are kept as the draw is called and put back for the
  draws again; from what stood at the wait the tint was a frame early.
  What he holds is drawn with his shadow and has a record of its own
  (FA_B_HELD + n * 64: its matrix, its model, how many, the flags of each):
  the model and the flags are kept with the look, or it was translucent a
  frame before he was, as one struck down goes.
- A solid's faces (the ice of a spell) are made in another order from frame
  to frame. Paired by that order a face was put between two others and
  stretched across the thing, in light streaks. Pairs that change their shape
  change partners among themselves, and with what the frame before has left
  over, until the corners have the least way to go (bt_pair_faces); a face
  still far from any is new. Smoke is the same: its puffs stand still and
  change their picture, and as one goes the others move up in the order. One
  that keeps its shape changes only for a partner that stands where it does,
  and where half of a kind stand still one that jumps is new.
- A stage's draw steps the stage: ten parts of 0x34 bytes (FA_B_PARTS: angles
  and place; the rings of the last fight, the walls that pass the lift at
  1000 a frame, the train's), the counts of a shaking one (FA_B_SHAKES). Its
  light (FA_B_LIGHT) is stepped after it. So are the bits by which it leaves
  some of itself out, or all (FA_B_HIDDEN): an effect that hides the stage
  can end between the draw and the wait, and the pictures between had the
  stage under the effect's stars for one frame (Pandora's Box). They are kept as the draw is called
  and put between the two frames' for the draws again: from what stood at the
  wait the parts were a step ahead in the pictures between, and went back
  with each frame's own. Of the 90 stages 1, 18, 57, 68, 69 and 78 are not of
  the plain kind (the first byte of the stage's first section).
- At a cut there is nothing between, and the new view is on show for those
  presents too: held back to its flip, the old view had 15 presents and the
  new one 1, and a flash of one frame was hardly seen.
- The game's count of frames (B_COUNTER) goes from 255 to 0: frames follow
  each other modulo 256, or every 17 seconds one has no pictures between.
- A pose has two ways to be written: RotMatrix (0x8003c21c) turns by y, x
  and z, so x, y, z is also half a turn less x, y and half a turn, z and half
  a turn. An animation goes from one to the other between two frames, and put
  between number by number the figure turned right round in one frame (seen
  as one stands again after a summon). Frame k-1's angles are taken the way
  nearer to frame k's (`bt_turn`).
- The callback draws frame k-1's list the field after the flip. A frame with
  little to do reaches its wait before that, the GPU idle and the list yet to
  come; what the list draws off screen for frame k to use as a texture (the
  enemies a summon cuts in two) is not there. The callback's first word is
  the struct it drew last: where that is not the last one flipped and the
  list draws off screen, or copies its picture there (the heat after Ifrit's
  fire: each frame's list ends with the copy the next lays over itself),
  every picture clears and draws it first (`bt_before`). Without the copies
  there was one frame of whatever the texture memory held.
- Limit: such a short frame's upload also reaches VRAM before the callback
  draws the frame before it. At one cut of that summon a frame has the floor's
  grey palette and is never seen so on the console, the next frame's palette
  being in by then; its own picture, made before there is a next, shows it for
  one frame.
- The callback's word for not clearing the screen (FA_B_NOCLEAR) was one word
  off on the Japanese disc: pictures of some summons had the last one left
  behind them. All the battle's data addresses of the three other releases
  have been compared since with the code that reads them.
- The marker over the one whose turn it is, or who is pointed at, is drawn in
  the actor's draw (0x800C1394, from 0x800C14C0) while a window of the menu
  (FA_B_WINDOWS + 1, + 0x13) is in state 2. The menu steps that a field at a
  time, so it could be up by the wait where it was not at the draw: the
  pictures between had the marker, the frame's own did not, and it was gone
  for one picture. The four bytes it hangs on are kept with the actor's look.
- Every draw turns the marker on (128). A rotation with none in frame k-1 to
  go from is put back as the frame's own draw had it, or the marker was a
  step too far in its first pictures. And the marker is one more rotation
  before the bones: frame k-1's are found by their struct, not by their
  number, or the actor stood still between the frames where it comes or goes.
- The signs over the sleeping and the silenced turn a page by a count that
  every draw of one steps (FA_B_ICONS, 0x800C2000). It is kept with the
  actor's look, or the pictures between turned it several times too fast.
- One stage (0x3A at FA_B_STAGE) has rain: 256 drops (FA_B_RAIN, 52 bytes
  each) that the stage's draw lets fall 400, splash for eight frames and begin
  again at a height by the kernel's random numbers (0x80014BE4: its state at
  gp + 8, + 0xCC to + 0xD4). The heights and splashes (`bt_rain`) and that
  state are kept as the draw is called; a drop falling in both frames is put
  between them. Such a stage is drawn again though the view stands still.
- Two or more rotations of an actor near half a turn at once are a pose
  written anew (one turns the figure, another turns it back) in a way
  `bt_turn` has none for. Which way each goes is not known, so the angles are
  frame k's from the first picture between (`bt_ways`); its place is
  still put between.
- Each bone's way (its matches in frames k-1 and k-2, the cuts, the curve's
  terms) is found once a frame, before the first picture between
  (`bt_ways`, 800 bones; past those it is found again for each picture):
  up to seven pictures only take their place on it (`bt_way_put`).
- A place moved more than 1024 in a frame is a new one (BT_CUT_TR), but not
  where it goes on as it went to the frame before, to within as much
  (`bt_cut_tr`). One who leaps back after a blow at all of the enemies
  (Flash) goes 1275 a frame with the camera on him: the camera was put
  between and he was not, and stood before it and away again in every frame.
- A frame may come some presents late. Its forerunner's own picture is held
  half a frame past the next one's flip; let go before, the console's own
  display showed the late frame, and the pictures between then went back.
  The hold ends sooner where there are pictures between, for the slots: it is
  held up to the present before the first of them.
- The flames at the start of a limit break are cones one in the other, four
  calls of one model each (a quarter, mirrored by its flags), a new cone every
  four frames as the oldest ends. Where a frame has fewer or more calls of a
  model than the one before, they are aligned in their order
  (`bt_models_align`): flags the same, the corners and the colour near, the
  ones over next to each other. Each with the nearest first corner, as it was
  before, three quarters of a cone had their partner in the one that ended,
  and the flames fell in for the pictures between of every fourth frame.
- Seen and left: such a cone close to the camera, some of whose quarters are
  past the GTE's range, has an edge of a quarter in one picture (Earth Rave).
- The numbers over the sentenced and those going numb count down by the time,
  between the draw and the wait. Two bytes and the state's bits by which they
  are drawn (FA_B_COUNTS, 16 bytes an actor; 0x800C14C0) are kept with the
  look, or the pictures between had the next number before the frame's own
  had the last.

### 6.3 Results and limits

- 18 sites at the 15 Hz of the 3D: 3D 15 Hz, camera 30, menu 60, so the
  in-betweens are of the 3D frame (4 fields) at 59.83 and 120 (verified in
  the states tried).
- Battle CD-load transient: libcd words differ for a few frames on some
  abilities (a PROVISIONAL class in the gate's list).
- Host cost: the battle at 120 costs about 3 to 6 times stock per field
  (callgrind, lightrec, battle f300: 16.2 M instructions a field stock
  against 107.8 M at 120, 6.6x) (verified). Rule: guest instructions per
  vertical blank should be a fraction of a stock field's ~565k; the battle
  does not meet it yet (open).
- The walks of the ordering tables (taking frame k's draws out, finding
  the other packets, splicing each picture's packets into frame k's
  entries) are done on the host through PATCH_MANAGER_CHAIN_PORT. In the
  user's Machine Gun state at 120, interpreter: the patch's own code went
  from 380k to 155k guest instructions a field and the whole run from 974k
  to 749k; 300 fields ran in 2.46 s against 2.79 s. Under lightrec the
  patch's loops were already cheap: 0.5 % fewer host instructions
  (callgrind). RAM and pictures are the same as the patch's own walks, field
  by field, for 400 fields on both CPU cores (verified).
- Effect packets new in a frame (a spark, a number as it appears) have
  nothing to move from and are drawn as frame k's in every picture
  between, so they show up to one 3D frame early; the others move between
  frames (6.1). Holding them back until their own share of the frame
  (the i-th of n at (i + 1) / (n + 1)) is not used (limit): many effects
  make their packets anew every frame (a lightning spell at 120: 13,696
  of 24,808 packets over 169 frames have nothing in the frame before),
  and held back those would be in only part of each frame's pictures,
  the effect thinner than stock's. The frame after a savestate is loaded
  has no lists of the frame before either, so every packet counts as new
  there.
- The pairing of the other packets misses few: counted at 120 from the
  ability sweep's base state, the packets left unpaired that had one of
  the same signature unpaired in the frame before were 8 of 5,200 (a
  fire spell on all), 7 of 161,318 (a summon), 11 of 5,694, 5 of 4,517,
  and 322 of 24,808 in the lightning spell, whose bolts are new shapes
  every frame. Those are drawn as frame k's.
- The battle sweep (the notes' sweep tools: each case run in three
  instances in step, stock, 59.83 and 120, the RAM compared at each
  battle frame and the 3D's rows of each present), on the tree of
  2026-12-16, the battle group's site words not compared:
  - 283 abilities of the party (magic, summons, enemy skills, items,
    commands, limits): the RAM the same and every tick's picture the
    same at both rates in all of them. Escape and the Smoke Bomb end the
    battle (the RAM the same; pictures apart only after it, on the
    field). Aerith's fourth limit at 120: the effect's file area apart
    at one battle frame's end while it is read from the disc, the same
    from the next (a run at 120 ends where the scan's frame does, 10.9).
    Sense: new pictures at 80 % of the frames that move.
  - 1000 formations (240 battle frames each, the enemies acting): 992
    with the RAM and every tick's picture the same at both rates and a
    new picture at nearly every present (the last ten of them with the
    entries found by their heads); 8 left out because the stock run
    itself does not get there (0x10 to 0x13, 0x39D and 0x39F reach no
    battle frame 0x60; 0x339 and 0x33A hang with no patch in).
  - The notes' layers pass poked a word of the old battle code in game
    RAM (0x801f3470) and is not for this design.

## 7. World map group

Commit a03ff85f. 4 site words (group "world", WM_CODE 0x80840000):

| Site | Original | Role | Entry |
|------|----------|------|-------|
| 0x800A1664 | 0x0C00F3B7 (VSync) | the wait | WM_CODE + 0x00 |
| 0x800A167C | 0x0C0110EC (PutDrawEnv) | present, draw env | + 0x08 |
| 0x800A168C | 0x0C01112B (PutDispEnv) | present, display env | + 0x10 |
| 0x800B6218 | 0x0C03022A (ModelDraw 0x800c08a8) | models | + 0x18 |

### 7.1 Design

The tick is 30 Hz always. A free section replays the tick's draws in order
(W_FrameStart .. W_Models, 4.7) per in-between at the lerped camera and
entity set, with the animated textures at a fractional phase, and presents
into the slots. Sky (W_Sky0..2) cloud accumulators advance by the fraction.

Kept of a tick besides, and put part of the way:

- The place it was drawn at (0x80109d44, x and z): the game's own setting of
  it (0x800a6994) takes the entity's, brings it there by quarters while the
  word 0x800e56f8 is set, or leaves it alone on the snowfield.
- A place's step over the edge of the world, 0x48000 by 0x38000, is the short
  way.
- The row of the view's middle (0x800e55f0): the frame's start gives it to the
  GTE and the camera moves it after that, so a tick's is read from the GTE.
  With the word as the wait finds it, the view went up and down by some rows
  every tick by a mountain.
- The frame of an entity's movement (+0x53): stepped once it is drawn.
- The small things, wakes, dust and prints (0x800b40b4 draws them, 0x800b4244
  steps them, the list at 0x8010d9a8): drawn from where the tick drew them,
  the ones that ended in it too (the next two words are their list), the ones
  begun since left out.
- The snake's shadow (0x800b0bf4; its places, one a tick, 48 of them up to
  0x8010c42c).
- What the tick put in front of the scene: the chain of its table's first
  entry, without what is in the frame's primitive buffer, which is the scene
  and is drawn again. In it, the windows (5.3), the fade, a rectangle of the
  screen's size, whose colour goes on, and the snowfield's mist, two sheets of
  that size whose texture goes on.

The tick in which the way out is taken (the state 0x800e566c 6 or more) has no
pictures: its loop is left and the game never shows it.

### 7.2 Findings

- The OT's "empty" entry: ClearOTagR leaves entry 0 pointing to the library
  terminator 0x80062cbc; a replay that follows the chain must stop there
  (found for the mini-map).
- Draw order matters: W_Pos, then W_Sky0, then W_PrevPos, then the terrain.
- The terrain block list is 32 nodes of 0x18 bytes from 0x80109a38 (an
  earlier span-keep bug kept one node too few).
- An open bug of the notes' world-map work tree (world port at 1841aa6e +
  5849ef3f): the in-betweens showed a black sky (frame index 0x800a0bd4,
  packets 0x800c6770 + F * 0x24, cloud draw mode packets 0x8010b068 + F *
  0xc). The tree's commit a03ff85f is later; whether it fixed this is not
  verified here (unverified).
- Under the old CPU floors an encounter on the world map started one field
  earlier than stock, and the animated-texture swap came a tick late. In
  the tree the encounter starts at the same field at 120 as at Off
  (walking north from the world map state, interpreter and lightrec: the
  battle's module word at field 844 in both, the RAM the same but for the
  site words on every field before it); the texture swap is the game's
  own upload, its RAM the same, not checked on screen.
- The place the picture is drawn about (0x80109D44, three words) is copied
  from the followed entity (the word at FA_W_LIST + 8) at the frame's start.
  The tick can still move the entity after that, off a slope it was walked
  against, so the kept place is the copy: from the entity's own, the
  pictures between were a step away from the tick's. While the word at
  FA_W_SHAKE + 0xc8 is set the copy is brought to the entity by steps, and
  the entity's own place is kept.
- Tick pictures against stock: 31 of 31 found in the floor era.
- The world builder (0x800bc420..0x800bcf00) is 55 % of a draw frame's CPU
  in the game (11); the idle frame's VSync busy wait is 88 % of an idle frame.
- Cost: the world map at 120 takes about 2 to 3 times stock (estimate from
  the world and field figures; not separately measured in the notes).

### 7.3 Graphics Enhancements: the land far out

patch_scus94163_gfx, off by default. The game keeps four of the world's 63
blocks in memory, draws the 5 by 5 tiles about the place seen (20,000
units) and bends them down hard at their far side. With the option the
core draws the land in its place, from the file on the disc, out to
120,000 units, on a round world large enough for that.

| Site (NTSC-U) | Original | Entry |
|------|----------|-------|
| 0x800A82A0 | jal 0x800A71E8, the land's drawing | WM_GFX_CODE + 0x00 |
| 0x800AAF0C, 0x800B417C | jal 0x800AA8F8, how far down the bend puts a model | + 0x08 |
| 0x800B0D14 | the same for an effect, a quarter of it | + 0x10 |
| 0x800AE6F8 | jal 0x800A1DC0 in the sky's drawing, once where it ends is known | + 0x18 |

- **The land's drawing** runs the game's own first, for the time it takes
  and what it finds out as it goes (what covers the one walked), and then
  writes the request to PATCH_MANAGER_TERRAIN_PORT. The core projects,
  bends, lights and sorts every tile in the view, writes the packets into
  patch memory (no console time, 2.3) and links them into the frame's
  ordering table, and takes the game's packets of the land out of it.
  Their lengths and commands are left: the game writes those once, as the
  map starts.
- **What is near is as the game has it**: the same transform, light and
  texture, no bend within 20,000 units. Seen from above, half the world's
  blocks are the same picture bit for bit; in the rest a corner is a pixel
  off here and there, the GTE dropping the fractions of what it projects
  and the core not. The lane compares the lower rows of a picture with the
  option's and without it.
- **The bend**: ((d - 20000) / 1000)^2 down at d from under the view, so
  the sea ends about 65,000 units off on foot and further from higher up.
  Models stand by the same measure. A tile past the sea's end that is not
  high enough to be seen over it is left out.
- **The sky** ends, and its clouds stand, at a line the game takes from a
  point of the sea 16,384 units ahead (kept at FA_W_SKY_END): 26 to 32
  lines below where its own sea ends, from any height. The line put there
  is 28 below where the larger world's sea ends, so the clouds stand on
  that.
- **The ordering table**: an entry 16 units of depth, as the game has it,
  to 36,000; the rest up to 131,072 shares the entries below the sky's
  (2500). Within an entry the furthest is drawn first.
- **The file** (WORLD/WM0.MAP; its place on the disc is in the game's own
  table): 69 blocks of 0xB800 bytes of 16 tiles, LZSS each. The last six
  replace blocks 50, 41, 42, 60, 47 and 48 from the story's steps 1, 2, 2,
  3, 4 and 4 on (the word at FA_W_STORY), as the game's loader has it. All
  of the world's textures are in VRAM whenever the map is up. The core
  reads and unpacks the file once, at the first drawing (8 ms on the
  development machine), and keeps it until the game goes; a savestate has
  none of it.
- **Between ticks**: wm_build.c draws the land by the call at 0x800A82A0,
  wherever that leads, so every picture of FPS Unlock has it.
  The game's own drawing is not run for those: nothing of it is seen, and
  it is half such a picture's work. The tick's is, always, for its time and
  what it finds out.
- **Hanging bridges** (tiles 5, 18; 4, 17; 4, 14) swing while a script has
  them do so: the game turns up to 12 points of the tile (table at
  0x800C68E8, 20 bytes each) as it draws it, and moves the one walked with
  them. wm_gfx.c works out the turn with the game's routines and the core
  turns the same points. On a swinging bridge the pictures between run the
  game's drawing too.
- Which triangles are seen from the front is told by their corners on whole
  pixels, as the GTE's NCLIP tells it: the land being one piece, those cover
  it without a gap, and the third of them that come to a line is left out.
  By the exact corners single pixels of sky were left where the land turns
  away. (With PGXP by either.) Far triangles stay a texel inside their part
  of the page.
- PGXP gets the corners as they were before they were put on pixels.
- Not covered: the map under water and the snowfield (the word at FA_W_MAP
  is not 0), a disc in a drive, whose file is not there to read. Both are
  the game's own.
- About 2,300 triangles a picture on foot, 4,700 at most anywhere; the
  room is 13,000, and the furthest tiles are the ones left out past it.
- Host cost, measured on the development machine (lightrec, software
  renderer, walking): 0.3 ms a picture for the core's drawing; with the
  GPU's work for the land, 0.55 ms a present more than without the option
  at the console's rate and 1.0 ms at 120 (4.2 to 5.2 ms). A tile is held
  against the view by the box it is bent in, the bend is a table by the
  square of the distance, a point is divided only where a triangle that
  may be seen has it, and the packets are written where they lie.
- Checks: tools/patch_manager/pm_terrain_test.c (the drawing, on a file
  made there) and the lane's ff7land, on each release.

## 8. Minigames

### 8.1 Shared code block

One block `mg_code` at 0x80860000 (limit 0x8086BE00) holds the four
builders; entries (8 bytes each, in this order, each a `j` or a hook):

| Entry (MG_CODE +) | Role |
|-------------------|------|
| 0x00 | gb_last |
| 0x08, 0x10, 0x18, 0x20 | gb_part1..4 (object-draw recorders) |
| 0x28 | gb_model |
| 0x30 | gb_vsync |
| 0x38 | ch_wait |
| 0x40, 0x48, 0x50 | ch_bones1..3 |
| 0x58 | sb_exec |
| 0x60 | sb_vsync |
| 0x68 | cd_exec |
| 0x70 | cd_vsync |

The state of the running module is at 0x8086C000 in all four (mg_gb, mg_ch,
mg_sb, mg_cd are exclusive; each carries its own magic so a stale state of
another module is told from its own). Registers at 0x8086BE00, the game's `sp`
and the call slots at 0x8086BF00..0x8086BF0C, the stack top 0x80880000.

### 8.2 G-bike (MINI/HIGHWAY.BIN), commit ac04ae67

Loop 0x800a0184..0x800a038c. 6 sites:

| Site | Original | Role |
|------|----------|------|
| 0x800A0278 | 0x0C02ADCE (jal 0x800AB738, the loop's last routine) | MG_GB_LAST |
| 0x800A0288 | 0x0C00F3B7 (VSync(2)) | MG_GB_VSYNC |
| 0x800A97E8, 0x800A9C34, 0x800A9DC8, 0x800B0594 | 0x0C028AB7 (jal 0x800A2ADC, object draws) | PART1..4 recorders |
| 0x800AFE4C | 0x0C02C4AC (jal 0x800B12B0, model draw) | MG_GB_MODEL |

- Buffers: 0x800C4C4C and 0x800E8FAC (0x24360 each), pointer 0x80110A90, the
  flip byte 0x800B43BC (the replay must NOT toggle it), view 0x800B41C8 +
  matrix *0x801163E8, model entries *0x800BD658 + i * 0x24, the models' OT
  pointer 0x800B43C0.
- The build runs at the VSync(2) after the game's DrawSync(0), NOT before:
  a section's DrawOTag while the game's GPU list is in flight garbled the
  pictures on lightrec only (verified, the repro is recorded in the notes;
  the interpreter did not show it). The GTE (64 registers) is recorded with
  each replayed call.
- The riders' gauges (0x800AEB88) are stepped as they are drawn: the glow
  after a hit (0x8011004C, five of ten bytes) goes down by 8, and the
  portraits blink by chance (the byte after it). The redraw calls the draw of
  one gauge (0x800AECE4) for each with what the tick's own had.
- Callgrind: Off 4.90 G, 59.83 8.37 G, 120 13.92 G (verified).

### 8.3 Chocobo race (MINI/CHOCOBO.BIN), commit 420371ec

4 sites: the wait 0x800A0C80 (VSync(2), orig 0x0C00F3B7) and the bone
evaluation `jal 0x800AF11C` at 0x800A07F0, 0x800A0824, 0x800A14A0 (orig
0x0C02BC47).
- Packet buffers: the base pointer 0x800f5074 alternates 0x800b7a68 and
  0x800d6548 (0x1eae0 each); the camera block 0x800b7544; the tick counter
  0x800b7538; the flip byte 0x800b66cc; the course 0x800a2afc; the HUD
  0x800a8ae8; the models 0x800ae534.
- In-betweens are drawn into the tick's own buffer; slot (k & 3) | (builds
  & 1) << 2.
- The background's ordering table (buffer + 0x1C7E8, 4 entries) is the
  race's reverse one: the race clears it with ClearOTagR (0x8004418C) and
  draws it from its first entry. The builder cleared it with ClearOTag,
  and every picture between had no background where the race draws one
  (black where the sky is); it clears it as the race does. The lane
  `ff7choco` (tools/patch_manager/run.sh, with FF7_USA_CUE and FF7_BIOS)
  runs the race on the user's disc to a place with a background and holds
  every picture between at 120 to the race's own: none blacker than those
  beside it by more than one pixel in 200 (16 of 84,000 now; 1,236 with
  ClearOTag).
- 30 Hz module. Callgrind: Off 5.27 G, 59.83 9.46 G, 120 16.15 G.

### 8.4 Snowboard (MINI/SNOBO.BIN), commit 6c747c27

2 sites: `jal 0x800AAE98` at 0x800A04FC (orig 0x0C02ABA6; keeps the view at
0x801027F4 and the queue at 0x80101194, 0x2C bytes each, count 0x80102954)
and the present VSync at 0x800A1710 (orig 0x0C00F3B7).
- Terrain 0x800A212C, sky 0x800AAB88, display 0x800A5E80 / 0x800A1978 /
  0x800A633C / 0x800A1A68.
- The game runs at 60 or 30 fps (toggle word 0x80102848; the button 0x0800
  toggles). Callgrind in the 60 fps state: Off 5.13 G, 59.83 5.98 G, 120
  9.93 G.

- Two things in the redraw were not the tick's. The display reads its
  clock from the time source each time it is drawn while the byte
  0x801027A4 is set (PAL 0x80102844, Japan 0x80105370): drawn after the
  tick's work it can be a field on, and the digits went forward and back
  from picture to picture; the redraw clears the byte and draws the time
  the tick stored. The snow behind the board is one of four pictures by a
  count its drawing adds to (0x800DBA84; PAL 0x800DD7C8, Japan
  0x800DE650): the redraw takes one off first.
- The terrain's drawing adds the course's own objects (the balloons) to the
  queue, and the queue as kept has them already: the redraw puts the kept
  queue back after the terrain, or each balloon is drawn twice.

### 8.5 Fort Condor (MINI/CONDOR.BIN), commit de9a61c5

2 sites: `jal 0x800B9668` at 0x800B7EA0 (orig 0x0C02E59A, keeps the areas)
and the present VSync(0) at 0x800B7978 (orig 0x0C00F3B7). Tick 0x800B7AEC,
present 0x800B7874. 60 Hz module.
- The game's state is kept as areas (CD_WORDS 0x1200): 0x80096600 + 0x1100,
  0x800BE800 + 0x2400, 0x8010B800 + 0xC00, 0x8012C000 + 0x700. A halfword
  that moves by 2..1024 between ticks is lerped; others are not, and a word
  that is an address of RAM or the scratchpad in either tick is the tick's
  whole (ff_between.h, as on the submarine, 8.7).
- The notes' "VSync sites" at 0x800B2C64 and 0x800B2CB8 are CD loader polls,
  not waits.
- The builder calls DrawSync(0) inside the section, on patch memory's stack,
  after drawing and before SHOW (mg_condor.c).
- Motion limit: in the state the notes use, the scroll moves 3 px a tick and
  the in-between shows 1, then 2 px.
- Callgrind a user state: 38.0 M / 52.2 M / 52.5 M instructions per retro_run
  (Off, 59.83, 120).

### 8.6 Roller coaster (MINI/JET.BIN)

4 sites, the same places on both discs: the present's VSync(0) at
0x800A0770 (orig 0x0C00F3B7; PAL 0x0C00F36A), where the pictures between are
built; the things' draws `jal 0x800A0874` at 0x800A6A94 (orig 0x0C02821D) and
`jal 0x800A0D78` at 0x800A6AB4 (orig 0x0C02835E); the beams' `jal 0x800A3E58`
at 0x800A4728 (orig 0x0C028F96). 60 Hz module: a tick is a field.
- The present: DrawSync(0), VSync(0), then PutDrawEnv and PutDispEnv of the
  buffer just built (0x800D1964: 0x800AB898 or 0x800BDEF4), whose display
  environment shows the other's area, ClearImage, and its two tables (+0x406C
  the ride, +0x4364 the gauge and score, while the byte 0x800E25F4 is set).
  At the wait the tick before goes on show and this tick is built: the
  presents to the next flip are the ones between the two (as the world map).
- Kept as the tick draws: each thing's draw (the function, the matrix address
  and its nine words, the index, the record from the stack's fifth argument)
  and, at the beams' draw, the crosshair's place (0x800E25EC, 0x800E25F0),
  the firing byte (0x800D1C4C) and the guns' ten words (0x800B895C). At the
  wait: the camera's rotation (0x800EE404, nine halfwords) and place
  (0x800B83A8, three words).
- A picture between (mg_jet.c): the camera k/P of the way, the other buffer's
  tables cleared and built again by the game's camera (0x800A1450), ride
  (0x800A13AC, 0x800A12EC), cart (0x800A1B64 with 5, 0x28, 0), crosshair and
  beams between the two ticks' places, each thing from its matrix between the
  two ticks' (matched by function, matrix and record; rotation halfwords cut
  at 2048, place words at 0x4000), the sights (0x800A1A64); drawn with this
  tick's second table into the display area that holds that buffer's area.
  0x800A372C is not called: it advances the track's lists. 0x800A2058 is,
  last: it puts two quads without a size into the table for their texture
  page, which says how the lights over the track blend; without them the
  lights were half as bright in the pictures between.
- The pictures are early (5.5): the ones between for the presents before
  the tick's flip, the tick's own (its buffer as built) for the flip.
- PAL (SCES-00867): JET.BIN has six words more at 0x800A7D1C; the code and
  the data after them are 24 bytes further on (mg_jet.c's JP()), every
  address checked by the instructions that name it. Entered from a field for
  the test: 0x8009ABB0 = 5 << 16, 0x8009AAC0 = 0x0C00 (NTSC-U 0x8009ACE4,
  0x8009ABF4).
- Checked on the interpreter, no input, from user_coaster.st (NTSC-U) and
  from the PAL entry: new pictures 299 in 300 vblanks off, 449 in 450 at 90,
  599 in 600 at 120 (NTSC-U) and at 100 (PAL); the RAM the same as off but
  for the four site words, at the end and (NTSC-U, 311 ticks) at every
  tick's wait; the core's VRAM check finds no picture that leaves VRAM
  changed. Every stock picture is among the pictures at 50 and 100 on the
  PAL disc (300 of 300). Firing (mini_jet_b.st, lightrec, 120): the target
  plane and the beams move at every picture.
- The game's own pictures at 120 on the NTSC-U disc: 300 of 300 stock
  pictures are among them. Before the core's fix for a display moved in
  the console's vertical blank (9.3) 228 were, the others differing in
  lines 0 to 4 (the scan at 120 has shown them when the game flips).

### 8.7 Submarine (MINI/SUBMAR.BIN)

2 sites, the same places on both discs: `jal 0x800A1BE8` at 0x800A06C4
(orig 0x0C0286FA; PAL 0x0C0286FF), the first call of the tick's drawing
part, where what it draws from is kept; the loop's VSync(2) at 0x800A0B3C
(orig 0x0C00F3B7; PAL 0x0C00F36A), where the pictures between are built.
A tick is two fields (30 pictures a second at the console's rate).
- The loop: DrawOTag of the buffer the tick before built (its table at
  0x801B730C + index * 0x1800 from entry *(s16 *)0x800AD3BA, 0x801C5700 +
  index * 0x240, 0x801BCF58, 0x801BCF08), the index (0x800AD3B8) turned and
  the new table cleared, the tick's logic, its drawing part (0x800A06C4 ..
  0x800A0A18), sounds, DrawSync(0), VSync(2), PutDispEnv and PutDrawEnv of
  the new index. At the wait the tick before goes on show and this tick is
  built, as on the coaster.
- Kept at the start of the drawing part: 0x828 words, 0x800AD380 + 0xC80
  (the game's variables, flags at 0x800AD388), 0x800AE880 + 0x380 (the
  camera), 0x800B08E0 + 0x420 (the vessels), 0x800C2FC0 + 0xC40,
  0x800F5F40 + 0x40 (the view's matrix). A picture between (mg_sub.c): every
  halfword that moves by 2..1024 between the two ticks set k/P of the way
  (Fort Condor's rule; a word that is an address of RAM or the scratchpad
  in either tick is the tick's whole: a third of the way between two
  vessel pointers was an odd address, the game's load from it an address
  exception, and the game stopped in the BIOS at 90), the index turned to the other buffer, its table
  cleared, the drawing part run again as the loop runs it (its routines
  gated by the same flags, the GTE's matrix and projection distance as it
  sets them, the screen's shake into the drawing environment), and the four
  tables drawn as the loop draws them, into the display area that holds
  that buffer's area.
- With the fraction fixed at 1 (MG_TEST_FRAC=4096) a picture between is the
  game's own picture of the tick: the replay draws what the tick draws.
- PAL (SCES-00867): five words more before 0x800A18E8; the code and the
  data after them are 20 bytes further on (mg_sub.c's SP(), the stub's
  SM_CAMERA), every address checked by the instructions that name it.
  Entered from a field for the test with index 4 (0x8009ABB0 = 4 << 16,
  0x8009AAC0 = 0x0C00; NTSC-U 0x8009ACE4, 0x8009ABF4).
- Checked on the interpreter, moving and turning: new pictures 99 in 200
  vblanks off; NTSC-U 198 in 200 at 60, 396 in 400 at 120; PAL 199 in 200 at
  50, 399 in 400 at 100. The RAM at the end the same as off but for the two
  site words. Every stock picture is among the pictures at 50 and 100 on the
  PAL disc (200 of 200) and on the NTSC-U disc at 60 and 120 (199 of 200:
  the run's first picture, before the two runs meet).

## 9. Core-side findings

The patch is code in the game and rules in the core. These are the core
changes it depends on and the bugs they came from. Where a fix is in the
tree, its commit is named.

### 9.1 Interface

- Patch memory, ports and the savestate sections: 2.3 to 2.5. Frozen rules
  from the shared rules file: patch memory 2 MiB at physical 0x00800000;
  ports IDLE, PICTURE, FREE; new struct fields are appended; a new
  `lightrec_state` field goes before `code_lut[]`; without a Patch Manager
  disc the core is upstream bit for bit.
- Lightrec: patch memory is the map PSX_MAP_PATCH with its own LUT slice,
  `patch_code_map` and inline arms. After any change to `struct
  lightrec_state` the stale objects must go (`rm deps/lightrec/*.o`: the
  tree has no .d files).
- Savestate: the optional sections are searched through the frontend's
  whole 16 MiB buffer; state.c stops at the first unnamed section (the
  "OCREM" remainder is its own section). Picture sections PMPIC and PMPICD.
- Patch memory takes no time and runs no events (c5e41f3c, d88ea9ea): the
  load/store branch for patch memory is before the event check, and the
  +3 cycle charge applies at 0x00807568 only.
- PGXP: patch memory has a shadow (7ba4acdc "PGXP: patch memory keeps
  precise vertices"); kept primitives' PGXP data is read at their RAM
  address, so in-betweens fall back to native vertex precision (verified).
  An "empty" PGXP value is not a named item in the notes; the nearest facts
  are this and the OT's empty entry (7.2).

### 9.2 Free ranges and sections

2.7. Commits: 3f0c23d8 (lightrec compiles free-range code), 05292235 (with
every patch off the processor runs the plain paths).

### 9.3 Bugs found through FF7, with their fixes

| Bug | Cause | Fix | Lane test |
|-----|-------|-----|-----------|
| GPU thread command-kind race | a command drawn in a picture was published as a plain command and its kind set after; the thread could read it and draw it into VRAM instead of the overlay | b7ff2f27 "GPU thread: a picture's command is the picture's before the thread can read it": the record gets its kind when published | a case with 1000 small blended rectangles |
| Lightrec store in a delay slot over cached code | the overlay loader (0x80016360..0x800166a0) does `sb` in the delay slot of a `bne`; lightrec did not invalidate the code it overwrote: black screen after the field-to-battle transition | 6359bd20 / be580507 (also 7817fd1b in the log) "Lightrec: a store in a delay slot over cached code is done by the generic path" | dsstore |
| Load in a delay slot leaving free code | on the interpreter the free code's pending load landed after the game's first instruction | f076e43b "Patch Manager: a load leaving a patch's code is done as the game goes on", with 6bdbfb07 "lightrec: complete loads before returning from free code" | free_load_test.S |
| Scan off the console's grid | a state loaded half a field off the console's grid stayed so at 59.83 | ce5e176f "the scan goes back on the console's grid after a load or a setting change" (GPU_StockReanchor, requested at load with GPUSTOCK and at presents/fields change), f8e2e2db | stock_reanchor |
| Non-aligned picture rectangles | ov_fill_row | fixed in the overlay (024e77d9) | picture |
| Free sections across the library's DrawSync(0) | idle-and-check never ended in the old free mode | free sections never wait for interrupts (2.7) | free |
| A display moved in the console's vertical blank | at more pictures than fields the scan of a present has shown its first lines before the console's beam reaches them; a game that flips late in its blank (the coaster, the submarine at 120 on the NTSC-U disc) had those lines from the other buffer, and on a PAL console the end of the present before took the new display start | the lines of a present that began in the console's blank are scanned again from a display start set in it; a present that began before it keeps the display start the blank began with (gpu.c, gpu_update.h) | stock: tools/patch_manager/flip_test.S |
| A present begun before the console's blank at 3 in 2 | at 90 a flip on an odd field falls in a present; its lines after the blank came from the new display start (a tear) | the display start latched at a present's start holds to its end, the blank or not; only the scan from VRAM takes it, picture slots keep their lines (gpu_update.h) | stock: flip cases at 90, NTSC and PAL |
| A picture shown while its present is scanned, in a present the game flips in | the lines above the flip came from VRAM (the coaster at 90: the upper half of every third picture missing in part of the ride); software renderer | a line scanned keeps the display's start of then, and is scanned again as the same row of the picture (gpu.c, `pm_pic_rescan`) | picture: `picture_late` |

### 9.4 Timing exactness at stock time

| Commit | What |
|--------|------|
| 3e5d0932 | an idle GPU's line end is a real stop |
| 0a6ad13d | the frame's end stops the processor at once |
| 59ec5704 | the console's own time at its transfers and the frame's end (the GPU_GameTime hunk was found because an FF7 probe differed) |
| 96d1f982 | exactness of the scan |
| 0392a628 | the dynarec does not stop for a device access at the scan's line end |
| ba659b17 | lightrec takes an interrupt where the GPU event is passed |
| 36155745 | an interrupt held right after the hook |
| 8e010e3f | an interrupt at a hook is taken as without it |
| 0c313b5f | lightrec: an interrupt the events raise is taken at once |
| 3302a12b, c9d72d6c | stock time scan/event details |
| a6147f24 | CPU overclock: devices keep the console's time (the PSX_events remainder carry) |

Free code reading the root counters: what free code reads of a device is
what the device holds at its time (a read at T - cost), so a section does
not move a counter.
The GPU's own overclock rounding is left as upstream (2.2e-5).
Hashes in the notes that are NOT in this tree: 5df6c9b9 (lightrec stop at
a hook), 3c8d71d9, bb620ac6.

### 9.5 Dynarec against the interpreter

- Free-range code is compiled by lightrec at no cost (3f0c23d8); free sections
  run compiled game blocks with the cycles thrown away (CPU_RunRealFree is
  interpreter-only).
- Lightrec has no load-delay model: states saved under lightrec may have
  crashed on the interpreter (an RI at 0x800fc68c).
- Lightrec Off against a patched run differs in residue of block timing
  granularity (a dead stack word at 0x8000E2E8 and the kernel/exception
  area, the sound driver's blocks): it is not game state. Comparisons use
  the interpreter's result or compare with these ranges named (and each
  such exclusion needs the writing routine named, 10).
- A frozen state saved before a core change (walk2, battle1, k1200,
  pre_enc, after_b in the notes) is void: re-make states with the core under
  test.

### 9.6 DrawSync(0) in free sections

A section has no GPU wait in the game's lane: the lane is always idle in a
section, so the library's DrawSync(0) returns at once. The builders call it
on patch memory's stack after drawing and before SHOW so the library's
bookkeeping stays right (wm_build.c, mg_condor.c). The game's own
DrawSync(0) runs the library's loop on the game's lane. The battle and the
G-bike build AFTER the game's DrawSync(0) (6.1, 8.2).

## 10. Verification methods

### 10.1 The lane

`tools/patch_manager/run.sh`. It builds the core and the guest test
programs and runs unit checks (patch table, option handling, serial
matching for the serials in the table: SCUS-94300, SCES-00001, SCUS-94301,
SLUS-00214, SCUS-94163) and core checks: pmem, free, clock, stock, wait,
picture, hook, dsstore, stock_reanchor, free_load_test, dma_loop_test, and
the negatives. The counts moved as it grew (24, 28, 34, 36, 42, 43). At
the last full run recorded in the notes it was 43 ok, 0 FAIL, the
interpreter and lightrec both. Run the lane after any change to a core
file named in 9.

### 10.2 Lockstep against Off

Two cores run side by side, Off and the patched one at 59.83; at every
console vertical blank (and every field) the game's RAM is compared with no
exclusions, the site words compared to their expected values. 15 scenes,
120 fields each, 0 differ on the interpreter and lightrec (verified, 2.6).
Above 60 a retro_run is not a console field, so use the probe.

### 10.3 Probes

A build flag (FB_PROBE and MG_PROBE) makes the guest write a digest of the
game's RAM at the logic end of each tick (a fixed game instruction), so 59.83
and 90/120 can be compared tick by tick. Stock-against-stock control: 0
differ; negative control with different input differs (e.g. 180 of 180).

### 10.4 Tick pictures

A tick's picture at 59.83 / 60 is compared pixel for pixel with Off's: 14
scenes identical (verified). At 120 the in-betweens are checked with motion
metrics: per-draw motion (battle), centroid steps (field, 1.24 px median),
evenness (world map), per-object steps (minigames).

A picture between made with every part put all of the way (the build
switches `MG_TEST_FRAC` and `WM_TEST_FRAC`, or test_frac in a builder's state:
4096) must be the
tick's own picture: whatever differs is something the drawing steps or reads
anew. The lane `ff7redraw` does this with the core as built, for the
motorcycle, the chocobo race, the snowboard, the submarine, the coaster and
the world map and a scene of the field on all four releases: it puts the fraction into the builder's
state (the word test_frac) in a savestate, and counts no more pictures than
with the patch off. To the pixel but for the last step of a gauge's glow on
the motorcycle and the edge of a figure's shadow on the world map (some 10
pixels, one step of colour). Fort Condor by hand, in a battle on all four
releases, to the pixel. The lane `ff7cast` does it for a battle: the first
fight past its first turn, a spell cast in it and an enemy beaten, and four with a stage or
effects of their own, on all four releases, and five where a draw leaves
something changed behind it (rain, the sign over the silenced, the count over
the sentenced), one changes his pose all at once, or a frame comes late, Cloud's first limit break, a leap
back the camera goes with and views that swing round.
It looks
too for light in a picture between that neither frame beside it has, and for
pictures between where the count of frames begins again. And no part of the picture may go back:
blocks of 16 by 16 nearer the picture two before than the one between are
counted against the game's own (the lane `ff7back`). A pattern that moves
half its spacing a picture counts too: the motorcycle's road at 60.

The lane `ff7scenes` runs scenes of the field at 120 twice from one state,
once with every picture between the tick's own, and holds each picture against
the two ticks it is between: no block of it may be darker or lighter than what
is round it in both. In it a layer that goes round at 40 px a tick, one turned
by 80 degrees in a tick, and a fade from colour to colour. The 702 scenes of
the American disc's table that can be entered were gone through so on
2026-12-24 (entered where the game's own ways in lead to, let be, then walked
in with the buttons pressed), and once more from 1156 other places in them. It
also has a message window grow, one put there by its record's words.

The lane `ff7world` enters the world map by three of its ways (the ones of
the field's request, 1 to 64, lead to every place that can be entered from, the
ship, the submarine and the snowfield) and goes about there with every picture
between as the tick itself: a tick has one picture then, or something is not
drawn in all of them. All 63 of those ways were gone through so on 2026-12-24,
with the buttons and the view's turn. It passes the world's edge as well, and
measures the snowfield's mist from picture to picture.

The lane `ff7spells` casts big magic and summons in the first fight, every
spell in hand, and measures each picture against the ones eight before and
after: pixels brighter than in both, sharp edges more than either has, and
how far all of it goes from picture to picture in eight. Its limits are the
four releases' own figures with some room. Seen to fail with each of these
off: the models' faces, the alignment, the sheets, the kinds, the list before,
the two ways to write a pose, the copies of the list before (on the PAL
disc), the depth of the faces not drawn, the stage's hidden bits, the flags of what an actor holds, and with the Japanese address as it was. All 54
spells and 16 summons of the American disc were gone through by the same
measures and by eye at each one's worst pictures (software renderer), at 120.
So were the limit breaks in a fight with a party of three (of Tifa's seven
all but Meteor Strike were seen by name, her reels being stopped at a few
times), the 24 enemy skills, 22 commands and 70 uses of items. And so was
a fight with each of the disc's 246 sets of enemies (every fourth formation
from 20 to 996, 2400 presents); 29 of them, the summons, the enemy skills and
the commands at 60 and 90 too.
On the three other releases the 246 sets were shared out (every third of
them on each) at 120, and one in the party cast every summon and enemy skill
and gave every command on all three; the spells and items were shared out as
the fights were. On the American disc 82 fights (every twelfth formation from
20 to 992) were run with all of the enemies struck down in them, and each of the nine
characters attacked, gave 15 commands, cast and used an item.

### 10.5 Negative controls

Every gate has a negative that must fail. The lane's negatives neg1 to
neg19 are caught (neg11 was missed on the first two tries and caught on
the third: a reminder to write the negative before trusting a pass). The
`clock` negative on an upstream core fails as it must.

### 10.6 Sanitizers

An ASan + UBSan lane: clean, apart from UBSan notes of misaligned stores in
deps/lightning's jit_x86-cpu.c. TSan: 6 reports in retro_spsc_* from a partly
instrumented build (also with the patch off, so not the patch's). In the
later picture work the ASan and TSan builds were killed for memory at -j2
(void) and re-run at -j1. A mingw build links the .dll with no new warnings.

### 10.7 Savestates

Save then load mid-run, then compare: identical at 59.83 and 120 on both
cores. With the GPU thread on, 28..35 of 40 and the uninterrupted run itself
differed between two runs until b7ff2f27; later gates owed (open).
Audio: byte-identical Off / 59.83 / 60 / 120 on the interpreter; lightrec
Off differs by an intended core change.

### 10.8 The delivery gate (the shared rules)

A game with a patch ships only when all of these hold, on a clean build
with the provenance (the build's md5) written down:
1. comparator controls (a negative for each comparator);
2. a transition run from power-on;
3. audio levels and the SPU key-write order;
4. per-object motion;
5. no game RAM written beyond the sites;
6. state migration;
7. interpreter and lightrec both;
8. forced variants of every option;
9. the full run again after the last rebase, with a regression test that
   was negative-tested;
10. exclusion rules: no new lockstep exclusion without the writing routine,
    a proof the game logic never reads it, and a second reviewer; a range
    over 64 bytes only for draw output.
No game ships with a CPU or GPU floor. Host cost (item 11): the host
milliseconds per retro_run and a callgrind split are recorded; the guest
instructions per vertical blank are a fraction of a stock field's ~565k;
copies and compares belong in the core; no O(n^2) in guest code.

### 10.9 Host cost, as measured

| Scene | Off | 59.83 | 120 |
|-------|-----|-------|-----|
| field, rain | 5.36 G | | 12.08 G |
| battle, f300 (lightrec, per field) | 16.2 M | | 107.8 M |
| G-bike | 4.90 G | 8.37 G | 13.92 G |
| chocobo race | 5.27 G | 9.46 G | 16.15 G |
| snowboard (60 fps state) | 5.13 G | 5.98 G | 9.93 G |
| Fort Condor (per retro_run) | 38.0 M | 52.2 M | 52.5 M |

All callgrind instruction counts (verified, one run each).

Host time (user time, lightrec, the pictures drawn in software, 600 runs
of the frontend from a state:
600 fields at Off, 300 at 120), measured in the tree with Code
Optimizations on:

| Scene | Off, a field | 120, a field | 120, a present |
|-------|--------------|--------------|----------------|
| field, rain | 3.1 ms | 9.7 ms (3.1x) | 4.9 ms (1.6x) |
| battle, the first fight | 3.1 ms | 11.9 ms (3.8x) | 5.9 ms (1.9x) |
| world map | 3.5 ms | 12.8 ms (3.6x) | 6.4 ms (1.8x) |

Comparing the RAM at Off and 120 at a run's end: the run at 120 ends
where the scan's frame does, so in a battle the fields where the 3D
build is under way at that moment show the build's words apart; the
next field's are the same again, and the instructions the interrupts
come at are the same, one for one, at both settings (checked over the
fields 1440 to 1452 after a world map encounter). A movie-backed field
and the opening movie: the RAM the same at 120 as at Off but for the
site words after 300 fields, on the interpreter and on lightrec.

## 11. Waste and Code Optimizations

The option "Code Optimizations" (on by default, every release) lists
the game's waits the interpreter passes the turns of (cpu.c, "Polling
loops"; patch_manager_loop_t): libetc's VSync(), its wait for the count
of vertical blanks (0x8003D04C on the American disc, 0x8003CF18 PAL,
0x8003CE84 International, 0x8003CDFC Japan), and the battle's and the
world map's two waits for a halfword an interrupt's callback changes
(0x800B3190; 0x800A0EA0 and 0x800A0F90 on the American disc), each
release's at its own address with its own words. FPS Unlock lists the
same set, so with both on it is there once. Lightrec passes the turns
of libetc's VSync() wait too (b546e42b, 322f9638: the loop is found by
its shape in the game's list, and each release's is found: the `wait`
lane passes about 101,800 turns with Lightrec and 121,100 with the
interpreter on every one of the four). The battle's and the world map's
waits for the halfword it runs as ever: passing their turns there was
tried and taken out. It was exact (the `wait` lane's comparison, all
four releases), but in 1200 fields each of a battle, the world map and
the field, at Off and at 120, the game was never found waiting in one,
so no turn was passed, and the look for them was up to 3.4 million
calls.

Checked on the interpreter, on against off at the same console time
(the field, the first battle, the world map on the American disc, at
FPS Unlock off and 120; a battle on each other release): the RAM, the
picture and the RAM hash of the twelve fields after the same. The polling-loop lane
(tools/patch_manager/run.sh, `wait`) runs each release's VSync() loop
against turns passed. Host time over 600 frames: about 14 % less in the
field, 18 % in a battle, 15 % on the world map. A state taken with FPS
Unlock on carries the DMA's clocks owed at the run's end; loaded with
every patch off (no patch in) they are not paid, so such a state goes
on otherwise than with any patch in: states need the same settings on
both sides.

With 8 MiB of RAM (verified, 4544f971, the American disc from boot,
interpreter, "Enable 8 MB RAM" on with Expansion RAM Enhancements and
Fast I/O, 82,000 words in use past 2 MiB): the whole 8 MiB the same
with the option on as off, in the field 300 fields in, the first battle
and the world map, at FPS Unlock off and 120. The fault 73a2e2cf mended
(the VSync countdown at 16(sp) taken 6 MiB lower when the stack is past
2 MiB) did not reach this game on that disc: its program header sets
the stack at 0x801FFFF0 and it stays there with 8 MiB (nothing in use
in the top 64 KiB), and the tree before that commit gives the same RAM
on as off in the field and the battle. The other releases' headers
set the same (read from each disc).

The audit's numbers (estimates by profile, before the option):

- the library VSync busy wait: 29.6 % of a field draw frame, 88 % of a
  world idle frame, 80 % of a battle menu-only frame;
- DrawSync and the GPU queue waits: 19 to 37 % at the old 120;
- identical texture re-uploads: world water 22 a tick (about 20 identical),
  field 15 a tick (about 13 identical);
- empty OT entries walked: 4100 of 5519 nodes in a field;
- redundant E1 (draw mode) commands: 317 of 335 in a field;
- world zero-area polygons 19..25 a picture;
- the battle's menu layer 61k draw cycles a frame;
- the world builder 0x800bc420..0x800bcf00 is 55 % of a draw frame's CPU.

Candidates A to I; A (an idle write in the library VSync loop at the back
edge 0x8003d040..0x8003d0a0) is exact; B and C are exact in pixels only;
G and H are not exact. Idle loops listed: DrawSync 0x80046190 / 0x800461c4,
GPU queue 0x80045df4, CD command wait 0x8003f2d8, CD DMA wait 0x8003f974,
CdReadSync 0x80041ec8; world 0x800a0eac, 0x800a0f9c, 0x800a3948,
0x800a4d7c; battle 0x800b3190..0x800b31a0 (exact), 0x800b7f80 (not proven);
the loader loops are not exact.

B (the world's water uploads), C (the field's texture uploads) and E
(the world's zero-area polygons) are closed, not to be done (measured
on lightrec, the world map, host instructions of 300 fields once warm,
21.9 million a field): everything the DMA writes to the GPU, of which
the uploads are a part, is 2.0 % and starting the uploads 0.08 %; the
23 polygons of some 570 are 0.3 % (estimate: their share of the
polygons' cost without the spans, which they have none of). All three
are exact in pixels only: the tick's timing would change.

## 12. Regions

| Region | Serials | Executable | State |
|--------|---------|------------|-------|
| USA | SCUS-94163, SCUS-94164, SCUS-94165 (discs 1 to 3) | SCUS_941.63 / .64 / .65 | in the tree; console 59.826 Hz |
| PAL | SCES-00867, SCES-10867, SCES-20867 (discs 1 to 3) | kernel 0x134 lower than the USA one (12.1) | in the tree for the field, the battle, the world map, the six minigames, Fast I/O and Expansion RAM Enhancements |
| Japan | SLPS-00700, 00701, 00702 (discs 1 to 3) | SLPS_007.00 (disc 1 read) | in the tree for the field, the battle, the world map, Fast I/O and Expansion RAM Enhancements (12.3, 12.5) |
| International | SLPS-01057, 01058, 01059 (discs 1 to 3) | SLPS_010.57 (disc 1 read) | in the tree for the field, the battle, the world map, the six minigames, Fast I/O and Expansion RAM Enhancements (12.3, 12.4) |

Discs 2 and 3 of each Japanese release are taken to have disc 1's
executable, as the American and European ones do; their executables have
not been read. The patch manager looks at every word before it writes
one, so a disc whose words differ is left as it is.

### 12.1 PAL addresses and the PAL branch

- Kernel addresses are 0x134 lower in the PAL executable: VSync 0x8003CEDC
  becomes 0x8003CDA8; the vertical blank count 0x80051568 becomes 0x80051434;
  libgpu, the queue words and VSYNC_LAST were found by their neighbours;
  each is now read from a PAL instruction that names it (`ff7/ff_addr.h`).
- PAL display is 240 lines.
- Work done on a local branch `pal-mg` (not in the repository): `mg_addr.h`
  with `MG_K()`; `build_mg.sh` builds the guest twice (MG_PAL); `mg_code.h`
  keeps the USA array byte-identical and adds `mg_code_pal` (37 words
  differ); tables for the PAL chocobo race (sites unchanged, the jal words
  0x0C00F36A and 0x0C02BC4C) and Fort Condor (0x0C02E59A and 0x0C00F36A);
  PAL values 49.76, 50, 99.52, 100; ready word 0x80051434.
- The field (in the tree): the field module's code is at the same
  addresses on both discs, but what it names is not: the kernel's
  routines are 0x134 lower, the kernel's data 0x11C to 0x134 lower by
  region, the field module's own data 0x18 higher, and one word
  (MOVIE_BG, 0x8009A060) is at 0x80062EF0, nowhere near. No shift is
  assumed: `ff7/ff_addr.h` holds each address the field's code names for
  both discs, every PAL one read from the instruction of the PAL game that
  names it, where the NTSC-U game names the NTSC-U one (two RAM dumps of
  the same field; every exact reference agreed). `build.sh` builds the
  field's code twice (FF_PAL), with its entries in the same places, into
  `ff_fps_code` and `ff_fps_pal_code`. The field group's words are the
  NTSC-U ones but for the kernel's LoadImage (`jal 0x80043ECC`).
- Checked on the PAL disc, from power-on (new game to the first reactor):
  walking, a new picture 24.5 times a second off, 49.3 at 50 fps, 98.3 at
  100 fps; at the same console time the picture is the same at 50 fps as
  off; walking, a map change and a battle at 100 fps, and the console's
  RAM at the end is word for word the same as off on the interpreter
  (lightrec leaves its known few words of the kernel's exception area,
  as on the NTSC-U disc).
- The battle (in the tree): BATTLE.X's code is at the same addresses on
  both discs; its data is 0x14 higher, the kernel's RotMatrix is
  0x8003C0E8 and VSync 0x8003CDA8, the library's small data ($gp, which
  the battle's hooks set for the game's draws) is 0x80062C10 and its
  terminating OT node 0x62B88 (0x134 lower; 84 links to it in a PAL
  battle's RAM, none to the NTSC-U one). All in `ff7/ff_addr.h`;
  `build.sh` builds the battle's code twice into `bt_fps_code` and
  `bt_fps_pal_code`. The group's words are the NTSC-U ones but for the
  kernel's VSync (`jal 0x8003CDA8`) and RotMatrix (`jal 0x8003C0E8`).
- Checked on the PAL disc, the first battle on the interpreter: a new
  picture 20.2 times a second off, 96.6 at 100 fps; with no input the
  battle's frame counter is the same off and at 100 fps at every sample,
  and so are the pictures but for in-betweens, as on the NTSC-U disc;
  Attack, a target and the enemy's turn go through at 50 and 100 fps.
  The NTSC-U $gp left in the PAL code made the hooked draws read the
  wrong small data and the battle stopped after the target was chosen.
- The world map (in the tree): WORLD.BIN is 12 bytes shorter on the PAL
  disc up to 0x800A80A8 and 60 bytes from there on, its code and its data
  (every address the world's code names mapped by its instructions, in
  `ff7/ff_addr.h`); the kernel's routines are 0x134 lower. `build_wm.sh`
  builds the world's code twice into `wm_code` and `wm_pal_code`; the
  group's sites are 0x800A1658, 0x800A1670, 0x800A1680 and 0x800B61DC with
  the PAL jal words. A PAL world map shows 240 lines from 8 above the
  drawing area (display 0 and 232; NTSC-U shows the drawing area itself),
  so a picture's slot is the display area that holds the drawing area,
  taken from the two frames' display environments on both discs.
- Checked on the PAL disc, the world map outside Midgar on the
  interpreter: a new picture 24.4 times a second off, 49.5 at 50 fps,
  99.5 at 100 fps; walking at 50 fps the console's RAM at the end is
  word for word the same as off but for the group's four site words, and
  the picture after it is the same at 50 and 100 fps as off. The game's
  own pictures and the pictures between are in the same place on screen.
- The world map state was made from a field: the field's request struct
  (0x8009AAC0 on PAL, 0x8009ABF4 on NTSC-U) set to code 1, destination 1
  takes the game to the world map outside Midgar.
- The field, the battle and the world map were run on the PAL disc 1
  (above). The six minigames too, each entered from a field by its
  request (0x8009AAC0 byte 1 = 0x0C, the selector 0x8009ABB2 = 0 to 5)
  and checked on the interpreter and on lightrec, 100 fps against Off:
  the RAM the same but for the site words; new pictures at 23 presents
  of 24 for the motorcycle, the chocobo race, the snowboard (holding
  up), the coaster and the submarine (moving and turning), Fort
  Condor's unit placement one a field, as on the other discs. The core
  test for SCES serials is not in the lane (it assumes NTSC rates).
- Method for finding the shifts: extract the disc's files (an iso extractor),
  gunzip each module (gzip at offset 8), and search a masked window of each
  USA routine in the PAL module.
- The decision to support PAL in addition to USA, and the supplied PAL disc
  1 image, came from the project owner (2026-12-14); no file of it is in
  the repository.

### 12.2 PAL timing (verified in the lane's stock case)

- Console 49.761 Hz progressive, 50.0 interlaced. With the USA value strings
  60, 90, 120 against 50 Hz the presents per field are 6/5, 9/5, 12/5
  (uneven), so the PAL values should be multiples of 50: 50, 75, 100 (2/2,
  3/2, 4/2). 49.76, 50, 99.52, 100 are the branch's.
- Lane `stock` numbers: PAL progressive 886.23 samples, 314 hblanks a field at
  49.76, 50, 75, 99.52, 100 (50 gives 44311.8 Hz; 75 gives 1.500 pictures);
  PAL interlaced 882.00 samples, 312.5 hblanks.
- The PAL discs' list has the NTSC list's value strings with the PAL
  rates as labels: 49.76, 50, 99.52 and 100 fps.

### 12.3 The Japanese releases

Disc 1 of each (images from the project owner, 2026-12-14). Every
module differs from the American disc in size: BATTLE.X 129,481 bytes
(Japan) and 130,438 (International) against 130,322, FIELD.BIN 84,441
and 74,506 against 85,435, WORLD.BIN 66,180 and 66,430 against 66,715.
The Japanese disc 1 has no MINI directory.

- Addresses were found as the European ones were: the American kernel's
  routines matched once and only once in a RAM dump of each release at
  the same place (the station in the first reactor), and the data each
  names read from its instructions there. Every pair was checked in the
  code itself: the post, the stream's start and step, the table of the
  loader's steps by state (entry 0xB: 0x800345BC Japan, 0x80034714
  International), the three directory reads, the swirl's call.
- The International kernel reaches the place on the disc through `$gp`
  (0x80062B94 + 400 = 0x80062D24), as the European one does; the Japanese
  one names it (0x800688A0, the ring 8 after). Taking the matched
  neighbour (0x80069770) for the International one sent the game's
  unpacker into a bad stream: the opening's field went black and the
  CPU took a reserved instruction at a garbage address.
- The swirl's step routine is a different one in the Japanese kernel,
  but its count (0x8019DA9C, the same in every release), its 79 steps and
  its clearing of the mode word (0x8009456C Japan, 0x8009542C
  International) are the same.
- BATTLE.X, unpacked from each disc at 0x800A0000: the International one
  has the battle's last call before its wait at 0x800B3188 as the others
  do; the Japanese one at 0x800B3974 (jal 0x800B877C).
- The module word is 0x8009ACF8 (Japan) and 0x8009BBB0 (International).
- The Japanese title's cursor started on Continue in the runs here.

Checked from power-on to the first battle on lightrec with 8 MB on: the
International release with Fast I/O reaches it at 22,931 frames against
23,575 with the drive (the opening is a movie); both releases' VRAM,
textures and effect textures (x >= 640) included, is word for word the
same 1,500 to 2,500 frames into the battle with Fast I/O as without it
(the Japanese from a field state just before the battle, with BATTLE.X
in at 70 frames against 210), and both go back to the field after it.

### 12.4 International FPS Unlock

The field, the battle and the world map, built from the same sources as
the American and European code with `-DFF_INT` (`ff_addr.h` holds the
International release's own table of every address the code names; the
other two keep theirs), and the six minigames with `-DMG_INT`
(`mg_code_int`). The Unlocked FPS Type's Real is in it for
the field and the world map (13.7).

The minigames (MINI/*.BIN on disc 1, unpacked over a field's RAM of each
release and matched as in 12.3): HIGHWAY, SNOBO, CONDOR, JET and SUBMAR
unpack to the American size and every address the code names is the
American one; CHOCOBO is 2,396 bytes longer: its code 0x8C0 further on
from before the course's draws (0x800A2984 at 0x800A3244), 0x9B8 from the
bones' setter (0x800AF11C at 0x800AFAD4), its data 0x95C (mg_choco.c's
MG_A). The kernel's code is 0x1C8 lower and its data 0x1B0 (mg_addr.h's
MG_K); Fort Condor's first area, the executable's data, 0x9AC lower
(0x80095C54). Each was entered from the station field by its request
(0x8009A244 byte 1 = 0x0C, 0x8009A336 = 0 to 5; modules 6 to 11) and
checked on the interpreter and on lightrec, 120 against Off: the RAM the
same but for the site words (and the kernel's stack words on lightrec);
the pictures new at 23 presents of 24 for the motorcycle, the chocobo
race, the snowboard (holding up) and the coaster, 19 to 23 for the
submarine (moving and turning), as the American disc's are in the same
scenes; Fort Condor's unit placement shows 11 in 24, as the American one
does there (nothing in it moves between its ticks).

Disc 2 (SLPS-01058) has the same executable and the same minigame files
as disc 1, byte for byte: the motorcycle entered from a field of disc 2
runs with the patch in, new pictures at 23 presents of 24 at 120.

- Addresses as in 12.3: kernel code at the American address less 0x1C8,
  its data less 0x1B0; FIELD.BIN's routines each matched once in a dump
  of the station field; BATTLE.X's 3D build is at the American addresses
  (stage, actors, shadows, their returns, the parts draw's return), its
  data 0x3FC on (the VSync argument 0x588 on), and its wait, `jal VSync`
  at 0x800D8A98, 8 before the American one. WORLD.BIN's wait and its two
  environment calls are at the American addresses, its model draw 0x30
  before (0x800B61E8).
- The battle's wait returned to a fixed 0x800D8AA8, the American
  instruction after the wait: on this disc that skipped the load of the
  build pointer, which then stayed on one buffer and the battle went its
  own way from the next tick (another damage roll within a second). The
  return is FA_B_WAIT_RET.
- The library's terminating node of an ordering table is 0x80062B0C
  ($gp less 0x88), 0x04FFFFFF in a battle dump.
- Writing the table also showed the European field reading the American
  movie word (0x80114488) for its check of a movie field; it reads its own
  (0x801144A0) now.

Checked on the interpreter and on lightrec, 120 against Off at the same
console time: in the station field (holding left), in the first battle
(160 fields from a state at its start) and on the world map outside
Midgar (reached by setting the field's request to a world place, holding
down), the console's RAM is the same but for the patch's words (and the
kernel's stack words on lightrec), and every present at 120 is a picture
of its own.

### 12.5 Japanese FPS Unlock

The field, the battle and the world map of the original release, built
with `-DFF_JP` (`ff_fps_jp_code`, `bt_fps_jp_code`, `wm_jp_code`; the
table in `ff_addr.h`), and the six minigames with `-DMG_JP`
(`mg_code_jp`). The Unlocked FPS Type's Real is in it for the field and
the world map (13.7).

The minigames are on disc 2, in FIELD/ (disc 1 has no MINI directory),
each unpacked over a field's RAM and matched against the American one:

- HIGHWAY.BIN: the American layout.
- CHOCOBO.BIN: a build of its own, each of its routines a word or twenty
  either way; each one the code calls was taken where the race's own
  call of it goes (background 0x800A2980, course 0x800A2AF8, models
  0x800AE584, display 0x800A8ABC, bones 0x800AF16C), its data 28 bytes
  lower (32 for the packet buffers and the birds); the wait at 0x800A0C84,
  the third bones' site 0x800A14A4.
- SNOBO.BIN: the American code but for a word or three either way, its
  data 0x2BCC on (mg_snow.c's third column).
- CONDOR.BIN: 180 bytes lower, 188 from 0x8012B700 on; its first area
  (the executable's data) 0x1868 lower.
- JET.BIN: the score's clamp (eight words at 0x800A7088) is not in it;
  from there on 32 bytes lower.
- SUBMAR.BIN: its drawing part a build of its own, the same steps but
  one call fewer where the American one shades the sea (0x800A8094 for
  0x800A832C and 0x800A8944), its routines 0x28 to 0x7D4 lower:
  mg_sub.c's sm_draw_part for it. Its data moved by part (mg_sub.c's
  SD): 0x8AC lower, 0x8BC from 0x800AD910, 0x8C4 from 0x800AE900, 0x8C0
  from 0x800AEAC0, 0x8F0 from 0x800B0C00, 0x710 further on from
  0x800B5E00 (the drawing environments, the vessels, the camera) and
  0x1C010 from 0x801B0000 (the ordering tables). Its sites are the first
  call of the drawing part (0x800A0684) and the loop's VSync(2)
  (0x800A0AF4). Every address of the module mg_sub.c names goes through
  SC, SD or SJ (tools/patch_manager/ff_addr_test -m, in run.sh); the six
  copies before the terrain's draw had been written with the American
  addresses on every disc, on a PAL disc 20 bytes off (inside the words
  put back after each picture; the pictures the same with them right).

Each was entered from field 0x75 with disc 2 in (the request 0x8009938C =
0x0C00, 0x8009947E = 0 to 5) and checked on the interpreter and on
lightrec, 120 against Off: the RAM the same but for the site words (and
the kernel's words on lightrec; the motorcycle on lightrec 60 fields in
also has two of its own buffers' words otherwise, at 100, 200 and 300
none); new pictures at 23 presents in 24 for the motorcycle, the chocobo
race, the snowboard (holding up), the coaster and the submarine (moving
and turning: 11 in 24 at Off), Fort Condor's unit
placement 11 in 24 as on the other discs. The chocobo race's pictures
between have its background where it draws one.

- Addresses as in 12.3, each read from the instructions that name it in
  dumps of the release's station field, first battle and world map
  against the American ones. The kernel's code is 0x250 and 0x260 lower,
  its data 0x238; the field module's code 0x68 to 0x9C lower around its
  loop and 0x4EC from its model draw on, its data 0x1048 and 0x1868
  lower; BATTLE.X's 3D build 0x7A0 further on and its wait 0x3D4, its
  data 0x84 to 0x540 on; WORLD.BIN's wait 4 bytes lower, its model draw
  0x13C (its routine 0x9C0), its data 0x1C0 and 0x9C0.
- The field's frame struct is 0x17710 bytes, not 0x1789C: the same up to
  its ordering table's end (offset 0x4000), every offset after it 0x18C
  lower (the small tables 0x4000 and 0x4004, the environments 0x400C, the
  last table 0x17300). The tick's drawing has no FieldDraw3: FieldDraw2 is
  its last draw (`FA_FRAME_SIZE`, `FA_FRAME_HI`, `FA_NO_DRAW3`).
- Entered for the checks by the field's request (0x8009938C: byte 1, 1
  for a map, the halfword at +2 the map): the debug room (0x41), the
  fields 0x74 and 0x75, a world place (1); the first battle from a state
  of the drive.

Checked on the interpreter and on lightrec, 120 against Off: the console's
RAM the same but for the patch's words (and the kernel's stack words on
lightrec) in the debug room walking, field 0x75 walking, the first battle
(160 fields) and the world map walking; new pictures at 120 as on the
American disc in the same places (the debug room 19 in 24 against 17,
field 0x75 7 against 6, the battle and the world map 23 in 24).

## 13. Unlocked FPS Type

Decided 2026-12-14 (by the project owner; the decisions are not in the code):

- Two types: Interpolated (the default; behaves as the tree does) and Real
  (the game's logic really ticks at the chosen rate).
- PAL values Off, 30, 50, 60, 90, 120 in both types. At 30 the
  interpolated picture still comes at 50 since the UI runs at 50. The
  option exists on all discs. A group not verified for Real falls back to
  Interpolated.

### 13.1 Code state (as first built; the flag, `group.real` and the field's Real at 60 are in the tree since 3d1fb157)

A branch `fpstype` (on 05292235): the flag PATCH_MANAGER_FPS_TYPE,
`group.real`, `patch_manager_set_fps_type` and `patch_manager_group_real`,
and a `pm_fps_values_pal` list 30, 50, 60, 90, 120 (used by the lane's patch
only; the PAL branch's FF7 list 49.76, 50, 99.52, 100 must switch to it).
The lane gate: 43 ok, 0 FAIL; f300 RAM and picture md5 equal at 59.83 and
120 for Interpolated and Real on the interpreter and on lightrec; Real
equals Interpolated because no group has real = 1. A local commit
dba2fdc8 in a battle work tree is the only commit of this; at the base d2c98d1a
none of it is in the repository.

### 13.2 Accumulator design

At the Real setting the game's tick (30 Hz in the field) is the
reference; a Real tick j of den per base tick advances state by part_j =
floor(d * (j + 1) / den) - floor(d * j / den) of the stock step d, summed
exactly (a remainder carry accumulator): the total after den Real ticks is
the stock tick. Only integer ratios (USA 60 and 120 from 30; PAL 50 from
25). PAL 30 and 60 are 1.2x and 2.4x (fractional): those fall back to
Interpolated.

### 13.3 Field slice 1 (design, not built)

- At a group's first Real tick save the base B (the movement and animation
  fields of every entity record and the scroll words).
- At every Real tick j restore B, run pad to direction and the full
  movement pass (stock step: collision, walkmesh) giving S_j, and show B +
  part_j(S_j - B); keyframes fractional through the existing bone lerp;
  the last tick of the group keeps S_(den-1) = the stock tick.
- The scripts, the encounter 0x800a14d8, 0x800a424c / 0x800a4bec and the CD
  streaming run only on the group's first Real tick (gates at the jal sites in
  ff_fps.S).
- Open: a per-guest-state console rate switch in the core; pinning the
  entity-record fields the pass changes; the build and draw per Real tick
  (60: VSync(1) at 0x800a2a68; 90 and 120: the free-section builder).
- Effort (estimate): 3 to 4 weeks; the first gate-able milestone is
  walking only, in one scene, about a week. The full field Real, with the
  about 40 time-bearing opcodes (4.5), movement, animation and streaming
  audit, is weeks with high risk. The VSync(3) movie scenes stay stock.

### 13.4 The field at 60 as built (`ff_real.c`)

- A group is made when nothing else is going on: no menu, no window among
  the four (4.4), the fade standing still, a sane actor count. Eight
  "windows" and a second "fade" were read before, which were a word that
  is no window and the second actor's animation frame: in scenes where
  either was set or stepping no group was ever made and Real was
  Interpolated's pictures.
- A tick whose logic or movement pass asks the main loop for a battle or
  another scene (CBMODE, or the two words of 4.4 changed over the tick)
  ends its group there and is the game's own tick, whole: the next tick
  answers the request and does not move the actors, so a part of the step
  would be all the step there was (the line to the next scene was crossed
  one step short of the game's place).
- Measured (the lane `ff7real`): walking, the ticks' places are the
  game's own in order with a place between each; the line to the next
  scene is crossed at the game's place; after a scene change and more
  walking RAM differs from Off in 58 words (the patch's sites, the stack,
  counters of the one-field phase) and the picture not at all.
- The walk starts a field sooner than at Off and the tick that asks
  for the scene is shown a field sooner, so the request is made two fields
  before Off's. The first is the design's: a group's last tick shows its
  pass's result whole for the pad as it is then, so a direction first
  held at that tick moves the actor a whole step in one field (half of
  it would be a place between two results of the pass from the same
  start, which for a turn can lie off the walkmesh; the whole result
  never does). The request's two words are at the actors' count - 0x28 on
  every release (each module's own code names them there; the line is
  crossed at the game's place on all four, 13.7).

- The camera (0x800a4bec) runs on both ticks of a group. It writes the
  layers' scroll to the drawing environments of the frame the tick draws,
  and the game's two frames take turns, so a group's second tick always
  has the same one: skipped there, that frame kept the scroll of before
  the first group, and in a scene that scrolls the picture shook by as
  far as it had scrolled. On the second tick it follows the actors where
  the first showed them (they are put back for the pass after it). What it
  steps itself: the layers' own speeds (four halfwords, the actors' count
  + 0x7e) go in two parts that make up the game's step; the height's
  easing only on the first tick.
- A script's pan (0x800a496c, state 1 at the actors' count - 9) steps on a
  group's first tick only, and no group is made while a pan or an easing
  is under way: those ticks are the game's own, with the pictures between.
  Stepped on both, a pan took half its time.
- The effects scripts put on models (a blink, a glow) are stepped as the
  model is drawn: 0x400 bytes at 0x800dfdfc (a mode for each of 16 models,
  the light, 0x3c bytes for each), kept as a group's first drawing finds
  them and put back for the second. Drawn twice they ran at twice the
  speed.
- The three were found by the picture's own motion (each picture matched
  with the one before) and by all of RAM after 300 fields with either
  type, in 27 scenes: no scene moves back and forth, and what differs is
  the patch's sites, stacks, and the drawing lists of a half tick. A count
  of new pictures shows none of it: a picture that shakes is new.
- A model is drawn at whole keys of its animation, so the half step a
  group's first tick leaves in its frame shows as none. The builder draws
  that tick from two poses instead (`fb_keep_start`, `rl_pose`): the one
  the tick before was drawn with (frame, animation, the way it faces, and
  the offsets at +0x40, +0x46 and +0x4c a script slides it by) and the one
  the group ends with, which the pass has already found; the bones are
  half way. The pose is at its own time, not a field late, and the
  pictures between at 90 and the 120s start from it.
- Measured with no pad in 27 scenes at 60 against Interpolated: the same
  pictures to the pixel in 21 of them. The others: outlines of a model
  walking or turning about (rounding, and the 60-degree rule), and a light
  or a flash a field apart.

### 13.5 The field at the 120s (119.65, 119.88, 120) and at 90

- The game keeps the console's time there, so its vertical blank, and
  with it the pad the game reads, come 60 times a second: logic ticking
  faster would read the same pad twice. The Real type's ticks are the
  fields as at 60 (`real_den` 2), and the builder (5.1) makes the picture
  between each two of them, as it does between the game's own ticks: a
  tick of a group is a field long, so its flip is a field off and its
  pictures are the presents of one field (`rl_tick_mine`, `rl_next_mine`;
  the next tick's length is what the wait will find, told at the logic's
  end).
- Measured, walking (the lane `ff7real`): 12 places in 24 presents
  against Interpolated's 7, a new picture at 23 presents of 24 in both;
  the first new picture after the pad 4 presents sooner than
  Interpolated's; no picture out of order (each picture differs more from
  the second after it than from the next); the line to the next scene
  crossed at the game's place. A movie-backed scene, where no group is
  made, shows Interpolated's pictures, every one.
- At 60 the builder no longer makes a picture for the present a group's
  first tick flips at (one tick of the game's own followed by a group).
- The type changed from Real to Interpolated while the game runs left the
  builder off at 60 (the group's flag stayed set): a group now counts
  only while the type's wait is run (`ff[10]`, its last field).
- 90: three presents in two fields, so a tick of a field has one present
  or two in turn. Shown at their flips the ticks would be half a tick, a
  half and a whole one apart. Each picture is taken a third of a field
  behind instead, two thirds of a tick after the one before: a third of
  the way and the tick itself, then two thirds of the way
  (`FF_UNEVEN_PART`, ff_between.h; modelled in ff_between_test.c), on the
  world map too. Measured (the lane `ff7real`): 16 places in 24 presents
  in the field and 17 on the world map, 23 new pictures in both.

### 13.6 The world map (the American disc; the others in 13.7)

- The world's logic steps by the fields of a tick: the word 0x8011650c,
  set to 2 where the world is entered (0x800a1184, the only store) and
  read at 27 places (speeds times it, animation frames plus it, paths of
  their own for 1; the wait is VSync(0) for 1). With 1 there the game
  itself ticks every field: walking, the same places as with 2 and one
  between each two.
- The Real type: three words at 0x800a1180 store 1 in place of 2 (the
  group `scus94163_world_real_writes`), and the wait's hook (`wm_fps.S`,
  outside its free section) sets the running game's word by them, 1 with
  them in and 2 with them out, from the next tick: the type takes and
  leaves at once, and a state made with either goes on as the core's
  setting says. The world's builder takes the tick's length from the
  wait's argument, so at the 120s it makes the picture between two
  one-field ticks with nothing changed.
- A tick does not fit a field at the console's CPU clock (355 new pictures
  in 479 fields; 478 at one and a half times it): the clock is 150 % at
  the least while the Real words of the field or of the world map are in
  (`cpu_percent` of the two groups; 125 % on a PAL disc, as many cycles to
  its longer field: the library's VSync gives up after 0x8000 turns of its
  loop a field, and at 150 % a PAL field is longer than that, so the
  game's own ticks of two fields came every one and a half), and the console's, or the
  option's, in the rest of the game. The field needs it where there is
  much to draw: scene 0x9C has 51 new pictures in 100 fields without it
  and 100 with it; three others tried are the same at both.
- Measured (the lane `ff7real`, lightrec): 24 places and 23 new pictures
  in 24 presents at 60 against 12 and 11 at Off; 12 places at 120 against
  Interpolated's 6, 23 new pictures in both; the type changed back while
  walking, ticks of two fields again.
- Encounters: not scaled by the word. The routine at 0x800b832c (called
  at 0x800a4ca4) counts the ticks the actor moved in (0x8011627c), counts
  steps at the eighth and the sixteenth (0x800262d8) and at the sixteenth
  rolls for a battle (0x800b7c7c, then 0x800a3f4c), ticks whatever their
  length: with ticks of a field the rolls came twice as often (the first
  battle of a walk at field 610 against 1210). The Real type's group has
  the call run every second tick of a field (`wm_steps`): the count goes
  on at the game's rate, 12 in 24 fields. Which field a battle comes at
  still differs from Off's, as the world's random numbers (a table of 521
  bytes, its index 0x8010ae58) are also drawn by other things once a tick.
- Walked 540 fields with the same pad at Off and with the type, the last
  picture is the same and the saved game's words (0x8009c000 ..
  0x8009dfff) are; of the world's own, the random table's index, a count
  of terrain draws (0x800e5710) and the tick's length differ.
- Entered by the field's request the world has its encounters off (the
  byte 0x8009ac2f, nonzero); the lane sets it to 0.
- Scripts: not scaled by the word either. The scripts' entities are a
  list from *0x8010ad38 (a record's first word the next); the opcode at
  0x800ad53c moves one a step a tick for a count of ticks (the byte at
  +86, set at 0x800ab8b8, 0x800ac5c0 and 0x800ad064), whatever the tick's
  length, so a scripted move would be done in half the time. Walking
  about, no entity has a count (the actor's script runs every tick and
  its moves go through 0x800a9678, which the word scales). The hook
  (`wm_real`, wm_build.c) makes the ticks a field only while the world's
  state (0x800e566c) is 1 and no entity has a count; otherwise they are
  the game's own two fields, with the pictures between. Read from the
  code and tried with a count set by hand (the lane): no scripted event
  of the game's was reached to time against Off (none is near where the
  field's request enters the world), and other counts of ticks a script
  may keep have not been looked for.
- Looked for and not found, a scripted event or a vehicle to time against
  Off from the state the lane makes. The actor can be put anywhere
  walkable by its record's words (the first entity of the list,
  0x8010a554 there: place at +0x0c/+0x14, the tick before's at
  +0x1c/+0x24; 0x80109d44 is a copy the drawing keeps); 81 places of the
  eastern continent (x 0x2d524 .. 0x37000, z 0x1e1bd .. 0x28000) walked
  30 ticks each brought no entity to the list and no count. The list
  there is the actor and seven models of the scenery (types 25, 16, 14,
  24, 12, 15, 7), no vehicle: the words at 0x8009d650 and 0x8009d658 of
  the saved game set to a place before the world is entered made none
  (where the world's scripts take the vehicles from was not found).
  A state on the world map with a vehicle is what this needs.
- FPS Unlock turned off on the world map with the type Real leaves
  the game's word at 1 until the world is entered again: the game's own
  60 a second, no code of the patch's running.

### 13.7 The other releases, and the groups with no Real

- The field and the world map have Real on the PAL, International and
  Japanese releases too. Each site and each word was found by its code in
  the release's own FIELD.BIN and WORLD.BIN, unpacked from disc 1, matched
  against the American one's with addresses left out: every site once,
  every reference to a word at the same new address.

  | | American | PAL | International | Japanese |
  |---|---|---|---|---|
  | the field's wait | 800A2A68 | 800A2A68 | 800A1DBC | 800A29E4 |
  | the world's fields of a tick | 8011650C | 801164D0 | 801164DC | 80116348 |
  | its store on entering | 800A1180 | 800A1174 | 800A1180 | 800A117C |
  | the walked ticks' routine | 800B832C | 800B82F0 | 800B82FC | 800B8164 |
  | its call | 800A4CA4 | 800A4C98 | 800A4CA4 | 800A4C98 |
  | the scripts' entities | 8010AD38 | 8010ACFC | 8010AD08 | 8010AB78 |

- A PAL disc's Real ticks its fields, 50 a second, with a picture between
  each two at 99.52 and 100, and at 75 as at 90.
- Measured, the lane `ff7real` with the release named (us, pal, int, jp),
  on lightrec and on the interpreter: the same on all four but for the
  phase of the walk. 24 places and 23 new pictures in 24 presents on the
  world map (12 or 13 at Off), 12 ticks counted as walked in both, the
  line to the next scene at the game's place (004EE234).
- BATTLE.X and WORLD.BIN are the same, byte for byte, on the American
  discs 1, 2 and 3, on the Japanese discs 1 and 2 and on the
  International discs 1 and 2. (PAL discs 2 and 3 are not here as images.)
- The hands over the battle's 3D (5.5): the callback's list is found on
  every release, 244 words from the wait (index and tables: PAL 800F19A8,
  800F50A0; International 800F1F1C, 800F5488; Japanese 800F1ED4,
  800F5358), and the hand is in 24 pictures of 24 at 60 on each.
- Every release's program header sets the stack at 0x801FFFF0 (11).
- The battle has no Real, and needs none for its rules. What the player
  times himself by already steps every field, whatever the 3D's frame is:
  with the frame's wait (0x800F19A4) held at 2 for 4, the battle's clocks
  (0x800F49A0 on, 91 and 182 a field) and its menus keep their pace and
  only the animations' and effects' counters (0x80151236 on, one a frame
  an actor) speed up. A Real there would tick the animations, which is
  what the pictures between show, and each effect (code of its own for
  every spell and summon, loaded at 0x801B0000) would have to be
  rescaled. A frame also takes 2.6 fields of the console's CPU to build
  (271 frames in 700 fields with the wait at 1).
- The coaster, the snowboard and Fort Condor tick every field themselves.
  The motorcycle, the chocobo race and the submarine tick every second
  one, and are closed too (by the council, three to none): each moves by
  a fixed step a tick, whatever its length (the wait held at 1 on the
  motorcycle and the submarine gives as much more distance as ticks,
  1.41 and 1.71 times both), so there is no word to set as on the world
  map; the step would have to be run twice, once to guess the picture
  half way and undone, and what it asks of the sound driver and draws
  from the random numbers undone with it. What there is to gain: from the
  pad to the first changed picture is 4 or 5 fields at Off and 1 or 2 with
  FPS Unlock (by the field the press falls in; the motorcycle and the
  submarine, 60, lightrec), and would be 1; the chocobo race does not
  answer the pad while it rides by itself.
- With the type Real a part with no Real is Interpolated's to the word:
  the six minigames and a battle, 100 and 150 fields at 60 and 120, have
  the same pictures and the same RAM with either type. While the clock
  above was the whole game's they had not: the submarine, whose ticks
  overrun at the console's clock (39 in 100 fields), made 49.

## 14. Known limitations and open items

| Item | Status |
|------|--------|
| Movie-backed field scenes stay at the game's pictures | by design |
| The way out (5.6) has steps of a field with the software renderer: the console's colours have none between | limit |
| Field, world map, G-bike and submarine pictures two fields late, the coaster's one (the game's own pipeline) | gone: early pictures (5.5), the chocobo race, the snowboard and Fort Condor (a field there) and the battle (three fields or four of its five) too |
| Field background flip-book animation stays at the game's rate | decision |
| Whole-pixel limit of 2D tiles (scroll stepped mid-tick, clouds) | limit with the software renderer and at 1x; gone above it in the field (5.3) |
| World map black sky of the old tree | gone on the NTSC-U disc: 6 pictures in a row at 120, the in-betweens with them, show the sky (the PAL check was at a place with no sky in view) |
| World map encounter one field early (floor era) | gone: the same field at 120 as at Off (7) |
| Battle: an effect's packets new in a frame have no earlier place to move from | limit: drawn as frame k's in the pictures between, up to one 3D frame early; held back, effects made anew every frame would thin out (6.1) |
| Battle host cost 3 to 6.6x stock | 3.2x stock a field (first battle at 120, lightrec: 52.9 M host instructions against 16.5 M); what is left is drawing the extra pictures (the span rasteriser, the GTE, the redraws' code) |
| Lightrec residue (kernel/exception area, sound driver blocks) in several lanes | known |
| GL and Vulkan picture paths run on lavapipe only, not on real GPUs | open |
| The battle's pictures have the rows above the command windows only | by design: the windows are VRAM's at every present, on every renderer (`tools/patch_manager/picture_hw.sh`, the part lanes) |
| Battle: the hand that points at a target seen at one present in four at 60 (the pictures covered it) | gone: in every picture (5.5) |
| Battle: that hand follows the pad 1 to 4 fields later than the game's own | limit (5.5): it is the one of the field the frame's pictures were made in |
| 480i LineSkipTest reads the scan's field (inexact at 3/2, 2/1) | gone: drawing skips the rows of the console's own field (`GPU_DrawField`); the stock lane draws in 480i at every setting |
| Ability sweep incomplete (283 abilities, 1000 formations) | done on 2026-12-16 (6.3) |
| Real mode | the field and the world map on every release: logic at the console's fields at every setting, pictures between at the 120s and 90 (13.4 to 13.7); not done: logic faster than the fields; the battle and the minigames are closed (13.7) |
| Savestates with the GPU thread race | fixed by b7ff2f27; later gates owed |
| Movie counter plus or minus 1 jitter | gone: a movie-backed field and the opening movie run with the RAM the same at 120 as at Off for 300 fields (10.9) |
| Code Optimizations for FF7 | done: the waits (11); B, C, E of 11 closed, under 1 % and not exact in time |

## 15. History: designs tried and left

Listed so nobody redoes them.
- A guest in game RAM at 0x801f1000 with CPU floors and VSync wrappers
  (ff_vsync, ff_vcount, ff_vblank gate): replaced by stock time and patch
  memory. The RAM ranges it used are why 4.9 exists.
- Floors: the CPU and GPU percent floors (150 to 350 %, later a 400/600/1000
  % stopgap) made the game run its time at the setting; no new game may ship
  with one.
- A VRAM stash port for the swirl (2 slots, later 18); the kept-lists port
  (LIST); a RAM-keep port; free mode in the battle tree.
- Old port numbers in old logs: 0x64 was the VRAM stash, 0x6C LIST, 0x70 the
  RAM-keep port; FREE was 0x68 in some trees and 0x6C in a battle tree;
  0x80, 0x84, 0x88 BIOS reads. The final map is in 2.4.
- Battle in-betweens in a main-thread wait with a CPU floor.
- A fix of the tear at 90 (the flip's picture kept whole): deleted.

### Commits

| Commit | Subject |
|--------|---------|
| 83a925d0 | field screens |
| d90298e4 | battles |
| ac04ae67 | G-bike |
| 420371ec | chocobo race |
| 6c747c27 | snowboard |
| de9a61c5 | Fort Condor |
| a03ff85f | world map |
| 05292235 | with every patch off the processor runs the plain paths |
| 98af1734 | pictures of a patch's own, presented by the core |
| 3ef26951 | sixteen picture slots |
| 5674f49c | Vulkan pictures |
| 024e77d9 | the software overlay |
| b7ff2f27 | GPU thread command-kind race |
| 3f0c23d8 | lightrec compiles free range |
| f076e43b | load leaving free code |
| 6359bd20, be580507, 7817fd1b | store in a delay slot |
| c5e41f3c, d88ea9ea | patch memory takes no time |
| 59ec5704, 0a6ad13d, 3e5d0932, ce5e176f, 0392a628, ba659b17, 36155745, 8e010e3f, 0c313b5f | timing and dynarec |
| a6147f24 | overclock |
| 7ba4acdc | PGXP patch memory |

## 16. Appendix: address tables

The tables above are the appendix: sites in 5, 6, 7 and 8; the patch
memory map in 2.3; the ports in 2.4; the game's structures in 4. The
kernel's: VSync 0x8003cedc; vertical blank count 0x80051568; callback
0x8001155c; callback mode word 0x80095dd4; module word 0x8009c560; play time
0x8009d26c.
