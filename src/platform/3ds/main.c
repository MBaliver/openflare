/* sf3ds: the first step of the 3DS front-end, a map viewer.
 *
 * The game folder goes on the SD card at sdmc:/3ds/openflare/ShadowFlare (the
 * one holding Map/). The top screen shows the map, drawn by the GPU; the bottom
 * screen says what it costs.
 * Circle pad / D-pad: pan (hold B to go faster). L / R: previous / next map.
 * Y: objects on/off. A: how much of the map the screen shows. X: the CPU's
 * speed (New models). START: quit.
 *
 * sdmc:/3ds/openflare/auto.txt, for tests: lines "MAP VIEW_W CAM_X CAM_Y"; each picture
 * goes to auto-N.bgr (240 x 400 x 3, as the framebuffer holds it), the costs to auto.log. */
#include <3ds.h>
#include <citro3d.h>
#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "blit.h"
#include "gpu.h"
#include "map.h"

#define ROOT "sdmc:/3ds/openflare"
#define GAMEDIR ROOT "/ShadowFlare"
enum { TOP_W = 400, TOP_H = 240, MAX_MAPS = 256 };

static char *names[MAX_MAPS];
static int nnames;

static int by_name(const void *a, const void *b) {
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

/* Every Map/<name>.Map, sorted. */
static void list_maps(void) {
    DIR *d = opendir(GAMEDIR "/Map");
    struct dirent *e;
    while (d && (e = readdir(d)) && nnames < MAX_MAPS) {
        size_t n = strlen(e->d_name);
        if (n > 4 && !strcasecmp(e->d_name + n - 4, ".map")) {
            names[nnames] = malloc(n - 3);
            if (!names[nnames]) break;
            memcpy(names[nnames], e->d_name, n - 4);
            names[nnames++][n - 4] = 0;
        }
    }
    if (d) closedir(d);
    qsort(names, (size_t)nnames, sizeof *names, by_name);
}

static const int VIEW_W[] = { 400, 512, 640 }; /* of the game's pixels across the screen */

typedef struct { double cpu, busy, gpu; } cost; /* ms: the core's drawing, all of the picture's CPU, the GPU */

static double ms_since(u64 t) { return (double)(svcGetSystemTick() - t) / CPU_TICKS_PER_MSEC; }

static int open_map(sf_map *m, const char *name) {
    gpu_forget();
    if (sf_map_load(m, GAMEDIR, name) || !m->has_gnd) return 0;
    return 1;
}

static cost draw(const sf_map *m, int view_w, int cam_x, int cam_y, int objs) {
    cost c;
    int view_h = view_w * TOP_H / TOP_W;
    static uint32_t none[640 * 480]; /* never painted: it only says where things go */
    sf_surface s = { none, view_w, view_h, 640 };
    sf_blit_screen(none, 640, 480);
    sf_upd_trim();
    u64 t = svcGetSystemTick();
    if (m) {
        sf_draw_ground(&s, m, cam_x, cam_y);
        if (objs) sf_draw_objects(&s, m, cam_x, cam_y);
    }
    c.cpu = ms_since(t);
    gpu_present(0, 0, view_w, view_h, 1);
    c.busy = C3D_GetProcessingTime();
    c.gpu = C3D_GetDrawingTime();
    return c;
}

static double heap_mb(void) { return (double)mallinfo().uordblks / 1048576.0; }

static int autotest(void) {
    FILE *in = fopen(ROOT "/auto.txt", "r");
    if (!in) return 0;
    FILE *log = fopen(ROOT "/auto.log", "w");
    char name[64], last[64] = "", path[96];
    int w, x, y, n = 0, loaded = 0;
    sf_map m;
    memset(&m, 0, sizeof m);
    while (log && aptMainLoop() && fscanf(in, "%63s %d %d %d", name, &w, &x, &y) == 4) {
        u64 t = svcGetSystemTick();
        double load = 0;
        if (strcmp(name, last)) {
            if (loaded) sf_map_free(&m);
            memset(&m, 0, sizeof m);
            loaded = open_map(&m, name);
            snprintf(last, sizeof last, "%s", name);
            load = ms_since(t);
        }
        if (!loaded) { fprintf(log, "%s cannot be read\n", name); continue; }
        cost first = draw(&m, w, x, y, 1), c = first;
        gpu_stats f, g;
        gpu_get_stats(&f);
        for (int i = 0; i < 4; i++) c = draw(&m, w, x, y, 1);
        gpu_get_stats(&g);
        C3D_FrameSync();
        gspWaitForVBlank();
        gspWaitForVBlank();
        sf_upd_stats st;
        sf_upd_stream_stats(&st);
        fprintf(log, "%d %s %d: load %.0f ms, first %.1f ms (%d uploads), then cpu %.2f gpu %.2f, %d quads %d batches %d dropped, "
                "%d pages %d evicted, heap %.1f MB, pixels %.1f MB, linear free %.1f MB, %ld errors\n", n, name, w, load, first.cpu, f.uploads,
                c.cpu, c.gpu, g.quads, g.batches, g.dropped, g.pages, g.evictions, heap_mb(), (double)st.bytes / 1048576.0,
                (double)linearSpaceFree() / 1048576.0, st.errors);
        fflush(log);
        snprintf(path, sizeof path, ROOT "/auto-%d.bgr", n++);
        /* the buffer on show: the one not handed out for writing */
        gfxSwapBuffers();
        u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
        GSPGPU_InvalidateDataCache(fb, TOP_W * TOP_H * 3);
        /* by way of memory of our own: written straight from the video memory a byte goes missing every 4096 */
        u8 *copy = malloc(TOP_W * TOP_H * 3);
        FILE *out = copy ? fopen(path, "wb") : NULL;
        if (out) {
            memcpy(copy, fb, TOP_W * TOP_H * 3);
            fwrite(copy, 1, TOP_W * TOP_H * 3, out);
            fclose(out);
        }
        free(copy);
        gfxSwapBuffers();
    }
    if (loaded) sf_map_free(&m);
    if (log) { fprintf(log, "done\n"); fclose(log); }
    fclose(in);
    return 1;
}

int main(void) {
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    int fast = is_new;
    osSetSpeedupEnable(fast);
    gfxInitDefault();
    consoleInit(GFX_BOTTOM, NULL);
    /* the first model's application memory is 64 MB in all; a New one keeps more of what it has read */
    sf_upd_stream(is_new ? 16 * 1024 * 1024 : 4 * 1024 * 1024);
    if (gpu_init(is_new ? 8 : 4, 0)) {
        printf("The GPU could not be set up.\n\nSTART: quit\n");
        while (aptMainLoop() && !(hidScanInput(), hidKeysDown() & KEY_START)) gspWaitForVBlank();
        gfxExit();
        return 1;
    }
    if (autotest()) goto out;

    list_maps();
    sf_map m;
    memset(&m, 0, sizeof m);
    int cur = 0, loaded = 0, objs = 1, view = 2, cam_x = 0, cam_y = 0, fresh = 1, frame = 0;
    double load = 0, worst = 0;
    if (!nnames) printf("No maps in " GAMEDIR "/Map\nCopy the game folder there.\n\nSTART: quit\n");

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        if (down & KEY_START) break;
        if (nnames && (down & (KEY_L | KEY_R))) {
            cur = (cur + (down & KEY_R ? 1 : nnames - 1)) % nnames;
            fresh = 1;
        }
        if (nnames && fresh) {
            u64 t = svcGetSystemTick();
            C3D_FrameSync();
            if (loaded) sf_map_free(&m);
            memset(&m, 0, sizeof m);
            loaded = open_map(&m, names[cur]);
            load = ms_since(t);
            if (loaded) {
                cam_x = (m.gnd.w * m.gnd.chip_w - VIEW_W[view]) / 2;
                cam_y = (m.gnd.h * m.gnd.chip_h - VIEW_W[view] * TOP_H / TOP_W) / 2;
            }
            fresh = 0;
            worst = 0;
            frame = 0;
        }
        if (down & KEY_Y) objs ^= 1;
        if (down & KEY_A) { view = (view + 1) % 3; worst = 0; }
        if ((down & KEY_X) && is_new) { fast ^= 1; osSetSpeedupEnable(fast); worst = 0; }
        circlePosition cp;
        hidCircleRead(&cp);
        int sp = held & KEY_B ? 4 : 1;
        cam_x += sp * (cp.dx / 16 + (held & KEY_DRIGHT ? 6 : 0) - (held & KEY_DLEFT ? 6 : 0));
        cam_y += sp * (-cp.dy / 16 + (held & KEY_DDOWN ? 6 : 0) - (held & KEY_DUP ? 6 : 0));

        cost c = draw(loaded ? &m : NULL, VIEW_W[view], cam_x, cam_y, objs);
        if (c.cpu > worst && frame > 0) worst = c.cpu; /* the first picture reads everything it shows */
        if (nnames && frame++ % 15 == 0) {
            gpu_stats g;
            sf_upd_stats st;
            gpu_get_stats(&g);
            sf_upd_stream_stats(&st);
            printf("\x1b[1;1HOpenFlare map viewer\x1b[K\n\n%d/%d %s%s\x1b[K\n", cur + 1, nnames, names[cur], loaded ? "" : " (cannot load)");
            printf("load %.0f ms\x1b[K\n\nCPU %s\x1b[K\n", load, fast ? "804 MHz" : "268 MHz");
            printf("draw %.1f ms (worst %.1f)\x1b[K\nGPU  %.1f ms\x1b[K\n", c.cpu, worst, c.gpu);
            printf("%d quads %d batches %d new\x1b[K\n%d dropped\x1b[K\n\n", g.quads, g.batches, g.uploads, g.dropped);
            printf("heap %.1f MB pixels %.1f MB\x1b[K\n%d pages %d emptied\x1b[K\n%ld reads %ld errors\x1b[K\n\n", heap_mb(),
                   (double)st.bytes / 1048576.0, g.pages, g.evictions, st.reads, st.errors);
            printf("Pad: pan (B: faster)  L/R: map\nA: view %d x %d\x1b[K\nY: objects   %s\nSTART: quit\n",
                   VIEW_W[view], VIEW_W[view] * TOP_H / TOP_W, is_new ? "X: CPU speed" : "");
        }
    }
    C3D_FrameSync();
    if (loaded) sf_map_free(&m);
    for (int i = 0; i < nnames; i++) free(names[i]);
out:
    gpu_exit();
    gfxExit();
    return 0;
}
