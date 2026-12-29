/* The 3DS buttons in the world: they act on the nearest thing, through a click where it stands. */
#ifndef PAD_H
#define PAD_H
enum { PAD_ACT = 1, PAD_TAKE, PAD_CAST };
int pad_world(int world); /* each tick: 1 = no window is open. The action whose button is held, 0 = none */
void pad_click(int x, int y, int button);
#endif
