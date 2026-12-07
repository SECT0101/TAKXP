/* TAK XP - Meshtastic radio on a USB serial port (Meshtastic serial API: 0x94 0xC3 + 2-byte length +
 * protobuf). TAK positions and chat use the ATAK plugin's TAKPacket on port 72, so ATAK users with the
 * Meshtastic plugin see us and we see them. Plain Meshtastic text and node positions show too. */
#include "takxp.h"

int meshtOk;
static HANDLE hDev = INVALID_HANDLE_VALUE;
static unsigned char rb[600];
static int rbn;
static DWORD lastPli, lastBeat, openedAt;
static unsigned long myNode;
static long rxN, txN;
static char lastErr[80];
static int configDone;

#define PORT_TEXT  1
#define PORT_POS   3
#define PORT_INFO  4
#define PORT_ATAK  72

/* ---------------- tiny protobuf writer ---------------- */
typedef struct { unsigned char b[512]; int n, bad; } PBW;

static void w_byte(PBW *w, unsigned char c) { if (w->n < (int)sizeof w->b) w->b[w->n++] = c; else w->bad = 1; }
static void w_var(PBW *w, unsigned long long v) { while (v >= 0x80) { w_byte(w, (unsigned char)(v | 0x80)); v >>= 7; } w_byte(w, (unsigned char)v); }
static void w_key(PBW *w, int f, int wt) { w_var(w, ((unsigned long long)f << 3) | (unsigned)wt); }
static void w_uint(PBW *w, int f, unsigned long long v) { w_key(w, f, 0); w_var(w, v); }
static void w_fix32(PBW *w, int f, unsigned long v) { w_key(w, f, 5); w_byte(w, (unsigned char)v); w_byte(w, (unsigned char)(v >> 8)); w_byte(w, (unsigned char)(v >> 16)); w_byte(w, (unsigned char)(v >> 24)); }
static void w_bytes(PBW *w, int f, const void *d, int n)
{
    int i;
    w_key(w, f, 2); w_var(w, (unsigned)n);
    for (i = 0; i < n; i++) w_byte(w, ((const unsigned char *)d)[i]);
}
static void w_str(PBW *w, int f, const char *s) { w_bytes(w, f, s, (int)strlen(s)); }
static void w_msg(PBW *w, int f, const PBW *m) { if (m->bad) w->bad = 1; w_bytes(w, f, m->b, m->n); }

/* ---------------- tiny protobuf reader ---------------- */
typedef struct { const unsigned char *p, *e; } PBR;
static int r_var(PBR *r, unsigned long long *v)
{
    int s = 0;
    *v = 0;
    while (r->p < r->e && s < 64) {
        unsigned char c = *r->p++;
        *v |= (unsigned long long)(c & 0x7f) << s;
        if (!(c & 0x80)) return 1;
        s += 7;
    }
    return 0;
}
/* next field: number, wire type, varint/fixed value, or sub-buffer for wire type 2 */
static int r_field(PBR *r, int *f, int *wt, unsigned long long *v, PBR *sub)
{
    unsigned long long k, l;
    if (r->p >= r->e || !r_var(r, &k)) return 0;
    *f = (int)(k >> 3); *wt = (int)(k & 7); *v = 0;
    switch (*wt) {
    case 0: return r_var(r, v);
    case 1: if (r->e - r->p < 8) return 0; *v = r->p[0] | (unsigned long long)r->p[1] << 8 | (unsigned long long)r->p[2] << 16 | (unsigned long long)r->p[3] << 24; r->p += 8; return 1;
    case 5: if (r->e - r->p < 4) return 0; *v = (unsigned long)r->p[0] | (unsigned long)r->p[1] << 8 | (unsigned long)r->p[2] << 16 | (unsigned long)r->p[3] << 24; r->p += 4; return 1;
    case 2:
        if (!r_var(r, &l) || l > (unsigned long long)(r->e - r->p)) return 0;
        sub->p = r->p; sub->e = r->p + l; r->p += l;
        return 1;
    }
    return 0;
}
static void r_str(const PBR *s, char *out, int n)
{
    int i = 0;
    const unsigned char *p;
    for (p = s->p; p < s->e && i < n - 1; p++) out[i++] = (*p >= 32 || *p >= 0x80) ? (char)*p : ' ';
    out[i] = 0;
}

