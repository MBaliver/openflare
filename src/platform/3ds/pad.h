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
int panel_touch(int x, int y); /* the key of what is at that point of the bottom screen, 0 = nothing; it looks pressed until (-1, -1) */
#endif
