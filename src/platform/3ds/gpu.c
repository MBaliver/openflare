#include "gpu.h"

#include <3ds.h>
#include <citro3d.h>
#include <stdlib.h>
#include <string.h>

#include "blit.h"
#include "gpu_shbin.h"

enum {
    SCR_W = 640, SCR_H = 480, /* the game's screen */
    PAGE = 1024,         /* a page's side; RGBA5551, 2 MB */
    MAX_PAGES = 16,
    MAX_QUADS = 8192,
    SLOTS = 8192,        /* of the hash table, a power of two */
    PROBES = 16,
    MAX_SHELVES = 128,
    MAX_BATCHES = 1024,
    WHITE = 8,           /* a white square in every page's corner: one colour is drawn from there */
    SHADES = 2,
    KEY_MASK = 1 << 30, KEY_IMAGE = 1 << 29, /* a sheet as white on nothing; a picture without a pattern file */
};

typedef struct { int16_t x, y; int16_t u, v; uint8_t col[4]; } vertex;

typedef struct { int y, h, x; } shelf;

typedef struct {
    C3D_Tex tex;
    int made;
    uint32_t gen;        /* a piece is good while its page's generation is the one it was put in */
    uint32_t used;       /* the picture that used it last */
    int drawn;           /* what that picture drew from it */
    shelf shelves[MAX_SHELVES];
    int nshelves, bottom;
    int dirty0, dirty1;  /* rows of tiles written since the last flush */
} page;

typedef struct {
    const sf_part *part; /* NULL = free */
    uint32_t variant;    /* palette, offset, key and grey */
    uint32_t gen;
    uint16_t page, x, y;
} piece;

static page g_page[MAX_PAGES];
static int g_max_pages, g_npages, g_full;
static piece g_piece[SLOTS];
static uint32_t g_gen = 1, g_picture = 1;

static C3D_RenderTarget *g_top;
static DVLB_s *g_dvlb;
static shaderProgram_s g_prog;
static int g_uproj;
static C3D_AttrInfo g_attr;
static vertex *g_vbuf[2];
static int g_vcur, g_nverts;

enum { BLEND_OVER, BLEND_ADD, BLEND_SHADE };
typedef struct { C3D_Tex *tex; int blend, layer; uint32_t plus; int start, count; } batch;
static batch g_batch[MAX_BATCHES];
static u64 g_opened; /* when the picture's first quad came */
static int g_nbatch, g_layer, g_open_picture, g_cur_page;
static C3D_RenderTarget *g_bottom;
static struct { C3D_Tex tex; int made, w, h, used; } g_shade[SHADES];
static gpu_stats g_stats, g_last;

/* The GPU still draws the last picture while this one is recorded (its vertices are in the other buffer, and new pieces go
 * where no picture has read yet): only what changes something it may be reading waits for it. */
static int g_stopped, g_waited;
static void gpu_wait(void) {
    if (g_waited || g_stopped) return;
    u64 t = svcGetSystemTick();
    g_waited = 1;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    g_stats.wait += svcGetSystemTick() - t;
}

/* ---- Texture pieces ---- */