/* ---------------- node names ---------------- */
#define MAXNODE 64
typedef struct { unsigned long num; char longName[40], shortName[8]; } NODE;
static NODE nodes[MAXNODE];
static int nnodes;
static NODE *node_get(unsigned long num, int make)
{
    int i;
    for (i = 0; i < nnodes; i++) if (nodes[i].num == num) return &nodes[i];
    if (!make) return NULL;
    if (nnodes == MAXNODE) { memmove(nodes, nodes + 1, (MAXNODE - 1) * sizeof(NODE)); nnodes--; }
    memset(&nodes[nnodes], 0, sizeof(NODE));
    nodes[nnodes].num = num;
    return &nodes[nnodes++];
}
static void node_name(unsigned long num, char *out, int n)
{
    NODE *d = node_get(num, 0);
    if (d && d->longName[0]) lstrcpynA(out, d->longName, n);
    else if (d && d->shortName[0]) lstrcpynA(out, d->shortName, n);
    else _snprintf(out, n, "!%08lx", num), out[n - 1] = 0;
}

/* ---------------- team / role names (ATAK plugin enums) ---------------- */
static const char *teams[] = { "", "White", "Yellow", "Orange", "Magenta", "Red", "Maroon", "Purple",
                               "Dark Blue", "Blue", "Cyan", "Teal", "Green", "Dark Green", "Brown" };
static const char *roles[] = { "", "Team Member", "Team Lead", "HQ", "Sniper", "Medic", "Forward Observer", "RTO", "K9" };
static int idx_of(const char **t, int n, const char *s)
{
    int i;
    for (i = 1; i < n; i++) if (!lstrcmpiA(t[i], s)) return i;
    return 0;
}

/* ---------------- serial ---------------- */
static int dev_write(const unsigned char *d, int n)
{
    DWORD w;
    if (hDev == INVALID_HANDLE_VALUE) return 0;
    if (!WriteFile(hDev, d, n, &w, NULL) || (int)w != n) { diag("meshtastic: write failed"); return 0; }
    return 1;
}

static int send_toradio(const PBW *tr)
{
    unsigned char f[520];
    if (tr->bad || tr->n > 512) return 0;
    f[0] = 0x94; f[1] = 0xC3; f[2] = (unsigned char)(tr->n >> 8); f[3] = (unsigned char)tr->n;
    memcpy(f + 4, tr->b, tr->n);
    return dev_write(f, tr->n + 4);
}

static void send_data(int port, const PBW *payload, unsigned long to)
{
    PBW data, pkt, tr;
    unsigned long id;
    if (!meshtOk || payload->bad) return;
    memset(&data, 0, sizeof data); memset(&pkt, 0, sizeof pkt); memset(&tr, 0, sizeof tr);
    w_uint(&data, 1, (unsigned)port);
    w_bytes(&data, 2, payload->b, payload->n);
    conn_random(&id, sizeof id);
    w_fix32(&pkt, 2, to);
    if (cfg.meshtChan) w_uint(&pkt, 3, (unsigned)cfg.meshtChan);
    w_msg(&pkt, 4, &data);
    w_fix32(&pkt, 6, id ? id : 1);
    w_uint(&pkt, 9, 3);                           /* hop limit */
    w_msg(&tr, 1, &pkt);
    if (send_toradio(&tr)) txN++;
}

void mesht_stop(void)
{
    if (hDev != INVALID_HANDLE_VALUE) {
        PBW tr;
        memset(&tr, 0, sizeof tr);
        w_uint(&tr, 4, 1);                        /* disconnect */
        send_toradio(&tr);
        CloseHandle(hDev);
        hDev = INVALID_HANDLE_VALUE;
    }
    meshtOk = 0;
}

