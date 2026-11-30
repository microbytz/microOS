
struct VB { int v; };
struct ND : virtual VB { int d; };
struct P { int p; virtual ~P() {} };
struct PD : virtual VB, P { int e; };
ND nd; PD pd;
