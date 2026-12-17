// fortgfx.c -- C driver for the Fortran kernels in fortgfx.f90.
// Window + gemkit syscalls live here; pixel colors come from Fortran.
#include "stdio.h"
#include "../gemkit.h"

extern int ft_color_(int* r, int* g, int* b);
extern int ft_mix_(int* c1, int* c2, int* t);
extern int ft_shade_(int* x, int* y);

int main(void) {
    int x, y, t, c, r, g, b;
    static char title[] = "Fortran Gfx";
    gk_win_t win;

    printf("fortgfx: starting\n");
    win = gk_win_create(40, 40, 320, 200, title);
    if (!win) { printf("fortgfx: no window\n"); return 1; }
    printf("fortgfx: window created\n");

    r = 40; g = 80; b = 200;
    c = ft_color_(&r, &g, &b);
    gk_fill_rect(win, 0, 0, 320, 200, c);
    printf("fortgfx: background\n");

    /* horizontal gradient across the top via ft_mix (Fortran blend) */
    { int c1 = ft_color_(&r, &g, &b);
      int rr = 220, gg = 60, bb = 40;
      int c2 = ft_color_(&rr, &gg, &bb);
      for (x = 0; x < 320; x += 8) {
          t = x * 256 / 320;
          gk_fill_rect(win, x, 0, 8, 24, ft_mix_(&c1, &c2, &t));
      }
      printf("fortgfx: gradient drawn\n"); }

    /* deterministic Fortran-computed pixel field */
    for (y = 30; y < 180; y += 3)
        for (x = 10; x < 300; x += 3) {
            int s = ft_shade_(&x, &y);
            gk_set_pixel(win, x, y, ft_color_(&s, &s, &s));
        }
    printf("fortgfx: pixels drawn\n");

    gk_draw_string(win, 12, 160, "HELLO FROM FORTRAN", ft_color_(&r, &g, &b));
    printf("fortgfx: text drawn\n");

    gk_beep(880);
    gk_sleep_ms(120);
    gk_beep(0);
    printf("fortgfx: beep done\n");

    { gk_event_t ev;
      int i;
      for (i = 0; i < 40; i++) {
          if (gk_poll_event(win, &ev) == 1 && ev.type == GK_EVT_KEY) {
              printf("fortgfx: key event\n");
              break;
          }
          gk_sleep_ms(50);
      }
    }
    printf("fortgfx: done\n");
    return 0;
}
