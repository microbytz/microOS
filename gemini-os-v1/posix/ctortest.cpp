#include <gemini/gemini.h>
static volatile int value;
struct Startup { Startup() { value = 42; } };
static Startup startup;
int main() {
    if (value == 42) {
        gk_write(1, "CTORTEST:passed\n", 16);
        return 0;
    }
    gk_write(1, "CTORTEST:failed\n", 16);
    return 1;
}