void mesht_start(void)
{
    DCB dcb;
    COMMTIMEOUTS to;
    unsigned char wake[32];
    PBW tr;
    unsigned long cid;
    char path[24];
    mesht_stop();
    lastErr[0] = 0;
    configDone = 0;
    if (!cfg.meshtOn) return;
    if (cfg.gps && !lstrcmpiA(cfg.meshtCom, cfg.com)) { strcpy(lastErr, "same COM port as the GPS"); return; }
    if (cfg.radioOn && !lstrcmpiA(cfg.meshtCom, cfg.radioCom)) { strcpy(lastErr, "same COM port as the TNC"); return; }
    sprintf(path, "\\\\.\\%s", cfg.meshtCom);     /* COM10 and up need the \\.\ form */
    hDev = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (hDev == INVALID_HANDLE_VALUE) { sprintf(lastErr, "%s will not open", cfg.meshtCom); diag("meshtastic: %s", lastErr); return; }
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    GetCommState(hDev, &dcb);
    dcb.BaudRate = 115200; dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE; dcb.fParity = FALSE; dcb.fOutxCtsFlow = FALSE; dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE; dcb.fRtsControl = RTS_CONTROL_DISABLE; dcb.fInX = dcb.fOutX = FALSE;   /* RTS high resets some ESP32 boards */
    SetCommState(hDev, &dcb);
    to.ReadIntervalTimeout = MAXDWORD; to.ReadTotalTimeoutMultiplier = 0; to.ReadTotalTimeoutConstant = 0;
    to.WriteTotalTimeoutMultiplier = 2; to.WriteTotalTimeoutConstant = 1000;
    SetCommTimeouts(hDev, &to);
    PurgeComm(hDev, PURGE_RXCLEAR | PURGE_TXCLEAR);
    rbn = 0;
    meshtOk = 1;
    memset(wake, 0xC3, sizeof wake);              /* wake the radio's serial API */
    dev_write(wake, sizeof wake);
    Sleep(100);
    memset(&tr, 0, sizeof tr);
    conn_random(&cid, sizeof cid);
    w_uint(&tr, 3, (cid & 0x7fffffffUL) | 1);     /* want_config_id: the radio sends its node list */
    send_toradio(&tr);
    lastPli = 0;
    lastBeat = openedAt = GetTickCount();
    diag("meshtastic: %s open", cfg.meshtCom);
}

/* ---------------- sending ---------------- */
static void takpacket_head(PBW *tp)
{
    PBW c, g;
    memset(&c, 0, sizeof c); memset(&g, 0, sizeof g);
    w_str(&c, 1, cfg.callsign);
    w_str(&c, 2, cfg.uid);
    w_msg(tp, 2, &c);
    w_uint(&g, 1, (unsigned)idx_of(roles, 9, cfg.role));
    w_uint(&g, 2, (unsigned)idx_of(teams, 15, cfg.team));
    w_msg(tp, 3, &g);
}

void mesht_send_pli(void)
{
    PBW tp, pli;
    double lat, lon, hdg, spd;
    const char *how;
    if (!meshtOk) return;
    my_pos(&lat, &lon, &how);
    memset(&tp, 0, sizeof tp); memset(&pli, 0, sizeof pli);
    takpacket_head(&tp);
    w_fix32(&pli, 1, (unsigned long)(long)(lat * 1e7));
    w_fix32(&pli, 2, (unsigned long)(long)(lon * 1e7));
    if (gps_heading(&hdg, &spd) && spd >= 0) {
        w_uint(&pli, 4, (unsigned)(spd + 0.5));
        w_uint(&pli, 5, (unsigned)(hdg + 0.5) % 360);
    }
    w_msg(&tp, 5, &pli);
    send_data(PORT_ATAK, &tp, 0xFFFFFFFFUL);
    lastPli = GetTickCount();
}

