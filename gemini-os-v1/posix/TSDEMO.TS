// On-device TypeScript demo: compiled inside Gemini OS by TSSTRIP.JS
// (type-stripping transpiler running on QuickJS) then eval'd directly.
interface Vec { x: number; y: number; }

enum Side { Left, Right }

class Acc {
    private total: number = 0;
    constructor(private step: number) {}
    add(v: number): this { this.total += v; return this; }
    sum(): number { return this.total + this.step; }
}

function combine(a: number, b: number): number {
    return a * 10 + b;
}

const adder = (x: number): number => x + 1;
const pt: Vec = { x: 3, y: 4 };
const acc = new Acc(100);
acc.add(1).add(2).add(3);

print('tsdemo: vec ' + combine(pt.x, pt.y));
print('tsdemo: arrow ' + adder(41));
print('tsdemo: class ' + acc.sum());
print('tsdemo: enum ' + Side.Right + ' ' + Side[1]);
print('tsdemo: done');
