/* Sprite pattern files: UnitePatData, NJudgeUniPat (.Njp/.njp), ShadowLowPat (.Sdw/.sdw).
 *
 * A file holds a pool of "parts" (small paletted bitmaps) and a list of
 * "patterns" (frames). A pattern is a list of entries, each placing one part
 * at an offset. Palettes are shared by the whole file. */
#ifndef SF_UPD_H
#define SF_UPD_H

#include <stdint.h>

enum sf_upd_kind { SF_UPD_UNITE = 1, SF_UPD_JUDGE = 2, SF_UPD_SHADOW = 4 };

typedef struct {
    int bpp;          /* 1 (shadow mask), 4 or 8 */
    int w, h;
    int stride;       /* bytes per row, 4-byte aligned */
    uint8_t *pixels;  /* stride * h bytes, NULL if empty, or not read yet when streamed (sf_part_need) */
    struct sf_upd_src *src; /* streamed: the file the pixels come from, else NULL */
    uint32_t off;     /* streamed: where they start in it */
    uint32_t in_size; /* streamed: packed bytes there, 0 = stored plain */
    uint32_t used;    /* streamed: the trim count at the last use */
} sf_part;

typedef struct {
    int32_t a;        /* flags: bit 30 / 31 mirror the part in x / y (8-bit parts; 0 in every shipped file) */
    int32_t part;     /* index into parts, -1 if none */
    int32_t x, y;
    int32_t b;        /* palette offset (added to the index, mod 256) */
    int32_t c, d;     /* x and y scale per mille (1000 = none) */
} sf_entry;

typedef struct {
    int nentries;
    sf_entry *entries;
    int32_t rect[4];  /* build rect */
    int32_t palette;  /* default palette (version > 0) */
    uint8_t *unite;   /* 0xA8 extra bytes, UnitePatData only */
    char *name;       /* version > 1, may be NULL */
} sf_pattern;

typedef struct {
    int kind;
    int version;
    int nparts;
    sf_part *parts;
    int npatterns;
    sf_pattern *patterns;
    int npalettes;
    uint8_t (*palettes)[256][4]; /* RGBA, A = 255 */
    struct sf_upd_src *src;      /* streamed files only */
} sf_upd;

/* Streaming, for machines with little memory: while `budget` is not 0, sf_upd_load keeps only a
 * file's index and each part's pixels are read when first needed. sf_upd_trim, called between two
 * pictures, frees the parts unused for longest until the pixels held fit the budget; nothing is
 * freed at any other time, so a pixel pointer stays good for the whole picture. One thread only.
 * Up to `keep` bytes of the files themselves, still packed, stay in memory: their parts need no read.
 * Set it before the first load. 0 (the default) reads whole files. */
void sf_upd_stream(long budget, long keep);
int sf_upd_streaming(void);
void sf_upd_trim(void);
void sf_upd_close(void); /* closes the files kept open; the next read opens its own again */

typedef struct { long bytes, peak, kept; long reads, read_bytes, errors; int parts; } sf_upd_stats;
void sf_upd_stream_stats(sf_upd_stats *out);

/* Parses a whole file held in memory. Returns 0 on success, -1 on error. */
int sf_upd_parse(sf_upd *u, const uint8_t *data, long len);
int sf_upd_load(sf_upd *u, const char *path);
void sf_upd_free(sf_upd *u);

/* Makes a part's pixels present and marks them used. Returns 0 if it has none (or they cannot be read). */
int sf_part_need(const sf_part *p);

/* Pixel value of a part, already unpacked (palette index, or 0/1 for masks). */
int sf_part_pixel(const sf_part *p, int x, int y);

#endif