/* chat: TAKPacket GeoChat for ATAK users, and (option) plain text for people on the Meshtastic app */
void mesht_send_chat(const char *text, const char *toUid, const char *toCs)
{
    PBW tp, ch;
    if (!meshtOk) return;
    memset(&tp, 0, sizeof tp); memset(&ch, 0, sizeof ch);
    takpacket_head(&tp);
    w_str(&ch, 1, text);
    w_str(&ch, 2, toUid && toUid[0] ? toUid : ALLCHAT);
    if (toCs && toCs[0]) w_str(&ch, 3, toCs);
    w_msg(&tp, 6, &ch);
    send_data(PORT_ATAK, &tp, 0xFFFFFFFFUL);
    if (cfg.meshtText && !(toUid && toUid[0])) {
        PBW t;
        char line[240];
        memset(&t, 0, sizeof t);
        _snprintf(line, sizeof line, "%s: %s", cfg.callsign, text);
        line[sizeof line - 1] = 0;
        t.n = (int)strlen(line);
        memcpy(t.b, line, t.n);
        send_data(PORT_TEXT, &t, 0xFFFFFFFFUL);
    }
}

/* ---------------- receiving ---------------- */
static void on_takpacket(unsigned long from, PBR *r)
{
    int f, wt;
    unsigned long long v;
    PBR s;
    static EVT e;
    char cs[48] = "", uid[96] = "", team[20] = "", role[24] = "", msg[512] = "", to[96] = "";
    int compressed = 0, hasPli = 0, hasChat = 0;
    long lat = 0, lon = 0;
    unsigned spd = 0, crs = 0;
    int hasTrack = 0;
    while (r_field(r, &f, &wt, &v, &s)) {
        if (f == 1 && wt == 0) compressed = (int)v;
        else if (f == 2 && wt == 2) {
            PBR q = s; PBR t; int f2, w2; unsigned long long v2;
            while (r_field(&q, &f2, &w2, &v2, &t)) {
                if (f2 == 1 && w2 == 2) r_str(&t, cs, sizeof cs);
                if (f2 == 2 && w2 == 2) r_str(&t, uid, sizeof uid);
            }
        } else if (f == 3 && wt == 2) {
            PBR q = s; PBR t; int f2, w2; unsigned long long v2;
            while (r_field(&q, &f2, &w2, &v2, &t)) {
                if (f2 == 1 && w2 == 0 && v2 < 9) scopy(role, roles[v2], sizeof role);
                if (f2 == 2 && w2 == 0 && v2 < 15) scopy(team, teams[v2], sizeof team);
            }
        } else if (f == 5 && wt == 2) {
            PBR q = s; PBR t; int f2, w2; unsigned long long v2;
            hasPli = 1;
            while (r_field(&q, &f2, &w2, &v2, &t)) {
                if (f2 == 1) lat = (long)(int)(unsigned int)(v2 & 0xFFFFFFFFUL);
                if (f2 == 2) lon = (long)(int)(unsigned int)(v2 & 0xFFFFFFFFUL);
                if (f2 == 4 && w2 == 0) { spd = (unsigned)v2; hasTrack = 1; }
                if (f2 == 5 && w2 == 0) { crs = (unsigned)v2; hasTrack = 1; }
            }
        } else if (f == 6 && wt == 2) {
            PBR q = s; PBR t; int f2, w2; unsigned long long v2;
            hasChat = 1;
            while (r_field(&q, &f2, &w2, &v2, &t)) {
                if (f2 == 1 && w2 == 2) r_str(&t, msg, sizeof msg);
                if (f2 == 2 && w2 == 2) r_str(&t, to, sizeof to);
            }
        }
    }
    if (compressed) { diag("meshtastic: compressed TAK packet from !%08lx skipped", from); return; }
    if (!uid[0]) sprintf(uid, "MESHTASTIC-%08lx", from);
    if (!cs[0]) node_name(from, cs, sizeof cs);
    if (!strcmp(uid, cfg.uid)) return;
    memset(&e, 0, sizeof e);
    if (hasPli && (lat || lon)) {
        scopy(e.uid, uid, sizeof e.uid);
        scopy(e.type, "a-f-G-U-C", sizeof e.type);
        scopy(e.how, "m-g", sizeof e.how);
        scopy(e.cs, cs, sizeof e.cs);
        scopy(e.team, team, sizeof e.team);
        scopy(e.role, role, sizeof e.role);
        e.lat = lat / 1e7; e.lon = lon / 1e7; e.haspt = 1;
        if (hasTrack) { e.course = crs; e.speed = spd; e.hastrack = 1; }
        e.staleSecs = cfg.meshtInterval > 0 ? cfg.meshtInterval * 3 : 900;
        if (e.staleSecs < 300) e.staleSecs = 300;
        handle_event(&e, 'T', NULL, 0);
    }
    if (hasChat && msg[0]) {
        int direct = to[0] && strcmp(to, ALLCHAT);
        if (direct && strcmp(to, cfg.uid)) return;     /* a direct message for someone else */
        memset(&e, 0, sizeof e);
        _snprintf(e.uid, sizeof e.uid, "GeoChat.%s.%s.%08lx", uid, direct ? cfg.uid : ALLCHAT, (unsigned long)crc32_buf((const unsigned char *)msg, (int)strlen(msg)) ^ (GetTickCount() / 30000));
        e.uid[sizeof e.uid - 1] = 0;
        scopy(e.type, "b-t-f", sizeof e.type);
        scopy(e.chatFrom, cs, sizeof e.chatFrom);
        scopy(e.chatRoom, direct ? cfg.callsign : ALLCHAT, sizeof e.chatRoom);
        scopy(e.chatId, direct ? cfg.uid : ALLCHAT, sizeof e.chatId);
        scopy(e.chatText, msg, sizeof e.chatText);
        scopy(e.linkUid, uid, sizeof e.linkUid);
        handle_event(&e, 'T', NULL, 0);
    }
}

