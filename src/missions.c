/* TAK XP - TAK Server Data Sync missions: list, follow (subscribe), pull the mission's map items
 * (/Marti/api/missions/{name}/cot) and files (/Marti/sync/content), re-sync when the server says the
 * mission changed (t-x-m-c). */
#include "takxp.h"

#define MJ_LIST   0
#define MJ_SUB    1
#define MJ_UNSUB  2
#define MJ_COT    3
#define MJ_DETAIL 4
#define MJ_FILE   5

typedef struct {
    int kind;
    char method[8], url[600], mission[96], hash[80], name[128];
    int verifyName, insecure;
    char ca[MAX_PATH], cert[MAX_PATH], key[MAX_PATH];
} MJOB;

typedef struct {
    int kind, status;
    char err[160], mission[96], hash[80], name[128];
    unsigned char *data;
    int len;
} MRES;

#define MAXMS 100
static MISSIONINFO ms[MAXMS];
static int nms;
static HWND hDlg;
static int jobs;
static int synced;               /* followed missions synced since the server connection came up */
static DWORD changeAt[8];
static char changeName[8][96];
static char msIni[MAX_PATH + 32];

static DWORD WINAPI mjob_thread(LPVOID p)
{
    MJOB *j = (MJOB *)p;
    MRES *r = (MRES *)calloc(1, sizeof(MRES));
    char host[128], path[520];
    int tls, port, ka;
    CONN *c;
    CONNOPT o;
    if (!r) { free(j); return 0; }
    r->kind = j->kind;
    scopy(r->mission, j->mission, sizeof r->mission);
    scopy(r->hash, j->hash, sizeof r->hash);
    scopy(r->name, j->name, sizeof r->name);
    if (!url_split(j->url, &tls, host, sizeof host, &port, path, sizeof path)) strcpy(r->err, "bad URL");
    else {
        memset(&o, 0, sizeof o);
        o.tls = tls; o.verifyName = j->verifyName; o.insecure = j->insecure;
        if (tls) { o.caFile = j->ca; o.certFile = j->cert; o.keyFile = j->key; }
        o.connectTimeoutMs = 15000;
        c = conn_open(host, port, &o, r->err, sizeof r->err);
        if (c) {
            r->status = http_request_ex(c, j->method, host, path, !strcmp(j->method, "PUT") ? "application/json" : NULL,
                                        "Accept: application/json, application/xml, */*\r\n", NULL, 0, &r->data, &r->len, &ka);
            if (r->status < 0) strcpy(r->err, "no answer from the server");
            conn_close(c);
        }
    }
    if (!PostMessageA(hMain, WM_MISSION_DONE, 0, (LPARAM)r)) { free(r->data); free(r); }
    free(j);
    return 0;
}

static void api_base(char *out)
{
    sprintf(out, "%s://%s:%d", cfg.apiTls ? "https" : "http", cfg.host, cfg.apiPort);
}

/* mission names go into the URL path */
static void url_enc(const char *in, char *out, int n)
{
    static const char hex[] = "0123456789ABCDEF";
    int i = 0;
    for (; *in && i < n - 4; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[i++] = (char)c;
        else { out[i++] = '%'; out[i++] = hex[c >> 4]; out[i++] = hex[c & 15]; }
    }
    out[i] = 0;
}

static int mjob(int kind, const char *method, const char *pathq, const char *mission, const char *hash, const char *name)
{
    MJOB *j;
    DWORD id;
    HANDLE h;
    char base[200];
    if (!cfg.host[0]) return 0;
    j = (MJOB *)calloc(1, sizeof(MJOB));
    if (!j) return 0;
    api_base(base);
    j->kind = kind;
    scopy(j->method, method, sizeof j->method);
    _snprintf(j->url, sizeof j->url, "%s%s", base, pathq);
    j->url[sizeof j->url - 1] = 0;
    if (mission) scopy(j->mission, mission, sizeof j->mission);
    if (hash) scopy(j->hash, hash, sizeof j->hash);
    if (name) scopy(j->name, name, sizeof j->name);
    j->verifyName = cfg.verifyName;
    j->insecure = cfg.insecure;
    scopy(j->ca, cfg.caFile, sizeof j->ca);
    scopy(j->cert, cfg.certFile, sizeof j->cert);
    scopy(j->key, cfg.keyFile, sizeof j->key);
    h = CreateThread(NULL, 0, mjob_thread, j, 0, &id);
    if (!h) { free(j); return 0; }
    CloseHandle(h);
    jobs++;
    return 1;
}

