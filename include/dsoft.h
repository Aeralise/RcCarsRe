/* DirectSound 8 on the rebuild's own mixer (src\sound\dsoft.c; Win32 builds, new code). */
#ifndef DSOFT_H
#define DSOFT_H

struct IDirectSound8;
struct SMBUF;
HRESULT dsoftCreate(struct IDirectSound8 **out);    /* in place of DirectSoundCreate8 */
int dsoftActive(void);                              /* the driver is ours */
struct SMBUF *dsoftVoice(void *buffer);             /* an IDirectSoundBuffer's voice in the mixer, NULL: not ours */

#endif