static uint32_t morton(uint32_t x, uint32_t y) { /* inside an 8 x 8 tile */
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

static void page_clear(page *p) {
    if (p->made) gpu_wait();
    p->gen = ++g_gen;
    p->nshelves = 0;
    p->bottom = WHITE;
    memset(p->tex.data, 0xFF, WHITE * WHITE * 2);
    GSPGPU_FlushDataCache(p->tex.data, WHITE * WHITE * 2);
}

/* Room for w x h in a page's shelves. */
static int page_place(page *p, int w, int h, int *x, int *y) {
    shelf *best = NULL;
    for (int i = 0; i < p->nshelves; i++) {
        shelf *s = &p->shelves[i];
        if (s->h >= h && s->h <= h + h / 4 + 8 && PAGE - s->x >= w && (!best || s->h < best->h)) best = s;
    }
    if (!best) {
        int sh = (h + 7) & ~7;
        if (sh > PAGE - p->bottom) sh = h;
        if (p->nshelves == MAX_SHELVES || sh > PAGE - p->bottom) return 0;
        best = &p->shelves[p->nshelves++];
        *best = (shelf){ p->bottom, sh, 0 };
        p->bottom += sh;
    }
    *x = best->x;
    *y = best->y;
    best->x += w;
    return 1;
}

static int place(int w, int h, int *x, int *y) {
    for (int i = 0; i < g_npages; i++)
        if (page_place(&g_page[i], w, h, x, y)) return i;
    if (g_npages < g_max_pages) {
        page *p = &g_page[g_npages];
        if (C3D_TexInit(&p->tex, PAGE, PAGE, GPU_RGBA5551)) {
            C3D_TexSetFilter(&p->tex, GPU_LINEAR, GPU_LINEAR);
            memset(p->tex.data, 0, PAGE * PAGE * 2);
            GSPGPU_FlushDataCache(p->tex.data, PAGE * PAGE * 2);
            page_clear(p);
            p->made = 1;
            return page_place(p, w, h, x, y) ? g_npages++ : -1;
        }
        g_max_pages = g_npages; /* no memory for another one */
    }
    int old = -1;
    for (int i = 0; i < g_npages; i++) /* never one this picture has drawn from */
        if (g_page[i].used != g_picture && (old < 0 || g_page[i].used < g_page[old].used)) old = i;
    if (old < 0) { g_full = 1; return -1; }
    page_clear(&g_page[old]);
    g_stats.evictions++;
    return page_place(&g_page[old], w, h, x, y) ? old : -1;
}

static void page_use(int n) {
    page *p = &g_page[n];
    if (p->used != g_picture) p->drawn = 0;
    p->used = g_picture;
    p->drawn++;
    g_cur_page = n;
}

/* Before a picture: when the last one drew from every page and none has room left, no page could be emptied for a new piece
 * and it would not be drawn. The page that gave the least is emptied; what is still needed of it goes together again. */
static void page_spare(void) {
    int least = 0;
    for (int i = 0; i < g_npages; i++) {
        if (!g_full && (g_npages < g_max_pages || g_page[i].used != g_picture || PAGE - g_page[i].bottom >= PAGE / 4)) return;
        if (g_page[i].drawn < g_page[least].drawn) least = i;
    }
    g_full = 0;
    page_clear(&g_page[least]);
    g_stats.evictions++;
}

/* A picture larger than a page is kept at half its size: the map's, up to 1920 x 1440 in episodes 2 to 4. */
static int halved(const sf_part *p) { return p->w + 2 > PAGE || p->h + 2 > PAGE - WHITE; }

/* The part's pixels in the page, with a border one pixel wide that repeats its edge (clear for a keyed part's clear
 * pixels), so that the filter never takes a neighbour's. */
static void upload(const sf_quad *q, page *pg, int px, int py, int mask) {
    const sf_part *p = q->part;
    const int nokey = (q->mode & SF_QUAD_NOKEY) && p->bpp != 1;
    uint16_t lut[256];
    if (p->bpp == 1) {
        lut[0] = 0;
        lut[1] = 1;
    } else if (mask) {
        for (int i = 1; i < 256; i++) lut[i] = 0xFFFF;
        lut[0] = 0;
    } else {
        for (int i = 0; i < 256; i++) {
            const uint8_t *c = q->u->palettes[q->pal][(i + q->pal_off) & 0xFF];
            int r = c[0], g = c[1], b = c[2];
            if (q->mode & SF_QUAD_GREY) {
                int m = r > g ? r : g;
                r = g = b = m > b ? m : b;
            }
            /* a clear pixel is black: the filtered colour comes out already multiplied by its opacity */
            lut[i] = (uint16_t)((r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (i || nokey));
        }
        if (!nokey) lut[0] = 0;
    }
    static uint8_t line[PAGE]; /* a row's indices, with the border's */
    static uint16_t xs[PAGE];  /* where each column is inside a row of tiles */
    uint16_t *data = pg->tex.data;
    const int s = halved(p), w = (p->w >> s) + 2, h = p->h >> s;
    for (int x = 0; x < w; x++) xs[x] = (uint16_t)(((px + x) >> 3) * 64 + morton((uint32_t)(px + x), 0));
    for (int y = -1; y <= h; y++) {
        const int ty = py + 1 + y;
        uint16_t *to = data + (ty >> 3) * PAGE * 8 + morton(0, (uint32_t)ty);
        if (y != 0 && y < h) { /* the border's rows repeat the ones beside them: still in `line` */
            const int sy = y < 0 ? 0 : y << s;
            if (p->bpp == 8 && !s) memcpy(line + 1, p->pixels + (long)(p->h - 1 - sy) * p->stride, (size_t)p->w); /* bottom-up */
            else for (int x = 0; x < w - 2; x++) line[x + 1] = (uint8_t)sf_part_pixel(p, x << s, sy);
        }
        line[0] = line[1];
        line[w - 1] = line[w - 2];
        for (int x = 0; x < w; x++) to[xs[x]] = lut[line[x]];
    }
    const int t0 = py >> 3, t1 = (py + h + 1) >> 3; /* rows of tiles, flushed together when the picture is shown */
    if (pg->dirty0 > t0) pg->dirty0 = t0;
    if (pg->dirty1 < t1) pg->dirty1 = t1;
}

static void pages_flush(void) {
    for (int i = 0; i < g_npages; i++) {
        page *p = &g_page[i];
        if (p->dirty1 >= p->dirty0)
            GSPGPU_FlushDataCache((uint16_t *)p->tex.data + p->dirty0 * PAGE * 8, (u32)(p->dirty1 - p->dirty0 + 1) * PAGE * 8 * 2);
        p->dirty0 = PAGE;
        p->dirty1 = -1;
    }
}

/* Where `key` is, or a slot for it with *hit = 0. */
static piece *slot_of(const void *key, uint32_t variant, int *hit) {
    uint32_t h = ((uint32_t)(uintptr_t)key >> 3) * 2654435761u ^ variant * 40503u;
    h ^= h >> 15;
    piece *spare = NULL;
    for (int k = 0; k < PROBES; k++) {
        piece *e = &g_piece[(h + (uint32_t)k) & (SLOTS - 1)];
        int good = e->part && e->gen == g_page[e->page].gen;
        if (good && e->part == key && e->variant == variant) { *hit = 1; return e; }
        if (!good && !spare) spare = e;
    }
    *hit = 0;
    return spare ? spare : &g_piece[h & (SLOTS - 1)];
}

static int room(int w, int h, int *x, int *y) {
    return w + 2 > PAGE || h + 2 > PAGE - WHITE ? -1 : place(w + 2, h + 2, x, y);
}

static piece *find(const sf_quad *q, int mask) {
    const sf_part *p = q->part;
    uint32_t variant = mask ? KEY_MASK : p->bpp == 1 ? 0 : (uint32_t)q->pal << 10 | (uint32_t)q->pal_off << 2 |
                       (q->mode & SF_QUAD_NOKEY ? 1u : 0u) | (q->mode & SF_QUAD_GREY ? 2u : 0u);
    int hit, x, y;
    piece *e = slot_of(p, variant, &hit);
    if (hit) return e;
    if (!sf_part_need(p)) return NULL;
    const int s = halved(p);
    int n = room(p->w >> s, p->h >> s, &x, &y);
    if (n < 0) return NULL;
    upload(q, &g_page[n], x, y, mask);
    g_stats.uploads++;
    *e = (piece){ p, variant, g_page[n].gen, (uint16_t)n, (uint16_t)(x + 1), (uint16_t)(y + 1) };
    return e;
}

/* ---- Quads ---- */

void gpu_stop(void) { g_stopped = 1; }

static void picture_open(void) {
    if (g_open_picture) return;
    g_open_picture = 1;
    g_stats.wait = 0;
    g_opened = svcGetSystemTick();
    page_spare();
    g_picture++;
    g_vcur ^= 1;
    g_nverts = g_nbatch = 0;
    g_shade[0].used = g_shade[1].used = 0;
    g_stats.quads = g_stats.batches = g_stats.uploads = 0;
}

/* The batch the next quad goes to; NULL = the picture is full. */
static batch *batch_for(C3D_Tex *tex, int blend, uint32_t plus) {
    if (g_nverts + 6 > MAX_QUADS * 6) return NULL;
    batch *b = g_nbatch ? &g_batch[g_nbatch - 1] : NULL;
    if (b && b->tex == tex && b->blend == blend && b->plus == plus && b->layer == g_layer) return b;
    if (g_nbatch == MAX_BATCHES) return NULL;
    b = &g_batch[g_nbatch++];
    *b = (batch){ tex, blend, g_layer, plus, g_nverts, 0 };
    return b;
}

static uint8_t to_byte(int per_mille) {
    int v = (per_mille * 255 + 500) / 1000;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* x, y, w, h on the screen, u, v, uw, vh in the texture (a negative size mirrors it), cut to the box and the screen. */
static void put(const sf_box *c, C3D_Tex *tex, int blend, uint32_t plus, const uint8_t col[4],
                int x, int y, int w, int h, int u, int v, int uw, int vh) {
    int l = c->x > 0 ? c->x : 0, t = c->y > 0 ? c->y : 0, r = c->x + c->w, b = c->y + c->h;
    int x1 = x + w, y1 = y + h, u1 = u + uw, v1 = v + vh;
    if (r > SCR_W) r = SCR_W;
    if (b > SCR_H) b = SCR_H;
    if (x >= r || y >= b || x1 <= l || y1 <= t) return;
    if (x < l) { u += uw * (l - x) / w; x = l; }
    if (x1 > r) { u1 -= uw * (x1 - r) / w; x1 = r; }
    if (y < t) { v += vh * (t - y) / h; y = t; }
    if (y1 > b) { v1 -= vh * (y1 - b) / h; y1 = b; }
    batch *k = batch_for(tex, blend, plus);
    if (!k) { g_stats.dropped++; return; }
    vertex *o = g_vbuf[g_vcur] + g_nverts;
    const int16_t X0 = (int16_t)x, Y0 = (int16_t)y, X1 = (int16_t)x1, Y1 = (int16_t)y1;
    const int16_t U0 = (int16_t)u, V0 = (int16_t)v, U1 = (int16_t)u1, V1 = (int16_t)v1;
    o[0] = (vertex){ X0, Y0, U0, V0, { col[0], col[1], col[2], col[3] } };
    o[1] = (vertex){ X0, Y1, U0, V1, { col[0], col[1], col[2], col[3] } };
    o[2] = (vertex){ X1, Y0, U1, V0, { col[0], col[1], col[2], col[3] } };
    o[3] = o[2];
    o[4] = o[1];
    o[5] = (vertex){ X1, Y1, U1, V1, { col[0], col[1], col[2], col[3] } };
    g_nverts += 6;
    k->count += 6;
    g_stats.quads++;
}

static void be_quad(const sf_box *clip, const sf_quad *q) {
    picture_open();
    piece *e = find(q, 0);
    if (!e) { g_stats.dropped++; return; }
    page_use(e->page);

    /* A strength up to 1000 darkens (c * t), above it goes towards white (c + (255 - c) * d): both are c * k + plus,
     * here with the opacity multiplied in (the blend is source + screen * (1 - opacity)).
     * An added part above 1000 goes towards white once more. */
    int alpha = q->alpha, extra = 0;
    uint8_t k[4];
    uint32_t plus = 0;
    if (alpha > 1000) { extra = alpha - 1000; alpha = 1000; }
    for (int i = 0; i < 3; i++) {
        int d = q->part->bpp == 1 ? 0 : q->tint[i] - 1000;
        int mul = d <= 0 ? 1000 + d : 1000 - d, add = d <= 0 ? 0 : d;
        if (mul < 0) mul = 0;
        if (extra) {
            mul = mul * (1000 - extra) / 1000;
            add = add * (1000 - extra) / 1000 + extra;
        }
        k[i] = to_byte(mul * alpha / 1000);
        plus |= (uint32_t)to_byte(add * alpha / 1000) << (8 * i);
    }
    k[3] = to_byte(alpha);
    const int s = halved(q->part), w = q->part->w >> s, h = q->part->h >> s;
    put(clip, &g_page[e->page].tex, q->mode & SF_QUAD_ADD ? BLEND_ADD : BLEND_OVER, plus, k, q->x, q->y, q->w, q->h,
        q->flipx ? e->x + w : e->x, q->flipy ? e->y + h : e->y, q->flipx ? -w : w, q->flipy ? -h : h);
}

static void colour(uint32_t argb, int alpha, uint8_t k[4]) {
    if (alpha > 1000) alpha = 1000;
    for (int i = 0; i < 3; i++) k[i] = (uint8_t)((argb >> (16 - 8 * i) & 255u) * (unsigned)alpha / 1000u);
    k[3] = to_byte(alpha);
}

static void be_fill(const sf_box *clip, int x, int y, int w, int h, uint32_t argb, int alpha) {
    uint8_t k[4];
    picture_open();
    colour(argb, alpha, k);
    page_use(g_cur_page);
    put(clip, &g_page[g_cur_page].tex, BLEND_OVER, 0, k, x, y, w, h, WHITE / 2, WHITE / 2, 0, 0);
}

static void be_glyph(const sf_box *clip, const sf_part *sheet, int sx, int sy, int w, int h, int x, int y, uint32_t argb, int alpha) {
    uint8_t k[4];
    sf_quad q = { .part = sheet };
    picture_open();
    piece *e = find(&q, 1);
    if (!e) { g_stats.dropped++; return; }
    page_use(e->page);
    colour(argb, alpha, k);
    put(clip, &g_page[e->page].tex, BLEND_OVER, 0, k, x, y, w, h, e->x + sx, e->y + sy, w, h);
}

static void be_image(const sf_box *clip, const uint32_t *px, int w, int h, int x, int y, int alpha) {
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    uint8_t k[4];
    uint32_t sum = (uint32_t)(w * h); /* the same memory may hold another picture later */
    int hit, tx, ty;
    picture_open();
    for (int i = 0; i < w * h; i += 97) sum = sum * 31u + px[i];
    piece *e = slot_of(px, KEY_IMAGE | (sum & (KEY_IMAGE - 1)), &hit);
    if (!hit) {
        int n = room(w, h, &tx, &ty);
        if (n < 0) { g_stats.dropped++; return; }
        uint16_t *data = g_page[n].tex.data;
        for (int j = -1; j <= h; j++)
            for (int i = -1; i <= w; i++) {
                uint32_t c = px[(j < 0 ? 0 : j >= h ? h - 1 : j) * w + (i < 0 ? 0 : i >= w ? w - 1 : i)];
                int X = tx + 1 + i, Y = ty + 1 + j;
                data[((Y >> 3) * (PAGE / 8) + (X >> 3)) * 64 + morton((uint32_t)X, (uint32_t)Y)] =
                    (uint16_t)((c >> 19 & 31u) << 11 | (c >> 11 & 31u) << 6 | (c >> 3 & 31u) << 1 | 1u);
            }
        GSPGPU_FlushDataCache(data + (ty >> 3) * PAGE * 8, (u32)(((ty + h + 1) >> 3) - (ty >> 3) + 1) * PAGE * 8 * 2);
        g_stats.uploads++;
        *e = (piece){ (const void *)px, KEY_IMAGE | (sum & (KEY_IMAGE - 1)), g_page[n].gen, (uint16_t)n, (uint16_t)(tx + 1), (uint16_t)(ty + 1) };
    }
    page_use(e->page);
    for (int i = 0; i < 4; i++) k[i] = (uint8_t)(white[i] * alpha / 1000);
    put(clip, &g_page[e->page].tex, BLEND_OVER, 0, k, x, y, w, h, e->x, e->y, w, h);
}

/* The values become an 8-bit texture the screen is multiplied by. One of each size a picture: the darkness, the map's mask. */
static void be_shade(const sf_box *clip, const uint8_t *v, int w, int h, int x, int y, int n) {
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const int i = n > 1 ? 0 : 1, tw = i ? 512 : 128, th = i ? 512 : 64;
    picture_open();
    if (w > tw || h > th || g_shade[i].used) { g_stats.dropped++; return; }
    if (!g_shade[i].made) {
        if (!C3D_TexInit(&g_shade[i].tex, (u16)tw, (u16)th, GPU_L8)) { g_stats.dropped++; return; }
        C3D_TexSetFilter(&g_shade[i].tex, i ? GPU_NEAREST : GPU_LINEAR, i ? GPU_NEAREST : GPU_LINEAR);
        g_shade[i].made = 1;
    }
    g_shade[i].used = 1;
    gpu_wait();
    uint8_t *data = g_shade[i].tex.data;
    for (int Y = 0; Y < th && Y <= h; Y++)
        for (int X = 0; X < tw && X <= w; X++)
            data[((Y >> 3) * (tw / 8) + (X >> 3)) * 64 + (int)morton((uint32_t)X, (uint32_t)Y)] =
                v[(Y < h ? Y : h - 1) * w + (X < w ? X : w - 1)];
    GSPGPU_FlushDataCache(data, (u32)(tw * th));
    /* the shader counts texels of a page: these are its texture's */
    const int fu = PAGE / tw, fv = PAGE / th;
    put(clip, &g_shade[i].tex, BLEND_SHADE, 0, white, x, y, w * n, h * n, 0, 0, w * fu, h * fv);
}

static void be_layer(int layer) { g_layer = layer; }

static void be_read(uint32_t *out, int x, int y, int w, int h);
static const sf_backend BACKEND = { be_quad, be_fill, be_glyph, be_image, be_shade, be_layer, be_read };

/* ---- The picture ---- */

int gpu_init(int pages, int both) {
    g_max_pages = pages < 1 ? 1 : pages > MAX_PAGES ? MAX_PAGES : pages;
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return -1;
    g_top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1);
    for (int i = 0; i < 2; i++) g_vbuf[i] = linearAlloc(sizeof(vertex) * 6 * MAX_QUADS);
    g_dvlb = DVLB_ParseFile((u32 *)gpu_shbin, gpu_shbin_size);
    if (!g_top || !g_vbuf[0] || !g_vbuf[1] || !g_dvlb) return -1;
    C3D_RenderTargetSetOutput(g_top, GFX_TOP, GFX_LEFT,
                              GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8));
    if (both) {
        g_bottom = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, -1);
        if (!g_bottom) return -1;
        C3D_RenderTargetSetOutput(g_bottom, GFX_BOTTOM, GFX_LEFT,
                                  GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8));
    }
    shaderProgramInit(&g_prog);
    shaderProgramSetVsh(&g_prog, &g_dvlb->DVLE[0]);
    g_uproj = shaderInstanceGetUniformLocation(g_prog.vertexShader, "proj");
    AttrInfo_Init(&g_attr);
    AttrInfo_AddLoader(&g_attr, 0, GPU_SHORT, 2);
    AttrInfo_AddLoader(&g_attr, 1, GPU_SHORT, 2);
    AttrInfo_AddLoader(&g_attr, 2, GPU_UNSIGNED_BYTE, 4);
    int x, y;
    if (place(1, 1, &x, &y) != 0) return -1; /* page 0, for what is drawn before any part */
    sf_blit_backend(&BACKEND);
    return 0;
}

