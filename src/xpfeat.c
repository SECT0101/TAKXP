/* TAK XP - XP additions: video feeds in VLC, photos from data packages, tablet keyboard,
 * quick replies */
#include "takxp.h"
#include <shellapi.h>

static int isalnum_(int c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
#define isalnum isalnum_

unsigned char *stbi_load_from_memory(const unsigned char *b, int len, int *x, int *y, int *comp, int req);
void stbi_image_free(void *p);

/* ------------------------------------------------------------------ */
/* video feeds                                                          */
/* ------------------------------------------------------------------ */
#define MAXVID 40
typedef struct { char url[256], name[64], uid[96]; DWORD seen; } VIDEO;
static VIDEO vids[MAXVID];
static int nvids;

void video_note(const char *url, const char *name, const char *uid)
{
    int i;
    if (!url || !url[0]) return;
    for (i = 0; i < nvids; i++) if (!strcmp(vids[i].url, url) || (uid && uid[0] && !strcmp(vids[i].uid, uid))) break;
    if (i == nvids) {
        if (nvids == MAXVID) { memmove(vids, vids + 1, (MAXVID - 1) * sizeof(VIDEO)); nvids--; i = nvids; }
        nvids++;
        memset(&vids[i], 0, sizeof vids[i]);
    }
    scopy(vids[i].url, url, sizeof vids[i].url);
    if (name && name[0]) scopy(vids[i].name, name, sizeof vids[i].name);
    else if (!vids[i].name[0]) scopy(vids[i].name, "Video", sizeof vids[i].name);
    if (uid) scopy(vids[i].uid, uid, sizeof vids[i].uid);
    vids[i].seen = GetTickCount();
}

/* VLC's path from its installer's registry key, else the usual folder */
static int find_vlc(char *out, int n)
{
    HKEY k;
    char v[MAX_PATH];
    DWORD len, type;
    static const char *keys[] = { "SOFTWARE\\VideoLAN\\VLC", "SOFTWARE\\Wow6432Node\\VideoLAN\\VLC" };
    int i;
    for (i = 0; i < 2; i++) {
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        len = sizeof v;
        if (RegQueryValueExA(k, NULL, NULL, &type, (BYTE *)v, &len) == ERROR_SUCCESS && type == REG_SZ && v[0]) {
            v[sizeof v - 1] = 0;
            RegCloseKey(k);
            if (GetFileAttributesA(v) != INVALID_FILE_ATTRIBUTES) { lstrcpynA(out, v, n); return 1; }
        }
        len = sizeof v;
        if (RegQueryValueExA(k, "InstallDir", NULL, &type, (BYTE *)v, &len) == ERROR_SUCCESS && type == REG_SZ && v[0]) {
            v[sizeof v - 1] = 0;
            RegCloseKey(k);
            _snprintf(out, n, "%s\\vlc.exe", v);
            out[n - 1] = 0;
            if (GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES) return 1;
            continue;
        }
        RegCloseKey(k);
    }
    if (ExpandEnvironmentStringsA("%ProgramFiles%\\VideoLAN\\VLC\\vlc.exe", v, sizeof v) && GetFileAttributesA(v) != INVALID_FILE_ATTRIBUTES) {
        lstrcpynA(out, v, n);
        return 1;
    }
    return 0;
}

void video_watch(HWND owner, const char *url, const char *name)
{
    char vlc[MAX_PATH], args[600];
    if (!url || !url[0]) return;
    if (find_vlc(vlc, sizeof vlc)) {
        _snprintf(args, sizeof args, "--network-caching=1000 %s--meta-title=\"%.60s\" \"%s\"",
                  !strncmp(url, "rtsp:", 5) ? "--rtsp-tcp " : "", name && name[0] ? name : "TAK XP video", url);
        args[sizeof args - 1] = 0;
        if ((INT_PTR)ShellExecuteA(owner, "open", vlc, args, NULL, SW_SHOWNORMAL) > 32) {
            diag("video: VLC %s", url);
            return;
        }
    }
    if ((INT_PTR)ShellExecuteA(owner, "open", url, NULL, NULL, SW_SHOWNORMAL) > 32) return;
    MessageBoxA(owner, "VLC media player is not installed.\n\nInstall VLC (version 3.0 runs on Windows XP SP3), then press Watch again.\n\n"
                       "The stream address is in the Videos window, ready to copy.", APP_TITLE, MB_ICONINFORMATION);
}

static void vid_fill(HWND dlg)
{
    HWND l = GetDlgItem(dlg, IDC_VD_LIST);
    int i;
    char t[340];
    SendMessageA(l, LB_RESETCONTENT, 0, 0);
    for (i = nvids - 1; i >= 0; i--) {
        _snprintf(t, sizeof t, "%s\t%s", vids[i].name, vids[i].url);
        t[sizeof t - 1] = 0;
        SendMessageA(l, LB_SETITEMDATA, SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)t), i);
    }
    if (nvids) SendMessageA(l, LB_SETCURSEL, 0, 0);
    SetDlgItemTextA(dlg, IDC_VD_NOTE, nvids ? "Pick a feed and press Watch. Feeds come from markers and video aliases sent over TAK."
                                            : "No video feeds yet. They show up here when a marker or video alias with a stream arrives. You can also type an address.");
}

