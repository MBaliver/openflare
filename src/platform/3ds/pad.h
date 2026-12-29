/* The 3DS buttons in the world: they act on the nearest thing, through a click where it stands. */
#ifndef PAD_H
#define PAD_H
enum { PAD_ACT = 1, PAD_TAKE, PAD_CAST };
/* Each tick. world: no window is open; else (x, y) is the corner of the 320 x 240 the bottom screen shows of it (map: the
 * circle pad stays the game's). The action whose button is held, 0 = none. */
int pad_world(int world, int x, int y, int map);
void pad_away(void); /* no world: the title's screens */
void pad_click(int x, int y, int button);
#endif