void gpu_forget(void) {
    for (int i = 0; i < g_npages; i++) page_clear(&g_page[i]);
}

static void state(const batch *b, const batch *was) {
    if (!was || b->tex != was->tex) C3D_TexBind(0, b->tex);
    if (!was || b->blend != was->blend) {
        if (b->blend == BLEND_SHADE)
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_SRC_COLOR, GPU_ZERO, GPU_ONE);
        else
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, b->blend == BLEND_ADD ? GPU_ONE : GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
        /* where the shade is 0 nothing may be skipped */
        C3D_AlphaTest(b->blend != BLEND_SHADE, GPU_GREATER, 0);
    }
    if (!was || b->plus != was->plus) C3D_TexEnvColor(C3D_GetTexEnv(1), b->plus);
}

/* The picture's rectangle (x, y, w, h) over a whole screen, the layers `from`..`last` of it; `fresh` clears the screen
 * first. */
static void show(C3D_RenderTarget *to, float x, float y, float w, float h, int from, int last, int fresh) {
    C3D_Mtx m;
    const batch *was = NULL;
    if (fresh) C3D_RenderTargetClear(to, C3D_CLEAR_ALL, 0x000000FF, 0);
    C3D_FrameDrawOn(to);
    Mtx_OrthoTilt(&m, x, x + w, y + h, y, 0.0f, 1.0f, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_uproj, &m);
    for (int i = 0; i < g_nbatch; i++) {
        const batch *b = &g_batch[i];
        if (b->layer < from || b->layer > last || !b->count) continue;
        state(b, was);
        C3D_DrawArrays(GPU_TRIANGLES, b->start, b->count);
        g_stats.batches++;
        was = b;
    }
}

