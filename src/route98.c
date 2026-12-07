/* TAK98 - routing on the screen: directions (online / offline), following a route, rerouting,
   road data downloads and the routing dialogs. The routing itself is in route.c / roaddl.c. */
#include "takxp.h"
#include "route.h"

ROUTE  rtAct;                 /* the route being followed */
int    routeOn;
RTSTATE rtState;              /* where we are on it (for the map) */
static int busy;              /* one background job at a time (route or download) */
static DWORD lastReroute, offSince;
static int arrived, legIdx;

static void roads_dir(char *out) { _snprintf(out, MAX_PATH - 1, "%sROADS\\", exeDir); out[MAX_PATH - 1] = 0; }

/* ------------------------------------------------------------------ */
/* background route job                                                */
/* ------------------------------------------------------------------ */
typedef struct { double la1, lo1, la2, lo2; char name[48], base[160], dir[MAX_PATH]; int mode, reroute; } RJOB;
typedef struct { ROUTE r; int ok, reroute; char err[220], name[48]; double la2, lo2; } RRES;

static DWORD WINAPI route_thread(LPVOID p)
{
    RJOB *j = (RJOB *)p;
    RRES *res = (RRES *)calloc(1, sizeof(RRES));
    char e1[200] = "", e2[200] = "";
    if (!res) { free(j); return 0; }
    res->reroute = j->reroute;
    scopy(res->name, j->name, sizeof res->name);
    res->la2 = j->la2; res->lo2 = j->lo2;
    if (j->mode != 2) res->ok = osrm_fetch(j->base, j->la1, j->lo1, j->la2, j->lo2, &res->r, e1, sizeof e1);
    if (!res->ok && j->mode != 1) {
        if (!roads_loaded()) roads_load_dir(j->dir, e2, sizeof e2);
        if (roads_loaded()) { memset(&res->r, 0, sizeof res->r); res->ok = roads_route(j->la1, j->lo1, j->la2, j->lo2, &res->r, e2, sizeof e2); }
    }
    if (!res->ok) {
        if (j->mode == 0) _snprintf(res->err, sizeof res->err, "online: %.90s; offline: %.90s", e1, e2);
        else scopy(res->err, j->mode == 1 ? e1 : e2, sizeof res->err);
        res->err[sizeof res->err - 1] = 0;
    }
    free(j);
    if (!PostMessageA(hMain, WM_ROUTE_DONE, 0, (LPARAM)res)) { route_free(&res->r); free(res); }
    return 0;
}

static int start_route(double la2, double lo2, const char *name, int reroute)
{
    RJOB *j;
    DWORD id;
    HANDLE h;
    const char *how;
    if (busy) { if (!reroute) chat_add(APP_NAME, "", "Still working on the last route or download - try again in a moment."); return 0; }
    j = (RJOB *)calloc(1, sizeof(RJOB));
    if (!j) return 0;
    my_pos(&j->la1, &j->lo1, &how);
    j->la2 = la2; j->lo2 = lo2;
    scopy(j->name, name && name[0] ? name : "point", sizeof j->name);
    scopy(j->base, cfg.routeServer, sizeof j->base);
    roads_dir(j->dir);
    j->mode = cfg.routeMode;
    j->reroute = reroute;
    h = CreateThread(NULL, 0, route_thread, j, 0, &id);
    if (!h) { free(j); return 0; }
    CloseHandle(h);
    busy = 1;
    if (!reroute) status_note("Finding a route...");
    return 1;
}

void route_to(double lat, double lon, const char *name) { start_route(lat, lon, name, 0); }

static void fmt_time(double s, char *out)
{
    long m = (long)(s / 60 + 0.5);
    if (m < 60) sprintf(out, "%ld min", m < 1 ? 1 : m);
    else sprintf(out, "%ld h %02ld min", m / 60, m % 60);
}

