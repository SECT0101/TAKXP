/* TAK98 - ATAK iconsets: ICONSETS\<uid>.zip, icon lookup by iconsetpath, picker */
#include "takxp.h"

unsigned char *stbi_load_from_memory(const unsigned char *b, int len, int *x, int *y, int *comp, int req);
void stbi_image_free(void *p);

#define ICON_SZ   32
#define MAXSETS   24
#define CACHE_N   160

typedef struct {
    char uid[64], name[96], file[MAX_PATH];
    unsigned char *zip;
    int zlen;
    char **names;                 /* .png entries */
    int nnames, cap;
} ICONSET;

typedef struct { char path[160]; TAKICON ic; int missing; DWORD used; } ICENTRY;

static ICONSET sets[MAXSETS];
static int nsets;
static ICENTRY cache[CACHE_N];

int iconset_count(void) { return nsets; }

static int lower_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x == '\\') x = '/';
        if (y == '\\') y = '/';
        if (x != y) return 0;
    }
    return *a == *b;
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static int add_name(void *ctx, const char *name)
{
    ICONSET *s = (ICONSET *)ctx;
    size_t l = strlen(name);
    if (l < 5 || !lower_eq(name + l - 4, ".png")) return 0;
    if (s->nnames == s->cap) {
        char **n;
        s->cap = s->cap ? s->cap * 2 : 64;
        n = (char **)realloc(s->names, s->cap * sizeof(char *));
        if (!n) return 1;
        s->names = n;
    }
    s->names[s->nnames] = (char *)malloc(l + 1);
    if (s->names[s->nnames]) { strcpy(s->names[s->nnames], name); s->nnames++; }
    return 0;
}

static void set_free(ICONSET *s)
{
    int i;
    for (i = 0; i < s->nnames; i++) free(s->names[i]);
    free(s->names);
    free(s->zip);
    memset(s, 0, sizeof *s);
}

static void cache_clear(void)
{
    int i;
    for (i = 0; i < CACHE_N; i++) { free(cache[i].ic.px); memset(&cache[i], 0, sizeof cache[i]); }
}

/* parse iconset.xml; returns 1 with uid/name filled */
static int read_meta(const unsigned char *d, int n, char *uid, char *name)
{
    int xl;
    unsigned char *x = zip_get(d, n, "iconset.xml", &xl);
    const char *t;
    uid[0] = name[0] = 0;
    if (!x) return 0;
    t = xml_tag((char *)x, "iconset");
    if (t) { xml_attr(t, "uid", uid, 64); xml_attr(t, "name", name, 96); }
    free(x);
    if (!name[0]) scopy(name, uid, 96);
    return uid[0] != 0;
}

static int register_set(const char *file, unsigned char *d, int n)
{
    char uid[64], name[96];
    int i;
    ICONSET *s;
    if (!read_meta(d, n, uid, name)) { free(d); return 0; }
    for (i = 0; i < nsets; i++) if (!strcmp(sets[i].uid, uid)) break;
    if (i < nsets) set_free(&sets[i]);
    else if (nsets < MAXSETS) i = nsets++;
    else { free(d); return 0; }
    s = &sets[i];
    scopy(s->uid, uid, sizeof s->uid);
    scopy(s->name, name, sizeof s->name);
    scopy(s->file, file, sizeof s->file);
    s->zip = d;
    s->zlen = n;
    zip_names(d, n, add_name, s);
    cache_clear();
    return 1;
}

