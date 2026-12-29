/* The worker threads of the native renderer's loading (RC_NATIVE_RENDER; new code, not in the original game): njobs.c. Shader
 * compiling, relief companions, a feature's start work. See research\reimpl\loading_stutter.md. */
#ifndef NJOBS_H
#define NJOBS_H

typedef void (*NJOBFN)(void *arg);

/* a set of jobs that is waited for as a whole; zeroed at the start */
typedef struct NJGROUP { volatile long left; } NJGROUP;

enum { NJ_HIGH, NJ_LOW };           /* the loading waits for it; the background (idle threads, few while a race runs) */

int njobsThreads(void);             /* the workers: the logical processors less two, 1 .. 24 */
void njobsPush(int prio, NJGROUP *g, NJOBFN fn, void *arg);     /* g may be NULL */
void njobsWait(NJGROUP *g);         /* until the group is done; the caller works on high jobs meanwhile */
int njobsDone(NJGROUP *g);
void njobsRace(int on);             /* a race runs: the background work takes at most two threads */
int njobsStop(int leave);           /* what is not started is dropped, what runs is waited for (the device goes); leave (the game
                                     * ends): not waited for, the number of jobs that still run */
int njobsLeft(void);                /* ... what the last njobsStop left */

#endif
