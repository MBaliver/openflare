#ifndef PLAY_GAMEDIR_H
#define PLAY_GAMEDIR_H

#include <stddef.h>

/* sfplay without arguments: moves to the user's settings folder, then finds the game (next to the program, the one chosen
 * before, or asks). 0 = `out` is a game folder with a Save/ that can be written, -1 = the player gave up. */
int gamedir_app_start(char *out, size_t n);

/* The project was called OpenSF up to v0.1.0. What a player has from then stays theirs: */
void oldname_adopt_files(void);           /* the working folder's opensf*.cfg become openflare*.cfg, unless those exist */
int oldname_own_save(const char *file);   /* is this file name (no folder) one of our own saves, openflare*.Ssv or opensf*.Ssv */

#endif
