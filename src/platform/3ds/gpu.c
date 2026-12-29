#include "gpu.h"

#include <3ds.h>
#include <citro3d.h>
#include <stdlib.h>
#include <string.h>

#include "blit.h"
#include "gpu_shbin.h"

enum {
    PAGE = 1024,         /* a page's side; RGBA5551, 2 MB */
    MAX_PAGES = 16,
    MAX_QUADS = 6144,
    SLOTS = 8192,        /* of the hash table, a power of two */
    PROBES = 16,
    MAX_SHELVES = 128,
};

typedef struct { int16_t x, y; int16_t u, v; uint8_t col[4]; } vertex;

typedef struct { int y, h, x; } shelf;

typedef struct {
    C3D_Tex tex;
    int made;
    uint32_t gen;        /* a piece is good while its page's generation is the one it was put in */
    uint32_t used;       /* the picture that used it last */
    shelf shelves[MAX_SHELVES];
    int nshelves, bottom;
} page;

typedef struct {
    const sf_part *part; /* NULL = free */
    uint32_t variant;    /* palette, offset, key and grey */
    uint32_t gen;
    uint16_t page, x, y;
} piece;

static page g_page[MAX_PAGES];
static int g_max_pages, g_npages;
static piece g_piece[SLOTS];
static uint32_t g_gen = 1, g_picture = 1;

static C3D_RenderTarget *g_top;
static DVLB_s *g_dvlb;
static shaderProgram_s g_prog;
static int g_uproj;
static C3D_AttrInfo g_attr;
static vertex *g_vbuf[2];
static int g_vcur, g_nverts, g_batch_start;
static struct { int page, add; uint32_t plus; } g_state;
static gpu_stats g_stats, g_last;

/* ---- Texture pieces ---- */

static uint32_t morton(uint32_t x, uint32_t y) { /* inside an 8 x 8 tile */
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

static void page_clear(page *p) {
    p->gen = ++g_gen;
    p->nshelves = p->bottom = 0;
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
            page_clear(p);
            p->made = 1;
            return page_place(p, w, h, x, y) ? g_npages++ : -1;
        }
        g_max_pages = g_npages; /* no memory for another one */
    }
    int old = -1;
    for (int i = 0; i < g_npages; i++) /* never one this picture has drawn from */
        if (g_page[i].used != g_picture && (old < 0 || g_page[i].used < g_page[old].used)) old = i;
    if (old < 0) return -1;
    page_clear(&g_page[old]);
    g_stats.evictions++;
    return page_place(&g_page[old], w, h, x, y) ? old : -1;
}

/* The part's pixels in the page, with a border one pixel wide that repeats its edge (clear for a keyed part's clear
 * pixels), so that the filter never takes a neighbour's. */
