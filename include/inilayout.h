/* The layout of RcCarsRe.ini (new code, not in the original; 2026-12-29, src\modern\inilayout.c): which section a key
 * lives in, its default and the short description written behind its value. */
#ifndef INILAYOUT_H
#define INILAYOUT_H

/* the section of a key ("Modern" for one that is not in the table) */
const char *iniLayoutSection(const char *key);
/* 0: the key belongs to a renderer this exe does not have (it is read, but never written into the file) */
int iniLayoutWritten(const char *key);
/* brings the file into the layout: every key in its section with its description, the values as they are, missing keys
 * with their defaults, unknown keys kept at the end; the old file stays as <path>.old. Returns 1 when it was rewritten,
 * 0 when nothing had to be done, -1 when it could not be written (the old file is untouched then).
 * create: 0 = a missing file stays missing */
void *iniLayoutLock(void);          /* the file is this instance's until iniLayoutUnlock */
void iniLayoutUnlock(void *lock);
int iniLayoutUpdate(const char *path, int create);

#endif
