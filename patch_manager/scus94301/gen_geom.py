#!/usr/bin/env python3
"""Makes scus94301/wo_geom_code.h: Wipeout's Geometry Correction writes.

Wipeout projects a vertex into a list of its own (SWC2 of SXY0..2), and
copies it from there into each polygon it is a corner of through a CPU
register: lw from the list, sw into the polygon. The copy has lost which
vertex it is, and Geometry Correction (Internal) is left to tell by the
pixel, where two vertices on one pixel look alike. The same copy made
through the GTE (lwc2 12 from the list, swc2 12 into the polygon) is
followed by the core, as PGXP follows it, and the corner is the vertex.

This finds the copies in the game's renderer (0x80010000..0x80015000)
and rewrites each group of them:

- a polygon's three or four sw of registers loaded by lw: the first
  becomes a jump to a few words of code in patch memory, the others
  nops. The code keeps SXY0 (swc2 to a word of its own, and back at the
  end, so that what the game has in the GTE is as it was), and copies
  each corner through it from where the lw took it;
- the mtc2 of such a register into SXY0..2, which the game does to see
  which way a face looks (NCLIP): lwc2 from where the lw took it;
- 0x80011fec, which stores $a0..$a3 for its 32 callers (the course's
  pieces): the callers pass where the vertices are (addiu in place of
  lw), and the routine's four sw become the same code.

A group is left alone, and named, unless: nothing between a lw and the
group changes the register it loaded from or the polygon's, no branch
leads into the group, its first two words are no branches nor a delay
slot, and $at, which the code uses, is not read after it before it is
written.

usage: gen_geom.py RAM out.h
  RAM: the console's 2 MiB of main RAM with a race loaded, or a
  savestate of this core made there (uncompressed)."""
import struct,sys
d=open(sys.argv[1],'rb').read()
if d[:8]==b'MDFNSVST': d=d[0xA6:]
A0,A1=0x80010000,0x80015000
def W(pc): return struct.unpack_from('<I',d,pc-0x80000000)[0]
def dec(x):
    op=x>>26; rs=(x>>21)&31; rt=(x>>16)&31; rd=(x>>11)&31; imm=x&0xffff; s=imm-0x10000 if imm&0x8000 else imm
    return op,rs,rt,rd,s
def writes(x):
    op,rs,rt,rd,s=dec(x)
    if op==0:
        f=x&0x3f
        if f in (8,): return None
        if f==9: return rd
        if f in (0x18,0x19,0x1a,0x1b,0x11,0x13,0xc,0xd): return None
        return rd
    if op==3: return 31
    if op in (8,9,10,11,12,13,14,15,0x20,0x21,0x22,0x23,0x24,0x25,0x26): return rt
    if op==0x12 and rs in (0,2): return rt
    return None
def isbr(x):
    op,rs,rt,rd,s=dec(x)
    return op in (1,2,3,4,5,6,7) or (op==0 and (x&0x3f) in (8,9))
def target(pc,x):
    op,rs,rt,rd,s=dec(x)
    if op in (1,4,5,6,7): return pc+4+s*4
    if op in (2,3): return (pc&0xf0000000)|((x&0x3ffffff)<<2)
    return None
targets=set()
for pc in range(A0,A1,4):
    t=target(pc,W(pc))
    if t: targets.add(t)
# vertex stores: sw rt, off(s2|s3), value last loaded by lw
def source(pc,reg):
    for q in range(pc-4,pc-0x200,-4):
        x=W(q); op,rs,rt,rd,s=dec(x)
        if writes(x)==reg:
            if op==0x23: return q,rs,s
            return None
        if op==0 and (x&0x3f)==8: return None
    return None
sites=[]; pc=A0
while pc<A1:
    x=W(pc); op,rs,rt,rd,s=dec(x)
    if op==0x2B and rs in (18,19) and rt!=0:
        # gather group within next 12 instrs
        grp=[]
        for q in range(pc,pc+48,4):
            y=W(q); o2,r2,t2,d2,s2=dec(y)
            if o2==0x2B and r2==rs:
                src=source(q,t2)
                if src: grp.append((q,t2,s2,src))
        offs=[g[2] for g in grp]
        if len(grp)>=3 and len(set(offs))==len(offs) and min(offs)==8 and len(set(b-a for a,b in zip(offs,offs[1:])))==1 and (offs[1]-offs[0]) in (8,12,16):
            grp=grp[:4] if len(grp)>=4 and offs[3]-offs[2]==offs[1]-offs[0] else grp[:3]
            sites.append((rs,grp)); pc=grp[-1][0]+4; continue
    pc+=4