/* ---- followed missions (cfg.missions = "a|b|c") ---- */
static int followed(const char *name)
{
    const char *p = cfg.missions;
    size_t l = strlen(name);
    if (!l) return 0;
    while (*p) {
        const char *e = strchr(p, '|');
        size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k == l && !strncmp(p, name, l)) return 1;
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

static void follow_set(const char *name, int on)
{
    char out[sizeof cfg.missions];
    const char *p = cfg.missions;
    int o = 0;
    out[0] = 0;
    while (*p) {
        const char *e = strchr(p, '|');
        size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k && !(k == strlen(name) && !strncmp(p, name, k)) && o + (int)k + 2 < (int)sizeof out) {
            if (o) out[o++] = '|';
            memcpy(out + o, p, k); o += (int)k; out[o] = 0;
        }
        if (!e) break;
        p = e + 1;
    }
    if (on && o + (int)strlen(name) + 2 < (int)sizeof out) {
        if (o) out[o++] = '|';
        strcpy(out + o, name);
    }
    scopy(cfg.missions, out, sizeof cfg.missions);
    cfg_save();
}

/* ---- sync one mission: subscribe, then its map items and its files ---- */
static void sync_one(const char *name)
{
    char enc[300], q[600];
    url_enc(name, enc, sizeof enc);
    sprintf(q, "/Marti/api/missions/%s/subscription?uid=%s", enc, cfg.uid);
    mjob(MJ_SUB, "PUT", q, name, NULL, NULL);
    sprintf(q, "/Marti/api/missions/%s/cot", enc);
    mjob(MJ_COT, "GET", q, name, NULL, NULL);
    sprintf(q, "/Marti/api/missions/%s", enc);
    mjob(MJ_DETAIL, "GET", q, name, NULL, NULL);
}

static void sync_all(void)
{
    char tmp[sizeof cfg.missions], *p, *e;
    scopy(tmp, cfg.missions, sizeof tmp);
    for (p = tmp; p && *p; p = e) {
        e = strchr(p, '|');
        if (e) *e++ = 0;
        if (*p) sync_one(p);
    }
}

/* ---- dialog ---- */
static void dlg_status(const char *s) { if (hDlg) SetDlgItemTextA(hDlg, IDC_MS_STATUS, s); }

static void fill_list(void)
{
    HWND l;
    int i, sel;
    char t[40];
    if (!hDlg) return;
    l = GetDlgItem(hDlg, IDC_MS_LIST);
    sel = (int)SendMessageA(l, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    SendMessageA(l, LVM_DELETEALLITEMS, 0, 0);
    for (i = 0; i < nms; i++) {
        LVITEMA it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = ms[i].name;
        SendMessageA(l, LVM_INSERTITEMA, 0, (LPARAM)&it);
        it.iSubItem = 1; it.pszText = followed(ms[i].name) ? "Yes" : "";
        SendMessageA(l, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        sprintf(t, "%d", ms[i].nuids);
        it.iSubItem = 2; it.pszText = t;
        SendMessageA(l, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        sprintf(t, "%d", ms[i].ncontents);
        it.iSubItem = 3; it.pszText = t;
        SendMessageA(l, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        it.iSubItem = 4; it.pszText = ms[i].locked ? "(password or invite only)" : ms[i].desc;
        SendMessageA(l, LVM_SETITEMTEXTA, i, (LPARAM)&it);
    }
    if (sel >= 0 && sel < nms) {
        LVITEMA it;
        memset(&it, 0, sizeof it);
        it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageA(l, LVM_SETITEMSTATE, sel, (LPARAM)&it);
    }
}

static int selected(void)
{
    int s = hDlg ? (int)SendDlgItemMessageA(hDlg, IDC_MS_LIST, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED) : -1;
    return s >= 0 && s < nms ? s : -1;
}

static void refresh(void)
{
    if (!cfg.host[0]) { dlg_status("Set up a TAK Server first (File > Settings)."); return; }
    if (mjob(MJ_LIST, "GET", "/Marti/api/missions?passwordProtected=true", NULL, NULL, NULL)) dlg_status("Asking the server for its missions...");
}

static BOOL CALLBACK MsProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG: {
        static const char *hdr[] = { "Mission", "Following", "Items", "Files", "Description" };
        static const int wid[] = { 130, 60, 44, 40, 200 };
        HWND l = GetDlgItem(dlg, IDC_MS_LIST);
        int i;
        hDlg = dlg;
        SendMessageA(l, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        for (i = 0; i < 5; i++) {
            LVCOLUMNA c;
            memset(&c, 0, sizeof c);
            c.mask = LVCF_TEXT | LVCF_WIDTH;
            c.pszText = (char *)hdr[i];
            c.cx = wid[i];
            SendMessageA(l, LVM_INSERTCOLUMNA, i, (LPARAM)&c);
        }
        fill_list();
        refresh();
        return TRUE;
    }
    case WM_NOTIFY:
        if (((NMHDR *)lp)->idFrom == IDC_MS_LIST && ((NMHDR *)lp)->code == NM_DBLCLK) SendMessageA(dlg, WM_COMMAND, IDC_MS_JOIN, 0);
        break;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_MS_REFRESH: refresh(); return TRUE;
        case IDC_MS_JOIN: {
            int s = selected();
            char t[200];
            if (s < 0) { dlg_status("Pick a mission first."); return TRUE; }
            if (ms[s].locked && !followed(ms[s].name)) {
                dlg_status("That mission needs a password or an invitation. Join it from ATAK or WinTAK once, then follow it here.");
            }
            follow_set(ms[s].name, 1);
            sync_one(ms[s].name);
            sprintf(t, "Following \"%.80s\" - getting its map items and files...", ms[s].name);
            dlg_status(t);
            fill_list();
            return TRUE;
        }
        case IDC_MS_LEAVE: {
            int s = selected();
            char enc[300], q[600], t[200];
            if (s < 0) { dlg_status("Pick a mission first."); return TRUE; }
            url_enc(ms[s].name, enc, sizeof enc);
            sprintf(q, "/Marti/api/missions/%s/subscription?uid=%s", enc, cfg.uid);
            mjob(MJ_UNSUB, "DELETE", q, ms[s].name, NULL, NULL);
            follow_set(ms[s].name, 0);
            sprintf(t, "Stopped following \"%.80s\". Its items stay on the map until they go stale.", ms[s].name);
            dlg_status(t);
            fill_list();
            return TRUE;
        }
        case IDC_MS_SYNC:
            if (!cfg.missions[0]) { dlg_status("You are not following any missions yet."); return TRUE; }
            sync_all();
            dlg_status("Syncing the missions you follow...");
            return TRUE;
        case IDCANCEL: EndDialog(dlg, 0); hDlg = NULL; return TRUE;
        }
        break;
    case WM_DESTROY: hDlg = NULL; break;
    }
    return FALSE;
}

void missions_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_MISSIONS), owner, (DLGPROC)MsProc);
}