void route_on_done(LPARAM lp)
{
    RRES *res = (RRES *)lp;
    char t[300], d[24], tm[24];
    busy = 0;
    if (res->ok) {
        route_free(&rtAct);
        rtAct = res->r;
        scopy(rtAct.destName, res->name, sizeof rtAct.destName);
        scopy(rtAct.name, res->name, sizeof rtAct.name);
        rtAct.destLat = res->la2; rtAct.destLon = res->lo2;
        routeOn = 1; arrived = 0; offSince = 0; legIdx = 0;
        if (navOn) nav_clear();
        fmt_dist(rtAct.totalM / 1000.0, cfg.miles, d);
        fmt_time(rtAct.totalS, tm);
        if (res->reroute) sprintf(t, "New route: %s, about %s.", d, tm);
        else sprintf(t, "Route to %.40s: %s, about %s (%s). Route > Show directions for the turns.", res->name, d, tm, rtAct.source);
        chat_add(APP_NAME, "", t);
        diag("route %s: %.0f m, %d steps, %s", res->name, rtAct.totalM, rtAct.nsteps, rtAct.source);
        update_buttons_soon();
    } else {
        sprintf(t, "%s: %.240s", res->reroute ? "Could not reroute" : "No route", res->err);
        chat_add(APP_NAME, "", t);
        diag("route failed: %s", res->err);
        route_free(&res->r);
    }
    free(res);
    status_note("");
    map_invalidate();
}

/* follow a waypoint route (TAK route or off-road legs) */
void route_follow_points(const double *pts, int n, const char *name)
{
    char t[200], d[24];
    if (n < 2) return;
    route_free(&rtAct);
    if (!route_from_points(&rtAct, pts, n, NULL, name)) { route_free(&rtAct); return; }
    rtAct.destLat = pts[(n - 1) * 2]; rtAct.destLon = pts[(n - 1) * 2 + 1];
    scopy(rtAct.destName, name, sizeof rtAct.destName);
    routeOn = 1; arrived = 0; legIdx = 0;
    {   /* start at the waypoint we are nearest to the route after */
        double la, lo, best = 1e18, km, b;
        const char *how;
        int i;
        my_pos(&la, &lo, &how);
        for (i = 0; i < n; i++) { dist_brg(la, lo, pts[i * 2], pts[i * 2 + 1], &km, &b); if (km < best) { best = km; legIdx = i; } }
        if (legIdx < n - 1 && legIdx > 0) legIdx++;
        else if (legIdx == 0 && best * 1000 < 40) legIdx = 1;
    }
    if (navOn) nav_clear();
    fmt_dist(rtAct.totalM / 1000.0, cfg.miles, d);
    sprintf(t, "Following %.40s: %d points, %s.", name, n, d);
    chat_add(APP_NAME, "", t);
    update_buttons_soon();
    map_invalidate();
}

void route_stop(void)
{
    routeOn = 0;
    route_free(&rtAct);
    memset(&rtState, 0, sizeof rtState);
    update_buttons_soon();
    map_invalidate();
}

/* once a second: progress, waypoint advance, arrival, off-route rerouting */
void route_tick(void)
{
    double la, lo, hdg, spd;
    const char *how;
    int moving;
    if (!routeOn) return;
    my_pos(&la, &lo, &how);
    moving = gps_heading(&hdg, &spd);
    route_follow(&rtAct, la, lo, &rtState.next, &rtState.toNext, &rtState.off, &rtState.left);
    if (rtAct.kind == RT_LEGS) {
        double km, b;
        dist_brg(la, lo, rtAct.wp[legIdx].lat, rtAct.wp[legIdx].lon, &km, &b);
        if (km * 1000 < 30 && legIdx < rtAct.nwp - 1) {
            char t[120];
            sprintf(t, "Reached %.30s. Next: %.30s.", rtAct.wp[legIdx].name, rtAct.wp[legIdx + 1].name);
            chat_add(APP_NAME, "", t);
            alert_sound(A_ARRIVE);
            legIdx++;
            dist_brg(la, lo, rtAct.wp[legIdx].lat, rtAct.wp[legIdx].lon, &km, &b);
        }
        rtState.leg = legIdx;
        rtState.legDist = km * 1000;
        rtState.legBrg = b;
        if (legIdx == rtAct.nwp - 1 && km * 1000 < 30 && !arrived) {
            arrived = 1;
            alert_sound(A_ARRIVE);
            chat_add(APP_NAME, "", "Arrived at the end of the route.");
        }
        return;
    }
    if (rtState.left < 30 && !arrived) {
        arrived = 1;
        alert_sound(A_ARRIVE);
        chat_add(APP_NAME, "", "Arrived at the destination.");
    }
    /* off the road route for 10 s while moving: ask for a new one (not more than every 30 s) */
    if (rtState.off > 80 && moving && !arrived) {
        if (!offSince) offSince = GetTickCount();
        if (GetTickCount() - offSince > 10000 && GetTickCount() - lastReroute > 30000) {
            lastReroute = GetTickCount();
            chat_add(APP_NAME, "", "Off the route - finding a new one...");
            start_route(rtAct.destLat, rtAct.destLon, rtAct.destName, 1);
        }
    } else offSince = 0;
}

