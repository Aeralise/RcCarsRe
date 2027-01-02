/* RcCarsRe's own version (not the original game's): the GitHub release's number. A network session only admits
 * players whose exe has the same version (net.c: the client sends it in its HELLO, the host in its session answer
 * and refuses a HELLO of another version), so it must change with every release.
 * 0.2.1 and older did not send it: they count as "0.2.1 or older". (0.2.2 was never released: the release after
 * 0.2.1 is 0.3.0, 2026-12-04; 0.3.1 the same day: added cars / tracks in network races changed the
 * session's messages; 0.3.2 2026-12-05: the weathers registered by mods; 0.3.3 2026-12-07: BoostNeedsThrottle, ResetReleasesGrab;
 * 0.3.4 the same day: the network fixes (results page, Esc, race messages, the lobby Mode row); 0.3.5 2026-12-10;
 * 0.4.0 2026-12-28: the native Direct3D 11 build (native renderer) becomes the released exe, Lua API 1.28, Steam names and pictures in network games;
 * 0.4.1 2027-01-02: the router's port opened by our own UPnP client, pause menu settings kept, rain / snow / shadow fixes, Lua API 1.29;
 * 0.4.2 2027-01-02: the internet list of games, the sound device opened again, no stalls from the log, Lua API 1.31.) */
#ifndef VERSION_H
#define VERSION_H

#define RCRE_VERSION "0.4.2"

#endif
