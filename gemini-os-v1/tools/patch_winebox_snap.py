import re,sys
src_path='apps_snapshot.c'
src=open(src_path,encoding='utf8').read()
d=open('posix/WINEBOX.ELF','rb').read()
lines=[]
for i in range(0,len(d),16):
    lines.append('    '+','.join(f'0x{b:02X}' for b in d[i:i+16])+',')
newbody='\n'.join(lines)
pat=re.compile(r'(app_file_144\[\]\s*=\s*\{)\n.*?\n\};',re.S)
m=pat.search(src)
if not m: sys.exit('array not found')
src=src[:m.start()]+m.group(1)+'\n'+newbody+'\n};'+src[m.end():]
open(src_path,'w',encoding='utf8').write(src)
print('patched app_file_144',len(d),'bytes')
