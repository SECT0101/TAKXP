/* TAK98 - TAK Server channels: list your groups and turn them on or off (like ATAK's Channels) */
#include "takxp.h"

#define MAXCH 64
typedef struct {
    int put;                             /* 0 list, 1 set then list */
    char *body;
    char host[128];
    int port, tls, verifyName, insecure;
    char ca[MAX_PATH], cert[MAX_PATH], key[MAX_PATH], uid[64];
} CHJOB;
typedef struct { int put, status, n; char err[160]; CHANINFO g[MAXCH]; } CHRES;

static CHANINFO ch[MAXCH];               /* one entry per group and direction, as the server sent them */
static int nch, busy, known;            /* known: the list has been fetched at least once */
static int again;                        /* a refresh was asked for while busy */
static HWND hDlg;

static int request(CONN **cp, CHJOB *j, const char *method, const char *path, const char *body,
                   unsigned char **resp, int *rlen, char *err, int errn)
{
    CONNOPT o;
    int ka, st;
    memset(&o, 0, sizeof o);
    o.tls = j->tls; o.verifyName = j->verifyName; o.insecure = j->insecure;
    if (j->tls) { o.caFile = j->ca; o.certFile = j->cert; o.keyFile = j->key; }
    o.connectTimeoutMs = 15000;
    *cp = conn_open(j->host, j->port, &o, err, errn);
    if (!*cp) return -1;
    st = http_request(*cp, method, j->host, path, body ? "application/json" : NULL,
                      (const unsigned char *)body, body ? (int)strlen(body) : 0, resp, rlen, &ka);
    conn_close(*cp); *cp = NULL;
    if (st < 0) scopy(err, "no answer from the server", errn);
    return st;
}

static DWORD WINAPI ch_thread(LPVOID p)
{
    CHJOB *j = (CHJOB *)p;
    CHRES *r = (CHRES *)calloc(1, sizeof(CHRES));
    CONN *c = NULL;
    unsigned char *resp = NULL;
    int rlen = 0;
    char path[200];
    if (!r) { free(j->body); free(j); return 0; }
    r->put = j->put;
    if (j->put) {
        sprintf(path, "/Marti/api/groups/active?clientUid=%s", j->uid);
        r->status = request(&c, j, "PUT", path, j->body, &resp, &rlen, r->err, sizeof r->err);
        free(resp); resp = NULL;
        if (r->status != 200) goto done;
    }
    r->status = request(&c, j, "GET", "/Marti/api/groups/all?useCache=true", NULL, &resp, &rlen, r->err, sizeof r->err);
    if (r->status == 200 && resp) {
        char *s = (char *)malloc(rlen + 1);
        if (s) {
            memcpy(s, resp, rlen); s[rlen] = 0;
            r->n = parse_groups(s, r->g, MAXCH);
            if (r->n < 0) { r->n = 0; strcpy(r->err, "could not read the channel list"); r->status = -1; }
            free(s);
        }
    }
done:
    free(resp);
    if (!PostMessageA(hMain, WM_CHAN_DONE, 0, (LPARAM)r)) free(r);
    free(j->body);
    free(j);
    return 0;
}

static void status(const char *s) { if (hDlg) SetDlgItemTextA(hDlg, IDC_CHSTATUS, s); }

static void enable_buttons(void)
{
    if (!hDlg) return;
    EnableWindow(GetDlgItem(hDlg, IDC_CHREFRESH), !busy);
    EnableWindow(GetDlgItem(hDlg, IDC_CHAPPLY), !busy && nch > 0);
}

static int start(char *putBody)
{
    CHJOB *j = (CHJOB *)calloc(1, sizeof(CHJOB));
    DWORD id;
    HANDLE h;
    if (!j) { free(putBody); return 0; }
    j->put = putBody != NULL;
    j->body = putBody;
    scopy(j->host, cfg.host, sizeof j->host);
    j->port = cfg.apiPort; j->tls = cfg.apiTls;
    j->verifyName = cfg.verifyName; j->insecure = cfg.insecure;
    scopy(j->ca, cfg.caFile, sizeof j->ca);
    scopy(j->cert, cfg.certFile, sizeof j->cert);
    scopy(j->key, cfg.keyFile, sizeof j->key);
    scopy(j->uid, cfg.uid, sizeof j->uid);
    h = CreateThread(NULL, 0, ch_thread, j, 0, &id);
    if (!h) { free(j->body); free(j); return 0; }
    CloseHandle(h);
    busy = 1;
    enable_buttons();
    status(putBody ? "Changing channels..." : "Asking the server for your channels...");
    return 1;
}

/* channel count for the status bar: "" until known */
void channels_status(char *out)
{
    int i, k, names = 0, on = 0;
    out[0] = 0;
    if (!known || !nch) return;
    for (i = 0; i < nch; i++) {
        int seen = 0, act = 0;
        for (k = 0; k < i; k++) if (!strcmp(ch[k].name, ch[i].name)) seen = 1;
        if (seen) continue;
        names++;
        for (k = i; k < nch; k++) if (!strcmp(ch[k].name, ch[i].name) && ch[k].active) act = 1;
        on += act;
    }
    sprintf(out, "CH %d/%d", on, names);
}

