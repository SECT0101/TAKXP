/* TAK98 - drawings: store, send (ATAK-compatible CoT), persist, geofences */
#include "takxp.h"

SHAPE shapes[MAXSH];
int   nshapes;
static int fenceGen = 1;
int fence_generation(void) { return fenceGen; }

static COLORREF argb_rgb(unsigned long v) { return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }
static long rgb_argb(COLORREF c, int alpha)
{
    unsigned long v = ((unsigned long)alpha << 24) | ((unsigned long)GetRValue(c) << 16) | ((unsigned long)GetGValue(c) << 8) | GetBValue(c);
    return (long)v;
}

int shape_find(const char *uid)
{
    int i;
    for (i = 0; i < nshapes; i++) if (!strcmp(shapes[i].uid, uid)) return i;
    return -1;
}

static void shape_free(int i)
{
    if (shapes[i].fence) fenceGen++;
    free(shapes[i].pts);
    memmove(&shapes[i], &shapes[i + 1], (nshapes - i - 1) * sizeof(SHAPE));
    nshapes--;
}

void shape_remove_uid(const char *uid)
{
    int i = shape_find(uid);
    if (i >= 0 && !shapes[i].own) shape_free(i);
}

int shape_put(const EVT *e, char via)
{
    int i = shape_find(e->uid), kind, n = e->nsp;
    SHAPE *s;
    DWORD now = GetTickCount();
    long st = e->staleSecs;
    double pts[4];
    if (!strncmp(e->type, "u-d-c", 5) || e->hasEllipse) { kind = SH_CIRCLE; if (!e->haspt || e->ellMajor <= 0) return -1; }
    else if (!strcmp(e->type, "u-rb-a") && e->hasRB && e->haspt) {
        kind = SH_LINE;
        pts[0] = e->lat; pts[1] = e->lon;
        dest_point(e->lat, e->lon, e->rbBearing, e->rbRange / 1000.0, &pts[2], &pts[3]);
        n = 2;
    } else {
        if (n < 2) return -1;
        kind = !strcmp(e->type, "u-d-r") ? SH_POLY : SH_LINE;
        if (kind == SH_LINE && n > 2 && fabs(e->spts[0] - e->spts[(n - 1) * 2]) < 1e-7 &&
            fabs(e->spts[1] - e->spts[(n - 1) * 2 + 1]) < 1e-7) kind = SH_POLY;
    }
    if (i < 0) {
        if (nshapes >= MAXSH) return -1;
        i = nshapes++;
        memset(&shapes[i], 0, sizeof shapes[i]);
        scopy(shapes[i].uid, e->uid, sizeof shapes[i].uid);
    } else if (shapes[i].own) return i;
    s = &shapes[i];
    free(s->pts);
    s->pts = NULL;
    s->npts = 0;
    s->kind = kind;
    scopy(s->type, e->type, sizeof s->type);
    scopy(s->name, e->cs, sizeof s->name);
    if (kind == SH_CIRCLE) { s->clat = e->lat; s->clon = e->lon; s->radius = e->ellMajor; }
    else {
        const double *src = (!strcmp(e->type, "u-rb-a") && e->hasRB) ? pts : e->spts;
        s->pts = (double *)malloc(n * 2 * sizeof(double));
        if (s->pts) { memcpy(s->pts, src, n * 2 * sizeof(double)); s->npts = n; }
    }
    s->stroke = e->hasStroke ? argb_rgb(e->stroke) : RGB(255, 140, 0);
    s->hasFill = e->hasFill && ((e->fill >> 24) & 0xFF) > 0 && kind != SH_LINE;
    s->fill = argb_rgb(e->fill);
    s->width = e->strokeW > 0 ? (int)(e->strokeW + 0.5) : 3;
    if (s->width > 8) s->width = 8;
    if (st < 60) st = 60;
    if (st > 86400L * 20) st = 86400L * 20;
    s->stale = now + (DWORD)st * 1000;
    s->via = via;
    return i;
}

