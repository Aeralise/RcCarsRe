/* Modern ([Controls] Gamepad, not in the original): the Sony pads' HID reports, written for this rebuild from the
 * pads' public report layouts (no library): the DualShock 4 (Sony 054c:05c4 / 09cc, the wireless adapter 0ba0) and
 * the DualSense (054c:0ce6, the Edge 0df2), over USB and Bluetooth. Pure functions (harness\inptest.c tests them
 * with made-up reports); the device I/O is in src\modern\gamepad.c.
 *
 * Input:
 *   DS4 USB 0x01 (64 bytes) and Bluetooth 0x01 (the reduced report before the full mode is asked for) from byte 1,
 *   Bluetooth 0x11 (78 bytes) from byte 3: LX LY RX RY, buttons (hat in the low nibble, Square Cross Circle
 *   Triangle), buttons (L1 R1 L2 R2 Share Options L3 R3), buttons (PS, touch pad click), L2, R2.
 *   DualSense USB 0x01 (64 bytes) from byte 1, Bluetooth 0x31 (78 bytes) from byte 2: LX LY RX RY L2 R2, a
 *   counter, the three button bytes (as the DS4's, the third with Mute); its Bluetooth 0x01 (the simple report)
 *   is laid out as the DS4's.
 * Output:
 *   DS4 USB 0x05 (32 bytes): flags 0x07 (motors, light bar, flash), the light motor, the heavy motor, R G B.
 *   DS4 Bluetooth 0x11 (78 bytes): 0xc0 | the poll interval 4, flags 0x07 at byte 3, the motors from byte 6, then
 *   R G B; the CRC-32 of 0xa2 and the first 74 bytes in the last four.
 *   DualSense USB 0x02 (the common part from byte 1), Bluetooth 0x31 (a sequence number << 4, 0x10, the common part
 *   from byte 3, the CRC-32 as above): valid flags 0 (vibration, haptics select, right / left trigger effect),
 *   valid flags 1 (light bar, player LEDs), the light and the heavy motor, the right trigger's effect at + 10 and the
 *   left's at + 21 (11 bytes each), valid flags 2 at + 38 (the light bar's setup), the setup at + 41, the player LEDs
 *   at + 43, R G B at + 44. */
#include <math.h>
#include <string.h>
#include "gamepad.h"
#include "inflate.h"

int padHidKind(unsigned short vid, unsigned short pid)
{
    if (vid != 0x054c)
        return 0;
    if (pid == 0x05c4 || pid == 0x09cc || pid == 0x0ba0)
        return PADHID_DS4;
    if (pid == 0x0ce6 || pid == 0x0df2)
        return PADHID_DUALSENSE;
    return 0;
}

static float stick(unsigned char b)
{
    float v = ((float)b - 128.0f) / 127.0f;
    return v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
}

/* the three button bytes of both pads */
static unsigned buttons(unsigned char b0, unsigned char b1, unsigned char b2, int *dpad)
{
    unsigned b = 0;
    int hat = b0 & 0x0f;
    *dpad = hat < 8 ? hat : -1;
    if (b0 & 0x10) b |= PADB_X;             /* Square */
    if (b0 & 0x20) b |= PADB_A;             /* Cross */
    if (b0 & 0x40) b |= PADB_B;             /* Circle */
    if (b0 & 0x80) b |= PADB_Y;             /* Triangle */
    if (b1 & 0x01) b |= PADB_LB;            /* L1 */
    if (b1 & 0x02) b |= PADB_RB;            /* R1 */
    if (b1 & 0x10) b |= PADB_BACK;          /* Share / Create */
    if (b1 & 0x20) b |= PADB_START;         /* Options */
    if (b1 & 0x40) b |= PADB_LS;            /* L3 */
    if (b1 & 0x80) b |= PADB_RS;            /* R3 */
    if (b2 & 0x01) b |= PADB_GUIDE;         /* PS */
    if (b2 & 0x02) b |= PADB_PAD;           /* the touch pad's click */
    if (b2 & 0x04) b |= PADB_MUTE;          /* (DualSense) Mute */
    return b;
}

/* the DS4 layout from byte o: sticks, three button bytes, L2, R2 */
static void ds4Layout(const unsigned char *r, PADSTATE *out)
{
    out->lx = stick(r[0]), out->ly = stick(r[1]), out->rx = stick(r[2]), out->ry = stick(r[3]);
    /* (the third byte's upper six bits are the DS4's report counter, not buttons: only PS and the touch pad's click;
     * found 2026-11-15 in the raw reports - the counter's bit 2 was taken as Mute and flickered) */
    out->buttons = buttons(r[4], r[5], (unsigned char)(r[6] & 0x03), &out->dpad);
    out->lt = (float)r[7] / 255.0f;
    out->rt = (float)r[8] / 255.0f;
}

