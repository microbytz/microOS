// 2048 — sliding-tile puzzle for the Gemini console.
// Play: w/a/s/d + Enter to move, q + Enter to quit.
#include "stdio.h"
#include "stdlib.h"
#include "time.h"
#include "unistd.h"

static int g[4][4];
static long score;
static unsigned long rs;

static int xr(void) {   // xorshift32 — libc has no rand()
    rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5;
    return (int)(rs & 0x7FFFFFFF);
}

static int empty_cells(int cells[][2]) {
    int n = 0;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            if (!g[y][x]) { cells[n][0] = x; cells[n][1] = y; n++; }
    return n;
}

static void spawn_tile(void) {
    int cells[16][2];
    int n = empty_cells(cells);
    if (!n) return;
    int pick = xr() % n;
    g[cells[pick][1]][cells[pick][0]] = (xr() % 10) ? 2 : 4;
}

static void draw(void) {
    printf("\n  score: %ld\n  +------+------+------+------+\n", score);
    for (int y = 0; y < 4; y++) {
        printf("  |");
        for (int x = 0; x < 4; x++)
            g[y][x] ? printf(" %4d |", g[y][x]) : printf("      |");
        printf("\n  +------+------+------+------+\n");
    }
}

// Slide+merge one line of 4 toward index 0. Returns 1 if it changed.
static int squash(int v[4]) {
    int w[4] = {0, 0, 0, 0}, wi = 0, moved = 0;
    for (int i = 0; i < 4; i++) if (v[i]) w[wi++] = v[i];
    for (int i = 0; i < 3; i++)
        if (w[i] && w[i] == w[i + 1]) {
            w[i] *= 2; score += w[i];
            for (int j = i + 1; j < 3; j++) w[j] = w[j + 1];
            w[3] = 0;
        }
    for (int i = 0; i < 4; i++) if (v[i] != w[i]) moved = 1;
    if (moved) for (int i = 0; i < 4; i++) v[i] = w[i];
    return moved;
}

// dir: 0=left(a) 1=right(d) 2=up(w) 3=down(s)
static int move(int dir) {
    int moved = 0;
    for (int i = 0; i < 4; i++) {
        int v[4];
        for (int j = 0; j < 4; j++) {
            switch (dir) {
            case 0: v[j] = g[i][j]; break;
            case 1: v[j] = g[i][3 - j]; break;
            case 2: v[j] = g[j][i]; break;
            default: v[j] = g[3 - j][i]; break;
            }
        }
        if (squash(v)) moved = 1;
        for (int j = 0; j < 4; j++) {
            switch (dir) {
            case 0: g[i][j] = v[j]; break;
            case 1: g[i][3 - j] = v[j]; break;
            case 2: g[j][i] = v[j]; break;
            default: g[3 - j][i] = v[j]; break;
            }
        }
    }
    return moved;
}

static int alive(void) {
    int cells[16][2];
    if (empty_cells(cells)) return 1;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            if (x + 1 < 4 && g[y][x] == g[y][x + 1]) return 1;
            if (y + 1 < 4 && g[y][x] == g[y + 1][x]) return 1;
        }
    return 0;
}

int main(void) {
    char line[16];
    rs = (unsigned long)time(0) ^ ((unsigned long)getpid() << 16) ^ 0x9E3779B9u;
    spawn_tile(); spawn_tile();
    printf("2048 — w/a/s/d + Enter to move, q to quit\n");
    for (;;) {
        draw();
        if (!alive()) { printf("  game over — final score %ld\n", score); return 0; }
        printf("  move: ");
        if (!fgets(line, sizeof(line), stdin)) return 0;
        int dir = line[0] == 'a' ? 0 : line[0] == 'd' ? 1 :
                  line[0] == 'w' ? 2 : line[0] == 's' ? 3 : -1;
        if (line[0] == 'q') { printf("  bye — score %ld\n", score); return 0; }
        if (dir >= 0 && move(dir)) spawn_tile();
    }
}
