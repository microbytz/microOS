extern void g(void*);
struct S { int x; ~S(); };
S::~S() { g(this); }
void f() { throw S(); }
