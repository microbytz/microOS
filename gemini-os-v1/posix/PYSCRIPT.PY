# PYSCRIPT.PY - cpython script-mode boot test: exercises the frozen stdlib
# expansion (json/re/collections/enum) plus the /APPDATA write path.
import json
import re
from collections import Counter, defaultdict
from enum import Enum

print('PYSCRIPT: start', flush=True)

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
