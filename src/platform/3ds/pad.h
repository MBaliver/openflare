/* The 3DS buttons in the world: they act on the nearest thing, through a click where it stands. */
#ifndef PAD_H
#define PAD_H
enum { PAD_ACT = 1, PAD_TAKE, PAD_CAST };
/* Each tick. world: no window is open; else (x, y) is the corner of the 320 x 240 the bottom screen shows of it (x < 0: all of it). The action whose button is held, 0 = none. */
int pad_world(int world, int x, int y);
void pad_away(void); /* no world: the title's screens */
void pad_click(int x, int y, int button);
int pad_aimed(void); /* the C stick moved the arrow since the player last walked: A and Y are clicks where it is */

/* The bottom screen's game panel (play_ui.c). g_panel: the next picture has it, and touches are its own. */
enum { PANEL_TOP_W = 400, PANEL_TOP_Y = 48 }; /* the top screen: 640 x 384 of the picture, from that row on, on 400 x 240 */
extern int g_panel;
/* A window's page on the bottom screen (play_ui.c): pieces of the window in the picture, put together again for 320 x 240.
 * A touch is the mouse where that spot stands in the picture, so the windows' own rules answer it. */
typedef struct { short x, y, w, h, sx, sy, sw, sh; } page_tile; /* on the screen; in the picture */
enum { PAGE_NONE, PAGE_BAG, PAGE_SHELF, PAGE_SPECIAL, PAGE_SHEET, PAGE_MAGIC, PAGE_MISSIONS, PAGE_MISSION, PAGE_MENU, PAGE_OPTIONS, PAGE_ASK, PAGE_GATE,
       PAGE_HELP, PAGE_CARD, PAGE_DYE, PAGE_TALK, PAGE_TITLE, PAGE_SAVES, PAGE_DELETE, PAGE_SEX }; /* from PAGE_TALK on the D-pad chooses and A is Enter: no arrow */
extern int g_page;                /* the page the next picture has */
extern int g_page_hand;           /* an item is in the hand */
extern int g_page_x, g_page_y;    /* the finger or the arrow, on the bottom screen */
extern int g_page_arrow;          /* it is the arrow (1) or the D-pad's frame (2) */
const page_tile *page_tiles(int *n);
enum { PAGE_AT_MOUSE = 1, PAGE_AT_FLIP, PAGE_AT_CLOSE };
extern int g_pages;               /* the title's screens have pages too: always on the 3DS, for a preview elsewhere */
void pad_top(int y);              /* the next picture: the top screen shows all of it from that row on, not the world */
int page_at(int x, int y, int *mx, int *my); /* what is there; for PAGE_AT_MOUSE, where that is in the picture */
void page_flip(void);             /* the other one of two open windows */
int page_steps(void);             /* the D-pad goes from cell to cell here, */
void page_step(int dx, int dy);   /* with this */
int page_plate(int x, int y);     /* a long touch there is a press too */
int page_next(void);              /* the key of the window L goes to, 0 = page_flip */
int page_uses(void);              /* what it is on is an item that A uses or wears */

extern int g_pad_r;
int panel_map(void); /* the map is open on it */
void panel_drag(int dx, int dy); /* the finger moved on it: the map goes along */
int panel_touch(int x, int y); /* the key of what is at that point of the bottom screen, 0 = nothing; it looks pressed until (-1, -1) */
#endif
