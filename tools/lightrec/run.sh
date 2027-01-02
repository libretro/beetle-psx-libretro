#!/bin/sh
# Lightrec threaded-compiler regression lane.
#
# Builds the software core three ways and runs the self-modifying EXE from
# gen_exe.py through each, checking the program's running sum against the
# host's own arithmetic (see lightrec_host.c):
#
#   1. ThreadSanitizer, 20 workers asked for, a 256 KiB code buffer:
#      every compile overflows the buffer within seconds, so the flush
#      request, the queue cancel, the chunk pool and the deferred frees
#      are all exercised under TSan, and the workers past the heaps
#      there are must not share the emulation thread's.
#   2. AddressSanitizer + UBSan, three workers, same tiny buffer, in
#      execute, run_interpreter and disabled modes; one code-free batch
#      per arena, so freed code also goes through heap batches.
#   3. The single-core shape: no worker thread, the second request for a
#      block compiles it inline on the emulation thread; a 4-entry reaper
#      pool, so its heap fallback runs too.
#   4. A plain THREADED_RECOMPILER=0 build, execute mode: the
#      single-threaded install path must stay bit-identical.
#
# gen_store_exe.py's stores test their address at run time (RAM, its
# mirrors, the scratchpad, an I/O register, the program's own code); it
# checks itself and must keep the interpreter's timing. Its "spgp" build
# goes through $gp with the SP GP option on: lightrec's guarded $sp/$gp
# loads and stores.
#
# gen_tag_exe.py rebuilds 64 blocks every pass and runs a load in each
# for the first time while the workers compile it: the wrapper tags it
# only once no worker can be reading the block (TSan).
#
# gen_oneshot_exe.py revisit: 2048 functions, each called twice, whose
# load the first pass tags; the second call must run while a code buffer
# flush is pending. Same count and sum in the dynarec and the interpreter.
#
# gen_cop_exe.py: LWC2 and SWC2 with COP2 disabled raise Coprocessor
# Unusable, in Beetle's interpreter (lightrec does not model it).
#
# gen_rgb24_exe.py: a 24-bit display from VRAM's last row, its start column
# swept; the native scanout must not read past the row (ASan, lane 2).
#
# gen_access_exe.py: random accesses through bases that change every pass, the
# same in the dynarec as in both interpreters.
#
# blockcache_test.c: the code LUT's entries, on the block cache alone.
#
# The lanes with workers, and the single-core one, are built with
# LIGHTREC_TEST_TAGS: code the LUT has that was compiled without a tag its
# block has stops the core, and so does code that is never made again with
# them (gen_inner_exe.py: a loop inside of a block, which nothing leaves).
# So does a place in the workers' queue that is free and not counted as it.
#
# usage: tools/lightrec/run.sh [frames]
set -e
cd "$(dirname "$0")/../.."
FRAMES="${1:-300}"
CC="${CC:-cc}"
HOST=tools/lightrec/lightrec_host
EXE=/tmp/lightrec_lane.exe
ONESHOTEXE=/tmp/lightrec_lane_oneshot.exe
REVISITEXE=/tmp/lightrec_lane_revisit.exe
GPUEXE=/tmp/lightrec_lane_gpu.exe
STATEXE=/tmp/lightrec_lane_stat.exe
TIMEREXE=/tmp/lightrec_lane_timer.exe
DMAEXE=/tmp/lightrec_lane_dma.exe
STALLEXE=/tmp/lightrec_lane_stall.exe
STALLIRQEXE=/tmp/lightrec_lane_stallirq.exe
STOREEXE=/tmp/lightrec_lane_store.exe
JOINEXE=/tmp/lightrec_lane_store_join.exe
LOADJOINEXE=/tmp/lightrec_lane_load_join.exe
SPGPEXE=/tmp/lightrec_lane_spgp.exe
TAGEXE=/tmp/lightrec_lane_tag.exe
COPEXE=/tmp/lightrec_lane_cop.exe
RGB24EXE=/tmp/lightrec_lane_rgb24.exe
KEYOFFEXE=/tmp/lightrec_lane_keyoff.exe
INNEREXE=/tmp/lightrec_lane_inner.exe
SYS=/tmp/lrhost_sys
# Iterations the two programs complete in 300 frames. They are emulated
# time, so they do not depend on the host; a change in GPU or CPU timing
# visible to the program moves them and fails the lane.
EXE_ITER=61827
GPU_ITER=24999
# The GPUSTAT program also pins the accumulated status words: they move
# with any change to when the GPU refills its draw-time budget.
STAT_ITER_REC=7152
STAT_SUM_REC=3099459584
STAT_ITER_INT=2836
STAT_SUM_INT=3402792960
# The timer program (timer 0 on the dot clock, timer 1 on hblank, GPUSTAT)
# pins the dot-clock and hblank delivery as well as the timer mode writes
# that wake an idle GPU.
TIMER_ITER_REC=16825
TIMER_SUM_REC=1814282418
TIMER_ITER_INT=6534
TIMER_SUM_INT=1462322098
# The DMA program (OTC clear on channel 6, a linked list on channel 2,
# polled to completion, GPUSTAT, DICR and periodic MDEC resets) pins the
# DMA controller's update cadence and everything it drives.
DMA_ITER_REC=151782
DMA_SUM_REC=4017406459
DMA_ITER_INT=69901
DMA_SUM_INT=1521173467
# The stall program (a linked list of large rectangles, polled while the
# channel waits on the GPU's drawing time, with GP1 writes and timer 0 on
# the dot clock meanwhile) pins the waits DMA's cadence skips.
STALL_ITER_REC=3069
STALL_SUM_REC=3862116242
STALL_ITER_INT=2199
STALL_SUM_INT=4115459312
# The stall program with the channel's interrupt taken in a handler of its
# own: where the main loop's count stands when it is taken pins that the
# processor stopped for the end of the wait, where the channel moves on
# and ends, as it would at every update of the regular cadence.
STALLIRQ_ITER_REC=1920
STALLIRQ_SUM_REC=17013197
STALLIRQ_ITER_INT=1919
STALLIRQ_SUM_INT=5305194
# The store program, in the dynarec and in lightrec's interpreter alike.
STORE_ITER=161773
# The tag program, 100 frames.
TAG_ITER=12604
# Revisit program, 30 frames, checked against the interpreter.
REVISIT_ITER=2048574