static void ready(void) {
    pages_flush();
    GSPGPU_FlushDataCache(g_vbuf[g_vcur], (u32)g_nverts * sizeof(vertex));
    C3D_BindProgram(&g_prog);
    C3D_SetAttrInfo(&g_attr);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, g_vbuf[g_vcur], sizeof(vertex), 3, 0x210);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    env = C3D_GetTexEnv(1); /* + plus * the texture's opacity */
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_RGB, GPU_CONSTANT, GPU_TEXTURE0, GPU_PREVIOUS);
    C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR);
    C3D_TexEnvFunc(env, C3D_RGB, GPU_MULTIPLY_ADD);
    for (int i = 2; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
}

/* A third target, 400 x 240 as the top screen: the GPU's part of the picture is finished, read, and the picture goes on. */
static void be_read(uint32_t *out, int x, int y, int w, int h) {
    static C3D_RenderTarget *to;
    for (int i = 0; i < w * h; i++) out[i] = 0xFF000000u;
    if (g_stopped || w > 400 || h > 240) return;
    if (!to && !(to = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1))) return;
    picture_open();
    gpu_wait();
    ready();
    show(to, (float)x, (float)y, 400.0f, 240.0f, SF_LAYER_WORLD, SF_LAYER_WORLD, 1);
    C3D_FrameEnd(0);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    const uint32_t *px = to->frameBuf.colorBuf; /* RGBA in tiles, turned as the screen is */
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const uint32_t X = (uint32_t)(239 - j), Y = (uint32_t)i;
            out[j * w + i] = 0xFF000000u | px[((Y >> 3) * (240 / 8) + (X >> 3)) * 64 + morton(X, Y)] >> 8;
        }
}

