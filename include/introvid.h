/* The intro video of the SDL3 / Linux builds (src\game\introvid_sdl.c, pl_mpeg; new code, 2026-11-17): intro.c's
 * DirectShow part (0x4a1da0 - 0x4a2600) in those builds. */
#ifndef INTROVID_H
#define INTROVID_H

int vsdlInit(void);
int vsdlOpen(const char *path, int volCentiDb);     /* the file; the volume as IBasicAudio's (1/100 dB) */
int vsdlPlayPart(double start, double stop);        /* seconds; stop < 0: to the end */
int vsdlTick(void);                                 /* decode / show up to now; 1 when the part is over */
void vsdlSkip(void);
int vsdlDone(void);
void vsdlTerm(void);

#endif
