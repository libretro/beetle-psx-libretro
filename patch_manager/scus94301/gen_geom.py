#!/usr/bin/env python3
"""Makes the Geometry Correction writes of the games that copy a
polygon's corners through CPU registers: scus94301/wo_geom_code.h
(Wipeout) and rrr/rrr_geom_code.h (Ridge Racer Revolution).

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
- 0x80011fec and 0x800123fc, which store $a0..$a3 for their 32 and 4
  callers (the course's pieces): the callers pass where the vertices
  are (addiu in place of lw), and the routine's four sw become the same
  code.

A group is left alone, and named, unless: nothing between a lw and the
group changes the register it loaded from or the polygon's, no branch
leads into the group, its first two words are no branches nor a delay
slot, and $at, which the code uses, is not read after it before it is
written.

Ridge Racer Revolution (slus00214) copies the same way in its face
routines (0x80052000..0x80057000, a polygon in $a2 or $a3), and its
strip as Ridge Racer's does: see build().

usage: gen_geom.py scus94301|slus00214|sces00242|slps00150|slps00150r1 RAM out.h
  RAM: the console's 2 MiB of main RAM with a race loaded, or a
  savestate of this core made there (uncompressed), or the game's
  executable laid out at its address (Ridge Racer Revolution's routines
  are all in RIDGE.EXE)."""
import struct,sys
GAMES={
 # the renderer's range, the registers a polygon is addressed by, where
 # the code goes and the word it keeps SXY0 in, the names in the header
 'scus94301': dict(range=(0x80010000,0x80015000), prims=(18,19), code=0x80820010, save=0x000C,
                   name='wo_geom_code', macro='WO_GEOM', writes='scus94301_geometry_writes'),
 'slus00214': dict(range=(0x80052000,0x80057000), prims=(6,7), code=0x80830010, save=0x000C,
                   name='rrr_geom_code', macro='RRR_GEOM', writes='slus00214_geometry_writes'),
 # Ridge Racer Revolution's other versions: the same routines, moved
 'sces00242': dict(range=(0x80052248,0x80057248), prims=(6,7), code=0x80830010, save=0x000C,
                   name='rrr_pal_geom_code', macro='RRR_PAL_GEOM', writes='sces00242_geometry_writes',
                   strip=(0x80053B8C,0x80053B30)),
 'slps00150': dict(range=(0x80051F6C,0x80056F6C), prims=(6,7), code=0x80830010, save=0x000C,
                   name='rrr_jp_geom_code', macro='RRR_JP_GEOM', writes='slps00150_geometry_writes',
                   strip=(0x800538B0,0x80053854)),
 'slps00150r1': dict(range=(0x80051F2C,0x80056F2C), prims=(6,7), code=0x80830010, save=0x000C,
                   name='rrr_jp1_geom_code', macro='RRR_JP1_GEOM', writes='slps00150r1_geometry_writes',
                   strip=(0x80053870,0x80053814)),
}
GAME=sys.argv[1]; G=GAMES[GAME]
d=open(sys.argv[2],'rb').read()
if d[:8]==b'MDFNSVST': d=d[0xA6:]
A0,A1=G['range']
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
    if op==0x2B and rs in G['prims'] and rt!=0:
        # gather group within next 12 instrs
        grp=[]
        for q in range(pc,pc+48,4):
            y=W(q); o2,r2,t2,d2,s2=dec(y)
            if o2==0x2B and r2==rs:
                src=source(q,t2)
                if src: grp.append((q,t2,s2,src))
        done=False
        for k in (4,3):
            g2=grp[:k]; offs=[g[2] for g in g2]
            if len(g2)==k and offs[0]==8 and len(set(b-a for a,b in zip(offs,offs[1:])))==1 and (offs[1]-offs[0]) in (4,8,12,16,20):
                sites.append((rs,g2)); pc=g2[-1][0]+4; done=True; break
        if done: continue
    pc+=4
