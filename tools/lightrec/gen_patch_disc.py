#!/usr/bin/env python3
"""A disc whose serial has patches, for the core's paths for those, and a BIOS
that goes on at 0x80010000, where lightrec_host puts a program (LRHOST_DISC).
The disc is a volume whose root has SYSTEM.CNF and nothing else.

usage: gen_patch_disc.py out.cue bios.bin BOOT-line"""
import os
import struct
import sys

SECTORS = 400
TABLE = []
for n in range(256):
    for _ in range(8):
        n = n >> 1 ^ (0xd8018001 if n & 1 else 0)
    TABLE.append(n)

def bcd(n):
    return n // 10 << 4 | n % 10

def sector(lba, data):                  # Mode 2 Form 1
    at = lba + 150
    raw = b"\0" + b"\xff" * 10 + b"\0" + bytes((bcd(at // 4500),
          bcd(at // 75 % 60), bcd(at % 75), 2)) + bytes(8) + data.ljust(2048, b"\0")
    edc = 0
    for byte in raw[16:]:
        edc = edc >> 8 ^ TABLE[(edc ^ byte) & 255]
    return (raw + struct.pack("<I", edc)).ljust(2352, b"\0")

def record(name, lba, size, flags):
    data = struct.pack("<BBIIII", 0, 0, lba, int.from_bytes(
        struct.pack(">I", lba), "little"), size, int.from_bytes(
        struct.pack(">I", size), "little"))
    data += bytes(7) + bytes((flags, 0, 0, 1, 0, 0, 1, len(name))) + name
    data += bytes(len(data) & 1)
    return bytes((len(data),)) + data[1:]

out, bios, boot = sys.argv[1:4]
cnf = ("BOOT = %s\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n"
       % boot).encode()
volume = bytearray(2048)
volume[:7] = b"\1CD001\1"
root = record(b"\0", 18, 2048, 2)
volume[156:156 + len(root)] = root
sectors = {16: bytes(volume), 17: b"\xffCD001\1",
           18: root + record(b"\1", 18, 2048, 2)
               + record(b"SYSTEM.CNF;1", 19, len(cnf), 0), 19: cnf}
image = os.path.splitext(out)[0] + ".bin"
with open(image, "wb") as output:
    for lba in range(SECTORS):
        output.write(sector(lba, sectors.get(lba, b"")))
with open(out, "w") as output:
    output.write('FILE "%s" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'
                 % os.path.basename(image))
with open(bios, "wb") as output:        # LUI $t0; JR $t0; NOP
    output.write(struct.pack("<3I", 0x3c088001, 0x01000008, 0).ljust(1 << 19, b"\0"))
