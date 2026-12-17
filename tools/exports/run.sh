#!/bin/sh
# Exports lane: a shared core exports the libretro API, the functions
# libretro.h declares RETRO_API, and no other symbol.
#
# usage: tools/exports/run.sh [core]
#   core defaults to the core in the tree root (MSYS2: the .dll)
set -e
cd "$(dirname "$0")/../.."

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*) CORE="${1:-mednafen_psx_hw_libretro.dll}" ;;
   *)                    CORE="${1:-mednafen_psx_hw_libretro.so}" ;;
esac
[ -f "$CORE" ] || { echo "no core at $CORE - build it first (make)"; exit 2; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

grep -oE 'RETRO_API [^;]*\bretro_[a-z_]+\(' libretro-common/include/libretro.h \
   | grep -oE 'retro_[a-z_]+\($' | tr -d '(' | sort -u > "$WORK/api"

case "$(uname -s)" in
   MINGW*|MSYS*|CYGWIN*)
      # the export table's name pointer lines: "[ n] name"
      objdump -p "$CORE" | sed -n '/\[Ordinal\/Name Pointer\] Table/,/^$/p' \
         | sed -n 's/^.*\] *//p' | sort -u > "$WORK/exports"
      ;;
   Darwin)
      nm -gU "$CORE" | awk '{print $3}' | sed 's/^_//' | sort -u > "$WORK/exports"
      ;;
   *)
      nm -D --defined-only "$CORE" | awk '$2 ~ /^[TDBRVWuiG]$/ {print $3}' \
         | sed 's/@.*//' | sort -u > "$WORK/exports"
      ;;
esac

if [ "$(wc -l < "$WORK/api")" -lt 20 ]; then
   echo "[exports] could not read the API from libretro.h FAIL"
   exit 1
fi
if cmp -s "$WORK/api" "$WORK/exports"; then
   echo "[exports] $(wc -l < "$WORK/exports" | tr -d ' ') symbols, the libretro API: OK"
   exit 0
fi
echo "[exports] exported but not the libretro API:"
comm -13 "$WORK/api" "$WORK/exports" | sed 's/^/   /' | head -20
echo "[exports] libretro API not exported:"
comm -23 "$WORK/api" "$WORK/exports" | sed 's/^/   /'
echo "[exports] FAIL"
exit 1