# ---- the patch ----
CODE=G['code']; SAVE_HI=CODE>>16; SAVE_LO=G['save']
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
    calls=[]
    if GAME=='scus94301':
        # Routines that store $a0..$a3 as a polygon's corners for their
        # callers, each of which loads them from the vertices' list (lw
        # $a0..$a2 before the jal, $a3 in its delay slot): the callers
        # pass where the vertices are instead (addiu in place of lw), and
        # the routine's four sw become the code. 0x80011fec is the
        # course's pieces', 0x800123fc the pieces' of a face cut in four
        for sub,stores,prim in ((0x80011fec,(0x80011fec,0x80011ff0,0x80011ff4,0x80011ff8),19),
                                (0x800123fc,(0x8001240c,0x80012410,0x80012414,0x8001241c),12)):
            sc=[pc for pc in range(A0,A1,4) if W(pc)==0x0C000000|((sub>>2)&0x3ffffff)]
            good=bool(sc)
            for c in sc:
                for q,reg in [(c-12,4),(c-8,5),(c-4,6),(c+4,7)]:
                    op,rs,rt,rd,sv=dec(W(q))
                    if not (op==0x23 and rt==reg and rs not in (4,5,6,7)): good=False
                # nothing after the call reads them before it writes them
                for reg in (4,5,6,7):
                    for z in range(c+8,c+8+4*24,4):
                        if reads(W(z),reg): good=False; break
                        if writes(W(z))==reg: break
                    else: good=False
            for i,q in enumerate(stores):
                op,rs,rt,rd,sv=dec(W(q))
                if not (op==0x2B and rs==prim and rt==4+i and sv==8+8*i): good=False
            # nor does the routine, but to store them
            for z in range(sub,stores[-1]+4,4):
                if z not in stores and any(reads(W(z),r) for r in (4,5,6,7)): good=False
            if stores[1]!=stores[0]+4 or isbr(W(stores[0]-4)) or any(t in targets for t in range(stores[0]+4,stores[-1]+4,4)): good=False
            others=[pc for pc in range(0x80010000,0x80070000,4) if target(pc,W(pc))==sub and pc not in sc]
            if good and not others and at_safe(stores[0]):
                for c in sc:
                    for q,reg in [(c-12,4),(c-8,5),(c-4,6),(c+4,7)]:
                        op,rs,rt,rd,sv=dec(W(q))
                        wr.append((q,0x24000000|(rs<<21)|(rt<<16)|(sv&0xffff),W(q)))   # addiu reg, base, off
                a=cave(stores[0],stores[0]+8,prim,[(4,0,8),(5,0,16),(6,0,24),(7,0,32)])
                wr.append((stores[0],J(a),W(stores[0])))
                for q in stores[1:]: wr.append((q,0,W(q)))
                calls+=sc
            else: skipped.append(sub)
    if GAME in ('slus00214','sces00242','slps00150','slps00150r1'):
        # the strip (0x800535xx): each face's first and third corners are
        # the two points before, copied from where SWC2 left them with
        # $t6 and $t7, which nothing reads after. Through SXY2 instead,
        # which holds the second of them already and holds it again
        # after: lwc2 14, 316($a0); swc2 14, 8($a3); lwc2 14, 320($a0);
        # swc2 14, 24($a3)
        a,b=G.get('strip',(0x80053944,0x800538E8))
        want=[0x8C8E013C,0x8C8F0140,0xACEE0008,0xACEF0018]
        if [W(a+4*i) for i in range(4)]==want and not any(t in targets for t in range(a+4,a+16,4)) and W(b)==lwc2(14,0x140,4):
            for i,n in enumerate([lwc2(14,0x13C,4),swc2(14,8,7),lwc2(14,0x140,4),swc2(14,0x18,7)]): wr.append((a+4*i,n,want[i]))
        else: skipped.append(a)
    return code,sorted(wr),skipped,calls
if __name__=='__main__':
    code,wr,skipped,calls=build()
    print('code words',len(code),'writes',len(wr),'skipped',[hex(s) for s in skipped],'calls',len(calls))
    if len(sys.argv)>3:
        o=open(sys.argv[3],'w')
        o.write('/* Made by gen_geom.py from the game\'s own code: do not edit. */\n')
        o.write('#define %s_PARAM 0x%08Xu\n#define %s_CODE  0x%08Xu\n\n'%(G['macro'],(CODE&~0xFFFF)|8,G['macro'],CODE))
        o.write('static const uint32_t %s[] = {\n'%G['name'])
        for i in range(0,len(code),4): o.write('   '+' '.join('0x%08Xu,'%w for w in code[i:i+4])+'\n')
        o.write('};\n\nstatic const patch_manager_write_t %s[] = {\n'%G['writes'])
        for a,n,old in wr: o.write('   {0x%08Xu, 0x%08Xu, 0x%08Xu},\n'%(a,n,old))
        o.write('};\n')