static BOOL CALLBACK VideoProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        int tabs = 90;
        char vlc[MAX_PATH];
        SendDlgItemMessageA(dlg, IDC_VD_LIST, LB_SETTABSTOPS, 1, (LPARAM)&tabs);
        vid_fill(dlg);
        SetDlgItemTextA(dlg, IDC_VD_VLC, find_vlc(vlc, sizeof vlc) ? "VLC found." : "VLC is not installed (version 3.0 runs on Windows XP SP3).");
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_VD_LIST:
            if (HIWORD(wp) == LBN_SELCHANGE) {
                int s = (int)SendDlgItemMessageA(dlg, IDC_VD_LIST, LB_GETCURSEL, 0, 0);
                if (s >= 0) {
                    int i = (int)SendDlgItemMessageA(dlg, IDC_VD_LIST, LB_GETITEMDATA, s, 0);
                    if (i >= 0 && i < nvids) SetDlgItemTextA(dlg, IDC_VD_URL, vids[i].url);
                }
            } else if (HIWORD(wp) == LBN_DBLCLK) SendMessageA(dlg, WM_COMMAND, IDC_VD_WATCH, 0);
            return TRUE;
        case IDC_VD_WATCH: {
            char url[256], name[64] = "";
            int s = (int)SendDlgItemMessageA(dlg, IDC_VD_LIST, LB_GETCURSEL, 0, 0);
            GetDlgItemTextA(dlg, IDC_VD_URL, url, sizeof url);
            if (s >= 0) {
                int i = (int)SendDlgItemMessageA(dlg, IDC_VD_LIST, LB_GETITEMDATA, s, 0);
                if (i >= 0 && i < nvids && !strcmp(vids[i].url, url)) scopy(name, vids[i].name, sizeof name);
            }
            if (!url[0]) { MessageBoxA(dlg, "Pick a feed or type a stream address (rtsp://, rtmp://, http://, udp://).", APP_TITLE, MB_ICONINFORMATION); return TRUE; }
            video_watch(dlg, url, name);
            return TRUE;
        }
        case IDCANCEL: EndDialog(dlg, 0); return TRUE;
        }
    }
    return FALSE;
}

void videos_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_VIDEOS), owner, (DLGPROC)VideoProc);
}

/* ------------------------------------------------------------------ */
/* photos from data packages                                            */
/* ------------------------------------------------------------------ */
#define MAXPH 300
typedef struct { char path[MAX_PATH], name[96], uid[96], pkg[96]; } PHOTO;
static PHOTO ph[MAXPH];
static int nph;
static char phIni[MAX_PATH + 64];

static int is_image(const char *n)
{
    size_t l = strlen(n);
    if (l < 5) return 0;
    return !lstrcmpiA(n + l - 4, ".jpg") || !lstrcmpiA(n + l - 5, ".jpeg") || !lstrcmpiA(n + l - 4, ".png") || !lstrcmpiA(n + l - 4, ".bmp");
}

static void photo_dir(char *out)
{
    sprintf(out, "%sPACKAGES", exeDir);
    CreateDirectoryA(out, NULL);
    strcat(out, "\\PHOTOS");
    CreateDirectoryA(out, NULL);
}