void shapes_expire(void)
{
    int i;
    DWORD now = GetTickCount();
    for (i = nshapes - 1; i >= 0; i--)
        if (!shapes[i].own && !shapes[i].fence && (long)(now - shapes[i].stale) > 0) shape_free(i);
}

/* ---- CoT out ---- */
int build_shape(char *out, int max, const SHAPE *sh)
{
    char t[32], s[32], cs[128], nm[160];
    int n, k;
    if (!strcmp(sh->type, "b-m-r") && sh->npts >= 2) {     /* ATAK route: linked waypoints */
        ROUTE r;
        iso_now(t, 0);
        iso_now(s, 86400);
        if (!route_from_points(&r, sh->pts, sh->npts, NULL, sh->name)) { route_free(&r); return -1; }
        n = route_cot(&r, sh->uid, cfg.uid, cfg.callsign, t, s, cfg.routeDriving, out, max);
        route_free(&r);
        return n;
    }
    double lat = sh->kind == SH_CIRCLE ? sh->clat : sh->pts[0], lon = sh->kind == SH_CIRCLE ? sh->clon : sh->pts[1];
    iso_now(t, 0);
    iso_now(s, 86400);
    xesc(cfg.callsign, cs, sizeof cs);
    xesc(sh->name, nm, sizeof nm);
    if (sh->kind != SH_CIRCLE && sh->npts > 0) {        /* anchor at the centroid like ATAK */
        double a = 0, b = 0;
        for (k = 0; k < sh->npts; k++) { a += sh->pts[k * 2]; b += sh->pts[k * 2 + 1]; }
        lat = a / sh->npts; lon = b / sh->npts;
    }
    n = _snprintf(out, max,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"%s\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-e\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>",
        sh->uid, sh->type, t, t, s, lat, lon);
    if (sh->kind == SH_CIRCLE)
        n += _snprintf(out + n, max - n, "<shape><ellipse major=\"%.1f\" minor=\"%.1f\" angle=\"360\"/></shape>", sh->radius, sh->radius);
    else {
        for (k = 0; k < sh->npts && n < max - 80; k++)
            n += _snprintf(out + n, max - n, "<link point=\"%.7f,%.7f,0\"/>", sh->pts[k * 2], sh->pts[k * 2 + 1]);
        if (sh->kind == SH_POLY && strcmp(sh->type, "u-d-r") && n < max - 80)      /* close freehand polygons */
            n += _snprintf(out + n, max - n, "<link point=\"%.7f,%.7f,0\"/>", sh->pts[0], sh->pts[1]);
    }
    n += _snprintf(out + n, max - n,
        "<strokeColor value=\"%ld\"/><strokeWeight value=\"%d.0\"/>%s"
        "<contact callsign=\"%s\"/><remarks/><archive/><labels_on value=\"true\"/>"
        "<creator uid=\"%s\" callsign=\"%s\" time=\"%s\" type=\"a-f-G-U-C\"/>"
        "<link uid=\"%s\" type=\"a-f-G-U-C\" parent_callsign=\"%s\" relation=\"p-p\"/></detail></event>",
        rgb_argb(sh->stroke, 255), sh->width, "", nm, cfg.uid, cs, t, cfg.uid, cs);
    if (sh->hasFill) {
        char fill[64];
        char *p = strstr(out, "<contact callsign=");
        sprintf(fill, "<fillColor value=\"%ld\"/>", rgb_argb(sh->fill, 96));
        if (p && n + (int)strlen(fill) < max) {
            memmove(p + strlen(fill), p, strlen(p) + 1);
            memcpy(p, fill, strlen(fill));
            n += (int)strlen(fill);
        }
    }
    if (n < 0 || n >= max) return 0;
    return n;
}

void shapes_resend(void)
{
    static char buf[16384];
    int i, n;
    for (i = 0; i < nshapes; i++) if (shapes[i].own && (n = build_shape(buf, sizeof buf, &shapes[i])) > 0) send_cot(buf, n);
}