/* an input report into the state; 0 when it is not one of the pad's input reports */
int padHidParse(int kind, int bt, const unsigned char *rep, int len, PADSTATE *out)
{
    memset(out, 0, sizeof(*out));
    out->dpad = -1;
    if (!rep || len < 10)
        return 0;
    if (kind == PADHID_DS4) {
        if (rep[0] == 0x01) {               /* USB, or Bluetooth's reduced report */
            ds4Layout(rep + 1, out);
            return 1;
        }
        if (rep[0] == 0x11 && len >= 12) {  /* Bluetooth */
            ds4Layout(rep + 3, out);
            return 1;
        }
        return 0;
    }
    if (kind == PADHID_DUALSENSE) {
        const unsigned char *r;
        if (rep[0] == 0x01 && bt) {         /* Bluetooth's simple report: the DS4's layout */
            ds4Layout(rep + 1, out);
            return 1;
        }
        if (rep[0] == 0x01 && len >= 11)
            r = rep + 1;                    /* USB */
        else if (rep[0] == 0x31 && len >= 12)
            r = rep + 2;                    /* Bluetooth */
        else
            return 0;
        out->lx = stick(r[0]), out->ly = stick(r[1]), out->rx = stick(r[2]), out->ry = stick(r[3]);
        out->lt = (float)r[4] / 255.0f;
        out->rt = (float)r[5] / 255.0f;
        out->buttons = buttons(r[7], r[8], r[9], &out->dpad);
        return 1;
    }
    return 0;
}

static unsigned char byte01(float v)
{
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    return (unsigned char)(v * 255.0f + 0.5f);
}

/* the CRC-32 of the Bluetooth output reports: 0xa2 (the HID output header) and the report's bytes */
static void btCrc(unsigned char *buf, int len)
{
    static const unsigned char hdr = 0xa2;
    unsigned crc = infCrc32(0, &hdr, 1);
    crc = infCrc32(crc, buf, (size_t)(len - 4));
    buf[len - 4] = (unsigned char)crc;
    buf[len - 3] = (unsigned char)(crc >> 8);
    buf[len - 2] = (unsigned char)(crc >> 16);
    buf[len - 1] = (unsigned char)(crc >> 24);
}

/* the output report for the motors, the light bar and (DualSense) the triggers in the pad's output report length
 * size (HIDP_CAPS; WriteFile takes exactly that many bytes, the rest zero), or 0 when size is shorter than the
 * report (DS4 32 / 78, DualSense 48 / 78 bytes over USB / Bluetooth) */
int padHidOutput(int kind, int bt, const PADOUT *o, unsigned seq, unsigned char *buf, int size)
{
    int len;
    if (kind == PADHID_DS4) {
        len = bt ? 78 : 32;
        if (size < len)
            return 0;
        memset(buf, 0, (size_t)size);
        if (bt) {
            buf[0] = 0x11;
            buf[1] = 0xc0 | 0x04;           /* HID + CRC, the poll interval */
            buf[3] = 0x07;
            buf[6] = byte01(o->high);
            buf[7] = byte01(o->low);
            buf[8] = o->r, buf[9] = o->g, buf[10] = o->b;
            btCrc(buf, 78);
            return size;                    /* (the rest of the pad's report length zero, as hidapi pads it) */
        }
        buf[0] = 0x05;
        buf[1] = 0x07;
        buf[2] = 0x04;
        buf[4] = byte01(o->high);
        buf[5] = byte01(o->low);
        buf[6] = o->r, buf[7] = o->g, buf[8] = o->b;
        return size;
    }
    if (kind == PADHID_DUALSENSE) {
        unsigned char *c;
        len = bt ? 78 : 48;
        if (size < len)
            return 0;
        memset(buf, 0, (size_t)size);
        if (bt) {
            buf[0] = 0x31;
            buf[1] = (unsigned char)((seq & 0x0f) << 4);
            buf[2] = 0x10;
            c = buf + 3;
        } else {
            buf[0] = 0x02;
            c = buf + 1;
        }
        /* the vibration (compatible) and haptics select: the coils as rumble motors. Left out (noVib, PadHaptics)
         * while the motors stay at 0, so the coils are not held by the rumble emulation and take report 0x32 */
        c[0] = o->noVib ? 0 : 0x01 | 0x02;
        c[2] = byte01(o->high);
        c[3] = byte01(o->low);
        if (o->triggers) {
            c[0] |= 0x04 | 0x08;
            memcpy(c + 10, o->trigR, 11);
            memcpy(c + 21, o->trigL, 11);
        }
        if (o->light) {
            c[1] |= 0x04;                   /* the light bar */
            c[44] = o->r, c[45] = o->g, c[46] = o->b;
        }
        if (o->playerLeds || o->ledsOff) {
            c[1] |= 0x10;                   /* the player indicator */
            c[43] = (unsigned char)(o->ledsOff ? 0 : o->playerLeds);
        }
        if (o->first) {
            c[38] = 0x02;                   /* the light bar's setup: the start-up light fades out */
            c[41] = 0x02;
        }
        /* (PadSpeaker, USB only) the audio stream's right channel to the built-in speaker: valid flags 0 0x20 the speaker's
         * volume (+ 5, 0x64) and 0x80 the audio control (+ 7, bits 4 .. 5 the output path, 3 the speaker), valid flags 1
         * 0x80 the audio control 2 (+ 37, bits 0 .. 2 the speaker's gain). The layout is the public one of the Linux
         * hid-playstation driver, written from memory: not checked on a real pad */
        if (o->speaker && !bt) {
            c[0] |= 0x20 | 0x80;
            c[1] |= 0x80;
            c[5] = 0x64;
            c[7] = 0x30;
            c[37] = 0x02;
        }
        if (bt) {
            btCrc(buf, 78);
            return size;                    /* (the rest of the pad's report length zero, as hidapi pads it) */
        }
        return size;
    }
    return 0;
}

