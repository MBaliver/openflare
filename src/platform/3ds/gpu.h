/* The core's drawing on the 3DS's GPU: parts become pieces of a few texture pages. The game draws one 640 x 480 picture;
 * it is recorded and shown twice, the world on the top screen and all of it at half size on the bottom one. */
#ifndef SF_GPU_H
#define SF_GPU_H

typedef struct {
    int quads, batches;     /* of the last picture */
    int uploads;            /* parts turned into texture pieces in it */
    int dropped;            /* quads there was no room for, since the start */
    int pages, evictions;   /* pages in memory; pages emptied since the start */
    unsigned long long busy, wait; /* ticks from its first quad to the hand-over, without and only the wait for the GPU */
} gpu_stats;

/* `pages`: how many 1024 x 1024 pages (2 MB each) it may take; both: draw on the bottom screen too. 0 on success.
 * From here on the core's drawing on sf_blit_screen's surface comes here. */
int gpu_init(int pages, int both);
void gpu_stop(void); /* the program is being closed: the screens are gone, and waiting for their next picture would never end */
void gpu_exit(void);
/* Forgets every texture piece: call it when a pattern file has been freed. */
void gpu_forget(void);
/* Shows what was drawn since the last call: that rectangle of the picture on the top screen, without the windows and
 * texts when `world_only`. */
void gpu_present(int view_x, int view_y, int view_w, int view_h, int world_only);
/* The rectangle of the picture on the bottom screen, from the next gpu_present on. */
void gpu_bottom(int x, int y, int w, int h);
/* Or `n` pieces of the picture's interface there, over what SF_LAYER_PANEL has of it and under SF_LAYER_HAND; for the next gpu_present. */
void gpu_pieces(const short (*pieces)[8], int n, int whole); /* whole: of its world layer too; x, y, w, h on the screen; x, y, w, h in the picture */
void gpu_get_stats(gpu_stats *out);

#endif
