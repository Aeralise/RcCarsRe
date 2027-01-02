/* src\sound\sndwatch.c: how often Windows' default playback device has changed since the start */
#ifndef SNDWATCH_H
#define SNDWATCH_H

void sndWatchStart(void);
void sndWatchStop(void);
int sndWatchChanges(void);

#endif
