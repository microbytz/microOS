
struct A { int a; virtual ~A() {} };
struct B { int b; virtual ~B() {} };
struct C : A, B { int c; };
struct V { int v; virtual ~V() {} };
struct D : virtual V { int d; virtual ~D() {} };
struct E : A, virtual V { int e; };
C cc; D dd; E ee;