/* the report that hands the pad back when the game ends (user report 2026-11-15: after the quit the DualSense's
 * triggers stayed stiff and the light bar kept the game's colour): the motors 0; both trigger effects mode 0x05
 * (no resistance, the mode gamepad.c already sends for "off"), with their valid flags (DualSense flags 0: 0x04 right,
 * 0x08 left; 0x01 / 0x02 the vibration); the light bar (flags 1: 0x04) in the colour the pads show without a game
 * driving them - no report bit gives the light bar back to the system, so the default blue: DualShock 4 0 0 64,
 * DualSense 0 0 128 (the defaults of the Linux hid-playstation driver); the DualSense player LEDs (flags 1: 0x10)
 * none, as Windows leaves them; the DS4's flash 0. Bluetooth reports with their CRC as padHidOutput's. */
int padHidResetOutput(int kind, int bt, unsigned seq, unsigned char *buf, int size)
{
    PADOUT o;
    memset(&o, 0, sizeof(o));
    o.light = 1;
    o.b = kind == PADHID_DS4 ? 0x40 : 0x80;
    o.triggers = 1;
    o.trigR[0] = 0x05;
    o.trigL[0] = 0x05;
    o.ledsOff = 1;
    return padHidOutput(kind, bt, &o, seq, buf, size);
}

/* The DualSense's trigger effects (the 11 bytes at + 10 / + 21 of the output report). The modes 0x01 (a simple
 * resistance, Lua's rc.triggers) and 0x05 (off) were here before; 0x21, 0x25 and 0x26 follow the community's published
 * description of the effects (Nielk1's TriggerEffectGenerator, MIT; written here anew): ten zones along
 * the travel, a mask of the active ones in bytes 1 .. 2, for a force per zone three bits each (0 = 1 .. 7 = 8) from
 * byte 3 on, little-endian. 0x25: the bits of the start and the end zone, byte 3 the force - 1. 0x26: byte 9 the
 * frequency in Hz. Not checked against a real pad by this code's tests (tools\padfxtest.c checks the bytes). */
void padTrigOff(unsigned char *o)
{
    memset(o, 0, 11);
    o[0] = 0x05;
}

static int trigZones(unsigned char *o, int mode, const int *zones)
{
    unsigned mask = 0, f = 0;
    int i;
    memset(o, 0, 11);
    for (i = 0; i < 10; i++)
        if (zones[i] > 0) {
            mask |= 1u << i;
            f |= (unsigned)((zones[i] > 8 ? 8 : zones[i]) - 1) << (3 * i);
        }
    if (!mask) {
        padTrigOff(o);
        return 0;
    }
    o[0] = (unsigned char)mode;
    o[1] = (unsigned char)mask, o[2] = (unsigned char)(mask >> 8);
    o[3] = (unsigned char)f, o[4] = (unsigned char)(f >> 8), o[5] = (unsigned char)(f >> 16);
    o[6] = (unsigned char)(f >> 24);
    return 1;
}

void padTrigFeedback(unsigned char *o, const int *zones)
{
    trigZones(o, 0x21, zones);
}

void padTrigWeapon(unsigned char *o, int start, int end, int strength)
{
    unsigned mask;
    padTrigOff(o);
    if (strength <= 0)
        return;
    start = start < 2 ? 2 : start > 7 ? 7 : start;
    end = end <= start ? start + 1 : end > 8 ? 8 : end;
    mask = 1u << start | 1u << end;
    o[0] = 0x25;
    o[1] = (unsigned char)mask, o[2] = (unsigned char)(mask >> 8);
    o[3] = (unsigned char)((strength > 8 ? 8 : strength) - 1);
}

