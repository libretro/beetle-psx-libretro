"""Relocate a MIPS R3000 routine of an executable image to a new base,
with instructions inserted or replaced, fixing branches and jumps.
Words are little-endian 32-bit. Raw words only: no assembler round trip."""
import struct

def sx16(v): return v-0x10000 if v&0x8000 else v

def is_branch(w):
    op=w>>26
    if op in (4,5,6,7): return True
    if op==1 and ((w>>16)&0x1f) in (0,1,0x10,0x11): return True
    return False

def btarget(w,pc): return (pc+4+(sx16(w&0xffff)<<2))&0xffffffff
def is_jump(w): return (w>>26) in (2,3)
def jtarget(w,pc): return ((pc+4)&0xf0000000)|((w&0x03ffffff)<<2)
def is_jr_nonra(w): return (w>>26)==0 and (w&0x3f)==8 and ((w>>21)&0x1f)!=31

class Reloc:
    def __init__(self, mem, s, e):
        self.mem=mem; self.s=s; self.e=e
        self.before={}; self.after={}; self.replace={}
        self.raw=set()   # replaced words taken as they are (a 'rep' block's)
        self.tables=[]   # (address, entries) of jump tables into the routine
    def jump_table(self,addr,n): self.tables.append((addr,n))
    def word(self,a): return self.mem[a]
    def insert_before(self,a,words): self.before.setdefault(a,[]).extend(words)
    def insert_after(self,a,words): self.after.setdefault(a,[]).extend(words)
    def replace_word(self,a,word,raw=False):
        self.replace[a]=word
        if raw: self.raw.add(a)
    def build(self, base):
        items=[]  # (orig_addr or None, word, kind)
        label={}  # orig addr -> index where a branch to it lands
        for a in range(self.s,self.e,4):
            label[a]=len(items)
            for w in self.before.get(a,[]): items.append((None,w))
            w=self.replace.get(a,self.mem[a])
            items.append((a,w))
            for w2 in self.after.get(a,[]):
                # never between a control transfer and its delay slot
                prev=self.mem[a-4] if a-4 in self.mem else 0
                if is_branch(self.mem[a]) or is_jump(self.mem[a]) or (self.mem[a]>>26==0 and (self.mem[a]&0x3e)==8):
                    raise ValueError('insert after a control transfer at %08x'%a)
                items.append((None,w2))
        stubs=[]  # external branch targets
        out=[0]*len(items)
        def naddr(i): return base+4*i
        for i,(a,w) in enumerate(items):
            pc=naddr(i)
            if a in self.raw:
                out[i]=w; continue
            if a is not None and is_branch(w):
                t=btarget(w,a)
                if self.s<=t<self.e: nt=naddr(label[t])
                else:
                    stubs.append((i,t)); out[i]=w; continue
                off=(nt-(pc+4))>>2
                assert -32768<=off<32768
                w=(w&0xffff0000)|(off&0xffff)
            elif a is not None and is_jump(w):
                t=jtarget(w,a)
                if self.s<=t<self.e: t=naddr(label[t])
                w=(w&0xfc000000)|((t>>2)&0x03ffffff)
            elif a is not None and is_jr_nonra(w) and not self.tables:
                raise ValueError('jump table jr at %08x'%a)
            out[i]=w
        # stubs after the body: j target; nop
        for i,t in stubs:
            k=len(out); out.append(0x08000000|((t>>2)&0x03ffffff)); out.append(0)
            pc=naddr(i); off=(naddr(k)-(pc+4))>>2
            out[i]=(out[i]&0xffff0000)|(off&0xffff)
        m={a:naddr(i) for a,i in label.items()}
        self.table_writes=[]
        for ta,n in self.tables:
            for k in range(n):
                old=self.mem[ta+4*k]; self.table_writes.append((ta+4*k,m[old],old))
        return out, m

def load_exe(path):
    d=open(path,'rb').read()
    t=struct.unpack('<I',d[24:28])[0]; n=struct.unpack('<I',d[28:32])[0]
    mem={}
    for k in range(0,n,4): mem[t+k]=struct.unpack_from('<I',d,2048+k)[0]
    return mem

def callers(mem, target):
    return [a for a,w in mem.items() if (w>>26)==3 and jtarget(w,a)==target]
