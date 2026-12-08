#!/usr/bin/env python3
"""GPU stall program: each iteration sends a linked list of large filled
rectangles with DMA2, so the channel spends most of the transfer waiting
at a node for the GPU's drawing time (DMA's cadence goes virtual then).
While it waits the CPU polls the channel's control word and GPUSTAT,
summing both; every 64th poll it sends GP1(0x10) and reads GPUREAD,
every 256th it resets the GPU's command buffer (ending the wait),
and every eighth iteration it puts timer 0 on the dot clock for the
transfer and reads it while polling. The iteration count and the sum pin
everything the program can see of the wait: when the channel moves
again, GPUSTAT's bits along the way, and the dot clocks the GPU's
updates deliver."""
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
loop=here()
# every eighth iteration timer 0 counts dot clocks for the transfer
emit(andi(T6,S0,7))
def dot_on():
    li32(T0,0x0100); emit(sw(T0,S4,4))
skip_if_nonzero(T6, dot_on)
li32(T0,LIST); emit(sw(T0,S3,0x20))
emit(sw(ZERO,S3,0x24))
li32(T0,0x01000401); emit(sw(T0,S3,0x28))
emit(addiu(T7,ZERO,0))                       # polls
p=here()
emit(lw(T2,S3,0x28)); emit(NOP); emit(addu(A0,A0,T2))
emit(lw(T4,S1,4)); emit(NOP); emit(addu(A0,A0,T4))  # GPUSTAT
emit(lw(T4,S4,0)); emit(NOP); emit(addu(A0,A0,T4))  # timer 0
emit(addiu(T7,T7,1)); emit(andi(T5,T7,63))
def info():
    li32(T0,0x10000007); emit(sw(T0,S1,4))   # GP1(0x10): GPU version
    emit(lw(T4,S1,0)); emit(NOP); emit(addu(A0,A0,T4))
skip_if_nonzero(T5, info)
emit(andi(T5,T7,255))
def fifo_reset():
    li32(T0,0x01000000); emit(sw(T0,S1,4))   # GP1(0x01): command buffer reset
skip_if_nonzero(T5, fifo_reset)
emit(srl(T3,T2,24)); emit(andi(T3,T3,1)); emit(bne(T3,ZERO,(p-here()-4)>>2)); emit(NOP)
emit(sw(ZERO,S4,4))                          # timer 0 back on the system clock
emit(lw(T2,S3,0x74)); emit(NOP); emit(addu(A0,A0,T2))   # DICR
emit(addu(A0,A0,T7))
emit(addiu(S0,S0,1)); emit(sw(S0,S2,4)); emit(sw(A0,S2,0))
emit(j(loop)); emit(NOP)
text=b''.join(struct.pack('<I',w) for w in code); text+=b'\0'*((-len(text))%0x800)
hdr=bytearray(0x800); hdr[0:8]=b'PS-X EXE'
struct.pack_into('<I',hdr,0x10,BASE); struct.pack_into('<I',hdr,0x18,BASE&0x9fffffff)
struct.pack_into('<I',hdr,0x1c,len(text)); struct.pack_into('<I',hdr,0x30,0xA01ffff0)
open(sys.argv[1],'wb').write(bytes(hdr)+text)
