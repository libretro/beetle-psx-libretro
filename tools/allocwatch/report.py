#!/usr/bin/env python3
"""Names the allocations allocwatch logged and fails on any made during
play. One is allowed only where a core frame above it is a load, unload,
option, rescale or video context entry point, or the memory card writer's
file write. A result with no frames watched fails too.

usage: report.py core.so result-file..."""
import re, subprocess, sys
from collections import defaultdict

ALLOWED = re.compile(
   r'^(retro_load_game|retro_unload_game|retro_init|retro_deinit|'
   r'retro_set_controller_port_device|retro_cheat_set|retro_cheat_reset|'
   r'check_variables|apply_\w+_settings|GPU_Rescale|'
   r'\w*context_reset\w*|\w*context_destroy\w*|mc_async_file_write)$')

core = sys.argv[1]
sites = defaultdict(lambda: [0, 0, 1 << 30])
unwatched = []
for path in sys.argv[2:]:
   watched = False
   for line in open(path, errors='replace'):
      m = re.match(r'SITE n=(\d+) bytes=(\d+) first_frame=(-?\d+) chain(.*)', line)
      if m:
         s = sites[tuple(m.group(4).split())]
         s[0] += int(m.group(1)); s[1] += int(m.group(2))
         s[2] = min(s[2], int(m.group(3)))
         continue
      m = re.match(r'TOTAL \d+ after (\d+) frames \(warmup (\d+)\)', line)
      if m and int(m.group(1)) > int(m.group(2)):
         watched = True
   if not watched:
      unwatched.append(path)

offs = sorted({o for c in sites for o in c})
sym = {}
if offs:
   out = subprocess.run(['addr2line', '-f', '-i', '-C', '-a', '-e', core] +
                        ['0x%x' % (int(o, 16) - 1) for o in offs],
                        capture_output=True, text=True).stdout.split('\n')
   cur, frames, i = None, [], 0
   while i < len(out):
      l = out[i]
      if l.startswith('0x'):
         if cur is not None:
            sym[cur] = frames
         cur, frames = '0x%x' % (int(l, 16) + 1), []
         i += 1
      elif l and i + 1 < len(out):
         frames.append((l, out[i + 1].split(' ')[0].split('/')[-1]))
         i += 2
      else:
         i += 1
   if cur is not None:
      sym[cur] = frames

bad = []
for chain, (n, b, first) in sites.items():
   funcs = [f for o in chain for f in sym.get(o, [('?', '?')])]
   if not any(ALLOWED.match(f[0]) for f in funcs):
      bad.append((n, first, funcs))
bad.sort(key=lambda x: -x[0])
for n, first, funcs in bad:
   print('%7d first@%-4d %s' % (n, first, ' < '.join('%s %s' % f for f in funcs[:5])))
for path in unwatched:
   print('no frames watched: %s' % path)
print('allocations during play: %d at %d sites' % (sum(x[0] for x in bad), len(bad)))
sys.exit(1 if bad or unwatched else 0)
