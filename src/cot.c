/* TAK98 - CoT parsing: XML and TAK Protocol v1 (protobuf). Portable. */
#include "portable.h"

static const char *xtag(const char *s, const char *tag)
{
    size_t n = strlen(tag);
    const char *p = s;
    while ((p = strchr(p, '<')) != NULL) {
        if (!strncmp(p + 1, tag, n)) {
            char c = p[1 + n];
            if (c == ' ' || c == '>' || c == '/' || c == '\t' || c == '\r' || c == '\n') return p;
        }
        p++;
    }
    return NULL;
}

static int xattr(const char *tag, const char *name, char *out, int n)
{
    const char *end, *p;
    size_t nl = strlen(name);
    out[0] = 0;
    if (!tag) return 0;
    end = strchr(tag, '>');
    if (!end) end = tag + strlen(tag);
    p = tag + 1;
    while ((p = strstr(p, name)) != NULL && p < end) {
        char b = p[-1];
        if ((b == ' ' || b == '\t' || b == '\n' || b == '\r') && p[nl] == '=' &&
            (p[nl + 1] == '"' || p[nl + 1] == '\'')) {
            char q = p[nl + 1];
            const char *v = p + nl + 2;
            int i = 0;
            while (*v && *v != q && i < n - 1) out[i++] = *v++;
            out[i] = 0;
            xunesc(out);
            return 1;
        }
        p += nl;
    }
    return 0;
}

static int xtext(const char *tag, const char *name, char *out, int n)
{
    const char *s, *e;
    char close[48];
    int i = 0;
    out[0] = 0;
    if (!tag) return 0;
    s = strchr(tag, '>');
    if (!s || s[-1] == '/') return 0;
    s++;
    sprintf(close, "</%s>", name);
    e = strstr(s, close);
    if (!e) return 0;
    while (s < e && i < n - 1) out[i++] = *s++;
    out[i] = 0;
    xunesc(out);
    return 1;
}

static unsigned long argb_val(const char *v) { return (unsigned long)(long)atof(v) & 0xFFFFFFFFUL; }

static void parse_shape_xml(const char *d, EVT *e)
{
    const char *t, *p = d;
    char v[80];
    while ((t = xtag(p, "link")) != NULL && e->nsp < MAXSP) {
        if (xattr(t, "point", v, sizeof v)) {
            char *c;
            double la = pdouble(v, &c), lo;
            if (*c == ',') {
                lo = pdouble(c + 1, NULL);
                e->spts[e->nsp * 2] = la;
                e->spts[e->nsp * 2 + 1] = lo;
                e->nsp++;
            }
        }
        p = t + 1;
    }
    if ((t = xtag(d, "ellipse")) != NULL) {
        if (xattr(t, "major", v, sizeof v)) { e->ellMajor = atof(v); e->hasEllipse = 1; }
        if (xattr(t, "minor", v, sizeof v)) e->ellMinor = atof(v);
    }
    if ((t = xtag(d, "strokeColor")) != NULL && xattr(t, "value", v, sizeof v)) { e->stroke = argb_val(v); e->hasStroke = 1; }
    if ((t = xtag(d, "fillColor")) != NULL && xattr(t, "value", v, sizeof v)) { e->fill = argb_val(v); e->hasFill = 1; }
    if ((t = xtag(d, "strokeWeight")) != NULL && xattr(t, "value", v, sizeof v)) e->strokeW = atof(v);
    if ((t = xtag(d, "range")) != NULL && xattr(t, "value", v, sizeof v)) { e->rbRange = atof(v); e->hasRB = 1; }
    if ((t = xtag(d, "bearing")) != NULL && xattr(t, "value", v, sizeof v)) e->rbBearing = atof(v);
}