# The block cache on its own: what a write or a pass of the reaper does to
# the entries of the code LUT.
BLOCKCACHE=/tmp/lightrec_lane_blockcache
$CC -O1 -Ideps/lightrec -Ideps/lightning/include -Iinclude \
   -Ilibretro-common/include -include include/debug.h \
   -DENABLE_THREADED_COMPILER=1 -DENABLE_DISASSEMBLER=0 -DLOG_LEVEL=3 \
   -DHAS_DEFAULT_ELM=1 -o "$BLOCKCACHE" tools/lightrec/blockcache_test.c
"$BLOCKCACHE"

mkdir -p "$SYS"
[ -f "$SYS/scph5501.bin" ] || head -c 524288 /dev/zero > "$SYS/scph5501.bin"
python3 tools/lightrec/gen_exe.py "$EXE"
python3 tools/lightrec/gen_oneshot_exe.py "$ONESHOTEXE"
python3 tools/lightrec/gen_oneshot_exe.py "$REVISITEXE" revisit
python3 tools/lightrec/gen_gpu_exe.py "$GPUEXE"
python3 tools/lightrec/gen_stat_exe.py "$STATEXE"
python3 tools/lightrec/gen_timer_exe.py "$TIMEREXE"
python3 tools/lightrec/gen_dma_exe.py "$DMAEXE"
python3 tools/lightrec/gen_stall_exe.py "$STALLEXE"
python3 tools/lightrec/gen_stallirq_exe.py "$STALLIRQEXE"
python3 tools/lightrec/gen_store_exe.py "$STOREEXE"
python3 tools/lightrec/gen_store_join_exe.py "$JOINEXE"
python3 tools/lightrec/gen_load_join_exe.py "$LOADJOINEXE"
python3 tools/lightrec/gen_store_exe.py "$SPGPEXE" spgp
python3 tools/lightrec/gen_tag_exe.py "$TAGEXE"
python3 tools/lightrec/gen_cop_exe.py "$COPEXE"
python3 tools/lightrec/gen_rgb24_exe.py "$RGB24EXE"
python3 tools/lightrec/gen_keyoff_exe.py "$KEYOFFEXE"
python3 tools/lightrec/gen_inner_exe.py "$INNEREXE"