static void node_position(unsigned long num, PBR *pos)
{
    int f, wt;
    unsigned long long v;
    PBR s;
    long lat = 0, lon = 0;
    static EVT e;
    if (num == myNode || !cfg.meshtNodes) return;
    while (r_field(pos, &f, &wt, &v, &s)) {
        if (f == 1) lat = (long)(int)(unsigned int)(v & 0xFFFFFFFFUL);
        if (f == 2) lon = (long)(int)(unsigned int)(v & 0xFFFFFFFFUL);
    }
    if (!lat && !lon) return;
    memset(&e, 0, sizeof e);
    sprintf(e.uid, "MESHTASTIC-%08lx", num);
    if (contact_find(e.uid) < 0) {                /* a TAK user's node: its TAK marker already shows it */
        int i;
        for (i = 0; i < ncon; i++) if (con[i].via == 'T' && !strncmp(con[i].type, "a-f-G-U-C", 9) && strncmp(con[i].uid, "MESHTASTIC-", 11)) {
            char nm[48];
            node_name(num, nm, sizeof nm);
            if (!strcmp(nm, con[i].cs)) return;
        }
    }
    scopy(e.type, "a-f-G-E-S", sizeof e.type);
    scopy(e.how, "m-g", sizeof e.how);
    node_name(num, e.cs, sizeof e.cs);
    scopy(e.remarks, "Meshtastic node", sizeof e.remarks);
    e.lat = lat / 1e7; e.lon = lon / 1e7; e.haspt = 1;
    e.staleSecs = 3600;
    handle_event(&e, 'T', NULL, 0);
}

static void on_user(unsigned long num, PBR *u)
{
    int f, wt;
    unsigned long long v;
    PBR s;
    NODE *d = node_get(num, 1);
    while (r_field(u, &f, &wt, &v, &s)) {
        if (f == 2 && wt == 2) r_str(&s, d->longName, sizeof d->longName);
        if (f == 3 && wt == 2) r_str(&s, d->shortName, sizeof d->shortName);
    }
}

static void on_packet(PBR *mp)
{
    int f, wt, port = 0;
    unsigned long long v;
    PBR s, payload;
    unsigned long from = 0, to = 0xFFFFFFFFUL;
    int hasData = 0;
    payload.p = payload.e = NULL;
    while (r_field(mp, &f, &wt, &v, &s)) {
        if (f == 1) from = (unsigned long)v;
        else if (f == 2) to = (unsigned long)v;
        else if (f == 4 && wt == 2) {
            PBR q = s; PBR t; int f2, w2; unsigned long long v2;
            hasData = 1;
            while (r_field(&q, &f2, &w2, &v2, &t)) {
                if (f2 == 1 && w2 == 0) port = (int)v2;
                if (f2 == 2 && w2 == 2) payload = t;
            }
        }
    }
    if (!hasData || !payload.p || from == myNode) return;
    rxN++;
    if (port == PORT_ATAK) on_takpacket(from, &payload);
    else if (port == PORT_TEXT) {
        char who[48], txt[260];
        r_str(&payload, txt, sizeof txt);
        node_name(from, who, sizeof who);
        chat_add(who, to == 0xFFFFFFFFUL ? "Meshtastic" : "Meshtastic DM", txt);
        alert_sound(A_CHAT);
    } else if (port == PORT_POS) node_position(from, &payload);
    else if (port == PORT_INFO) on_user(from, &payload);
}

