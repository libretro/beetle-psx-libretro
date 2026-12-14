#!/usr/bin/env python3
"""DMA interrupt timing program: each iteration sends the stall program's
linked list of large filled rectangles with DMA2 (the channel waits at
nodes for the GPU's drawing time, where DMA's cadence goes virtual) and
takes the channel's interrupt in an exception handler of its own while
the main program counts. The count the handler finds says at which
instruction the interrupt was taken: the processor must have stopped for
the end of the wait as the regular cadence does, or the line rises later
than the console's. The iteration count and the sum pin it."""
import struct, sys
BASE=0xA0010000; RESULT=0xA00F0000; GP0=0x1F801810; DMAB=0x1F801080
TMR0=0x1F801100
LIST=0x00100100 # linked list packets
def addiu(rt, rs, imm): return (9 << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def lui(rt, imm):       return (0xF << 26) | (rt << 16) | (imm & 0xffff)
def ori(rt, rs, imm):   return (0xD << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def addu(rd, rs, rt):   return (rs << 21) | (rt << 16) | (rd << 11) | 0x21
def j(t):               return (2 << 26) | ((t >> 2) & 0x3ffffff)
def sw(rt, rs, off):    return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def lw(rt, rs, off):    return (0x23 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def bne(rs, rt, off):   return (5 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def andi(rt, rs, imm):  return (0xC << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)
def srl(rd, rt, sa):    return (rt << 16) | (rd << 11) | (sa << 6) | 2
NOP=0

def mtc0(rt, rd):       return (0x10 << 26) | (4 << 21) | (rt << 16) | (rd << 11)
def mfc0(rt, rd):       return (0x10 << 26) | (rt << 16) | (rd << 11)
def beq(rs, rt, off):   return (4 << 26) | (rs << 21) | (rt << 16) | (off & 0xffff)
def jr(rs):             return (rs << 21) | 8
RFE=0x42000010
S5,K0,T8,T9=21,26,24,25
ZERO,V0,A0,A1,A2,T0,T1,T2,T3,T4,T5,T6,T7,S0,S1,S2,S3,S4=0,2,4,5,6,8,9,10,11,12,13,14,15,16,17,18,19,20
code=[]
def emit(w): code.append(w)
def here(): return BASE+4*len(code)
def li32(r,v): emit(lui(r,v>>16)); emit(ori(r,r,v&0xffff))
def skip_if_nonzero(reg, body):
    at=len(code); emit(0); emit(NOP)
    body()
    code[at]=bne(reg,ZERO,(here()-(BASE+4*at)-4)>>2)
li32(S1,GP0); li32(S2,RESULT); li32(S3,DMAB); li32(S4,TMR0)
emit(addiu(S0,ZERO,0)); emit(addiu(A0,ZERO,0))
li32(T0,0x00000000); emit(sw(T0,S1,4))
li32(T0,0x03000000); emit(sw(T0,S1,4))
li32(T0,0x08000001); emit(sw(T0,S1,4))
li32(T0,0xE1000400); emit(sw(T0,S1,0))
li32(T0,0xE3000000); emit(sw(T0,S1,0))
li32(T0,0xE4000000|(511<<10)|1023); emit(sw(T0,S1,0))
li32(T0,0xE5000000); emit(sw(T0,S1,0))
li32(T0,0x1F1F1F1F); emit(sw(T0,S3,0x70))   # DPCR: enable all channels
# the list once: 6 packets, each a large rectangle and a small one, then
# a draw-mode word (a command that only sets state), terminator
li32(T1,0xA0000000|LIST)
for k in range(6):
    nxt = (LIST + (k+1)*32) & 0xffffff if k < 5 else 0xffffff
    words = [0x60FF8040 ^ (k*0x001010), ((k*8)<<16)|(k*12), ((120+k*10)<<16)|(160+k*16),
             0x60204080 ^ (k*0x000808), ((200)<<16)|(300), (8<<16)|8,
             0xE1000400 | (k & 3)]
    hdr = (len(words)<<24) | nxt
    li32(T0,hdr); emit(sw(T0,T1,k*32+0))
    for i,w in enumerate(words):
        li32(T0,w); emit(sw(T0,T1,k*32+4+i*4))

# the exception handler, copied to 0x80000080 (no BIOS code is relied on)
handler=[mfc0(K0,14), lui(T8,0xA00F), sw(S5,T8,8), addiu(T9,ZERO,1), sw(T9,T8,12),
         lui(T8,0x1F80), ori(T8,T8,0x1070), lui(T9,0xFFFF), ori(T9,T9,0xFFF7), sw(T9,T8,0),
         addiu(T8,T8,0x84), lui(T9,0x7F84), sw(T9,T8,0), jr(K0), RFE]
li32(T1,0xA0000080)
for i,w in enumerate(handler):
    li32(T0,w); emit(sw(T0,T1,i*4))
li32(T1,0x1F801070)
emit(addiu(T0,ZERO,8)); emit(sw(T0,T1,4))                         # I_MASK: DMA
emit(addiu(T0,ZERO,0x401)); emit(mtc0(T0,12))                      # SR: interrupts on, vectors in RAM
loop=here()
emit(sw(ZERO,S2,12))
li32(T0,0xFFFFFFF7); emit(sw(T0,T1,0))                             # I_STAT: acknowledge DMA
li32(T0,0x7F840000); emit(sw(T0,S3,0x74))                         # DICR: flags off, channel 2 interrupt on
li32(T0,LIST); emit(sw(T0,S3,0x20))
emit(sw(ZERO,S3,0x24))
emit(addiu(S5,ZERO,0))
li32(T0,0x01000401); emit(sw(T0,S3,0x28))
p=here()
emit(addiu(S5,S5,1)); emit(lw(T2,S2,12)); emit(NOP)
emit(beq(T2,ZERO,(p-here()-4)>>2)); emit(NOP)
emit(lw(T2,S2,8)); emit(NOP); emit(addu(A0,A0,T2))
emit(addiu(S0,S0,1)); emit(sw(S0,S2,4)); emit(sw(A0,S2,0))
emit(j(loop)); emit(NOP)
text=b''.join(struct.pack('<I',w) for w in code); text+=b'\0'*((-len(text))%0x800)
hdr=bytearray(0x800); hdr[0:8]=b'PS-X EXE'
struct.pack_into('<I',hdr,0x10,BASE); struct.pack_into('<I',hdr,0x18,BASE&0x9fffffff)
struct.pack_into('<I',hdr,0x1c,len(text)); struct.pack_into('<I',hdr,0x30,0xA01ffff0)
open(sys.argv[1],'wb').write(bytes(hdr)+text)
