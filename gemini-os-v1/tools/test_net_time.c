#include "../net_time.h"
#include <assert.h>
int main(void) {
    assert(!net_elapsed(100, 100, 54));
    assert(!net_elapsed(153, 100, 54));
    assert(net_elapsed(154, 100, 54));
    assert(net_elapsed(155, 100, 54));
    assert(!net_elapsed(10, 0xfffffff0u, 27));
    assert(net_elapsed(11, 0xfffffff0u, 27));
    return 0;
}
