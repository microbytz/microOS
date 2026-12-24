proc fib(n: int): int =
  if n < 2: n else: fib(n-1) + fib(n-2)

proc gcd(a, b: int): int =
  if b == 0: a else: gcd(b, a mod b)

var s = "hello"
echo "NIM:hello"
echo "NIM:arith:", 6 * 7, " ", 100 div 7
for i in 0..4:
  stdout.write $i, " "
stdout.write "\n"
echo "NIM:fib20=", fib(20)
echo "NIM:gcd(1071,462)=", gcd(1071, 462)
echo "NIM:str:", s, " len=", s.len
var values = newSeq[int](4)
for i in 0..<values.len:
  values[i] = i * i
echo "NIM:seq=", values[3]
try:
  raise newException(ValueError, "expected")
except ValueError as e:
  echo "NIM:exception=", e.msg
try:
  writeFile("/APPDATA/NIMTEST.TXT", "nim file works")
  echo "NIM:file=", readFile("/APPDATA/NIMTEST.TXT")
except IOError as e:
  echo "NIM:file-error=", e.msg
echo "NIM:done"
