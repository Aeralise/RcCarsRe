/* the native renderer (RC_NATIVE_RENDER): where a track's sun stands (src\native\nsun.c; not in the original) */
#ifndef NSUN_H
#define NSUN_H
#ifdef RC_NATIVE_RENDER

/* the level's sun: unit, towards it; 0 = not in use (Volumetrics=0 and Sky=0, ShadowDir=marker, no mark): the caller
 * does as before. nsunLevelDir: the level's own; nsunDir: a script's rc.sun while one is set */
int nsunLevelDir(float *d);
int nsunDir(float *d);
int nsunPlace(const float *eye, float *p);      /* the disc's place in the world for an eye; 0 as above */
void nsunLevel(void);                           /* a level is loaded, its model still in memory (may be called twice) */

/* the test aid RCCARSRE_SUNFIT=1 (once): the baked light's direction measured, logged ("sunfit: ...") */
void nsunSkyKeep(const char *name, const unsigned char *bgra, int w, int h);
void nsunFitAid(const float *eye);

#endif
#endif
