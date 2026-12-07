/* TAK98 - packet radio on a second COM port through a KISS TNC */
#include "takxp.h"

int radioOk;
static HANDLE hTnc = INVALID_HANDLE_VALUE;
static KISSDEC kd;
static char seen[64][48];
static int seenPos;
static DWORD lastSa;
static long rxFrames, txFrames;
static char lastErr[80];

static int callsign_ok(const char *c)
{
    int letters = 0, digits = 0;
    for (; *c && *c != '-'; c++) {
        if ((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z')) letters++;
        else if (*c >= '0' && *c <= '9') digits++;
        else return 0;
    }
    return letters >= 2 && digits >= 1 && letters + digits <= 6;
}

void radio_stop(void)
{
    if (hTnc != INVALID_HANDLE_VALUE) { CloseHandle(hTnc); hTnc = INVALID_HANDLE_VALUE; }
    radioOk = 0;
}

void radio_start(void)
{
    DCB dcb;
    COMMTIMEOUTS to;
    radio_stop();
    lastErr[0] = 0;
    if (!cfg.radioOn) return;
    if (cfg.gps && !lstrcmpiA(cfg.radioCom, cfg.com)) { strcpy(lastErr, "same COM port as the GPS"); diag("radio: %s", lastErr); return; }
    if (cfg.radioHam && !callsign_ok(cfg.radioCall)) { strcpy(lastErr, "amateur mode needs your callsign"); diag("radio: %s", lastErr); return; }
    hTnc = CreateFileA(cfg.radioCom, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (hTnc == INVALID_HANDLE_VALUE) { sprintf(lastErr, "%s will not open", cfg.radioCom); diag("radio: %s", lastErr); return; }
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    GetCommState(hTnc, &dcb);
    dcb.BaudRate = cfg.radioBaud; dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE; dcb.fParity = FALSE; dcb.fOutxCtsFlow = FALSE; dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE; dcb.fRtsControl = RTS_CONTROL_ENABLE; dcb.fInX = dcb.fOutX = FALSE;
    SetCommState(hTnc, &dcb);
    to.ReadIntervalTimeout = MAXDWORD; to.ReadTotalTimeoutMultiplier = 0; to.ReadTotalTimeoutConstant = 0;
    to.WriteTotalTimeoutMultiplier = 2; to.WriteTotalTimeoutConstant = 1000;
    SetCommTimeouts(hTnc, &to);
    PurgeComm(hTnc, PURGE_RXCLEAR | PURGE_TXCLEAR);
    if (cfg.radioKissInit) {                  /* text-mode TNCs (Kantronics/TAPR style) */
        static const char init[] = "\r\r\rKISS ON\rRESTART\r";
        DWORD w;
        WriteFile(hTnc, init, sizeof init - 1, &w, NULL);
        Sleep(800);
        PurgeComm(hTnc, PURGE_RXCLEAR);
    }
    memset(&kd, 0, sizeof kd);
    radioOk = 1;
    lastSa = 0;
    diag("radio: %s open at %d baud, %s mode, %s format", cfg.radioCom, cfg.radioBaud,
         cfg.radioHam ? "amateur" : "government", cfg.radioFormat ? "CoT XML" : "compact");
}

void radio_send_text(const char *info)
{
    unsigned char frame[1400];
    char src[16];
    int n, len = (int)strlen(info);
    DWORD w;
    if (!radioOk) return;
    if (len > 600) len = 600;
    scopy(src, cfg.radioCall[0] ? cfg.radioCall : "TAKXP", sizeof src);
    n = kiss_frame(src, cfg.radioDest[0] ? cfg.radioDest : "TAK", cfg.radioPath, (const unsigned char *)info, len, frame, sizeof frame);
    if (n <= 0) return;
    if (!WriteFile(hTnc, frame, n, &w, NULL) || (int)w != n) { diag("radio: write failed"); return; }
    txFrames++;
    if (cfg.logCot) cot_log("RADIO-TX", info, len);
}

static void clean(const char *in, char *out, int n)
{
    int i = 0;
    for (; *in && i < n - 1; in++) out[i++] = (*in == '|' || *in == '\r' || *in == '\n') ? '/' : *in;
    out[i] = 0;
}

void radio_send_sa(void)
{
    char t[300], cs[48], team[24], role[24];
    double lat, lon, hdg, spd;
    const char *how;
    if (!radioOk) return;
    my_pos(&lat, &lon, &how);
    clean(cfg.callsign, cs, sizeof cs);
    clean(cfg.team, team, sizeof team);
    clean(cfg.role, role, sizeof role);
    if (cfg.radioFormat) {
        static char xml[2048];
        char tm[32], st[32];
        iso_now(tm, 0); iso_now(st, cfg.radioInterval * 3);
        sprintf(xml, "<event version=\"2.0\" uid=\"%s\" type=\"a-f-G-U-C\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"%s\">"
                     "<point lat=\"%.6f\" lon=\"%.6f\" hae=\"9999999\" ce=\"9999999\" le=\"9999999\"/>"
                     "<detail><contact callsign=\"%s\"/><__group name=\"%s\" role=\"%s\"/></detail></event>",
                cfg.uid, tm, tm, st, how, lat, lon, cs, team, role);
        radio_send_text(xml);
    } else {
        if (gps_heading(&hdg, &spd) && spd >= 0)
            sprintf(t, "T98S|%s|%s|%.5f|%.5f|%s|%s|%.0f|%.1f", cfg.uid, cs, lat, lon, team, role, hdg, spd);
        else
            sprintf(t, "T98S|%s|%s|%.5f|%.5f|%s|%s||", cfg.uid, cs, lat, lon, team, role);
        radio_send_text(t);
    }
    lastSa = GetTickCount();
}

void radio_send_chat(const char *msgid, const char *toUid, const char *text)
{
    char t[400], cs[48], tx[260];
    if (!radioOk) return;
    clean(cfg.callsign, cs, sizeof cs);
    clean(text, tx, sizeof tx);
    sprintf(t, "T98C|%.20s|%s|%s|%s|%s", msgid, cfg.uid, cs, toUid && toUid[0] ? toUid : "*", tx);
    radio_send_text(t);
}

void radio_send_marker(const CONTACT *m)
{
    char t[300], nm[60];
    if (!radioOk) return;
    clean(m->cs, nm, sizeof nm);
    sprintf(t, "T98M|%s|%s|%.5f|%.5f|%s|%s", m->uid, m->type, m->lat, m->lon, nm, cfg.uid);
    radio_send_text(t);
}

void radio_send_alert(const char *uid, const char *callsign, const char *type, double lat, double lon)
{
    char t[260], cs[48];
    if (!radioOk) return;
    clean(callsign, cs, sizeof cs);
    sprintf(t, "T98A|%.80s|%s|%s|%.5f|%.5f", uid, cs, type, lat, lon);
    radio_send_text(t);
}

void radio_send_delete(const char *uid)
{
    char t[160];
    if (!radioOk) return;
    sprintf(t, "T98D|%s", uid);
    radio_send_text(t);
}

static int seen_before(const char *key)
{
    int i;
    for (i = 0; i < 64; i++) if (!strcmp(seen[i], key)) return 1;
    scopy(seen[seenPos], key, sizeof seen[0]);
    seenPos = (seenPos + 1) % 64;
    return 0;
}

void radio_poll(void)
{
    unsigned char b[512], *frame;
    DWORD got = 0, i;
    int flen;
    if (!radioOk) return;
    if (cfg.radioInterval > 0 && GetTickCount() - lastSa > (DWORD)cfg.radioInterval * 1000) radio_send_sa();
    while (ReadFile(hTnc, b, sizeof b, &got, NULL) && got > 0) {
        for (i = 0; i < got; i++) {
            if (kiss_feed(&kd, b[i], &frame, &flen)) {
                char src[16], dst[16], mid[48], key[64];
                const unsigned char *info;
                int il;
                EVT e;
                if (!ax25_parse(frame, flen, src, dst, &info, &il)) continue;
                rxFrames++;
                if (!radio_parse((const char *)info, il, &e, mid, sizeof mid)) continue;
                /* digipeated copies arrive more than once */
                sprintf(key, "%.40s|%.20s", e.uid, mid[0] ? mid : "");
                if (!strncmp(e.type, "a-", 2)) sprintf(key, "%.30s|%.5f|%.5f", e.uid, e.lat, e.lon);
                if (seen_before(key)) continue;
                handle_event(&e, 'R', (const char *)info, il);
            }
        }
        if (got < sizeof b) break;
    }
}

void radio_status(char *out)
{
    if (!cfg.radioOn) { out[0] = 0; return; }
    if (!radioOk) sprintf(out, "  Radio: %s", lastErr[0] ? lastErr : "off");
    else sprintf(out, "  Radio %s rx %ld tx %ld", cfg.radioCom, rxFrames, txFrames);
}
