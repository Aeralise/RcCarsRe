/* The command line tokenizer of the console and script commands (0x418a20 - 0x418b3f): a copy of the line, then
 * one word after the other: blanks skipped, a word ends at a blank or the line's end, a quoted one at its closing
 * quote (kept or dropped). One line at a time, like the original's two globals. */
#include <ctype.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"

static char *s_line;                /* 0x70c9b8 */
static char *s_pos;                 /* 0x70c9b4 */

/* @ 0x418a20 */
int tioCmdBegin(const char *line)
{
    size_t n;
    if (!line)
        return 0;
    n = strlen(line) + 1;
    if (!(s_line = (char *)memAlloc(n)))       /* 0x402b00 _strdup */
        return 0;
    memcpy(s_line, line, n);
    s_pos = s_line;
    return 1;
}

/* @ 0x418a50 */
void tioCmdEnd(void)
{
    memFree(s_line);
    s_line = NULL;
    s_pos = NULL;
}

/* @ 0x418a70  the next word into out (size bytes with the zero); strip: a quoted word without its quotes.
 * 0: none left */
int tioCmdToken(char *out, int size, int strip)
{
    int n = 0, quoted = 0;
    if (!s_pos)
        return 0;
    while (isspace((unsigned char)*s_pos))
        s_pos++;
    if (!*s_pos)
        return 0;
    if (*s_pos == '"') {
        quoted = 1;
        if (!strip)
            out[n++] = '"';
        s_pos++;
    }
    for (;; s_pos++) {
        char c = *s_pos;
        if (quoted && !c)                       /* the original runs past an unclosed quote */
            break;
        if (quoted ? c == '"' : (signed char)c <= ' ') {
            if (quoted) {
                if (!strip && n < size - 1)
                    out[n++] = c;
                s_pos++;
            }
            break;
        }
        if (n < size - 1)
            out[n++] = c;
    }
    out[n] = 0;
    return 1;
}