static void photo_add(const char *path, const char *name, const char *uid, const char *pkg)
{
    int i;
    for (i = 0; i < nph; i++) if (!lstrcmpiA(ph[i].path, path)) break;
    if (i == nph) {
        if (nph == MAXPH) { memmove(ph, ph + 1, (MAXPH - 1) * sizeof(PHOTO)); nph--; i = nph; }
        nph++;
    }
    scopy(ph[i].path, path, sizeof ph[i].path);
    scopy(ph[i].name, name, sizeof ph[i].name);
    scopy(ph[i].uid, uid ? uid : "", sizeof ph[i].uid);
    scopy(ph[i].pkg, pkg ? pkg : "", sizeof ph[i].pkg);
}

/* photos saved earlier (PACKAGES\PHOTOS\PHOTOS.INI keeps which marker each belongs to) */
void photos_load(void)
{
    char dir[MAX_PATH + 32], pat[MAX_PATH + 40], full[MAX_PATH * 2];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    photo_dir(dir);
    _snprintf(phIni, sizeof phIni - 1, "%s\\PHOTOS.INI", dir);
    sprintf(pat, "%s\\*.*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char uid[96], pkg[96], name[96];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!is_image(fd.cFileName)) continue;
        _snprintf(full, sizeof full - 1, "%s\\%s", dir, fd.cFileName); full[sizeof full - 1] = 0;
        GetPrivateProfileStringA(fd.cFileName, "uid", "", uid, sizeof uid, phIni);
        GetPrivateProfileStringA(fd.cFileName, "package", "", pkg, sizeof pkg, phIni);
        GetPrivateProfileStringA(fd.cFileName, "name", fd.cFileName, name, sizeof name, phIni);
        photo_add(full, name, uid, pkg);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

int photo_for_uid(const char *uid, char *out, int n)
{
    int i;
    out[0] = 0;
    if (!uid || !uid[0]) return 0;
    for (i = nph - 1; i >= 0; i--) if (!strcmp(ph[i].uid, uid)) { lstrcpynA(out, ph[i].path, n); return 1; }
    return 0;
}

/* which marker a package entry belongs to: the manifest's <Parameter name="uid"> for that zipEntry,
   else the folder it sits in (ATAK keeps attachments in a folder named after the marker's uid) */
static void entry_uid(const char *man, const char *entry, char *uid, int n)
{
    const char *p, *q;
    char key[300];
    uid[0] = 0;
    if (man) {
        _snprintf(key, sizeof key, "zipEntry=\"%s\"", entry);
        key[sizeof key - 1] = 0;
        p = strstr(man, key);
        if (p) {
            const char *end = strstr(p, "</Content>");
            q = strstr(p, "name=\"uid\"");
            if (q && (!end || q < end)) {
                q = strstr(q, "value=\"");
                if (q && (!end || q < end)) {
                    int i = 0;
                    q += 7;
                    while (*q && *q != '"' && i < n - 1) uid[i++] = *q++;
                    uid[i] = 0;
                    return;
                }
            }
        }
    }
    p = strrchr(entry, '/');
    if (p && p > entry) {
        const char *s = p - 1;
        int i = 0;
        while (s > entry && s[-1] != '/') s--;
        while (s < p && i < n - 1) uid[i++] = *s++;
        uid[i] = 0;
        if (!strcmp(uid, "MANIFEST")) uid[0] = 0;
    }
}

typedef struct { const unsigned char *zip; int zlen; const char *pkg; char *man; int count; } PHCTX;
static int ph_cb(void *c, const char *name)
{
    PHCTX *x = (PHCTX *)c;
    unsigned char *d;
    int n;
    char dir[MAX_PATH + 32], file[MAX_PATH * 2], base[96], fn[160], uid[96];
    const char *b;
    int i, k;
    if (!is_image(name)) return 0;
    if (strstr(name, "iconset") || !strncmp(name, "icons/", 6)) return 0;
    d = zip_get(x->zip, x->zlen, name, &n);
    if (!d || n <= 0) { free(d); return 0; }
    b = strrchr(name, '/');
    b = b ? b + 1 : name;
    for (i = 0, k = 0; x->pkg[k] && i < 40; k++) {
        char ch = x->pkg[k];
        if (ch == '.' && !lstrcmpiA(x->pkg + k, ".zip")) break;
        base[i++] = (isalnum((unsigned char)ch) || ch == '-' || ch == '_') ? ch : '_';
    }
    base[i] = 0;
    for (i = 0, k = 0; b[k] && i < 100; k++) {
        char ch = b[k];
        fn[i++] = (isalnum((unsigned char)ch) || ch == '-' || ch == '_' || ch == '.') ? ch : '_';
    }
    fn[i] = 0;
    photo_dir(dir);
    _snprintf(file, sizeof file - 1, "%s\\%s_%s", dir, base, fn); file[sizeof file - 1] = 0;
    {
        HANDLE h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        DWORD w;
        if (h == INVALID_HANDLE_VALUE) { free(d); return 0; }
        WriteFile(h, d, n, &w, NULL);
        CloseHandle(h);
    }
    free(d);
    entry_uid(x->man, name, uid, sizeof uid);
    {
        const char *leaf = strrchr(file, '\\') + 1;
        WritePrivateProfileStringA(leaf, "uid", uid, phIni);
        WritePrivateProfileStringA(leaf, "package", x->pkg, phIni);
        WritePrivateProfileStringA(leaf, "name", b, phIni);
    }
    photo_add(file, b, uid, x->pkg);
    if (uid[0]) {
        int ci = contact_find(uid);
        if (ci >= 0) scopy(con[ci].photo, file, sizeof con[ci].photo);
    }
    x->count++;
    return 0;
}

/* save the pictures in a data package; returns how many */
int photos_from_zip(const unsigned char *d, int len, const char *path)
{
    PHCTX x;
    int ml;
    const char *pkg = strrchr(path, '\\');
    char dir[MAX_PATH + 32];
    if (!zip_is(d, len)) return 0;
    photo_dir(dir);
    if (!phIni[0]) _snprintf(phIni, sizeof phIni - 1, "%s\\PHOTOS.INI", dir);
    memset(&x, 0, sizeof x);
    x.zip = d; x.zlen = len;
    x.pkg = pkg ? pkg + 1 : path;
    x.man = (char *)zip_get(d, len, "MANIFEST/manifest.xml", &ml);
    if (x.man) {
        char *m2 = (char *)realloc(x.man, ml + 1);
        if (m2) { x.man = m2; x.man[ml] = 0; } else { free(x.man); x.man = NULL; }
    }
    zip_names(d, len, ph_cb, &x);
    free(x.man);
    if (x.count) ui_refresh_soon();
    return x.count;
}

/* a picture file on its own (a mission file, or an imported JPG): keep a copy with the photos */
int photos_add_file(const char *path)
{
    char dir[MAX_PATH + 32], file[MAX_PATH * 2];
    const char *leaf = strrchr(path, '\\');
    leaf = leaf ? leaf + 1 : path;
    if (!is_image(leaf)) return 0;
    photo_dir(dir);
    if (!phIni[0]) _snprintf(phIni, sizeof phIni - 1, "%s\\PHOTOS.INI", dir);
    _snprintf(file, sizeof file - 1, "%s\\%s", dir, leaf); file[sizeof file - 1] = 0;
    if (lstrcmpiA(file, path)) CopyFileA(path, file, FALSE);
    WritePrivateProfileStringA(leaf, "name", leaf, phIni);
    photo_add(file, leaf, "", "");
    return 1;
}

/* -------- photo viewer -------- */
static int phSel = -1;
static unsigned char *phPx;      /* BGRA, decoded once per selection */
static int phW, phH;

static void viewer_load(int i)
{
    int len, c;
    unsigned char *d, *rgba;
    free(phPx); phPx = NULL; phW = phH = 0;
    phSel = i;
    if (i < 0 || i >= nph) return;
    d = read_file(ph[i].path, &len);
    if (!d) return;
    rgba = stbi_load_from_memory(d, len, &phW, &phH, &c, 4);
    free(d);
    if (!rgba) { phW = phH = 0; return; }
    phPx = (unsigned char *)malloc((size_t)phW * phH * 4);
    if (phPx) {
        int k, n = phW * phH;
        for (k = 0; k < n; k++) {
            phPx[k * 4] = rgba[k * 4 + 2]; phPx[k * 4 + 1] = rgba[k * 4 + 1];
            phPx[k * 4 + 2] = rgba[k * 4]; phPx[k * 4 + 3] = 255;
        }
    } else phW = phH = 0;
    stbi_image_free(rgba);
}

static void viewer_draw(DRAWITEMSTRUCT *di)
{
    RECT r = di->rcItem;
    HBRUSH bg = CreateSolidBrush(RGB(32, 32, 32));
    FillRect(di->hDC, &r, bg);
    DeleteObject(bg);
    if (phPx && phW > 0 && phH > 0) {
        BITMAPINFO bi;
        int aw = r.right - r.left, ah = r.bottom - r.top, w, h;
        double s = (double)aw / phW;
        if (phH * s > ah) s = (double)ah / phH;
        w = (int)(phW * s); h = (int)(phH * s);
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = phW; bi.bmiHeader.biHeight = -phH;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(di->hDC, HALFTONE);
        SetBrushOrgEx(di->hDC, 0, 0, NULL);
        StretchDIBits(di->hDC, r.left + (aw - w) / 2, r.top + (ah - h) / 2, w, h, 0, 0, phW, phH, phPx, &bi, DIB_RGB_COLORS, SRCCOPY);
    } else {
        SetBkMode(di->hDC, TRANSPARENT);
        SetTextColor(di->hDC, RGB(200, 200, 200));
        DrawTextA(di->hDC, nph ? "Pick a photo" : "No photos yet.\nPhotos inside data packages you import or download are saved here.",
                  -1, &r, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    }
}

static void viewer_info(HWND dlg)
{
    char t[300];
    int ci;
    if (phSel < 0 || phSel >= nph) { SetDlgItemTextA(dlg, IDC_PH_INFO, ""); EnableWindow(GetDlgItem(dlg, IDC_PH_SHOW), FALSE); return; }
    ci = ph[phSel].uid[0] ? contact_find(ph[phSel].uid) : -1;
    _snprintf(t, sizeof t, "%s  %dx%d%s%s%s%s", ph[phSel].name, phW, phH,
              ph[phSel].pkg[0] ? "   from " : "", ph[phSel].pkg,
              ci >= 0 ? "   marker: " : "", ci >= 0 ? con[ci].cs : "");
    t[sizeof t - 1] = 0;
    SetDlgItemTextA(dlg, IDC_PH_INFO, t);
    EnableWindow(GetDlgItem(dlg, IDC_PH_SHOW), ci >= 0);
}

static const char *phWant;
static BOOL CALLBACK PhotoProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG: {
        int i, want = -1;
        HWND l = GetDlgItem(dlg, IDC_PH_LIST);
        for (i = nph - 1; i >= 0; i--) {
            int r = (int)SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)ph[i].name);
            SendMessageA(l, LB_SETITEMDATA, r, i);
        }
        for (i = 0; i < nph; i++) if (phWant && !lstrcmpiA(ph[i].path, phWant)) want = i;
        if (want < 0 && nph) want = nph - 1;
        for (i = 0; i < (int)SendMessageA(l, LB_GETCOUNT, 0, 0); i++)
            if ((int)SendMessageA(l, LB_GETITEMDATA, i, 0) == want) SendMessageA(l, LB_SETCURSEL, i, 0);
        viewer_load(want);
        viewer_info(dlg);
        return TRUE;
    }
    case WM_DRAWITEM:
        if (wp == IDC_PH_VIEW) { viewer_draw((DRAWITEMSTRUCT *)lp); return TRUE; }
        break;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_PH_LIST:
            if (HIWORD(wp) == LBN_SELCHANGE) {
                int s = (int)SendDlgItemMessageA(dlg, IDC_PH_LIST, LB_GETCURSEL, 0, 0);
                viewer_load(s >= 0 ? (int)SendDlgItemMessageA(dlg, IDC_PH_LIST, LB_GETITEMDATA, s, 0) : -1);
                viewer_info(dlg);
                InvalidateRect(GetDlgItem(dlg, IDC_PH_VIEW), NULL, FALSE);
            } else if (HIWORD(wp) == LBN_DBLCLK) SendMessageA(dlg, WM_COMMAND, IDC_PH_OPEN, 0);
            return TRUE;
        case IDC_PH_OPEN:
            if (phSel >= 0 && phSel < nph) ShellExecuteA(dlg, "open", ph[phSel].path, NULL, NULL, SW_SHOWNORMAL);
            return TRUE;
        case IDC_PH_FOLDER: {
            char dir[MAX_PATH + 32];
            photo_dir(dir);
            ShellExecuteA(dlg, "explore", dir, NULL, NULL, SW_SHOWNORMAL);
            return TRUE;
        }
        case IDC_PH_SHOW:
            if (phSel >= 0 && phSel < nph && contact_find(ph[phSel].uid) >= 0) {
                char uid[96];
                scopy(uid, ph[phSel].uid, sizeof uid);
                EndDialog(dlg, 0);
                contact_select(uid);
                SendMessageA(hMain, WM_COMMAND, IDM_CENTERSEL, 0);
            }
            return TRUE;
        case IDCANCEL: EndDialog(dlg, 0); return TRUE;
        }
        break;
    case WM_DESTROY:
        free(phPx); phPx = NULL; phSel = -1;
        break;
    }
    return FALSE;
}