# ---- the patch ----
CODE=0x80820010; SAVE_HI=0x8082; SAVE_LO=0x000C
def J(a): return 0x08000000|((a>>2)&0x3ffffff)
def lwc2(r,off,b): return 0xC8000000|(b<<21)|(r<<16)|(off&0xffff)
def swc2(r,off,b): return 0xE8000000|(b<<21)|(r<<16)|(off&0xffff)
def reads(x,reg):
    op,rs,rt,rd,s=dec(x)
    if x==0: return False
    if op in (2,3,0xf): return False
    if rs==reg: return True
    if op==0 or op in (4,5,0x28,0x29,0x2a,0x2b,0x2e,0x3a) or (op==0x12 and ((x>>21)&31) in (4,6)): return rt==reg
    return False
def at_safe(pc):
    for q in range(pc,pc+160,4):
        x=W(q)
        if reads(x,1): return False
        if writes(x)==1: return True
    return True
def build():
    code=[]; wr=[]; skipped=[]
    def cave(first,ret,prim,corners):
        a=CODE+4*len(code)
        code.extend([0x3C010000|SAVE_HI, swc2(12,SAVE_LO,1)])
        for (b,so,o) in corners: code.extend([lwc2(12,so,b), swc2(12,o,prim)])
        code.extend([J(ret), lwc2(12,SAVE_LO,1)])
        return a
    for prim,grp in sites:
        first=grp[0][0]; last=grp[-1][0]
        ok = grp[1][0]==first+4 and not isbr(W(first-4)) and at_safe(first)
        ok = ok and not any(t in targets for t in range(first+4,last+4,4))
        for q,t,o,(lq,b,so) in grp:
            for z in range(lq+4,first,4):
                if writes(W(z)) in (b,prim): ok=False
        if isbr(W(first)) or isbr(W(first+4)): ok=False
        for z in range(first,last,4):
            if writes(W(z))==prim: ok=False
        if not ok: skipped.append(first); continue
        # the corners loaded into the GTE to see which way the face
        # looks (mtc2 of the copy) are loaded from where the vertex is
        for q,t,o,(lq,b,so) in grp:
            for z in range(lq+4,last+4,4):
                x=W(z)
                if writes(x) in (b,t): break
                if (x&0xFFE007FF)==0x48800000 and ((x>>16)&31)==t and ((x>>11)&31) in (12,13,14):
                    wr.append((z,lwc2((x>>11)&31,so,b),x)); break
        a=cave(first,first+8,prim,[(b,so,o) for q,t,o,(lq,b,so) in grp])
        wr.append((first,J(a),W(first)))
        for q,t,o,src in grp[1:]: wr.append((q,0,W(q)))
    # the course's pieces: 0x80011fec stores $a0..$a3, which each of its
    # callers loads from the scratch pad's vertices; they pass where
    # the vertices are instead
    sub=0x80011fec; calls=[pc for pc in range(A0,A1,4) if W(pc)==0x0C000000|((sub>>2)&0x3ffffff)]
    good=True
    for c in calls:
        pat=[(c-12,4),(c-8,5),(c-4,6),(c+4,7)]
        for q,reg in pat:
            op,rs,rt,rd,s=dec(W(q))
            if not (op==0x23 and rt==reg and rs==30): good=False
    others=[pc for pc in range(0x80010000,0x80070000,4) if target(pc,W(pc))==sub and pc not in calls]
    if good and not others and at_safe(sub):
        for c in calls:
            for q,reg in [(c-12,4),(c-8,5),(c-4,6),(c+4,7)]:
                op,rs,rt,rd,s=dec(W(q))
                wr.append((q,0x24000000|(rs<<21)|(rt<<16)|(s&0xffff),W(q)))   # addiu reg, fp, off
        a=cave(sub,sub+8,19,[(4,0,8),(5,0,16),(6,0,24),(7,0,32)])
        wr.append((sub,J(a),W(sub)))
        for q in (sub+4,sub+8,sub+12): wr.append((q,0,W(q)))
    else: skipped.append(sub)
    return code,sorted(wr),skipped,calls
if __name__=='__main__':
    code,wr,skipped,calls=build()
    print('code words',len(code),'writes',len(wr),'skipped',[hex(s) for s in skipped],'calls',len(calls))
    if len(sys.argv)>2:
        o=open(sys.argv[2],'w')
        o.write('/* Made by gen_geom.py from the game\'s own code: do not edit. */\n')
        o.write('#define WO_GEOM_PARAM 0x80820008u\n#define WO_GEOM_CODE  0x%08Xu\n\n'%CODE)
        o.write('static const uint32_t wo_geom_code[] = {\n')
        for i in range(0,len(code),4): o.write('   '+' '.join('0x%08Xu,'%w for w in code[i:i+4])+'\n')
        o.write('};\n\nstatic const patch_manager_write_t scus94301_geometry_writes[] = {\n')
        for a,n,old in wr: o.write('   {0x%08Xu, 0x%08Xu, 0x%08Xu},\n'%(a,n,old))
        o.write('};\n')
