/* The rebuild's own save folder (src\game\saves.c; not in the original). */
#ifndef SAVES_H
#define SAVES_H

const char *savesDir(void);                 /* <exe dir>\Saves (RCCARSRE_SAVES overrides), created when needed */
const char *savesPlayersDir(void);          /* <Saves>\Players: the profiles (the original's PlayerPath) */
const char *savesGhostDir(void);            /* <Saves>\GhostRecords (the original's GhostPath) */
int savesMayWrite(const char *path);        /* 1 when path lies inside the Saves folder */
int savesMigratePlayers(void);              /* first start: the game's Players\*.scp copied (read only) */

#endif
