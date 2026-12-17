// DARTTEST.DART - Dart smoke test for Gemini OS (compiled by dart2js,
// runs under QJS.ELF). Exercises core language features end to end.

int fib(int n) => n < 2 ? n : fib(n - 1) + fib(n - 2);

class Point {
  final int x;
  final int y;
  Point(this.x, this.y);
  int sum() => x + y;
}

void main() {
  print('DART:hello');
  print('DART:arith:' + (6 * 7).toString() + ':' + fib(10).toString());
  final mapped = [1, 2, 3, 4].map((x) => x * x).join('_');
  print('DART:map:' + mapped);
  print('DART:str:' + 'hello world'.toUpperCase().split('').reversed.join());
  final p = Point(19, 23);
  print('DART:class:' + p.sum().toString());
  String caught;
  try {
    throw StateError('boom');
  } catch (e) {
    caught = e.toString();
  }
  print('DART:exc:' + caught.substring(0, 14));
  print('DART:DONE');
}