/* The interface as a texture, for the pieces: each is a quad of it. They stand after the picture's own vertices. */
enum { MAX_PIECES = 40 };
static const short (*g_pieces)[8];
static int g_npieces, g_piece_at, g_piece_whole;
static C3D_Tex g_ui_tex;
static C3D_RenderTarget *g_ui;

void gpu_pieces(const short (*pieces)[8], int n, int whole) {
    g_piece_whole = whole;
    g_pieces = pieces;
    g_npieces = n > MAX_PIECES ? MAX_PIECES : n;
}

static void pieces_put(void) {
    if (g_npieces && !g_ui) {
        if (!C3D_TexInitVRAM(&g_ui_tex, 1024, 512, GPU_RGB565)) { g_npieces = 0; return; }
        g_ui = C3D_RenderTargetCreateFromTex(&g_ui_tex, GPU_TEXFACE_2D, 0, -1);
        C3D_TexSetFilter(&g_ui_tex, GPU_LINEAR, GPU_LINEAR);
        if (!g_ui) { C3D_TexDelete(&g_ui_tex); g_npieces = 0; return; }
    }
    if (g_nverts + 6 * g_npieces > MAX_QUADS * 6) g_npieces = 0;
    g_piece_at = g_nverts;
    for (int i = 0; i < g_npieces; i++) {
        const short *p = g_pieces[i];
        vertex *o = g_vbuf[g_vcur] + g_nverts;
        const int16_t l = p[0], t = p[1], r = (int16_t)(p[0] + p[2]), b = (int16_t)(p[1] + p[3]);
        const int16_t u = p[4], u1 = (int16_t)(p[4] + p[6]), v = (int16_t)(2 * p[5]), v1 = (int16_t)(2 * (p[5] + p[7])); /* the shader counts 1024 a side */
        o[0] = (vertex){ l, t, u, v, { 255, 255, 255, 255 } };
        o[1] = (vertex){ l, b, u, v1, { 255, 255, 255, 255 } };
        o[2] = (vertex){ r, t, u1, v, { 255, 255, 255, 255 } };
        o[3] = o[2];
        o[4] = o[1];
        o[5] = (vertex){ r, b, u1, v1, { 255, 255, 255, 255 } };
        g_nverts += 6;
    }
}

