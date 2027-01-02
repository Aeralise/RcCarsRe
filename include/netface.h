/* modern: the network players' Steam names and pictures (src\net\netface.c). */
#ifndef NETFACE_H
#define NETFACE_H

#include "tex.h"

struct GMNETMSG;
struct PLAYER;

#define NETFACE_ID 0x22             /* the table message */

int netFaceName(char *utf8, int size);                  /* this player's Steam name, 0 none (or SteamProfile=0) */
int netFaceShown(const char *utf8, char *out, int size);    /* a name in the game's letters, 0: nothing is left */
int netFaceShownCp(unsigned cp, const char *in, char *out, int size);   /* ... from another code page's */
void netFaceText(unsigned cp, const char *in, int n, char *out, int size);  /* a chat text's n bytes, every letter kept */
unsigned langCodePage(void);        /* lang.c */
void netFaceBegin(const struct PLAYER *p);              /* the network game begins: no pictures but this player's */
void netFaceNew(int id);                                /* a player with that wire id has joined */
void netFaceFrame(float dt);
void netFaceMsg(const struct GMNETMSG *m);
void netFaceRacer(int car, int id);                     /* the race's car of that index is that player's */
TEXTURE *netFaceTexture(int car, int *steam);           /* its picture, NULL not (yet) there */

#endif