/* ------------------------------------------------------------------ */
/* Route > Show directions                                             */
/* ------------------------------------------------------------------ */
static BOOL CALLBACK ListProc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (m == WM_INITDIALOG) {
        int i;
        char t[200], dd[24], tm[24];
        if (!routeOn) { SetDlgItemTextA(d, IDC_RL_SUM, "No route."); return TRUE; }
        fmt_dist(rtAct.totalM / 1000.0, cfg.miles, dd);
        if (rtAct.kind == RT_ROAD) { fmt_time(rtAct.totalS, tm); sprintf(t, "To %.40s: %s, about %s (%s)", rtAct.destName, dd, tm, rtAct.source); }
        else sprintf(t, "%.40s: %d points, %s straight-line legs", rtAct.name, rtAct.nwp, dd);
        SetDlgItemTextA(d, IDC_RL_SUM, t);
        for (i = 0; i < rtAct.nsteps; i++) {
            fmt_dist(rtAct.steps[i].at / 1000.0, cfg.miles, dd);
            sprintf(t, "%8s   %s", dd, rtAct.steps[i].text);
            SendDlgItemMessageA(d, IDC_RL_LIST, LB_ADDSTRING, 0, (LPARAM)t);
        }
        if (rtState.next >= 0) SendDlgItemMessageA(d, IDC_RL_LIST, LB_SETCURSEL, rtState.next, 0);
        return TRUE;
    }
    if (m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) { EndDialog(d, 0); return TRUE; }
    return FALSE;
}
void route_list_dialog(HWND owner) { DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_ROUTELIST), owner, (DLGPROC)ListProc); }

/* ------------------------------------------------------------------ */
/* Route > Routing settings                                            */
/* ------------------------------------------------------------------ */
static BOOL CALLBACK SetProc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (m == WM_INITDIALOG) {
        SendDlgItemMessageA(d, IDC_RS_MODE, CB_ADDSTRING, 0, (LPARAM)"Automatic: online, offline without Internet");
        SendDlgItemMessageA(d, IDC_RS_MODE, CB_ADDSTRING, 0, (LPARAM)"Online only");
        SendDlgItemMessageA(d, IDC_RS_MODE, CB_ADDSTRING, 0, (LPARAM)"Offline only (road data on this PC)");
        SendDlgItemMessageA(d, IDC_RS_MODE, CB_SETCURSEL, cfg.routeMode, 0);
        SetDlgItemTextA(d, IDC_RS_SERVER, cfg.routeServer);
        SetDlgItemTextA(d, IDC_RS_MAPDATA, cfg.mapDataServer);
        CheckDlgButton(d, IDC_RS_DRIVING, cfg.routeDriving ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDC_RS_DEFAULTS) {
        SetDlgItemTextA(d, IDC_RS_SERVER, ROUTE_SERVER_DEFAULT);
        SetDlgItemTextA(d, IDC_RS_MAPDATA, MAPDATA_SERVER_DEFAULT);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDOK) {
        int k = (int)SendDlgItemMessageA(d, IDC_RS_MODE, CB_GETCURSEL, 0, 0);
        cfg.routeMode = k < 0 ? 0 : k;
        GetDlgItemTextA(d, IDC_RS_SERVER, cfg.routeServer, sizeof cfg.routeServer);
        GetDlgItemTextA(d, IDC_RS_MAPDATA, cfg.mapDataServer, sizeof cfg.mapDataServer);
        if (!cfg.routeServer[0]) strcpy(cfg.routeServer, ROUTE_SERVER_DEFAULT);
        if (!cfg.mapDataServer[0]) strcpy(cfg.mapDataServer, MAPDATA_SERVER_DEFAULT);
        cfg.routeDriving = IsDlgButtonChecked(d, IDC_RS_DRIVING) == BST_CHECKED;
        cfg_save();
        EndDialog(d, IDOK);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDCANCEL) { EndDialog(d, IDCANCEL); return TRUE; }
    return FALSE;
}
void route_settings_dialog(HWND owner) { DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_ROUTESET), owner, (DLGPROC)SetProc); }

/* ------------------------------------------------------------------ */
/* Route > Download road data                                          */
/* ------------------------------------------------------------------ */
typedef struct { char server[160], dir[MAX_PATH], region[64]; double s, w, n, e; int region_mode; } DJOB;
static HWND hDl;

static void dl_progress(const char *t)
{
    char *c = (char *)malloc(strlen(t) + 1);
    if (!c) return;
    strcpy(c, t);
    if (!hDl || !PostMessageA(hDl, WM_ROADS_STEP, 0, (LPARAM)c)) free(c);
}

