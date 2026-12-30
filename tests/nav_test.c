/* The navigation grids after a reset are the map's own again, whatever was blocked in between. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nav.h"

int main(void) {
    enum { W = 97, H = 61, N = W * H };
    static uint8_t blocked[N], base[N], proj[N], proj_base[N];
    sf_nav nav = { .w = W, .h = H, .x0 = -20, .y0 = 5, .mag_x = 160, .mag_y = 160,
                   .blocked = blocked, .base_blocked = base, .proj_blocked = proj, .proj_base_blocked = proj_base };
    int bad = 0, marked = 0;
    srand(1);
    for (int i = 0; i < N; i++) { base[i] = rand() % 5 == 0; proj_base[i] = base[i] && rand() % 2; }
    memcpy(blocked, base, N);
    memcpy(proj, proj_base, N);
    for (int round = 0; round < 2000; round++) {
        for (int k = rand() % 90; k > 0; k--) { /* some reach over the edges */
            int32_t x = rand() % ((W + 10) * 160) - 25 * 160, y = rand() % ((H + 10) * 160);
            sf_nav_block_rect_shots(&nav, x, y, x + rand() % 900, y + rand() % 900, rand() % 2);
        }
        marked += memcmp(blocked, base, N) != 0;
        sf_nav_reset_dynamic(&nav);
        bad += nav.ndyn != 0 || memcmp(blocked, base, N) || memcmp(proj, proj_base, N);
    }
    free(nav.dyn);
    printf("nav_test: %d rounds left something behind, %d had marked something\n", bad, marked);
    return bad || !marked;
}