lane_build() {
	make clean >/dev/null 2>&1 || true
	make -j"$(nproc)" "$@" >/dev/null
}

lane_run() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$EXE" "$FRAMES" "$1" "$2"
}

lane_run_stat() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$STATEXE" 300 "$1" "$2" "sum=$3"
}

lane_run_timer() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$TIMEREXE" 300 "$1" "$2" "sum=$3"
}

lane_run_dma() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$DMAEXE" 300 "$1" "$2" "sum=$3"
}

lane_run_stall() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$STALLEXE" 300 "$1" "$2" "sum=$3"
}

lane_run_stallirq() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$STALLIRQEXE" 300 "$1" "$2" "sum=$3"
}

lane_run_store() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$STOREEXE" 300 "$1" $STORE_ITER selfcheck
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$JOINEXE" 160 "$1" "" selfcheck
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$LOADJOINEXE" 160 "$1" "" selfcheck
	LRHOST_VARS="beetle_psx_dynarec_spgp_opt=enabled" \
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$SPGPEXE" 300 "$1" $STORE_ITER selfcheck
}

lane_run_cop() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$COPEXE" 60 disabled "" selfcheck
}

lane_run_rgb24() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$RGB24EXE" 60 disabled "" selfcheck
}

# 2048 functions, each loading 123 twice. A tagged block with no
# compiled entry must still run while a code buffer flush is pending.
lane_run_revisit() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 300 "$HOST" ./mednafen_psx_libretro.so "$REVISITEXE" 30 "$1" $REVISIT_ITER sum=503808
}

lane_run_tag() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$TAGEXE" 100 "$1" $TAG_ITER selfcheck
}

# gen_keyoff_exe.py: voices keyed off one by one within one SPU sample,
# with the CPU overclocked: every one is taken (checks itself)
lane_run_keyoff() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	LRHOST_VARS="beetle_psx_cpu_freq_scale=400%" \
	"$HOST" ./mednafen_psx_libretro.so "$KEYOFFEXE" 120 "$1" "" selfcheck
}

lane_run_inner() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	timeout 600 "$HOST" ./mednafen_psx_libretro.so "$INNEREXE" 1200 "$1" "" selfcheck
}

lane_run_access() {
	for seed in 1 2 3 4 5 6 7 8; do
		python3 tools/lightrec/gen_access_exe.py /tmp/lightrec_lane_access.exe $seed
		want=$("$HOST" ./mednafen_psx_libretro.so /tmp/lightrec_lane_access.exe 60 disabled 600 nosum 2>&1 |
			sed -n 's/.* sum=\([0-9]*\).*/\1/p')
		for mode in run_interpreter execute; do
			LRHOST_VARS="beetle_psx_dynarec_spgp_opt=enabled" \
			"$HOST" ./mednafen_psx_libretro.so /tmp/lightrec_lane_access.exe 60 $mode 600 "sum=$want"
		done
		"$HOST" ./mednafen_psx_libretro.so /tmp/lightrec_lane_access.exe 60 execute 600 "sum=$want"
	done
}

lane_run_gpu() {
	ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	TSAN_OPTIONS=halt_on_error=1 \
	"$HOST" ./mednafen_psx_libretro.so "$GPUEXE" "$FRAMES" "$1" "$2" nosum
}

echo "== lane 1: TSan, 20 workers asked for, 256 KiB code buffer"
$CC -O1 -g -fsanitize=thread -Ilibretro-common/include -o "$HOST" tools/lightrec/lightrec_host.c -ldl
lane_build DEBUG=1 SANITIZER=thread \
	EXTRA_FLAGS="-DLIGHTREC_TEST_TAGS -DLIGHTREC_TEST_WORKERS=20 -DLIGHTREC_CODEBUFFER_SIZE=262144"
