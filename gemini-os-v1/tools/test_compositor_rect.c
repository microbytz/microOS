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

    comp_damage_rect_t regions[4];
    uint8_t full = 0;
    uint32_t count = 0;
    count = comp_damage_add(regions, count, 4, 100, 100, 0, 0, 10, 10, &full);
    count = comp_damage_add(regions, count, 4, 100, 100, 20, 0, 10, 10, &full);
    count = comp_damage_add(regions, count, 4, 100, 100, 8, 0, 15, 10, &full);
    assert(count == 1 && !full);
    assert(regions[0].x == 0 && regions[0].y == 0);
    assert(regions[0].w == 30 && regions[0].h == 10);
    uint32_t merged_area = regions[0].w * regions[0].h;
    uint32_t one_pass_area = 23u * 10u + 10u * 10u;
    assert(merged_area == 300 && one_pass_area == 330);
    printf("Damage bridge coalescing: %u -> %u composed pixels\n",
           one_pass_area, merged_area);

    count = comp_damage_add(regions, count, 4, 100, 100, 90, 90, 20, 20, &full);
    assert(count == 2 && regions[1].x == 90 && regions[1].y == 90);
    assert(regions[1].w == 10 && regions[1].h == 10);

    count = 0;
    full = 0;
    count = comp_damage_add(regions, count, 4, 100, 100, 0, 0, 20, 2, &full);
    count = comp_damage_add(regions, count, 4, 100, 100, 18, 1, 2, 20, &full);
    assert(count == 2 && !full);

    comp_damage_rect_t small[2];
    count = 0;
    full = 0;
    count = comp_damage_add(small, count, 2, 100, 100, 0, 0, 10, 10, &full);
    count = comp_damage_add(small, count, 2, 100, 100, 20, 0, 10, 10, &full);
    count = comp_damage_add(small, count, 2, 100, 100, 40, 0, 10, 10, &full);
    assert(count == 2 && full);

    puts("Compositor rectangle tests passed");
    return 0;
}
