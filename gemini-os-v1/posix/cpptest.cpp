// C++ runtime test: virtual dispatch, new/delete, static constructor.
#include "stdio.h"
#include "stdlib.h"

class Shape {
public:
    virtual ~Shape() {}
    virtual int area() = 0;
};
class Square : public Shape {
    int s;
public:
    Square(int x) : s(x) {}
    int area() { return s * s; }
};
class Circle : public Shape {
    int r;
public:
    Circle(int x) : r(x) {}
    int area() { return 3 * r * r; }   // integer pi-ish
};

// Global with a constructor — exercises .init_array before main.
class GlobalInit {
public:
    int v;
    GlobalInit() { v = 7; }
};
static GlobalInit g_init;

extern "C" int main(void) {
    Shape* shapes[2];
    shapes[0] = new Square(9);
    shapes[1] = new Circle(4);
    int total = shapes[0]->area() + shapes[1]->area();
    printf("cpp: area=%d g_init.v=%d\n", total, g_init.v);
    for (int i = 0; i < 2; i++) delete shapes[i];
    int* arr = new int[4];
    arr[3] = 99;
    int arrv = arr[3];
    printf("new[] ok=%d\n", arrv);
    delete[] arr;
    printf("DONE\n");
    return (total == 129 && g_init.v == 7 && arrv == 99) ? 0 : 1;
}
