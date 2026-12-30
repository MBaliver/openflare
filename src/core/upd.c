#include "upd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fs.h"
#include "lz.h"

/* A little-endian reader over a buffer in memory, or over a file through a window that slides forward. */
typedef struct {
    const uint8_t *p;
    long len, pos;  /* the bytes at `p`, and the next one */
    long base;      /* the file offset of p[0] */
    int err;
    FILE *f;        /* NULL: all of it is in memory */
    uint8_t *win;
    long cap;
} rdr;

enum { WINDOW = 512 * 1024 }; /* each read of the 3DS's card has some 10 ms of delay, whatever its size */

static const uint8_t *rd_take(rdr *r, long n) {
    if (r->err || n < 0) { r->err = 1; return NULL; }
    if (n > r->len - r->pos && r->f) {
        long left = r->len - r->pos;
        if (n > r->cap) {
            uint8_t *q = malloc((size_t)n);
            if (!q) { r->err = 1; return NULL; }
            memcpy(q, r->win + r->pos, (size_t)left);
            free(r->win);
            r->win = q;
            r->cap = n;
        } else {
            memmove(r->win, r->win + r->pos, (size_t)left);
        }
        r->p = r->win;
        r->base += r->pos;
        r->pos = 0;
        r->len = left + (long)fread(r->win + left, 1, (size_t)(r->cap - left), r->f);
    }
    if (n > r->len - r->pos) { r->err = 1; return NULL; }
    const uint8_t *q = r->p + r->pos;
    r->pos += n;
    return q;
}

static void rd_skip(rdr *r, long n) {
    while (n > 0 && !r->err) {
        long k = r->f && n > WINDOW ? WINDOW : n;
        rd_take(r, k);
        n -= k;
    }
}

