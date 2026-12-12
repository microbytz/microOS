import io
doc = open('_tsdoc.txt', encoding='utf-8').read()
s = io.open('AGENTS.md', encoding='latin-1').read()
anchor = 'by build_java.py.\n'
idx = s.find(anchor)
assert idx > 0
pos = idx + len(anchor)
s = s[:pos] + '\n' + doc + s[pos:]
io.open('AGENTS.md','w',encoding='latin-1',newline='').write(s)
print('AGENTS.md documented')