/* All of the interface into its texture. */
static void ui_draw(void) {
    C3D_Mtx m;
    const batch *was = NULL;
    C3D_RenderTargetClear(g_ui, C3D_CLEAR_COLOR, 0x0000, 0);
    C3D_FrameDrawOn(g_ui);
    Mtx_Ortho(&m, 0.0f, 1024.0f, 512.0f, 0.0f, 0.0f, 1.0f, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_uproj, &m);
    for (int i = 0; i < g_nbatch; i++) {
        const batch *b = &g_batch[i];
        if ((b->layer != SF_LAYER_UI && !(g_piece_whole && b->layer == SF_LAYER_WORLD)) || !b->count) continue;
        state(b, was);
        C3D_DrawArrays(GPU_TRIANGLES, b->start, b->count);
        g_stats.batches++;
        was = b;
    }
}

static void pieces_draw(void) {
    C3D_Mtx m;
    const batch b = { .tex = &g_ui_tex };
    C3D_FrameDrawOn(g_bottom);
    Mtx_OrthoTilt(&m, 0.0f, 320.0f, 240.0f, 0.0f, 0.0f, 1.0f, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_uproj, &m);
    state(&b, NULL);
    C3D_DrawArrays(GPU_TRIANGLES, g_piece_at, 6 * g_npieces);
}

