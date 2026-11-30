#include <cstdio>
#include <typeinfo>
#include <cxxabi.h>
using namespace __cxxabiv1;
struct A { int a; virtual ~A() {} };
struct B { int b; virtual ~B() {} };
struct C : A, B { int c; };
struct V { int v; virtual ~V() {} };
struct D : virtual V { int d; virtual ~D() {} };
struct E : A, virtual V { int e; };
int main() {
    C cc; D dd; E ee;
    printf("sizeof C=%d D=%d E=%d\n", (int)sizeof(C), (int)sizeof(D), (int)sizeof(E));
    printf("C: A@%d B@%d\n", (int)((char*)(A*)&cc-(char*)&cc), (int)((char*)(B*)&cc-(char*)&cc));
    printf("D: V@%d\n", (int)((char*)(V*)&dd-(char*)&dd));
    printf("E: A@%d V@%d\n", (int)((char*)(A*)&ee-(char*)&ee), (int)((char*)(V*)&ee-(char*)&ee));
    void** vt = *(void***)&ee;
    for (int i = -6; i < 3; i++) printf("E.vt[%d]=%p\n", i, vt[i]);
    void** vd = *(void***)&dd;
    for (int i = -6; i < 3; i++) printf("D.vt[%d]=%p\n", i, vd[i]);
    const __vmi_class_type_info* ti = dynamic_cast<const __vmi_class_type_info*>(&typeid(ee));
    printf("E bases=%d\n", (int)ti->__base_count);
    for (unsigned i = 0; i < ti->__base_count; i++) {
        printf("  base %d: ti=%p off_flags=%d\n", i, ti->__base_info[i].__base_type, (int)ti->__base_info[i].__offset_flags);
    }
    return 0;
}
