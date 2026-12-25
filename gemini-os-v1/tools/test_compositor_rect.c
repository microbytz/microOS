#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../compositor_rect.h"

static int contains(comp_rect_t r, uint32_t x, uint32_t y) {
    return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1;
}
int main(void) {
    comp_rect_t a = {2, 2, 7, 7};
    for (uint32_t x0 = 0; x0 < 10; x0++)
    for (uint32_t y0 = 0; y0 < 10; y0++)
    for (uint32_t x1 = x0 + 1; x1 <= 10; x1++)
    for (uint32_t y1 = y0 + 1; y1 <= 10; y1++) {
        comp_rect_t cover = {x0,y0,x1,y1}, pieces[4];
        int n = comp_subtract(a, cover, pieces);
        assert(n >= 0 && n <= 4);
        for (uint32_t y = 0; y < 10; y++)
        for (uint32_t x = 0; x < 10; x++) {
            int hits = 0;
            for (int i = 0; i < n; i++) hits += contains(pieces[i], x, y);
            assert(hits == (contains(a,x,y) && !contains(cover,x,y)));
        }
    }
    puts("Compositor rectangle tests passed");
    return 0;
}
