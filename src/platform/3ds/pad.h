/* The 3DS buttons in the world: they act on the nearest thing, through a click where it stands. */
#ifndef PAD_H
#define PAD_H
enum { PAD_ACT = 1, PAD_TAKE, PAD_CAST };
/* Each tick. world: no window is open; else (x, y) is the corner of the 320 x 240 the bottom screen shows of it (map: the
 * circle pad stays the game's). The action whose button is held, 0 = none. */
int pad_world(int world, int x, int y, int map);
void pad_away(void); /* no world: the title's screens */
void pad_click(int x, int y, int button);
int pad_aimed(void); /* the C stick moved the arrow since the player last walked: A and Y are clicks where it is */

/* The bottom screen's game panel (play_ui.c). g_panel: the next picture has it, and touches are its own. */
enum { PANEL_TOP_W = 400, PANEL_TOP_Y = 48 }; /* the top screen: 640 x 384 of the picture, from that row on, on 400 x 240 */
extern int g_panel;
/* A window's page on the bottom screen (play_ui.c): pieces of the window in the picture, put together again for 320 x 240.
 * A touch is the mouse where that spot stands in the picture, so the windows' own rules answer it. */
typedef struct { short x, y, w, h, sx, sy, sw, sh; } page_tile; /* on the screen; in the picture */
enum { PAGE_NONE, PAGE_BAG, PAGE_SHELF, PAGE_SPECIAL, PAGE_SHEET, PAGE_MAGIC, PAGE_MISSIONS, PAGE_MISSION, PAGE_MENU, PAGE_OPTIONS, PAGE_ASK, PAGE_GATE };
extern int g_page;                /* the page the next picture has */
extern int g_page_hand;           /* an item is in the hand */
extern int g_page_x, g_page_y;    /* the finger or the arrow, on the bottom screen */
extern int g_page_arrow;          /* it is the arrow */
const page_tile *page_tiles(int *n);
enum { PAGE_AT_MOUSE = 1, PAGE_AT_FLIP, PAGE_AT_CLOSE };
int page_at(int x, int y, int *mx, int *my); /* what is there; for PAGE_AT_MOUSE, where that is in the picture */
void page_flip(void);             /* the other one of two open windows */

int panel_touch(int x, int y); /* the key of what is at that point of the bottom screen, 0 = nothing; it looks pressed until (-1, -1) */
#endif