/* ---- persistence: SHAPES.TXT ---- */
void shapes_save(void)
{
    char path[MAX_PATH + 32];
    FILE *f;
    int i, k;
    sprintf(path, "%sSHAPES.TXT", exeDir);
    f = fopen(path, "w");
    if (!f) return;
    for (i = 0; i < nshapes; i++) {
        SHAPE *s = &shapes[i];
        if (!s->own) continue;
        fprintf(f, "%s|%s|%s|%lu|%lu|%d|%d|%d|%.1f|%.7f|%.7f|%d|", s->uid, s->type, s->name,
                (unsigned long)s->stroke, (unsigned long)s->fill, s->hasFill | (s->kind == SH_POLY ? 2 : 0), s->width, s->fence, s->radius,
                s->clat, s->clon, s->npts);
        for (k = 0; k < s->npts; k++) fprintf(f, "%s%.7f,%.7f", k ? ";" : "", s->pts[k * 2], s->pts[k * 2 + 1]);
        fprintf(f, "\n");
    }
    fclose(f);
}

void shapes_load(void)
{
    char path[MAX_PATH + 32];
    static char line[16384];
    FILE *f;
    sprintf(path, "%sSHAPES.TXT", exeDir);
    f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f) && nshapes < MAXSH) {
        char *fl[13], *p = line;
        int n = 0, k;
        SHAPE *s;
        fl[n++] = p;
        while (*p && n < 13) { if (*p == '|') { *p = 0; fl[n++] = p + 1; } p++; }
        if (n < 13) continue;
        s = &shapes[nshapes];
        memset(s, 0, sizeof *s);
        scopy(s->uid, fl[0], sizeof s->uid);
        scopy(s->type, fl[1], sizeof s->type);
        scopy(s->name, fl[2], sizeof s->name);
        s->stroke = (COLORREF)strtoul(fl[3], NULL, 10);
        s->fill = (COLORREF)strtoul(fl[4], NULL, 10);
        s->hasFill = atoi(fl[5]); s->width = atoi(fl[6]); s->fence = atoi(fl[7]);
        s->radius = atof(fl[8]); s->clat = atof(fl[9]); s->clon = atof(fl[10]);
        s->npts = atoi(fl[11]);
        s->kind = !strncmp(s->type, "u-d-c", 5) ? SH_CIRCLE : (!strcmp(s->type, "u-d-r") || (s->hasFill & 2)) ? SH_POLY : SH_LINE;
        if (s->hasFill & 2) s->hasFill &= 1;
        if (s->npts > 0) {
            s->pts = (double *)malloc(s->npts * 2 * sizeof(double));
            p = fl[12];
            for (k = 0; s->pts && k < s->npts && *p; k++) {
                char *e;
                s->pts[k * 2] = pdouble(p, &e);
                p = e + (*e == ',' ? 1 : 0);
                s->pts[k * 2 + 1] = pdouble(p, &e);
                p = e + (*e == ';' ? 1 : 0);
            }
            s->npts = k;
        }
        s->own = 1; s->via = 'O';
        s->stale = GetTickCount() + 0x7FFFFFFF;
        nshapes++;
    }
    fclose(f);
}

/* ---- finishing a drawing ---- */
static const char *COLN[] = { "Red", "Orange", "Yellow", "Green", "Cyan", "Blue", "Magenta", "White", "Black", NULL };
static const COLORREF COLV[] = { RGB(255,0,0), RGB(255,140,0), RGB(255,255,0), RGB(0,200,0), RGB(0,255,255),
                                 RGB(0,0,255), RGB(255,0,255), RGB(255,255,255), RGB(0,0,0) };
static char shName[64];
static int shColor, shFill, shFence, shKind;