void photos_dialog(HWND owner, const char *path)
{
    phWant = path;
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_PHOTOS), owner, (DLGPROC)PhotoProc);
    phWant = NULL;
}

/* ------------------------------------------------------------------ */
/* tablet: on-screen keyboard                                           */
/* ------------------------------------------------------------------ */
void tablet_keyboard(HWND owner)
{
    char p[MAX_PATH];
    /* Tablet PC Input Panel first (XP Tablet PC Edition), then the Accessibility keyboard */
    if (ExpandEnvironmentStringsA("%CommonProgramFiles%\\microsoft shared\\ink\\TabTip.exe", p, sizeof p) &&
        GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES &&
        (INT_PTR)ShellExecuteA(owner, "open", p, NULL, NULL, SW_SHOWNORMAL) > 32) return;
    if ((INT_PTR)ShellExecuteA(owner, "open", "osk.exe", NULL, NULL, SW_SHOWNORMAL) > 32) return;
    MessageBoxA(owner, "Windows did not start its on-screen keyboard (osk.exe).", APP_TITLE, MB_ICONINFORMATION);
}

/* ------------------------------------------------------------------ */
/* quick replies dialog: one reply per line                             */
/* ------------------------------------------------------------------ */
static BOOL CALLBACK QuickProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        char t[700];
        int i = 0, k;
        for (k = 0; cfg.quick[k] && i < (int)sizeof t - 3; k++) {
            if (cfg.quick[k] == '|') { t[i++] = '\r'; t[i++] = '\n'; } else t[i++] = cfg.quick[k];
        }
        t[i] = 0;
        SetDlgItemTextA(dlg, IDC_QR_TEXT, t);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            char t[700], out[300];
            int i, o = 0, cnt = 0, lineLen = 0;
            GetDlgItemTextA(dlg, IDC_QR_TEXT, t, sizeof t);
            for (i = 0; t[i] && o < (int)sizeof out - 2; i++) {
                char c = t[i];
                if (c == '\r') continue;
                if (c == '\n') {
                    if (lineLen) { if (++cnt >= QUICK_MAX) break; out[o++] = '|'; lineLen = 0; }
                    continue;
                }
                if (c == '|') c = '/';
                if (lineLen < 40) { out[o++] = c; lineLen++; }
            }
            while (o && out[o - 1] == '|') o--;
            out[o] = 0;
            scopy(cfg.quick, out, sizeof cfg.quick);
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

int quick_dialog(HWND owner)
{
    return DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_QUICK), owner, (DLGPROC)QuickProc) == IDOK;
}

/* the n-th quick reply, or 0 */
int quick_get(int n, char *out, int len)
{
    const char *p = cfg.quick;
    int i = 0;
    while (n > 0 && *p) { if (*p == '|') n--; p++; }
    if (n > 0 || !*p) return 0;
    while (*p && *p != '|' && i < len - 1) out[i++] = *p++;
    out[i] = 0;
    return i > 0;
}