static float g_bot[4] = { 0.0f, 0.0f, SCR_W, SCR_H };
void gpu_bottom(int x, int y, int w, int h) {
    g_bot[0] = (float)x; g_bot[1] = (float)y; g_bot[2] = (float)w; g_bot[3] = (float)h;
}

void gpu_present(int view_x, int view_y, int view_w, int view_h, int world_seen) {
    if (g_stopped) { g_open_picture = 0; return; }
    picture_open();
    gpu_wait();
    pieces_put();
    ready();
    int panel = 0;
    if (g_npieces) ui_draw();
    for (int i = 0; i < g_nbatch; i++) panel |= g_batch[i].layer == SF_LAYER_PANEL;
    show(g_top, (float)view_x, (float)view_y, (float)view_w, (float)view_h, SF_LAYER_WORLD, world_seen ? SF_LAYER_WORLD : SF_LAYER_UI, 1);
    if (panel) show(g_top, 0.0f, 0.0f, 400.0f, 240.0f, SF_LAYER_PANEL, SF_LAYER_PANEL, 0);
    if (g_bottom && panel) show(g_bottom, 0.0f, 240.0f, 320.0f, 240.0f, SF_LAYER_PANEL, SF_LAYER_PANEL, 1);
    if (g_bottom && panel && g_npieces) {
        pieces_draw();
        show(g_bottom, 0.0f, 240.0f, 320.0f, 240.0f, SF_LAYER_HAND, SF_LAYER_HAND, 0);
    }
    if (g_bottom && !panel) show(g_bottom, g_bot[0], g_bot[1], g_bot[2], g_bot[3], SF_LAYER_WORLD, SF_LAYER_UI, 1);
    C3D_FrameEnd(0);
    g_open_picture = g_waited = 0;
    g_stats.busy = svcGetSystemTick() - g_opened - g_stats.wait;
    g_layer = SF_LAYER_WORLD;
    g_last = g_stats;
    g_last.pages = g_npages;
}

void gpu_get_stats(gpu_stats *out) { *out = g_last; }

void gpu_exit(void) {
    sf_blit_backend(NULL);
    for (int i = 0; i < SHADES; i++) if (g_shade[i].made) C3D_TexDelete(&g_shade[i].tex);
    for (int i = 0; i < g_npages; i++) C3D_TexDelete(&g_page[i].tex);
    g_npages = 0;
    shaderProgramFree(&g_prog);
    if (g_dvlb) DVLB_Free(g_dvlb);
    for (int i = 0; i < 2; i++) linearFree(g_vbuf[i]);
    C3D_Fini();
}
