# PYSCRIPT.PY - single-instance cpython boot test: core language, gemini
# gfx module, frozen stdlib (json/re/collections/enum/heapq), /APPDATA write.
print('PYSCRIPT: start', flush=True)

x = sum(i*i for i in range(10))
print('PYSCRIPT: genexp ok', x, flush=True)
try:
    raise ValueError('boom')
except ValueError as e:
    print('PYSCRIPT: exception ok', e, flush=True)
d = {'a': 1, 'b': 2}
print('PYSCRIPT: dict ok', sorted(d.items()), flush=True)
class Dog:
    def speak(self): return 'woof'
print('PYSCRIPT: class ok', Dog().speak(), flush=True)
import math
print('PYSCRIPT: math ok', math.gcd(12, 18), flush=True)
s2 = 'hello gemini'
print('PYSCRIPT: str ok', s2.upper(), flush=True)

try:
    import gemini
    print('PYSCRIPT: gemini module ok', gemini.ticks() >= 0, flush=True)
    w = gemini.win_create(300, 220, 260, 130, 'cpython')
    gemini.fill_rect(w, 0, 0, 200, 100, 0x1A3A5A)
    gemini.draw_string(w, 10, 10, 'cpython gfx', 0xFFFFFF)
    gemini.set_pixel(w, 5, 5, 0xFF0000)
    print('PYSCRIPT: gemini gfx ok', flush=True)
except Exception as e:
    print('PYSCRIPT: gemini FAIL', type(e).__name__, e, flush=True)

import json
import re
from collections import Counter, defaultdict
from enum import Enum


import _imp
for m in ['heapq', 'operator', 'tokenize', 'bisect', 'textwrap', 'copyreg']:
    print('PYSCRIPT: isfrozen', m, _imp.is_frozen(m), flush=True)
    try:
        __import__(m)
        print('PYSCRIPT: import', m, 'OK', flush=True)
    except Exception as e:
        print('PYSCRIPT: import', m, 'FAIL', type(e).__name__, e, flush=True)
import heapq
print('PYSCRIPT: nlargest', heapq.nlargest(2, [5,1,9,3]), flush=True)


data = {'gemini': [1, 2, 3], 'nested': {'ok': True}}
s = json.dumps(data, sort_keys=True)
back = json.loads(s)
print('PYSCRIPT: json ok', back['nested']['ok'], len(s) > 20, flush=True)

m = re.match(r'(\w+)@(\w+)', 'user@host')
print('PYSCRIPT: re ok', m.group(1), m.group(2), flush=True)

c = Counter('mississippi')
print('PYSCRIPT: collections ok', c['s'], c.most_common(1)[0][0], flush=True)

class Color(Enum):
    RED = 1
    GREEN = 2
print('PYSCRIPT: enum ok', Color.RED.value, Color(2).name, flush=True)

words = re.findall(r'[a-z]+', 'the quick brown fox')
print('PYSCRIPT: re words', len(words), words[1], flush=True)

# write path: /APPDATA only
f = open('/APPDATA/pyout.txt', 'w')
f.write('cpython write test\n')
f.close()
f = open('/APPDATA/pyout.txt', 'r')
line = f.read().strip()
f.close()
print('PYSCRIPT: file io ok', line == 'cpython write test', flush=True)

print('PYSCRIPT: done', flush=True)
