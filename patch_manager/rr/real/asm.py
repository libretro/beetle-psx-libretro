import subprocess,tempfile,os,struct
def asm(lines):
    """Assemble MIPS I lines (no branches out) into words."""
    src='\t.set noreorder\n\t.set noat\n\t.text\n'+'\n'.join('\t'+l for l in lines)+'\n'
    d=tempfile.mkdtemp()
    s=os.path.join(d,'a.s'); o=os.path.join(d,'a.o'); b=os.path.join(d,'a.bin')
    open(s,'w').write(src)
    subprocess.check_call(['mipsel-linux-gnu-as','-march=r3000','-mabi=32','-EL','-mno-shared','-o',o,s])
    subprocess.check_call(['mipsel-linux-gnu-objcopy','-O','binary','-j','.text',o,b])
    data=open(b,'rb').read()
    return list(struct.unpack('<%dI'%(len(data)//4),data))[:len(lines)]