static void parse_detail_xml(const char *d, EVT *e)
{
    const char *t;
    char v[40];
    parse_shape_xml(d, e);
    if ((t = xtag(d, "contact")) != NULL) {
        if (!e->cs[0]) xattr(t, "callsign", e->cs, sizeof e->cs);
        if (!e->endpoint[0]) xattr(t, "endpoint", e->endpoint, sizeof e->endpoint);
    }
    if (!e->team[0] && (t = xtag(d, "__group")) != NULL) {
        xattr(t, "name", e->team, sizeof e->team);
        xattr(t, "role", e->role, sizeof e->role);
    }
    if ((t = xtag(d, "__chat")) != NULL) {
        xattr(t, "senderCallsign", e->chatFrom, sizeof e->chatFrom);
        xattr(t, "chatroom", e->chatRoom, sizeof e->chatRoom);
        xattr(t, "id", e->chatId, sizeof e->chatId);
    }
    if ((t = xtag(d, "remarks")) != NULL) {
        xtext(t, "remarks", e->chatText, sizeof e->chatText);
        scopy(e->remarks, e->chatText, sizeof e->remarks);
    }
    if ((t = xtag(d, "link")) != NULL) xattr(t, "uid", e->linkUid, sizeof e->linkUid);
    if ((t = xtag(d, "track")) != NULL) {
        if (xattr(t, "course", v, sizeof v)) { e->course = atof(v); e->hastrack = 1; }
        if (xattr(t, "speed", v, sizeof v)) e->speed = atof(v);
    }
    if (!e->iconPath[0] && (t = xtag(d, "usericon")) != NULL) xattr(t, "iconsetpath", e->iconPath, sizeof e->iconPath);
    if (!e->hasColor && (t = xtag(d, "color")) != NULL && xattr(t, "argb", v, sizeof v)) {
        e->color = (unsigned long)(long)atof(v) & 0xFFFFFFFFUL;
        e->hasColor = 1;
    }
    if ((t = xtag(d, "fileshare")) != NULL) {
        char sz[24];
        xattr(t, "senderUrl", e->fsUrl, sizeof e->fsUrl);
        xattr(t, "filename", e->fsFile, sizeof e->fsFile);
        xattr(t, "name", e->fsName, sizeof e->fsName);
        xattr(t, "sha256", e->fsSha, sizeof e->fsSha);
        xattr(t, "senderCallsign", e->fsFrom, sizeof e->fsFrom);
        if (xattr(t, "sizeInBytes", sz, sizeof sz)) e->fsSize = (long)atof(sz);
    }
    if ((t = xtag(d, "emergency")) != NULL) {
        xattr(t, "type", e->emergency, sizeof e->emergency);
        if (xattr(t, "cancel", v, sizeof v) && (v[0] == 't' || v[0] == 'T')) e->emergCancel = 1;
        if (!e->emergency[0]) scopy(e->emergency, "Alert", sizeof e->emergency);
    }
    /* video feed: <__video url="rtsp://..."/> or <__video><ConnectionEntry protocol address port path/></__video> */
    if ((t = xtag(d, "__video")) != NULL) {
        const char *ce = xtag(t, "ConnectionEntry");
        xattr(t, "url", e->video, sizeof e->video);
        if (ce) {
            char proto[16], addr[128], port[12], path[128];
            xattr(ce, "protocol", proto, sizeof proto);
            xattr(ce, "address", addr, sizeof addr);
            xattr(ce, "port", port, sizeof port);
            xattr(ce, "path", path, sizeof path);
            if (addr[0] && !e->video[0]) {
                if (!proto[0]) strcpy(proto, "rtsp");
                if (!strcmp(proto, "raw")) strcpy(proto, "udp");
                _snprintf(e->video, sizeof e->video - 1, "%.15s://%s%.120s%s%.11s%s%.110s", proto,
                        (!strcmp(proto, "udp") || !strcmp(proto, "rtp")) ? "@" : "", addr,
                        port[0] && strcmp(port, "-1") ? ":" : "", port[0] && strcmp(port, "-1") ? port : "",
                        path[0] && path[0] != '/' ? "/" : "", path);
            }
            if (!e->videoName[0]) xattr(ce, "alias", e->videoName, sizeof e->videoName);
        }
    }
    if ((t = xtag(d, "mission")) != NULL) xattr(t, "name", e->mission, sizeof e->mission);
}

int parse_xml_event(const char *buf, EVT *e)
{
    const char *ev, *pt;
    char tm[40], st[40], v[40];
    double a, b;
    memset(e, 0, sizeof *e);
    e->staleSecs = 300;
    ev = xtag(buf, "event");
    if (!ev) return 0;
    xattr(ev, "uid", e->uid, sizeof e->uid);
    xattr(ev, "type", e->type, sizeof e->type);
    xattr(ev, "how", e->how, sizeof e->how);
    if (xattr(ev, "time", tm, sizeof tm) && xattr(ev, "stale", st, sizeof st) &&
        parse_iso(tm, &a) && parse_iso(st, &b))
        e->staleSecs = (long)(b - a);
    if ((pt = xtag(ev, "point")) != NULL) {
        if (xattr(pt, "lat", v, sizeof v)) e->lat = atof(v);
        if (xattr(pt, "lon", v, sizeof v)) { e->lon = atof(v); e->haspt = 1; }
        if (xattr(pt, "hae", v, sizeof v)) e->hae = atof(v);
    }
    parse_detail_xml(ev, e);
    return e->uid[0] != 0 || !strcmp(e->type, "t-x-g-c");     /* server: your channels changed (no uid) */
}

/* ---- protobuf ---- */
typedef const unsigned char *PB;

int pb_varint(PB *p, PB end, unsigned long long *v)
{
    unsigned long long r = 0;
    int sh = 0;
    while (*p < end && sh < 64) {
        unsigned char b = *(*p)++;
        r |= (unsigned long long)(b & 0x7f) << sh;
        if (!(b & 0x80)) { *v = r; return 1; }
        sh += 7;
    }
    return 0;
}