lane_run execute "$([ "$FRAMES" = 300 ] && echo $EXE_ITER)"
lane_run_store execute
lane_run_tag execute
lane_run_inner execute
lane_run_revisit execute

echo "== lane 2: ASan+UBSan, 3 workers, 256 KiB code buffer"
# lightning writes x86 immediates at whatever byte the code stream is at,
# so the alignment check is off for the core; everything else stays on.
$CC -O1 -g -fsanitize=address,undefined -Ilibretro-common/include -o "$HOST" tools/lightrec/lightrec_host.c -ldl
lane_build DEBUG=1 SANITIZER=address,undefined \
	EXTRA_FLAGS="-fno-sanitize=alignment -DLIGHTREC_TEST_TAGS -DLIGHTREC_TEST_WORKERS=3 -DLIGHTREC_CODEBUFFER_SIZE=262144 -DREC_BATCHES_PER_ARENA=1"
lane_run execute "$([ "$FRAMES" = 300 ] && echo $EXE_ITER)"
lane_run run_interpreter "$([ "$FRAMES" = 300 ] && echo $EXE_ITER)"
lane_run disabled
lane_run_gpu execute "$([ "$FRAMES" = 300 ] && echo $GPU_ITER)"
lane_run_gpu disabled
lane_run_stat execute $STAT_ITER_REC $STAT_SUM_REC
lane_run_stat disabled $STAT_ITER_INT $STAT_SUM_INT
lane_run_timer execute $TIMER_ITER_REC $TIMER_SUM_REC
lane_run_timer disabled $TIMER_ITER_INT $TIMER_SUM_INT
lane_run_dma execute $DMA_ITER_REC $DMA_SUM_REC
lane_run_dma disabled $DMA_ITER_INT $DMA_SUM_INT
lane_run_stall execute $STALL_ITER_REC $STALL_SUM_REC
lane_run_stall disabled $STALL_ITER_INT $STALL_SUM_INT
lane_run_stallirq execute $STALLIRQ_ITER_REC $STALLIRQ_SUM_REC
lane_run_stallirq disabled $STALLIRQ_ITER_INT $STALLIRQ_SUM_INT
lane_run_store execute
lane_run_store run_interpreter
lane_run_tag execute
lane_run_tag run_interpreter
lane_run_inner execute
lane_run_revisit execute
lane_run_revisit run_interpreter
lane_run_cop
lane_run_rgb24
lane_run_keyoff execute
lane_run_keyoff disabled

echo "== lane 2b: ASan+UBSan, single-core shape (no worker, inline compile)"
# A 4-entry reaper pool: most passes queue more, so jobs past the pool
# take the heap and the pool's entries are reused every pass.
lane_build DEBUG=1 SANITIZER=address,undefined \
	EXTRA_FLAGS="-fno-sanitize=alignment -DLIGHTREC_TEST_TAGS -DLIGHTREC_TEST_WORKERS=0 -DLIGHTREC_CODEBUFFER_SIZE=262144 -DREAPER_POOL=4"
lane_run execute
lane_run_inner execute
lane_run_revisit execute
# more blocks queued once than the queue has slots, then a loop: it is
# compiled and the run ends in time (blocks queued once used to hold every
# slot, and the loop ran interpreted: past five minutes)
ASAN_OPTIONS=detect_leaks=1:fast_unwind_on_malloc=0 \
	timeout 120 "$HOST" ./mednafen_psx_libretro.so "$ONESHOTEXE" 300 execute "" nosum

echo "== lane 3: non-threaded recompiler"
$CC -O1 -g -Ilibretro-common/include -o "$HOST" tools/lightrec/lightrec_host.c -ldl
lane_build THREADED_RECOMPILER=0
lane_run execute "$([ "$FRAMES" = 300 ] && echo $EXE_ITER)"
lane_run_gpu execute "$([ "$FRAMES" = 300 ] && echo $GPU_ITER)"
lane_run_store execute
lane_run_tag execute
lane_run_inner execute
lane_run_revisit execute

lane_run_access

rm -f "$HOST"
make clean >/dev/null 2>&1 || true
echo "== lightrec lane OK"