void padTrigVibration(unsigned char *o, const int *zones, int hz)
{
    if (hz > 0 && trigZones(o, 0x26, zones))
        o[9] = (unsigned char)(hz > 255 ? 255 : hz);
    else
        padTrigOff(o);
}

/* The DualSense's voice-coil haptics over Bluetooth ([Controls] PadHaptics, src\modern\padspk.c). The protocol knowledge
 * is from SAxense by egormanga / Sdore (https://github.com/egormanga/SAxense, MPL-2.0, https://apps.sdore.me/SAxense;
 * the first public description of it), written here anew: report 0x32 of 142 bytes - the id, a byte of tag / sequence
 * (0 in SAxense), packet 0x11 (header 0x91: id | the "sized" bit 0x80, length 7: FE 00 00 00 00 FF and a counter that
 * goes up by one every report), packet 0x12 (header 0x92, length 64: 32 frames of signed 8-bit stereo PCM at
 * 3000 Hz), zeros up to byte 137, then the CRC-32 of 0xa2 and bytes 0 .. 137 at 138 .. 141 (little-endian). One report
 * every 64 / (3000 x 2) s = 10.67 ms. The pad's output report length (547 over Bluetooth) is filled with zeros.
 * Until 2026-12-29 the CRC stood at 137 (SAxense's REPORT_SIZE 141 does not count the id: its struct is the id, 137 bytes and
 * the CRC), so the pad threw every report away. The sizes agree with the pad's other reports: 0x31 is 78 bytes, each next one
 * 64 more, 0x32 142 .. 0x39 547, the output length Windows names.
 * Felt on a real pad over Bluetooth on 2026-12-29 (tools\padtest.c; WriteFile with 547 or 142 bytes, not HidD_SetOutputReport).
 * pcm: 64 bytes (32 frames, left / right); returns the length written, 0 when size is short. */
int padHidHapticsReport(unsigned char counter, const signed char *pcm, unsigned char *buf, int size)
{
    if (size < 142)
        return 0;
    memset(buf, 0, (size_t)size);
    buf[0] = 0x32;
    buf[1] = 0x00;
    buf[2] = 0x80 | 0x11;
    buf[3] = 7;
    buf[4] = 0xfe;
    buf[9] = 0xff;
    buf[10] = counter;
    buf[11] = 0x80 | 0x12;
    buf[12] = 64;
    memcpy(buf + 13, pcm, 64);
    {
        static const unsigned char hdr = 0xa2;
        unsigned crc = infCrc32(infCrc32(0, &hdr, 1), buf, 138);
        buf[138] = (unsigned char)crc;
        buf[139] = (unsigned char)(crc >> 8);
        buf[140] = (unsigned char)(crc >> 16);
        buf[141] = (unsigned char)(crc >> 24);
    }
    return size;
}

/* a stick's axis with the dead zone (as DirectInput's DIPROP_DEADZONE: 0 inside, the rest stretched to the full
 * range) in DirectInput's -10000 .. 10000 */
static long axisDI(float v, float dz)
{
    float a = fabsf(v);
    long r;
    if (a <= dz)
        return 0;
    a = (a - dz) / (1.0f - dz);
    if (a > 1.0f)
        a = 1.0f;
    r = (long)(a * 10000.0f + 0.5f);
    return v < 0.0f ? -r : r;
}

/* the pad as the DIJOYSTATE the original's joystick reads (0x49ba40): the left stick X / Y, the right stick Rx / Ry,
 * LT / RT the sliders 0 / 1, the D-pad POV 0, the buttons in the Xbox order */
void padToJoyState(const PADSTATE *p, float deadZone, INPJOYSTATE *s)
{
    float tdz = deadZone < 0.1f ? deadZone : 0.1f;
    int i;
    memset(s, 0, sizeof(*s));
    s->lX = axisDI(p->lx, deadZone);
    s->lY = axisDI(p->ly, deadZone);
    s->lRx = axisDI(p->rx, deadZone);
    s->lRy = axisDI(p->ry, deadZone);
    s->slider[0] = axisDI(p->lt, tdz);
    s->slider[1] = axisDI(p->rt, tdz);
    s->pov[0] = p->dpad >= 0 && p->dpad < 8 ? (unsigned long)p->dpad * 4500u : 0xffffffffu;
    s->pov[1] = s->pov[2] = s->pov[3] = 0xffffffffu;
    for (i = 0; i < 13; i++)
        if (p->buttons & (1u << i))
            s->button[i] = 0x80;
}