static int pb_field(PB *p, PB end, int *fn, int *wt, PB *val, unsigned long long *vi, int *vlen)
{
    unsigned long long key, x;
    if (*p >= end || !pb_varint(p, end, &key)) return 0;
    *fn = (int)(key >> 3); *wt = (int)(key & 7);
    switch (*wt) {
    case 0: return pb_varint(p, end, vi);
    case 1: if (end - *p < 8) return 0; *val = *p; *p += 8; return 1;
    case 2:
        if (!pb_varint(p, end, &x) || x > (unsigned long long)(end - *p)) return 0;
        *val = *p; *vlen = (int)x; *p += (int)x; return 1;
    case 5: if (end - *p < 4) return 0; *val = *p; *p += 4; return 1;
    }
    return 0;
}

static void pb_str(PB v, int len, char *out, int n)
{
    if (len > n - 1) len = n - 1;
    memcpy(out, v, len);
    out[len] = 0;
}

static void pb_detail(PB v, int len, EVT *e)
{
    PB p = v, end = v + len, val = NULL;
    int fn, wt, vl = 0;
    unsigned long long vi;
    while (pb_field(&p, end, &fn, &wt, &val, &vi, &vl)) {
        PB q, qe;
        int f2, w2, l2 = 0;
        PB v2 = NULL;
        unsigned long long i2;
        if (wt != 2) continue;
        if (fn == 1) {                                          /* xmlDetail */
            char *x = (char *)malloc(vl + 1);
            if (x) { memcpy(x, val, vl); x[vl] = 0; parse_detail_xml(x, e); free(x); }
            continue;
        }
        q = val; qe = val + vl;
        while (pb_field(&q, qe, &f2, &w2, &v2, &i2, &l2)) {
            if (fn == 2 && w2 == 2) {                           /* Contact */
                if (f2 == 1) pb_str(v2, l2, e->endpoint, sizeof e->endpoint);
                if (f2 == 2) pb_str(v2, l2, e->cs, sizeof e->cs);
            } else if (fn == 3 && w2 == 2) {                    /* Group */
                if (f2 == 1) pb_str(v2, l2, e->team, sizeof e->team);
                if (f2 == 2) pb_str(v2, l2, e->role, sizeof e->role);
            } else if (fn == 7 && w2 == 1) {                    /* Track */
                if (f2 == 1) memcpy(&e->speed, v2, 8);
                if (f2 == 2) { memcpy(&e->course, v2, 8); e->hastrack = 1; }
            }
        }
    }
}

int pb_takmsg(PB v, int len, EVT *e)
{
    PB p = v, end = v + len, val = NULL;
    int fn, wt, vl = 0, got = 0;
    unsigned long long vi, sendT = 0, staleT = 0;
    memset(e, 0, sizeof *e);
    e->staleSecs = 300;
    while (pb_field(&p, end, &fn, &wt, &val, &vi, &vl)) {
        if (fn == 2 && wt == 2) {                               /* CotEvent */
            PB q = val, qe = val + vl;
            got = 1;
            while (pb_field(&q, qe, &fn, &wt, &val, &vi, &vl)) {
                switch (fn) {
                case 1:  if (wt == 2) pb_str(val, vl, e->type, sizeof e->type); break;
                case 5:  if (wt == 2) pb_str(val, vl, e->uid, sizeof e->uid); break;
                case 6:  if (wt == 0) sendT = vi; break;
                case 8:  if (wt == 0) staleT = vi; break;
                case 9:  if (wt == 2) pb_str(val, vl, e->how, sizeof e->how); break;
                case 10: if (wt == 1) memcpy(&e->lat, val, 8); break;
                case 11: if (wt == 1) { memcpy(&e->lon, val, 8); e->haspt = 1; } break;
                case 12: if (wt == 1) memcpy(&e->hae, val, 8); break;
                case 15: if (wt == 2) pb_detail(val, vl, e); break;
                }
            }
        }
    }
    if (staleT > sendT && sendT) e->staleSecs = (long)((staleT - sendT) / 1000ULL);
    return got && (e->uid[0] || !strcmp(e->type, "t-x-g-c"));
}

void make_guid(char *out)
{
    sprintf(out, "%04x%04x-%04x-4%03x-%04x-%04x%04x%04x",
            rand() & 0xffff, rand() & 0xffff, rand() & 0xffff, rand() & 0xfff,
            (rand() & 0x3fff) | 0x8000, rand() & 0xffff, rand() & 0xffff, rand() & 0xffff);
}

const char *xml_tag(const char *s, const char *tag) { return xtag(s, tag); }
int xml_attr(const char *tag, const char *name, char *out, int n) { return xattr(tag, name, out, n); }
