/* The chat console '&CHA' and the race's automatic chat lines (src\game\chat.c; 0x4ad250, 0x4ad370 ..). */
#ifndef CHAT_H
#define CHAT_H

struct GMPADDR;

void chatLine(int prio, unsigned id, ...);                  /* 0x4ad250: the language string `id` is the format */
int chatGate(int carType, int forAi, int forPlayer);        /* 0x4a4dc0 (car data + 0x50 as carType) */
int chatCreate(void);                                       /* the '&CHA' 0x2719 part of 0x4a5f60 */
void chatDestroy(void);
int chatSetPrior(struct GMPADDR *a, int prior);             /* 0x4adb10 */
struct FONT;
int chatSetupWidget(struct GMPADDR *a, int prior, struct FONT *font, unsigned fontFlags, int messages, int lines,
                    unsigned flags, float life, int framed);    /* 0x4ad950 (a widget made by a screen) */
void chatStoreNet(const void *data, unsigned size, const void *sender);         /* G_IF 0x3ef (0x4dd530 -> 0x4adcf0) */
void chatClearStore(void);
void chatLocal(const char *text, unsigned colour);          /* modern: a line on this machine only */
void chatShowHistory(void);                                 /* modern: the last lines again (race chat) */                                  /* 0x4addf0 */
int chatSend(int prio, int split, int colour, const char *fmt, ...);    /* 0x4ad2e0 */
unsigned chatColourOf(int i);                               /* 0x4e8850: a network player's chat colour */
extern struct GMPADDR *g_chatRace;                          /* 0x149afc4 */

#endif
