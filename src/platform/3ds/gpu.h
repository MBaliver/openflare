/* The core's drawing on the 3DS's GPU: parts become pieces of a few texture pages, quads go out in batches. */
#ifndef SF_GPU_H
#define SF_GPU_H

typedef struct {
    int quads, batches;     /* of the last picture */
    int uploads;            /* parts turned into texture pieces in it */
    int dropped;            /* quads it had no room for */
    int pages, evictions;   /* pages in memory; pages emptied since the start */
} gpu_stats;

/* `pages`: how many 1024 x 1024 pages (2 MB each) it may take. 0 on success. */
int gpu_init(int pages);
void gpu_exit(void);
/* Forgets every texture piece: call it when a pattern file has been freed. */
void gpu_forget(void);

/* One picture on the top screen, `view_w` x `view_h` of the game's pixels spread over it. The core's sf_draw_*
 * calls go between the two. */
void gpu_begin(int view_w, int view_h);
void gpu_end(void);
void gpu_get_stats(gpu_stats *out);

#endif