/* fetch the list without the window: after connecting, and when the server says channels changed */
void channels_refresh(void)
{
    if (!cfg.tcp || !cfg.tls || !cfg.host[0] || !cfg.certFile[0]) return;
    if (busy) { again = 1; return; }
    start(NULL);
}

/* the list shows each channel name once; it is on if the server has it on in either direction */
static void fill_list(void)
{
    HWND lv = GetDlgItem(hDlg, IDC_CHLIST);
    int i, k, row = 0;
    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
    for (i = 0; i < nch; i++) {
        LVITEMA it;
        int on = 0, seen = 0;
        for (k = 0; k < i; k++) if (!strcmp(ch[k].name, ch[i].name)) seen = 1;
        if (seen) continue;
        for (k = i; k < nch; k++) if (!strcmp(ch[k].name, ch[i].name) && ch[k].active) on = 1;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = row;
        it.pszText = ch[i].name;
        it.lParam = i;
        SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
        it.mask = LVIF_TEXT; it.iSubItem = 1;
        for (k = i; k < nch; k++) if (!strcmp(ch[k].name, ch[i].name) && ch[k].desc[0]) break;
        it.pszText = k < nch ? ch[k].desc : (char *)"";
        SendMessageA(lv, LVM_SETITEMTEXTA, row, (LPARAM)&it);
        ListView_SetCheckState(lv, row, on);
        row++;
    }
}

static void apply(void)
{
    HWND lv = GetDlgItem(hDlg, IDC_CHLIST);
    int rows = (int)SendMessageA(lv, LVM_GETITEMCOUNT, 0, 0), r, k, any = 0;
    char *body;
    CHANINFO *g = (CHANINFO *)malloc(sizeof ch);
    if (!g) return;
    memcpy(g, ch, sizeof ch);
    for (r = 0; r < rows; r++) {
        LVITEMA it;
        int on = ListView_GetCheckState(lv, r) ? 1 : 0;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_PARAM; it.iItem = r;
        SendMessageA(lv, LVM_GETITEMA, 0, (LPARAM)&it);
        for (k = 0; k < nch; k++) if (!strcmp(g[k].name, ch[it.lParam].name)) g[k].active = on;
        any |= on;
    }
    if (!any) {
        free(g);
        MessageBoxA(hDlg, "Leave at least one channel on. The server needs one to send you anything.", APP_NAME, MB_ICONEXCLAMATION);
        return;
    }
    body = (char *)malloc(nch * sizeof ch[0].raw + 16);
    if (!body || build_groups_put(g, nch, body, nch * (int)sizeof ch[0].raw + 16) < 0) {
        free(body); free(g); status("Too many channels to send."); return;
    }
    free(g);
    start(body);
}

static BOOL CALLBACK ChanProc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG: {
        HWND lv = GetDlgItem(d, IDC_CHLIST);
        LVCOLUMNA col;
        hDlg = d;
        SendMessageA(lv, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (char *)"Channel"; col.cx = 150;
        SendMessageA(lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
        col.pszText = (char *)"Description"; col.cx = 260;
        SendMessageA(lv, LVM_INSERTCOLUMNA, 1, (LPARAM)&col);
        if (known) { fill_list(); status("Tick the channels you want, then Apply."); }
        if (!busy) start(NULL); else { enable_buttons(); status("Asking the server for your channels..."); }
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_CHREFRESH: if (!busy) start(NULL); return TRUE;
        case IDC_CHAPPLY:   if (!busy && nch) apply(); return TRUE;
        case IDCANCEL:      EndDialog(d, 0); return TRUE;
        }
        break;
    }
    return FALSE;
}

void channels_on_done(LPARAM lp)
{
    CHRES *r = (CHRES *)lp;
    char t[240];
    busy = 0;
    if (r->status == 200) {
        memcpy(ch, r->g, sizeof ch);
        nch = r->n;
        known = 1;
        if (hDlg) {
            fill_list();
            if (!nch) status("The server lists no channels for your certificate.");
            else if (r->put) status("Channels changed. Tick or untick, then Apply.");
            else status("Tick the channels you want, then Apply.");
        }
        if (r->put) chat_add(APP_NAME, "", "Server channels changed.");
    } else if (hDlg) {
        if (r->status > 0) {
            if (r->put && r->status == 400)
                sprintf(t, "The server refused the change (HTTP 400). It must allow channel selection (x509 group cache).");
            else
                sprintf(t, "Server answered HTTP %d.", r->status);
        } else
            sprintf(t, "Could not reach the server: %.180s", r->err[0] ? r->err : "error");
        status(t);
    } else if (r->status == 404 || r->status == 403) {
        known = 0;                       /* server has no channel API for us: show nothing */
    }
    free(r);
    enable_buttons();
    ui_status_refresh();
    if (again) { again = 0; channels_refresh(); }
}

void channels_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_CHANNELS), owner, (DLGPROC)ChanProc);
    hDlg = NULL;
}