static void on_fromradio(const unsigned char *d, int n)
{
    PBR r, s;
    int f, wt;
    unsigned long long v;
    r.p = d; r.e = d + n;
    while (r_field(&r, &f, &wt, &v, &s)) {
        if (f == 2 && wt == 2) on_packet(&s);
        else if (f == 3 && wt == 2) {                       /* my_info */
            PBR q = s; PBR t; int f2, w2; unsigned long long v2;
            while (r_field(&q, &f2, &w2, &v2, &t)) if (f2 == 1 && w2 == 0) myNode = (unsigned long)v2;
            diag("meshtastic: my node !%08lx", myNode);
        } else if (f == 4 && wt == 2) {                     /* node_info: num, user, position */
            PBR q = s, user, pos; PBR t; int f2, w2; unsigned long long v2;
            unsigned long num = 0;
            user.p = user.e = pos.p = pos.e = NULL;
            while (r_field(&q, &f2, &w2, &v2, &t)) {
                if (f2 == 1 && w2 == 0) num = (unsigned long)v2;
                if (f2 == 2 && w2 == 2) user = t;
                if (f2 == 3 && w2 == 2) pos = t;
            }
            if (num && user.p) on_user(num, &user);
            if (num && pos.p) node_position(num, &pos);
        } else if (f == 7) {
            configDone = 1;
            diag("meshtastic: radio ready, %d node(s) known", nnodes);
            mesht_send_pli();
        }
    }
}

void mesht_poll(void)
{
    unsigned char b[512];
    DWORD got = 0, i;
    if (!meshtOk) return;
    if (configDone && cfg.meshtInterval > 0 && GetTickCount() - lastPli > (DWORD)cfg.meshtInterval * 1000) mesht_send_pli();
    if (GetTickCount() - lastBeat > 60000) {                 /* keep the serial API session alive */
        PBW tr, hb;
        memset(&tr, 0, sizeof tr); memset(&hb, 0, sizeof hb);
        w_msg(&tr, 7, &hb);
        send_toradio(&tr);
        lastBeat = GetTickCount();
    }
    for (;;) {
        if (!ReadFile(hDev, b, sizeof b, &got, NULL)) {
            sprintf(lastErr, "%s stopped answering (unplugged?)", cfg.meshtCom);
            diag("meshtastic: %s", lastErr);
            CloseHandle(hDev); hDev = INVALID_HANDLE_VALUE; meshtOk = 0;
            return;
        }
        if (!got) break;
        for (i = 0; i < got; i++) {
            unsigned char c = b[i];
            if (rbn == 0) { if (c == 0x94) rb[rbn++] = c; continue; }
            if (rbn == 1) { if (c == 0xC3) rb[rbn++] = c; else rbn = (c == 0x94); continue; }
            rb[rbn++] = c;
            if (rbn >= 4) {
                int len = (rb[2] << 8) | rb[3];
                if (len > 512) { rbn = 0; continue; }       /* not a frame: debug text that looked like one */
                if (rbn == 4 + len) { on_fromradio(rb + 4, len); rbn = 0; }
            }
        }
        if (got < sizeof b) break;
    }
}

void mesht_status(char *out)
{
    if (!cfg.meshtOn) { out[0] = 0; return; }
    if (!meshtOk) sprintf(out, "  Meshtastic: %s", lastErr[0] ? lastErr : "off");
    else if (!configDone) sprintf(out, "  Meshtastic %s: waiting for the radio", cfg.meshtCom);
    else sprintf(out, "  Meshtastic rx %ld tx %ld", rxN, txN);
}
