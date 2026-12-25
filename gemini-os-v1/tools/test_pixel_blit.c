#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../pixel_blit.h"

int main(void) {
    uint32_t pixels[1024];
    uint8_t actual[4104], expected[4104];
    for (unsigned i = 0; i < 1024; i++) pixels[i] = i * 2654435761u;
    for (unsigned offset = 0; offset < 8; offset++) {
        for (unsigned n = 0; n <= 1024; n++) {
            memset(actual, 0xA5, sizeof(actual));
            memset(expected, 0xA5, sizeof(expected));
            pixel_copy_32_to_24(actual + offset, pixels, n);
            for (unsigned i = 0; i < n; i++)
                for (unsigned b = 0; b < 3; b++) expected[offset + i * 3 + b] = pixels[i] >> (8 * b);
            assert(memcmp(actual, expected, sizeof(actual)) == 0);
            pixel_copy_bytes(actual + offset, pixels, n * 4);
            assert(memcmp(actual + offset, pixels, n * 4) == 0);
        }
    }
    clock_t begin = clock();
    for (unsigned i = 0; i < 100000; i++) pixel_copy_32_to_24(actual, pixels, 1024);
    double fast = (double)(clock() - begin) / CLOCKS_PER_SEC;
    begin = clock();
    for (unsigned i = 0; i < 100000; i++)
        for (unsigned p = 0; p < 1024; p++)
            for (unsigned b = 0; b < 3; b++) actual[p * 3 + b] = pixels[p] >> (8 * b);
    double baseline = (double)(clock() - begin) / CLOCKS_PER_SEC;
    printf("Pixel copy tests passed; packed %.3fs, byte loop %.3fs (host, unoptimized build)\n", fast, baseline);
    return 0;
}