/* ---- results ---- */
static int have_file(const char *mission, const char *hash)
{
    char v[8];
    if (!msIni[0]) sprintf(msIni, "%sPACKAGES\\MISSIONS.INI", exeDir);
    GetPrivateProfileStringA(mission, hash, "", v, sizeof v, msIni);
    return v[0] == '1';
}

static void cot_list(const char *mission, const char *xml, int len)
{
    const char *p = xml, *end = xml + len;
    int n = 0;
    static EVT e;
    while (p < end && (p = strstr(p, "<event")) != NULL) {
        const char *q = strstr(p, "</event>");
        char *one;
        int ol;
        if (!q) break;
        q += 8;
        ol = (int)(q - p);
        one = (char *)malloc(ol + 1);
        if (!one) break;
        memcpy(one, p, ol); one[ol] = 0;
        if (parse_xml_event(one, &e)) {
            if (e.staleSecs < 3600) e.staleSecs = 86400;    /* mission items stay while you follow the mission */
            handle_event(&e, 'S', one, ol);
            n++;
        }
        free(one);
        p = q;
    }
    if (n) { char t[160]; sprintf(t, "Mission \"%.80s\": %d map item(s).", mission, n); status_note(t); }
    ui_refresh_soon();
}

void missions_on_done(LPARAM lp)
{
    MRES *r = (MRES *)lp;
    char t[300];
    jobs--;
    switch (r->kind) {
    case MJ_LIST:
        if (r->status == 200 && r->data) {
            char *z = (char *)realloc(r->data, r->len + 1);
            if (z) { r->data = (unsigned char *)z; z[r->len] = 0; }
            nms = parse_missions((char *)r->data, ms, MAXMS);
            if (nms < 0) { nms = 0; dlg_status("The server's answer was not understood."); }
            else { sprintf(t, "%d mission(s) on the server.", nms); dlg_status(t); }
            fill_list();
        } else {
            if (r->status > 0) sprintf(t, "Server answered HTTP %d (check the API port in File > Server certificates).", r->status);
            else sprintf(t, "Could not reach the server API: %.150s", r->err);
            dlg_status(t);
        }
        break;
    case MJ_SUB:
        if (r->status != 200 && r->status != 201) {
            if (r->status == 403 || r->status == 401) sprintf(t, "Mission \"%.80s\": the server will not let you follow it (password or invitation needed).", r->mission);
            else if (r->status == 404) sprintf(t, "Mission \"%.80s\" is gone from the server.", r->mission);
            else if (r->status > 0) sprintf(t, "Mission \"%.80s\": subscribe answered HTTP %d.", r->mission, r->status);
            else sprintf(t, "Mission \"%.80s\": %.150s", r->mission, r->err);
            chat_add(APP_NAME, "", t);
            dlg_status(t);
        }
        break;
    case MJ_COT:
        if (r->status == 200 && r->data && r->len > 0) cot_list(r->mission, (const char *)r->data, r->len);
        break;
    case MJ_DETAIL:
        if (r->status == 200 && r->data) {
            static MCONTENT mc[100];
            int n, i, got = 0;
            char *z = (char *)realloc(r->data, r->len + 1);
            if (z) { r->data = (unsigned char *)z; z[r->len] = 0; }
            n = parse_mission_contents((char *)r->data, mc, 100);
            for (i = 0; i < n; i++) {
                char q[200];
                if (have_file(r->mission, mc[i].hash)) continue;
                _snprintf(q, sizeof q - 1, "/Marti/sync/content?hash=%.80s", mc[i].hash); q[sizeof q - 1] = 0;
                if (mjob(MJ_FILE, "GET", q, r->mission, mc[i].hash, mc[i].name)) got++;
            }
            if (got) { sprintf(t, "Mission \"%.80s\": downloading %d file(s)...", r->mission, got); dlg_status(t); status_note(t); }
        }
        break;
    case MJ_FILE:
        if (r->status == 200 && r->data && r->len > 0) {
            char hex[65], dir[MAX_PATH + 140], file[MAX_PATH * 2], fn[128], msg[200];
            int i, k;
            sha256_hex(r->data, r->len, hex);
            if (lstrcmpiA(hex, r->hash)) {
                sprintf(t, "Mission \"%.60s\": file \"%.60s\" failed its SHA-256 check - not used.", r->mission, r->name);
                chat_add(APP_NAME, "", t);
                break;
            }
            sprintf(dir, "%sPACKAGES", exeDir);
            CreateDirectoryA(dir, NULL);
            strcat(dir, "\\MISSIONS");
            CreateDirectoryA(dir, NULL);
            for (i = 0, k = 0; r->name[k] && i < (int)sizeof fn - 1; k++) {
                char c = r->name[k];
                fn[i++] = (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') ? '_' : c;
            }
            fn[i] = 0;
            if (!fn[0]) scopy(fn, r->hash, sizeof fn);
            sprintf(file, "%s\\%s", dir, fn);
            {
                HANDLE h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                DWORD w;
                if (h != INVALID_HANDLE_VALUE) { WriteFile(h, r->data, r->len, &w, NULL); CloseHandle(h); }
            }
            WritePrivateProfileStringA(r->mission, r->hash, "1", msIni);
            k = import_any(file, 0, msg);
            _snprintf(t, sizeof t - 1, "Mission \"%.60s\": %.80s - %.120s", r->mission, fn, k > 0 ? msg : "saved in PACKAGES\\MISSIONS"); t[sizeof t - 1] = 0;
            chat_add(APP_NAME, "", t);
            ui_refresh_soon();
        } else {
            if (r->status > 0) sprintf(t, "Mission \"%.60s\": file \"%.60s\" download answered HTTP %d.", r->mission, r->name, r->status);
            else sprintf(t, "Mission \"%.60s\": file \"%.60s\": %.120s", r->mission, r->name, r->err);
            chat_add(APP_NAME, "", t);
        }
        break;
    }
    free(r->data);
    free(r);
}

/* t-x-m-c: the server says a mission changed; re-sync it a few seconds later (changes come in bursts) */
void missions_on_change(const char *name)
{
    int i, slot = 0;
    if (!name[0] || !followed(name)) return;
    for (i = 0; i < 8; i++) {
        if (!strcmp(changeName[i], name)) { slot = i; break; }
        if (!changeName[i][0]) slot = i;
    }
    scopy(changeName[slot], name, sizeof changeName[slot]);
    changeAt[slot] = GetTickCount() + 3000;
}

/* once a second from the UI timer: sync when the server connection comes up, and after changes */
void missions_tick(int serverUp)
{
    int i;
    if (!serverUp) { synced = 0; return; }
    if (!synced && cfg.missions[0]) { synced = 1; sync_all(); }
    for (i = 0; i < 8; i++)
        if (changeName[i][0] && (long)(GetTickCount() - changeAt[i]) >= 0) {
            char enc[300], q[600];
            url_enc(changeName[i], enc, sizeof enc);
            sprintf(q, "/Marti/api/missions/%s/cot", enc);
            mjob(MJ_COT, "GET", q, changeName[i], NULL, NULL);
            sprintf(q, "/Marti/api/missions/%s", enc);
            mjob(MJ_DETAIL, "GET", q, changeName[i], NULL, NULL);
            changeName[i][0] = 0;
        }
}