static BOOL CALLBACK ShapeProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    if (m == WM_INITDIALOG) {
        SetDlgItemTextA(dlg, IDC_SHNAME, shName);
        SendDlgItemMessageA(dlg, IDC_SHNAME, EM_LIMITTEXT, 40, 0);
        SendDlgItemMessageA(dlg, IDC_SHNAME, EM_SETSEL, 0, -1);
        for (i = 0; COLN[i]; i++) SendDlgItemMessageA(dlg, IDC_SHCOLOR, CB_ADDSTRING, 0, (LPARAM)COLN[i]);
        SendDlgItemMessageA(dlg, IDC_SHCOLOR, CB_SETCURSEL, shColor, 0);
        CheckDlgButton(dlg, IDC_SHFILL, shFill ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(dlg, IDC_SHFILL), shKind != SH_LINE);
        EnableWindow(GetDlgItem(dlg, IDC_SHFENCE), shKind != SH_LINE);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDOK) {
        GetDlgItemTextA(dlg, IDC_SHNAME, shName, sizeof shName);
        if (!shName[0]) strcpy(shName, "Drawing");
        shColor = (int)SendDlgItemMessageA(dlg, IDC_SHCOLOR, CB_GETCURSEL, 0, 0);
        if (shColor < 0) shColor = 0;
        shFill = IsDlgButtonChecked(dlg, IDC_SHFILL) == BST_CHECKED;
        shFence = IsDlgButtonChecked(dlg, IDC_SHFENCE) == BST_CHECKED;
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}

void shapes_finish(int mode, const double *pts, int n)
{
    static char buf[16384];
    static int seq;
    SHAPE *s;
    char g[40];
    int len;
    if (nshapes >= MAXSH) { MessageBoxA(hMain, "Too many drawings - delete some first.", APP_NAME, MB_ICONEXCLAMATION); return; }
    shKind = (mode == 1 || mode == 5) ? SH_LINE : mode == 4 ? SH_CIRCLE : SH_POLY;
    if ((shKind == SH_LINE && n < 2) || (mode == 2 && n < 3) || ((mode == 3 || mode == 4) && n < 2)) return;
    sprintf(shName, "%s %d", mode == 1 ? "Line" : mode == 2 ? "Area" : mode == 3 ? "Box" : mode == 5 ? "Route" : "Circle", ++seq);
    shFence = 0;
    if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_SHAPE), hMain, (DLGPROC)ShapeProc) != IDOK) { seq--; return; }
    s = &shapes[nshapes];
    memset(s, 0, sizeof *s);
    make_guid(g);
    sprintf(s->uid, "%s-D-%.8s", cfg.uid, g);
    scopy(s->name, shName, sizeof s->name);
    s->kind = shKind;
    s->stroke = COLV[shColor];
    s->fill = COLV[shColor];
    s->hasFill = shFill && shKind != SH_LINE;
    s->width = 3;
    s->own = 1; s->via = 'O';
    s->fence = shFence && shKind != SH_LINE;
    if (s->fence) fenceGen++;
    s->stale = GetTickCount() + 0x7FFFFFFF;
    if (mode == 4) {
        double km, b;
        strcpy(s->type, "u-d-c-c");
        s->clat = pts[0]; s->clon = pts[1];
        dist_brg(pts[0], pts[1], pts[2], pts[3], &km, &b);
        s->radius = km * 1000.0;
        if (s->radius < 1) return;
    } else if (mode == 3) {                              /* rectangle from two corners */
        strcpy(s->type, "u-d-r");
        s->pts = (double *)malloc(8 * sizeof(double));
        if (!s->pts) return;
        s->pts[0] = pts[0]; s->pts[1] = pts[1];
        s->pts[2] = pts[0]; s->pts[3] = pts[3];
        s->pts[4] = pts[2]; s->pts[5] = pts[3];
        s->pts[6] = pts[2]; s->pts[7] = pts[1];
        s->npts = 4;
    } else {
        strcpy(s->type, mode == 5 ? "b-m-r" : "u-d-f");
        s->pts = (double *)malloc(n * 2 * sizeof(double));
        if (!s->pts) return;
        memcpy(s->pts, pts, n * 2 * sizeof(double));
        s->npts = n;
    }
    nshapes++;
    len = build_shape(buf, sizeof buf, s);
    if (len > 0) send_cot(buf, len);
    shapes_save();
    diag("drawing sent: %s (%s, %d points)", s->name, s->type, s->npts);
    if (s->fence) { chat_add(APP_NAME, "", "Geofence alerts are on for this drawing."); }
    if (mode == 5 && MessageBoxA(hMain, "Route sent. Follow it now?", APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES)
        route_follow_points(s->pts, s->npts, s->name);
    map_invalidate();
}

