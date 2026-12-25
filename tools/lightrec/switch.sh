#!/bin/sh
# Lightrec with the code memory of the Switch and the Switch 2 (switch_code.c):
# the software core for 64-bit ARM Linux on a system of the test's own
# (switch/system.c), in each way that gives such memory, or gives none. The
# programs and what they come to are run.sh's; the counts are emulated time and
# do not depend on the processor.
#
# usage: [CC=aarch64-linux-gnu-gcc] [RUN="qemu-aarch64-static -L /usr/aarch64-linux-gnu"]
#        tools/lightrec/switch.sh
# On a 64-bit ARM machine, CC=cc RUN= .
set -e
cd "$(dirname "$0")/../.."
CC="${CC-aarch64-linux-gnu-gcc}"
RUN="${RUN-qemu-aarch64-static -L /usr/aarch64-linux-gnu}"
HOST=tools/lightrec/lightrec_host
W=/tmp/lightrec_switch
CORE=./mednafen_psx_libretro.so

mkdir -p "$W" /tmp/lrhost_sys
[ -f /tmp/lrhost_sys/scph5501.bin ] || head -c 524288 /dev/zero > /tmp/lrhost_sys/scph5501.bin
for p in exe gpu_exe stat_exe timer_exe dma_exe stallirq_exe store_exe \
	store_join_exe load_join_exe tag_exe; do
	python3 tools/lightrec/gen_$p.py "$W/$p"
done
python3 tools/lightrec/gen_oneshot_exe.py "$W/revisit" revisit

# program, frames, mode, iterations, check
run() {
	program="$1"
	shift
	# shellcheck disable=SC2086
	timeout 900 $RUN "$HOST" "$CORE" "$W/$program" "$@"
}

all() {
	run exe 300 "$1" 61827
	run store_exe 300 "$1" 161773 selfcheck
	run store_join_exe 160 "$1" "" selfcheck
	run load_join_exe 160 "$1" "" selfcheck
	run tag_exe 100 "$1" 12604 selfcheck
	run revisit 30 "$1" 2048574 sum=503808
}

build() {
	make clean >/dev/null 2>&1 || true
	make -j"$(nproc)" platform=unix CC="$CC" HAVE_CDROM=0 SWITCH_HOST_TEST=1 "$@" >/dev/null
}

$CC -O1 -g -Ilibretro-common/include -o "$HOST" tools/lightrec/lightrec_host.c -ldl

# A buffer of 256 KiB is full within seconds: blocks are freed, and others
# compiled where they were, all the time
echo "== three workers, 256 KiB code buffer"
build EXTRA_FLAGS="-DLIGHTREC_TEST_WORKERS=3 -DLIGHTREC_CODEBUFFER_SIZE=262144"
for way in loader object one; do
	export SWITCH_WAY="$way"
	echo "-- $way"
	all execute
	run gpu_exe 300 execute 24999 nosum
	run stat_exe 300 execute 7152 sum=3099459584
	run timer_exe 300 execute 16825 sum=1844657834
	run dma_exe 300 execute 151782 sum=2773795323
	run stallirq_exe 300 execute 1920 sum=17013197
done
SWITCH_WAY=loader run exe 300 run_interpreter 61827

echo "-- no code memory: Beetle's interpreter"
SWITCH_WAY=none run timer_exe 300 execute 6534 sum=1446022084
SWITCH_WAY=none run dma_exe 300 execute 69901 sum=948388827

echo "-- the test sees code that was not published"
if (SWITCH_WAY=loader SWITCH_UNPUBLISHED=1 run exe 300 execute 61827) >/dev/null 2>&1; then
	echo "it ran" >&2
	exit 1
fi

echo "== one core, no worker"
build EXTRA_FLAGS="-DLIGHTREC_TEST_WORKERS=0 -DLIGHTREC_CODEBUFFER_SIZE=262144"
SWITCH_WAY=loader all execute

echo "== non-threaded recompiler"
build THREADED_RECOMPILER=0
SWITCH_WAY=loader all execute

rm -f "$HOST"
make clean >/dev/null 2>&1 || true
echo "== lightrec switch lane OK"