static int32_t rd_i32(rdr *r) {
    const uint8_t *q = rd_take(r, 4);
    if (!q) return 0;
    return (int32_t)((uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24);
}

static int rd_bytes(rdr *r, void *dst, long n) {
    const uint8_t *q = rd_take(r, n);
    if (!q) return 0;
    memcpy(dst, q, (size_t)n);
    return 1;
}

/* ---- Streaming ---- */

struct sf_upd_src {
    char *path;
    uint8_t *all;       /* the whole file, when there is room for it: its parts are unpacked from here */
    long size;
    uint32_t used;
    struct sf_upd_src *next; /* of the files kept whole */
};

/* Loading a file reads all of it anyway. SPARE stays free after each one kept, for the game itself. */
enum { SPARE = 3 * 1024 * 1024 };
static long g_keep;
static struct sf_upd_src *g_kept;

/* On the 3DS opening a file again costs as much as reading a part, and a part little less than AHEAD bytes: an animation's lie together. */
enum { MAX_OPEN = 8, AHEAD = 16 * 1024 };
static struct { struct sf_upd_src *src; FILE *f; uint32_t used; } g_open[MAX_OPEN];
static uint32_t g_open_clock;

static long g_budget;
static uint32_t g_now = 1;       /* trims so far */
static sf_part **g_held;         /* the streamed parts whose pixels are in memory */
static int g_nheld, g_held_cap;
static sf_upd_stats g_stats;

void sf_upd_stream(long budget, long keep) {
    g_budget = budget > 0 ? budget : 0;
    g_keep = keep;
}
int sf_upd_streaming(void) { return g_budget > 0; }

void sf_upd_stream_stats(sf_upd_stats *out) {
    *out = g_stats;
    out->parts = g_nheld;
}

static void src_close(int i) {
    if (g_open[i].f) fclose(g_open[i].f);
    memset(&g_open[i], 0, sizeof g_open[i]);
}

void sf_upd_close(void) {
    for (int i = 0; i < MAX_OPEN; i++) src_close(i);
}

/* `ahead`: how much a read takes in, 0 = what is asked for. A C library's own choice may be tiny (the 3DS's is 1 KB, each a trip to
 * the card). */
static FILE *open_ahead(const char *path, size_t ahead) {
    FILE *f = sf_open_read(path);
    if (f) setvbuf(f, NULL, ahead ? _IOFBF : _IONBF, ahead);
    return f;
}

static FILE *src_file(struct sf_upd_src *src) {
    int slot = 0;
    for (int i = 0; i < MAX_OPEN; i++) {
        if (g_open[i].src == src) {
            g_open[i].used = ++g_open_clock;
            return g_open[i].f;
        }
        if (g_open[i].used < g_open[slot].used) slot = i;
    }
    src_close(slot);
    FILE *f = open_ahead(src->path, AHEAD);
    if (!f) { /* the system may have no handle left (the 3DS): give back all of ours */
        sf_upd_close();
        f = open_ahead(src->path, AHEAD);
        if (!f) return NULL;
    }
    g_open[slot].src = src;
    g_open[slot].f = f;
    g_open[slot].used = ++g_open_clock;
    return f;
}

static void src_drop(struct sf_upd_src *src) {
    for (struct sf_upd_src **q = &g_kept; *q; q = &(*q)->next)
        if (*q == src) {
            *q = src->next;
            g_stats.kept -= src->size;
            free(src->all);
            src->all = NULL;
            return;
        }
}

/* Reads the whole file, in the place of the ones kept that were used longest ago (a new map is loaded while the old one is
 * still there). Returns 0 when it does not fit; `f` is then at its start. */
static int src_keep(struct sf_upd_src *src, FILE *f) {
    if (fseek(f, 0, SEEK_END) != 0) return 0;
    long size = ftell(f);
    rewind(f);
    if (size <= 0 || size > g_keep) return 0;
    while (g_stats.kept + size > g_keep) {
        struct sf_upd_src *old = NULL;
        for (struct sf_upd_src *k = g_kept; k; k = k->next)
            if (k->used <= g_now && (!old || k->used < old->used)) old = k;
        if (!old) return 0;
        src_drop(old);
    }
    uint8_t *all = malloc((size_t)size + SPARE);
    if (!all) return 0;
    if (fread(all, 1, (size_t)size, f) != (size_t)size) {
        free(all);
        rewind(f);
        return 0;
    }
    uint8_t *cut = realloc(all, (size_t)size);
    src->all = cut ? cut : all;
    src->size = size;
    src->used = g_now + 1; /* the files loaded together do not push each other out */
    src->next = g_kept;
    g_kept = src;
    g_stats.kept += size;
    return 1;
}

static void src_free(struct sf_upd_src *src) {
    if (!src) return;
    src_drop(src);
    for (int i = 0; i < MAX_OPEN; i++)
        if (g_open[i].src == src) src_close(i);
    free(src->path);
    free(src);
}

static long part_size(const sf_part *p) { return (long)p->stride * p->h; }

static void part_drop(sf_part *p) {
    g_stats.bytes -= part_size(p);
    free(p->pixels);
    p->pixels = NULL;
}

int sf_part_need(const sf_part *cp) {
    sf_part *p = (sf_part *)cp; /* the pixels are a cache */
    if (!p->src) return p->pixels != NULL;
    p->used = g_now;
    if (p->pixels) return 1;
    long size = part_size(p), in = p->in_size ? (long)p->in_size : size;
    if (g_nheld == g_held_cap) {
        int cap = g_held_cap ? g_held_cap * 2 : 1024;
        sf_part **q = realloc(g_held, (size_t)cap * sizeof *q);
        if (!q) goto bad;
        g_held = q;
        g_held_cap = cap;
    }
    if (p->src->used < g_now) p->src->used = g_now;
    const uint8_t *all = p->src->all;
    FILE *f = all ? NULL : src_file(p->src);
    uint8_t *px = all || f ? calloc(1, (size_t)size) : NULL;
    int ok;
    if (all) {
        ok = px && (!p->in_size || sf_lz_decode(all + p->off, (size_t)in, px, (size_t)size) >= 0);
        if (ok && !p->in_size) memcpy(px, all + p->off, (size_t)size);
    } else {
        uint8_t *packed = px && p->in_size ? malloc((size_t)in) : NULL;
        uint8_t *to = p->in_size ? packed : px;
        ok = to && fseek(f, (long)p->off, SEEK_SET) == 0 && fread(to, 1, (size_t)in, f) == (size_t)in &&
             (!p->in_size || sf_lz_decode(packed, (size_t)in, px, (size_t)size) >= 0);
        free(packed);
        g_stats.reads++;
        g_stats.read_bytes += in;
    }
    if (!ok) { free(px); goto bad; }
    p->pixels = px;
    g_held[g_nheld++] = p;
    g_stats.bytes += size;
    if (g_stats.bytes > g_stats.peak) g_stats.peak = g_stats.bytes;
    return 1;
bad:
    g_stats.errors++;
    return 0;
}

static int older(const void *a, const void *b) {
    uint32_t x = (*(sf_part *const *)a)->used, y = (*(sf_part *const *)b)->used;
    return x < y ? -1 : x > y;
}

void sf_upd_trim(void) {
    if (g_budget && g_stats.bytes > g_budget) {
        /* an eighth more than asked, so that a full cache is not sorted again at every picture */
        long goal = g_budget - g_budget / 8;
        int n = 0;
        qsort(g_held, (size_t)g_nheld, sizeof *g_held, older);
        while (n < g_nheld && g_stats.bytes > goal && g_held[n]->used != g_now) part_drop(g_held[n++]);
        memmove(g_held, g_held + n, (size_t)(g_nheld - n) * sizeof *g_held);
        g_nheld -= n;
    }
    g_now++;
}

/* ---- The file ---- */

static int row_stride(int bpp, int w) {
    int bytes;
    if (bpp == 1) bytes = (w + 7) / 8;
    else if (bpp == 4) bytes = (w + 1) / 2;
    else bytes = w;
    return (bytes + 3) & ~3;
}

static int read_part(rdr *r, sf_part *p, int shadow, struct sf_upd_src *src) {
    int32_t bpp = rd_i32(r);
    p->w = rd_i32(r);
    p->h = rd_i32(r);
    int32_t packed = rd_i32(r);
    if (r->err || p->w < 0 || p->h < 0) return -1;
    p->bpp = shadow ? 1 : (bpp == 4 ? 4 : 8);
    p->stride = row_stride(p->bpp, p->w);
    long size = part_size(p);
    p->pixels = NULL;
    if (size == 0) return 0;

    uint32_t out_size, in_size = 0;
    if (packed) {
        const uint8_t *hdr = rd_take(r, SF_LZ_HEADER_SIZE);
        if (!hdr || !sf_lz_header(hdr, SF_LZ_HEADER_SIZE, &out_size, &in_size)) return -1;
    }
    if (src) {
        p->src = src;
        p->off = (uint32_t)(r->base + r->pos);
        p->in_size = in_size;
        rd_skip(r, packed ? (long)in_size : size);
        return r->err ? -1 : 0;
    }
    p->pixels = malloc((size_t)size);
    if (!p->pixels) return -1;
    if (!packed) return rd_bytes(r, p->pixels, size) ? 0 : -1;
    const uint8_t *in = rd_take(r, (long)in_size);
    if (!in) return -1;
    memset(p->pixels, 0, (size_t)size);
    return sf_lz_decode(in, in_size, p->pixels, (size_t)size) < 0 ? -1 : 0;
}

/* Takes `src` over (NULL = the pixels are read now). */
static int parse(sf_upd *u, rdr rd, uint8_t **win, struct sf_upd_src *src) {
    rdr r = rd;
    memset(u, 0, sizeof *u);
    u->src = src;

    const uint8_t *magic = rd_take(&r, 16);
    if (!magic) goto fail;
    if (!memcmp(magic, "UnitePatData", 12)) u->kind = SF_UPD_UNITE;
    else if (!memcmp(magic, "NJudgeUniPat", 12)) u->kind = SF_UPD_JUDGE;
    else if (!memcmp(magic, "ShadowLowPat", 12)) u->kind = SF_UPD_SHADOW;
    else goto fail;
    u->version = (magic[12] - '0') * 100 + (magic[13] - '0') * 10 + (magic[14] - '0');
    if (u->version < 0 || u->version > 3) goto fail;

    u->nparts = rd_i32(&r);
    if (r.err || u->nparts < 0) goto fail;
    if (u->version > 2) rd_i32(&r); /* total pixel bytes, a sizing hint */
    u->parts = calloc((size_t)u->nparts + 1, sizeof *u->parts);
    for (int i = 0; i < u->nparts; i++)
        if (read_part(&r, &u->parts[i], u->kind == SF_UPD_SHADOW, src)) goto fail;

    u->npatterns = rd_i32(&r);
    if (r.err || u->npatterns < 0) goto fail;
    if (u->version > 2) rd_i32(&r); /* total entries, a sizing hint */
    u->patterns = calloc((size_t)u->npatterns + 1, sizeof *u->patterns);
    for (int i = 0; i < u->npatterns; i++) {
        sf_pattern *pt = &u->patterns[i];
        pt->nentries = rd_i32(&r);
        if (r.err || pt->nentries < 0) goto fail;
        for (int k = 0; k < 4; k++) pt->rect[k] = rd_i32(&r);
        if (u->kind == SF_UPD_UNITE) {
            pt->unite = malloc(0xA8);
            if (!rd_bytes(&r, pt->unite, 0xA8)) goto fail;
        }
        pt->palette = u->version > 0 ? rd_i32(&r) : -1; /* the constructor leaves -1: a version 0 file has no default palette */
        pt->entries = calloc((size_t)pt->nentries + 1, sizeof *pt->entries);
        for (int k = 0; k < pt->nentries; k++) {
            sf_entry *e = &pt->entries[k];
            e->a = rd_i32(&r);
            e->part = rd_i32(&r);
            if (e->part < 0 || e->part >= u->nparts) e->part = -1;
            e->x = rd_i32(&r);
            e->y = rd_i32(&r);
            e->b = rd_i32(&r); /* palette offset */
            e->c = rd_i32(&r); /* x scale per mille */
            e->d = rd_i32(&r); /* y scale per mille */
        }
        if (r.err) goto fail;
    }

    u->npalettes = rd_i32(&r);
    if (r.err || u->npalettes < 0) goto fail;
    u->palettes = calloc((size_t)u->npalettes + 1, sizeof *u->palettes);
    for (int i = 0; i < u->npalettes; i++) {
        for (int c = 0; c < 256; c++) {
            const uint8_t *q = rd_take(&r, 4);
            if (!q) goto fail;
            u->palettes[i][c][0] = q[0];
            u->palettes[i][c][1] = q[1];
            u->palettes[i][c][2] = q[2];
            u->palettes[i][c][3] = 255;
        }
    }

    /* Optional trailer: one length-prefixed name per pattern. */
    if (u->version > 1) {
        for (int i = 0; i < u->npatterns; i++) {
            int32_t n = rd_i32(&r);
            if (r.err || n < 0) break;
            const uint8_t *s = rd_take(&r, n);
            if (!s) break;
            u->patterns[i].name = malloc((size_t)n + 1);
            memcpy(u->patterns[i].name, s, (size_t)n);
            u->patterns[i].name[n] = 0;
        }
    }
    *win = r.win;
    return 0;

fail:
    *win = r.win;
    sf_upd_free(u);
    return -1;
}

int sf_upd_parse(sf_upd *u, const uint8_t *data, long len) {
    uint8_t *win;
    return parse(u, (rdr){ .p = data, .len = len }, &win, NULL);
}

static int load_streamed(sf_upd *u, const char *path) {
    int rc = -1;
    memset(u, 0, sizeof *u);
    FILE *f = open_ahead(path, 0);
    if (!f) return -1;
    uint8_t *win = NULL;
    struct sf_upd_src *src = calloc(1, sizeof *src);
    if (src) src->path = malloc(strlen(path) + 1);
    if (src && src->path && src_keep(src, f)) {
        strcpy(src->path, path);
        rc = parse(u, (rdr){ .p = src->all, .len = src->size }, &win, src);
    } else if (src && src->path && (win = malloc(WINDOW))) {
        strcpy(src->path, path);
        rc = parse(u, (rdr){ .p = win, .f = f, .win = win, .cap = WINDOW }, &win, src);
    } else {
        src_free(src);
    }
    free(win);
    fclose(f);
    return rc;
}

int sf_upd_load(sf_upd *u, const char *path) {
    if (g_budget) return load_streamed(u, path);
    long len;
    uint8_t *data = sf_read_file(path, &len);
    if (!data) return -1;
    int rc = sf_upd_parse(u, data, len);
    free(data);
    return rc;
}

void sf_upd_free(sf_upd *u) {
    if (u->src) {
        int n = 0;
        for (int i = 0; i < g_nheld; i++) {
            if (g_held[i]->src == u->src) part_drop(g_held[i]);
            else g_held[n++] = g_held[i];
        }
        g_nheld = n;
        src_free(u->src);
    }
    if (u->parts)
        for (int i = 0; i < u->nparts; i++) free(u->parts[i].pixels);
    if (u->patterns)
        for (int i = 0; i < u->npatterns; i++) {
            free(u->patterns[i].entries);
            free(u->patterns[i].unite);
            free(u->patterns[i].name);
        }
    free(u->parts);
    free(u->patterns);
    free(u->palettes);
    memset(u, 0, sizeof *u);
}

int sf_part_pixel(const sf_part *p, int x, int y) {
    if (x < 0 || y < 0 || x >= p->w || y >= p->h || (!p->pixels && !sf_part_need(p))) return 0;
    /* rows are stored bottom-up, like a Windows DIB */
    const uint8_t *row = p->pixels + (long)(p->h - 1 - y) * p->stride;
    switch (p->bpp) {
    case 1: return (row[x >> 3] >> (7 - (x & 7))) & 1;
    case 4: return (x & 1) ? row[x >> 1] & 0x0F : row[x >> 1] >> 4;
    default: return row[x];
    }
}
