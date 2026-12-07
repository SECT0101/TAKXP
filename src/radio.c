/* TAK98 - packet radio: KISS framing, AX.25 UI frames, compact TAK98 CoT. Portable.
 *
 * Compact messages (plain text, never encrypted - fine for amateur use):
 *   T98S|uid|callsign|lat|lon|team|role|course|speed          position (SA)
 *   T98C|msgid|uid|callsign|toUid or *|text                    chat
 *   T98M|uid|type|lat|lon|name|creatorUid                      marker
 *   T98A|uid|callsign|type|lat|lon                             alert (type b-a-o-can = cancel)
 *   T98D|uid                                                   delete marker
 * A frame whose info starts with "<" is treated as full CoT XML.
 */
#include "portable.h"

#define FEND  0xC0
#define FESC  0xDB
#define TFEND 0xDC
#define TFESC 0xDD

/* "CALL-SSID" -> 7 address bytes */
static int ax_addr(const char *s, unsigned char *o, int last, int cmd)
{
    int i, n = 0, ssid = 0;
    const char *d = strchr(s, '-');
    int len = d ? (int)(d - s) : (int)strlen(s);
    for (i = 0; i < 6; i++) {
        char c = i < len ? s[i] : ' ';
        if (c >= 'a' && c <= 'z') c -= 32;
        o[n++] = (unsigned char)(c << 1);
    }
    if (d) ssid = atoi(d + 1) & 15;
    o[6] = (unsigned char)(0x60 | (ssid << 1) | (cmd ? 0x80 : 0) | (last ? 1 : 0));
    return 7;
}

static int kiss_put(unsigned char *out, int n, int max, unsigned char c)
{
    if (c == FEND) { if (n + 2 > max) return -1; out[n++] = FESC; out[n++] = TFEND; }
    else if (c == FESC) { if (n + 2 > max) return -1; out[n++] = FESC; out[n++] = TFESC; }
    else { if (n + 1 > max) return -1; out[n++] = c; }
    return n;
}

int kiss_frame(const char *src, const char *dst, const char *path, const unsigned char *info, int ilen,
               unsigned char *out, int outMax)
{
    unsigned char hdr[7 * 10 + 2];
    int h = 0, n = 0, i, ndigi = 0;
    char digi[8][12];
    if (path && path[0]) {                     /* "WIDE1-1,WIDE2-1" */
        const char *p = path;
        while (*p && ndigi < 8) {
            int k = 0;
            while (*p && *p != ',' && k < 11) digi[ndigi][k++] = *p++;
            digi[ndigi][k] = 0;
            if (k) ndigi++;
            if (*p == ',') p++;
        }
    }
    h += ax_addr(dst, hdr + h, 0, 1);
    h += ax_addr(src, hdr + h, ndigi == 0, 0);
    for (i = 0; i < ndigi; i++) h += ax_addr(digi[i], hdr + h, i == ndigi - 1, 0);
    hdr[h++] = 0x03;                           /* UI */
    hdr[h++] = 0xF0;                           /* no layer 3 */
    if (outMax < 4) return -1;
    out[n++] = FEND;
    out[n++] = 0x00;                           /* port 0, data frame */
    for (i = 0; i < h; i++) if ((n = kiss_put(out, n, outMax - 1, hdr[i])) < 0) return -1;
    for (i = 0; i < ilen; i++) if ((n = kiss_put(out, n, outMax - 1, info[i])) < 0) return -1;
    out[n++] = FEND;
    return n;
}

int kiss_feed(KISSDEC *k, unsigned char c, unsigned char **frame, int *flen)
{
    if (c == FEND) {
        int ready = k->in && k->len > 1 && (k->buf[0] & 0x0F) == 0;     /* data frame */
        if (ready) { *frame = k->buf + 1; *flen = k->len - 1; }
        k->len = 0; k->esc = 0; k->in = 1;
        return ready;
    }
    if (!k->in) return 0;
    if (k->esc) {
        c = c == TFEND ? FEND : c == TFESC ? FESC : c;
        k->esc = 0;
    } else if (c == FESC) { k->esc = 1; return 0; }
    if (k->len < (int)sizeof k->buf) k->buf[k->len++] = c;
    return 0;
}

