/* TAK98 - File > Get certificate from server: TAK Server certificate enrollment with username and password */
#include "takxp.h"

typedef struct { int ok; char err[200]; } ENRES;
static HWND hDlg;
static int running;

static void step_cb(int step) { if (hDlg) PostMessageA(hDlg, WM_ENROLL_STEP, step, 0); }

static DWORD WINAPI enroll_thread(LPVOID p)
{
    ENROLLOPT *o = (ENROLLOPT *)p;
    ENRES *r = (ENRES *)calloc(1, sizeof(ENRES));
    if (r) r->ok = enroll_run(o, step_cb, r->err, sizeof r->err);
    memset(o->pass, 0, sizeof o->pass);
    free(o);
    if (r && !(hDlg && PostMessageA(hDlg, WM_ENROLL_DONE, 0, (LPARAM)r))) free(r);
    return 0;
}

static void set_status(const char *s) { SetDlgItemTextA(hDlg, IDC_ENSTATUS, s); }

static void start(HWND d)
{
    ENROLLOPT *o = (ENROLLOPT *)calloc(1, sizeof(ENROLLOPT));
    DWORD id;
    HANDLE h;
    char port[16];
    if (!o) return;
    GetDlgItemTextA(d, IDC_ENHOST, o->host, sizeof o->host);
    GetDlgItemTextA(d, IDC_ENPORT, port, sizeof port);
    GetDlgItemTextA(d, IDC_ENUSER, o->user, sizeof o->user);
    GetDlgItemTextA(d, IDC_ENPASS, o->pass, sizeof o->pass);
    o->port = atoi(port);
    if (!o->host[0] || o->port <= 0 || o->port > 65535 || !o->user[0] || !o->pass[0]) {
        free(o);
        MessageBoxA(d, "Fill in the server, port, username and password.", APP_NAME, MB_ICONEXCLAMATION);
        return;
    }
    scopy(o->uid, cfg.uid, sizeof o->uid);
    scopy(o->caFile, cfg.caFile, sizeof o->caFile);
    o->verifyName = cfg.verifyName;
    scopy(o->outDir, exeDir, sizeof o->outDir);
    h = CreateThread(NULL, 0, enroll_thread, o, 0, &id);
    if (!h) { memset(o->pass, 0, sizeof o->pass); free(o); return; }
    CloseHandle(h);
    SetDlgItemTextA(d, IDC_ENPASS, "");
    running = 1;
    EnableWindow(GetDlgItem(d, IDC_ENGO), FALSE);
    set_status("Signing in...");
}

static BOOL CALLBACK EnrollProc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG:
        hDlg = d;
        SetDlgItemTextA(d, IDC_ENHOST, cfg.host);
        SetDlgItemTextA(d, IDC_ENPORT, "8446");
        SendDlgItemMessageA(d, IDC_ENUSER, EM_LIMITTEXT, 90, 0);
        SendDlgItemMessageA(d, IDC_ENPASS, EM_LIMITTEXT, 90, 0);
        set_status(cfg.caFile[0]
            ? "Your CA file checks the server. TAK XP makes its own key; the password is not saved."
            : "No CA file is set, so TAK XP trusts this server for this one sign-in. The password is not saved.");
        return TRUE;
    case WM_ENROLL_STEP:
        set_status(wp == 1 ? "Signing in..." :
                   wp == 2 ? "Making a key. This can take a minute on an older PC..." :
                             "Getting the certificate...");
        return TRUE;
    case WM_ENROLL_DONE: {
        ENRES *r = (ENRES *)lp;
        char t[300];
        running = 0;
        EnableWindow(GetDlgItem(d, IDC_ENGO), TRUE);
        if (r->ok) {
            _snprintf(cfg.caFile, sizeof cfg.caFile - 1, "%sCA.PEM", exeDir);
            _snprintf(cfg.certFile, sizeof cfg.certFile - 1, "%sCLIENT.PEM", exeDir);
            _snprintf(cfg.keyFile, sizeof cfg.keyFile - 1, "%sCLIENT.KEY", exeDir);
            GetDlgItemTextA(d, IDC_ENHOST, cfg.host, sizeof cfg.host);
            if (!cfg.tls) { cfg.tls = 1; cfg.port = 8089; }
            cfg.tcp = 1;
            set_status("Done. CA.PEM, CLIENT.PEM and CLIENT.KEY are saved in the TAK XP folder.");
            chat_add(APP_NAME, "", "New client certificate saved. Connecting to the server with it.");
            diag("enrollment ok for %s", cfg.host);
            free(r);
            EndDialog(d, IDOK);
            return TRUE;
        }
        sprintf(t, "Could not get a certificate: %.200s", r->err[0] ? r->err : "error");
        set_status(t);
        diag("enrollment failed: %s", r->err);
        free(r);
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_ENGO: if (!running) start(d); return TRUE;
        case IDCANCEL: EndDialog(d, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}

/* returns 1 when a new certificate was saved and the settings now use it */
int enroll_dialog(HWND owner)
{
    int r = (int)DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_ENROLL), owner, (DLGPROC)EnrollProc);
    hDlg = NULL;
    running = 0;
    return r == IDOK;
}
