
struct B { int b; virtual ~B() {} };
struct D : B { int d; };
extern void sink(int);
void f() {
    try { throw new D(); }
    catch (B* p) { sink(p->b); }
    catch (void* v) { sink((int)v); }
}