static void ax_name(const unsigned char *a, char *out)
{
    int i, k = 0, ssid = (a[6] >> 1) & 15;
    for (i = 0; i < 6; i++) { char c = (char)(a[i] >> 1); if (c != ' ') out[k++] = c; }
    if (ssid) k += sprintf(out + k, "-%d", ssid);
    out[k] = 0;
}

int ax25_parse(const unsigned char *f, int n, char *src, char *dst, const unsigned char **info, int *ilen)
{
    int p = 14;
    if (n < 16) return 0;
    ax_name(f, dst);
    ax_name(f + 7, src);
    if (!(f[13] & 1)) {                        /* digipeaters */
        while (p + 7 <= n) { p += 7; if (f[p - 1] & 1) break; }
    }
    if (p + 2 > n || f[p] != 0x03 || f[p + 1] != 0xF0) return 0;
    *info = f + p + 2;
    *ilen = n - p - 2;
    return 1;
}

static int split(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s;
    while (*s && n < max) { if (*s == '|') { *s = 0; f[n++] = s + 1; } s++; }
    return n;
}

int radio_parse(const char *info, int ilen, EVT *e, char *msgid, int midn)
{
    char buf[600], *f[12];
    int n;
    memset(e, 0, sizeof *e);
    if (msgid) msgid[0] = 0;
    if (ilen <= 0) return 0;
    if (ilen > (int)sizeof buf - 1) ilen = sizeof buf - 1;
    memcpy(buf, info, ilen);
    buf[ilen] = 0;
    if (buf[0] == '<') return parse_xml_event(buf, e);
    if (strncmp(buf, "T98", 3) || buf[4] != '|') return 0;
    n = split(buf + 5, f, 12);
    e->staleSecs = 600;
    switch (buf[3]) {
    case 'S':
        if (n < 5) return 0;
        scopy(e->uid, f[0], sizeof e->uid);
        scopy(e->cs, f[1], sizeof e->cs);
        e->lat = atof(f[2]); e->lon = atof(f[3]); e->haspt = 1;
        if (n > 4) scopy(e->team, f[4], sizeof e->team);
        if (n > 5) scopy(e->role, f[5], sizeof e->role);
        if (n > 7 && f[6][0]) { e->course = atof(f[6]); e->speed = atof(f[7]); e->hastrack = 1; }
        strcpy(e->type, "a-f-G-U-C");
        return e->uid[0] != 0;
    case 'C':
        if (n < 5) return 0;
        if (msgid) scopy(msgid, f[0], midn);
        sprintf(e->uid, "GeoChat.%.40s.radio.%.40s", f[1], f[0]);
        scopy(e->chatFrom, f[2], sizeof e->chatFrom);
        if (strcmp(f[3], "*")) { scopy(e->chatId, f[3], sizeof e->chatId); scopy(e->chatRoom, f[3], sizeof e->chatRoom); }
        else scopy(e->chatRoom, "All Chat Rooms", sizeof e->chatRoom);
        scopy(e->chatText, f[4], sizeof e->chatText);
        strcpy(e->type, "b-t-f");
        return 1;
    case 'M':
        if (n < 5) return 0;
        scopy(e->uid, f[0], sizeof e->uid);
        scopy(e->type, f[1], sizeof e->type);
        e->lat = atof(f[2]); e->lon = atof(f[3]); e->haspt = 1;
        scopy(e->cs, f[4], sizeof e->cs);
        if (n > 5) scopy(e->linkUid, f[5], sizeof e->linkUid);
        e->staleSecs = 86400;
        return e->uid[0] != 0;
    case 'A':
        if (n < 5) return 0;
        sprintf(e->uid, "%.80s-9-1-1", f[0]);
        scopy(e->linkUid, f[0], sizeof e->linkUid);
        sprintf(e->cs, "%.40s-Alert", f[1]);
        scopy(e->type, f[2], sizeof e->type);
        e->lat = atof(f[3]); e->lon = atof(f[4]); e->haspt = 1;
        if (!strcmp(e->type, "b-a-o-can")) e->emergCancel = 1;
        return 1;
    case 'D':
        if (n < 1) return 0;
        sprintf(e->uid, "radio-delete-%.60s", f[0]);
        scopy(e->linkUid, f[0], sizeof e->linkUid);
        strcpy(e->type, "t-x-d-d");
        return 1;
    }
    return 0;
}