void shape_delete_own(const char *uid)
{
    static char buf[1024];
    char t[32], s[32], g[40];
    int i = shape_find(uid), n;
    double lat, lon;
    if (i < 0) return;
    if (shapes[i].own) {
        lat = shapes[i].kind == SH_CIRCLE ? shapes[i].clat : shapes[i].pts[0];
        lon = shapes[i].kind == SH_CIRCLE ? shapes[i].clon : shapes[i].pts[1];
        iso_now(t, 0); iso_now(s, 60); make_guid(g);
        n = sprintf(buf,
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<event version=\"2.0\" uid=\"%s\" type=\"t-x-d-d\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-g-i-g-o\">"
            "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
            "<detail><link uid=\"%s\" relation=\"none\" type=\"none\"/><__forcedelete/></detail></event>",
            g, t, t, s, lat, lon, uid);
        send_cot(buf, n);
    }
    shape_free(i);
    shapes_save();
    map_invalidate();
}

void shape_toggle_fence(const char *uid)
{
    int i = shape_find(uid);
    if (i < 0 || shapes[i].kind == SH_LINE) return;
    shapes[i].fence = !shapes[i].fence;
    fenceGen++;
    if (shapes[i].own) shapes_save();
    {
        char t[160];
        sprintf(t, "Geofence alerts %s for \"%.60s\".", shapes[i].fence ? "ON" : "OFF", shapes[i].name);
        chat_add(APP_NAME, "", t);
    }
    if (!cfg.geofence && shapes[i].fence) chat_add(APP_NAME, "", "Note: turn on geofence alerts in File > Settings > Options.");
    map_invalidate();
}

/* compare a position against every fence; bit i = inside fence shape #i (first 32 fences) */
void fences_check(const char *who, const char *uid, double lat, double lon, unsigned *in, unsigned *known)
{
    int i, bit = 0;
    if (!cfg.geofence) return;
    for (i = 0; i < nshapes && bit < 32; i++) {
        SHAPE *s = &shapes[i];
        int inside;
        unsigned mask;
        if (!s->fence) continue;
        mask = 1u << bit++;
        if (s->kind == SH_CIRCLE) {
            double km, b;
            dist_brg(s->clat, s->clon, lat, lon, &km, &b);
            inside = km * 1000.0 <= s->radius;
        } else inside = s->npts >= 3 && point_in_poly(lat, lon, s->pts, s->npts);
        if ((*known & mask) && (((*in & mask) != 0) != inside)) {
            char t[200];
            ALERT *a;
            sprintf(t, "%.40s %s %.60s", who, inside ? "entered" : "left", s->name);
            chat_add("GEOFENCE", "", t);
            diag("geofence: %s", t);
            alert_sound(A_FENCE);
            if (nalerts == 16) { memmove(alerts, alerts + 1, 15 * sizeof(ALERT)); nalerts--; }
            a = &alerts[nalerts++];
            memset(a, 0, sizeof *a);
            sprintf(a->uid, "fence-%.40s-%d", uid, i);
            scopy(a->from, who, sizeof a->from);
            sprintf(a->kind, "%s %.30s", inside ? "Entered" : "Left", s->name);
            a->lat = lat; a->lon = lon;
            a->since = GetTickCount();
        }
        if (inside) *in |= mask; else *in &= ~mask;
        *known |= mask;
    }
}