void icons_load_all(void)
{
    char pat[MAX_PATH + 32], file[MAX_PATH * 3];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    sprintf(pat, "%sICONSETS\\*.zip", exeDir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        int n;
        unsigned char *d;
        sprintf(file, "%sICONSETS\\%s", exeDir, fd.cFileName);
        d = read_file(file, &n);
        if (d) register_set(file, d, n);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

int iconset_import(const unsigned char *d, int n, char *msg)
{
    char uid[64], name[96], dir[MAX_PATH + 32], file[MAX_PATH * 2], safe[64];
    HANDLE h;
    DWORD w;
    unsigned char *copy;
    int i, k = 0;
    if (!zip_is(d, n) || !read_meta(d, n, uid, name)) { strcpy(msg, "not an iconset (no iconset.xml)"); return 0; }
    for (i = 0; uid[i] && k < 60; i++) {
        char c = uid[i];
        safe[k++] = ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-') ? c : '_';
    }
    safe[k] = 0;
    sprintf(dir, "%sICONSETS", exeDir);
    CreateDirectoryA(dir, NULL);
    sprintf(file, "%s\\%s.zip", dir, safe);
    h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { strcpy(msg, "cannot write to the ICONSETS folder"); return 0; }
    WriteFile(h, d, n, &w, NULL);
    CloseHandle(h);
    copy = (unsigned char *)malloc(n);
    if (!copy) { strcpy(msg, "out of memory"); return 0; }
    memcpy(copy, d, n);
    if (!register_set(file, copy, n)) { strcpy(msg, "iconset could not be loaded"); return 0; }
    for (i = 0; i < nsets; i++) if (!strcmp(sets[i].uid, uid)) break;
    sprintf(msg, "iconset \"%.60s\" (%d icons)", name, i < nsets ? sets[i].nnames : 0);
    return 1;
}

/* decode a PNG (any size) into a premultiplied ARGB icon, box-filtered to ICON_SZ */
static int decode_icon(const unsigned char *png, int len, TAKICON *out, int size)
{
    int w, h, c, x, y, tw, th;
    unsigned char *px = stbi_load_from_memory(png, len, &w, &h, &c, 4);
    if (!px) return 0;
    if (w <= size && h <= size) { tw = w; th = h; }
    else if (w >= h) { tw = size; th = h * size / w; if (th < 1) th = 1; }
    else { th = size; tw = w * size / h; if (tw < 1) tw = 1; }
    out->w = tw; out->h = th;
    out->px = (unsigned long *)malloc(tw * th * sizeof(unsigned long));
    if (!out->px) { stbi_image_free(px); return 0; }
    for (y = 0; y < th; y++) {
        int sy0 = y * h / th, sy1 = (y + 1) * h / th;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (x = 0; x < tw; x++) {
            int sx0 = x * w / tw, sx1 = (x + 1) * w / tw, sx, sy, n = 0;
            unsigned long r = 0, g = 0, b = 0, a = 0;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            for (sy = sy0; sy < sy1; sy++)
                for (sx = sx0; sx < sx1; sx++) {
                    unsigned char *p = px + (sy * w + sx) * 4;
                    r += p[0] * p[3]; g += p[1] * p[3]; b += p[2] * p[3]; a += p[3];
                    n++;
                }
            /* premultiplied: channel = sum(c*a)/(255*n) */
            out->px[y * tw + x] = ((a / n) << 24) | ((r / (255 * n)) << 16) | ((g / (255 * n)) << 8) | (b / (255 * n));
        }
    }
    stbi_image_free(px);
    return 1;
}

static const char *resolve_entry(ICONSET *s, const char *rest)
{
    int i;
    const char *b;
    for (i = 0; i < s->nnames; i++) if (lower_eq(s->names[i], rest)) return s->names[i];
    /* names may sit under an extra top folder */
    for (i = 0; i < s->nnames; i++) {
        size_t a = strlen(s->names[i]), r = strlen(rest);
        if (a > r && s->names[i][a - r - 1] == '/' && lower_eq(s->names[i] + a - r, rest)) return s->names[i];
    }
    b = base_name(rest);
    for (i = 0; i < s->nnames; i++) if (lower_eq(base_name(s->names[i]), b)) return s->names[i];
    return NULL;
}

const TAKICON *icon_get(const char *path)
{
    int i, best = 0;
    const char *slash;
    char uid[64];
    ICONSET *s = NULL;
    ICENTRY *e;
    if (!path || !path[0] || !nsets) return NULL;
    for (i = 0; i < CACHE_N; i++)
        if (cache[i].path[0] && !strcmp(cache[i].path, path)) {
            cache[i].used = GetTickCount();
            return cache[i].missing ? NULL : &cache[i].ic;
        }
    for (i = 1; i < CACHE_N; i++) if ((long)(cache[i].used - cache[best].used) < 0 || !cache[i].path[0]) { best = i; if (!cache[i].path[0]) break; }
    e = &cache[best];
    free(e->ic.px);
    memset(e, 0, sizeof *e);
    scopy(e->path, path, sizeof e->path);
    e->used = GetTickCount();
    e->missing = 1;
    slash = strchr(path, '/');
    if (!slash || slash - path >= (int)sizeof uid) return NULL;
    memcpy(uid, path, slash - path);
    uid[slash - path] = 0;
    for (i = 0; i < nsets; i++) if (!strcmp(sets[i].uid, uid)) { s = &sets[i]; break; }
    if (s) {
        const char *name = resolve_entry(s, slash + 1);
        if (name) {
            int len;
            unsigned char *png = zip_get(s->zip, s->zlen, name, &len);
            if (png) {
                if (decode_icon(png, len, &e->ic, ICON_SZ)) e->missing = 0;
                free(png);
            }
        }
    }
    return e->missing ? NULL : &e->ic;
}

/* ---------------- picker ---------------- */
static char *pickOut;
static int pickN, pickSet;
static HIMAGELIST pickIL;

static HBITMAP icon_bitmaps(const TAKICON *ic, HBITMAP *mask)
{
    BITMAPINFO bi;
    unsigned char *bits = NULL;
    HBITMAP b;
    int x, y, ox = (ICON_SZ - ic->w) / 2, oy = (ICON_SZ - ic->h) / 2;
    unsigned char mbits[ICON_SZ * 4];                 /* 1bpp rows padded to 16 bits: 32px = 4 bytes */
    unsigned char mrows[ICON_SZ][4];
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = ICON_SZ;
    bi.bmiHeader.biHeight = -ICON_SZ;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    b = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    memset(mrows, 0xFF, sizeof mrows);
    if (!b || !bits) { *mask = NULL; return NULL; }
    for (y = 0; y < ICON_SZ; y++)
        for (x = 0; x < ICON_SZ; x++) {
            unsigned char *d = bits + y * ICON_SZ * 3 + x * 3;
            unsigned long p = 0, a;
            if (x >= ox && x < ox + ic->w && y >= oy && y < oy + ic->h) p = ic->px[(y - oy) * ic->w + (x - ox)];
            a = p >> 24;
            /* composite on white */
            d[0] = (unsigned char)((p & 0xFF) + (255 - a));
            d[1] = (unsigned char)(((p >> 8) & 0xFF) + (255 - a));
            d[2] = (unsigned char)(((p >> 16) & 0xFF) + (255 - a));
            if (a >= 64) mrows[y][x / 8] &= (unsigned char)~(0x80 >> (x % 8));
        }
    memcpy(mbits, mrows, sizeof mbits);
    *mask = CreateBitmap(ICON_SZ, ICON_SZ, 1, 1, mbits);
    return b;
}

static void pick_fill(HWND dlg)
{
    HWND lv = GetDlgItem(dlg, IDC_ICONLIST);
    ICONSET *s;
    int i;
    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
    if (pickIL) ImageList_RemoveAll(pickIL);
    pickSet = (int)SendDlgItemMessageA(dlg, IDC_ICONSETS, CB_GETCURSEL, 0, 0);
    if (pickSet < 0 || pickSet >= nsets) return;
    s = &sets[pickSet];
    SetCursor(LoadCursorA(NULL, IDC_WAIT));
    for (i = 0; i < s->nnames; i++) {
        int len, img = -1;
        TAKICON ic;
        unsigned char *png = zip_get(s->zip, s->zlen, s->names[i], &len);
        LVITEMA it;
        char label[64];
        const char *bn = base_name(s->names[i]);
        int k;
        memset(&ic, 0, sizeof ic);
        if (png && decode_icon(png, len, &ic, ICON_SZ)) {
            HBITMAP mask, bmp = icon_bitmaps(&ic, &mask);
            if (bmp) { img = ImageList_Add(pickIL, bmp, mask); DeleteObject(bmp); }
            if (mask) DeleteObject(mask);
        }
        free(ic.px);
        free(png);
        for (k = 0; bn[k] && k < 63 && bn[k] != '.'; k++) label[k] = bn[k];
        label[k] = 0;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        it.iItem = i;
        it.pszText = label;
        it.iImage = img;
        it.lParam = i;
        SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
    }
    SetCursor(LoadCursorA(NULL, IDC_ARROW));
}

static BOOL CALLBACK PickProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    int i;
    switch (m) {
    case WM_INITDIALOG:
        for (i = 0; i < nsets; i++) SendDlgItemMessageA(dlg, IDC_ICONSETS, CB_ADDSTRING, 0, (LPARAM)sets[i].name);
        SendDlgItemMessageA(dlg, IDC_ICONSETS, CB_SETCURSEL, 0, 0);
        pickIL = ImageList_Create(ICON_SZ, ICON_SZ, ILC_COLOR24 | ILC_MASK, 64, 64);
        SendDlgItemMessageA(dlg, IDC_ICONLIST, LVM_SETIMAGELIST, LVSIL_NORMAL, (LPARAM)pickIL);
        pick_fill(dlg);
        return TRUE;
    case WM_NOTIFY:
        if (((NMHDR *)lp)->idFrom == IDC_ICONLIST && ((NMHDR *)lp)->code == NM_DBLCLK)
            PostMessageA(dlg, WM_COMMAND, IDOK, 0);
        break;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_ICONSETS:
            if (HIWORD(wp) == CBN_SELCHANGE) pick_fill(dlg);
            return TRUE;
        case IDOK: {
            int sel = (int)SendDlgItemMessageA(dlg, IDC_ICONLIST, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
            if (sel < 0 || pickSet < 0 || pickSet >= nsets) { MessageBoxA(dlg, "Pick an icon first.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
            {
                LVITEMA it;
                memset(&it, 0, sizeof it);
                it.mask = LVIF_PARAM;
                it.iItem = sel;
                SendDlgItemMessageA(dlg, IDC_ICONLIST, LVM_GETITEMA, 0, (LPARAM)&it);
                /* ATAK form: <iconset uid>/<group folder>/<file> */
                _snprintf(pickOut, pickN, "%s/%s", sets[pickSet].uid, sets[pickSet].names[it.lParam]);
                pickOut[pickN - 1] = 0;
            }
            EndDialog(dlg, IDOK);
            return TRUE; }
        case IDC_ICONNONE:
            pickOut[0] = 0;
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        if (pickIL) { ImageList_Destroy(pickIL); pickIL = NULL; }
        break;
    }
    return FALSE;
}

int icon_pick(HWND owner, char *path, int n)
{
    if (!nsets) {
        MessageBoxA(owner, "No iconsets yet. Use File > Import iconset to add an ATAK iconset (.zip).", APP_NAME, MB_ICONINFORMATION);
        return 0;
    }
    pickOut = path;
    pickN = n;
    return DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_ICONPICK), owner, (DLGPROC)PickProc) == IDOK;
}