static void upload(const sf_quad *q, page *pg, int px, int py) {
    const sf_part *p = q->part;
    const int nokey = (q->mode & SF_QUAD_NOKEY) && p->bpp != 1;
    uint16_t lut[256];
    if (p->bpp == 1) {
        lut[0] = 0;
        lut[1] = 1;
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
    uint16_t *data = pg->tex.data;
    for (int y = -1; y <= p->h; y++) {
        int sy = y < 0 ? 0 : y >= p->h ? p->h - 1 : y, ty = py + 1 + y;
        for (int x = -1; x <= p->w; x++) {
            int sx = x < 0 ? 0 : x >= p->w ? p->w - 1 : x, tx = px + 1 + x;
            data[((ty >> 3) * (PAGE / 8) + (tx >> 3)) * 64 + morton((uint32_t)tx, (uint32_t)ty)] = lut[sf_part_pixel(p, sx, sy)];
        }
    }
    /* whole rows of tiles: the pieces beside it are flushed again, which costs little */
    int t0 = py >> 3, t1 = (py + p->h + 1) >> 3;
    GSPGPU_FlushDataCache(data + t0 * PAGE * 8, (u32)(t1 - t0 + 1) * PAGE * 8 * 2);
}

static piece *find(const sf_quad *q) {
    const sf_part *p = q->part;
    uint32_t variant = p->bpp == 1 ? 0 : (uint32_t)q->pal << 10 | (uint32_t)q->pal_off << 2 |
                       (q->mode & SF_QUAD_NOKEY ? 1u : 0u) | (q->mode & SF_QUAD_GREY ? 2u : 0u);
    uint32_t h = ((uint32_t)(uintptr_t)p >> 3) * 2654435761u ^ variant * 40503u;
    h ^= h >> 15;
    piece *spare = NULL;
    for (int k = 0; k < PROBES; k++) {
        piece *e = &g_piece[(h + (uint32_t)k) & (SLOTS - 1)];
        int good = e->part && e->gen == g_page[e->page].gen;
        if (good && e->part == p && e->variant == variant) return e;
        if (!good && !spare) spare = e;
    }
    if (!spare) spare = &g_piece[h & (SLOTS - 1)];
    int x, y;
    if (p->w + 2 > PAGE || p->h + 2 > PAGE || !sf_part_need(p)) return NULL;
    int n = place(p->w + 2, p->h + 2, &x, &y);
    if (n < 0) return NULL;
    upload(q, &g_page[n], x, y);
    g_stats.uploads++;
    *spare = (piece){ p, variant, g_page[n].gen, (uint16_t)n, (uint16_t)(x + 1), (uint16_t)(y + 1) };
    return spare;
}

/* ---- Quads ---- */

static void flush(void) {
    int n = g_nverts - g_batch_start;
    if (n > 0) {
        C3D_DrawArrays(GPU_TRIANGLES, g_batch_start, n);
        g_stats.batches++;
    }
    g_batch_start = g_nverts;
}

static void set_state(int pg, int add, uint32_t plus) {
    if (pg == g_state.page && add == g_state.add && plus == g_state.plus) return;
    flush();
    if (pg != g_state.page) C3D_TexBind(0, &g_page[pg].tex);
    if (add != g_state.add)
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, add ? GPU_ONE : GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
    if (plus != g_state.plus) C3D_TexEnvColor(C3D_GetTexEnv(1), plus);
    g_state.page = pg;
    g_state.add = add;
    g_state.plus = plus;
}

static uint8_t to_byte(int per_mille) {
    int v = (per_mille * 255 + 500) / 1000;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static void quad(const sf_quad *q) {
    if (g_nverts + 6 > MAX_QUADS * 6) { g_stats.dropped++; return; }
    piece *e = find(q);
    if (!e) { g_stats.dropped++; return; }
    g_page[e->page].used = g_picture;

    /* A strength up to 1000 darkens (c * t), above it goes towards white (c + (255 - c) * d): both are c * k + plus,
     * here with the opacity multiplied in (the blend is source + screen * (1 - opacity)).
     * An added part above 1000 goes towards white once more. */
    int alpha = q->alpha, extra = 0;
    uint8_t k[3];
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
    set_state(e->page, q->mode & SF_QUAD_ADD ? 1 : 0, plus);

    int16_t x0 = (int16_t)q->x, y0 = (int16_t)q->y, x1 = (int16_t)(q->x + q->w), y1 = (int16_t)(q->y + q->h);
    int16_t u0 = (int16_t)e->x, v0 = (int16_t)e->y, u1 = (int16_t)(e->x + q->part->w), v1 = (int16_t)(e->y + q->part->h);
    if (q->flipx) { int16_t t = u0; u0 = u1; u1 = t; }
    if (q->flipy) { int16_t t = v0; v0 = v1; v1 = t; }
    uint8_t a = to_byte(alpha);
    vertex *v = g_vbuf[g_vcur] + g_nverts;
    v[0] = (vertex){ x0, y0, u0, v0, { k[0], k[1], k[2], a } };
    v[1] = (vertex){ x0, y1, u0, v1, { k[0], k[1], k[2], a } };
    v[2] = (vertex){ x1, y0, u1, v0, { k[0], k[1], k[2], a } };
    v[3] = v[2];
    v[4] = v[1];
    v[5] = (vertex){ x1, y1, u1, v1, { k[0], k[1], k[2], a } };
    g_nverts += 6;
    g_stats.quads++;
}

/* ---- The picture ---- */

int gpu_init(int pages) {
    g_max_pages = pages < 1 ? 1 : pages > MAX_PAGES ? MAX_PAGES : pages;
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return -1;
    g_top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1);
    for (int i = 0; i < 2; i++) g_vbuf[i] = linearAlloc(sizeof(vertex) * 6 * MAX_QUADS);
    g_dvlb = DVLB_ParseFile((u32 *)gpu_shbin, gpu_shbin_size);
    if (!g_top || !g_vbuf[0] || !g_vbuf[1] || !g_dvlb) return -1;
    C3D_RenderTargetSetOutput(g_top, GFX_TOP, GFX_LEFT,
                              GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8));
    shaderProgramInit(&g_prog);
    shaderProgramSetVsh(&g_prog, &g_dvlb->DVLE[0]);
    g_uproj = shaderInstanceGetUniformLocation(g_prog.vertexShader, "proj");
    AttrInfo_Init(&g_attr);
    AttrInfo_AddLoader(&g_attr, 0, GPU_SHORT, 2);
    AttrInfo_AddLoader(&g_attr, 1, GPU_SHORT, 2);
    AttrInfo_AddLoader(&g_attr, 2, GPU_UNSIGNED_BYTE, 4);
    return 0;
}

void gpu_forget(void) {
    for (int i = 0; i < g_npages; i++) page_clear(&g_page[i]);
}

void gpu_begin(int view_w, int view_h) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW); /* the GPU is done with the last picture: its pages may change */
    g_picture++;
    g_vcur ^= 1;
    g_nverts = g_batch_start = 0;
    g_stats.quads = g_stats.batches = g_stats.uploads = g_stats.dropped = 0;

    C3D_RenderTargetClear(g_top, C3D_CLEAR_ALL, 0x000000FF, 0);
    C3D_FrameDrawOn(g_top);
    C3D_BindProgram(&g_prog);
    C3D_SetAttrInfo(&g_attr);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, g_vbuf[g_vcur], sizeof(vertex), 3, 0x210);
    C3D_Mtx m;
    Mtx_OrthoTilt(&m, 0.0f, (float)view_w, (float)view_h, 0.0f, 0.0f, 1.0f, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_uproj, &m);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_AlphaTest(true, GPU_GREATER, 0);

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
    g_state.page = g_state.add = -1;
    g_state.plus = 0xFFFFFFFFu;
    sf_blit_backend(quad);
}

void gpu_end(void) {
    flush();
    sf_blit_backend(NULL);
    GSPGPU_FlushDataCache(g_vbuf[g_vcur], (u32)g_nverts * sizeof(vertex));
    C3D_FrameEnd(0);
    g_last = g_stats;
    g_last.pages = g_npages;
}

void gpu_get_stats(gpu_stats *out) { *out = g_last; }

void gpu_exit(void) {
    for (int i = 0; i < g_npages; i++) C3D_TexDelete(&g_page[i].tex);
    g_npages = 0;
    shaderProgramFree(&g_prog);
    if (g_dvlb) DVLB_Free(g_dvlb);
    for (int i = 0; i < 2; i++) linearFree(g_vbuf[i]);
    C3D_Fini();
}