static DWORD WINAPI dl_thread(LPVOID p)
{
    DJOB *j = (DJOB *)p;
    char *msg = (char *)malloc(300), err[220] = "";
    int n;
    CreateDirectoryA(j->dir, NULL);
    roads_unload();                        /* reloaded on the next route */
    n = roads_download(j->server, j->dir, 0, j->region_mode ? j->region : "", j->s, j->w, j->n, j->e, dl_progress, err, sizeof err);
    if (msg) {
        if (n > 0) _snprintf(msg, 300, "Done: %d file%s saved in the ROADS folder.%s%.200s", n, n == 1 ? "" : "s", err[0] ? " Stopped early: " : "", err);
        else _snprintf(msg, 300, "Download failed: %.250s", err[0] ? err : "no road data");
        msg[299] = 0;
    }
    diag("road data download: %d files %s", n, err);
    free(j);
    if (!msg || !(hDl && PostMessageA(hDl, WM_ROADS_DONE, n, (LPARAM)msg))) { busy = 0; free(msg); }
    return 0;
}

static void dl_info(HWND d)
{
    WIN32_FIND_DATAA fd;
    char pat[MAX_PATH + 8], t[160];
    HANDLE h;
    int n = 0;
    double kb = 0;
    roads_dir(pat);
    strcat(pat, "*.RDS");
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do { n++; kb += fd.nFileSizeLow / 1024.0; } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (n) sprintf(t, "Road data on this PC: %d file%s, %.0f KB (ROADS folder).", n, n == 1 ? "" : "s", kb);
    else strcpy(t, "No road data on this PC yet.");
    SetDlgItemTextA(d, IDC_RD_INFO, t);
}

static BOOL CALLBACK DlProc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG:
        hDl = d;
        CheckRadioButton(d, IDC_RD_AREA, IDC_RD_REGION, IDC_RD_AREA);
        SendDlgItemMessageA(d, IDC_RD_REGIONNAME, EM_LIMITTEXT, 60, 0);
        dl_info(d);
        SetDlgItemTextA(d, IDC_RD_STATUS, busy ? "Busy with a route or download - wait a moment." : "");
        return TRUE;
    case WM_ROADS_STEP:
        SetDlgItemTextA(d, IDC_RD_STATUS, (char *)lp);
        free((char *)lp);
        return TRUE;
    case WM_ROADS_DONE:
        busy = 0;
        SetDlgItemTextA(d, IDC_RD_STATUS, (char *)lp);
        chat_add(APP_NAME, "", (char *)lp);
        free((char *)lp);
        EnableWindow(GetDlgItem(d, IDC_RD_GO), TRUE);
        dl_info(d);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_RD_GO) {
            DJOB *j;
            DWORD id;
            HANDLE h;
            if (busy) { SetDlgItemTextA(d, IDC_RD_STATUS, "Busy with a route or download - wait a moment."); return TRUE; }
            j = (DJOB *)calloc(1, sizeof(DJOB));
            if (!j) return TRUE;
            scopy(j->server, cfg.mapDataServer, sizeof j->server);
            roads_dir(j->dir);
            j->region_mode = IsDlgButtonChecked(d, IDC_RD_REGION) == BST_CHECKED;
            GetDlgItemTextA(d, IDC_RD_REGIONNAME, j->region, sizeof j->region);
            if (j->region_mode && !j->region[0]) { free(j); SetDlgItemTextA(d, IDC_RD_STATUS, "Type the state or region name, e.g. Colorado."); return TRUE; }
            map_view_bounds(&j->s, &j->w, &j->n, &j->e);
            if (!j->region_mode && ((j->n - j->s) > 0.3 || (j->e - j->w) > 0.38)) {
                free(j);
                SetDlgItemTextA(d, IDC_RD_STATUS, "The map area is too big for all roads (about 20 x 20 miles at most). Zoom in, or use main roads for a region.");
                return TRUE;
            }
            h = CreateThread(NULL, 0, dl_thread, j, 0, &id);
            if (!h) { free(j); return TRUE; }
            CloseHandle(h);
            busy = 1;
            EnableWindow(GetDlgItem(d, IDC_RD_GO), FALSE);
            SetDlgItemTextA(d, IDC_RD_STATUS, "Starting...");
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        break;
    }
    return FALSE;
}

void roads_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_ROADS), owner, (DLGPROC)DlProc);
    hDl = NULL;                 /* a download still running finishes on its own; busy clears then */
}
