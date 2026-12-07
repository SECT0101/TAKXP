/* TAK98 2.0 - a TAK client for Windows 98 */
#include "takxp.h"
#include "aa.h"

CONFIG   cfg;
char     exeDir[MAX_PATH], iniPath[MAX_PATH];
HINSTANCE hInst;
HWND     hMain, hMap, hList, hChatList, hChatEdit, hChatTo, hSend, hStatus, hTabU, hTabI;
CONTACT  con[MAXC];
int      ncon;
char     selUid[96];
ALERT    alerts[16];
int      nalerts;
OVERLAY *ovs;
int      novs;
double  *selfTrail;
int      selfTn, selfTpos;
int      emergencyOn;
char     emergencyKind[32];

static HWND tb[IDC_TB_COUNT];
void update_buttons_pub(void);
static WNDPROC oldEditProc;
static int sortIdx[MAXC], listRows, listBusy, uiTick, tabCount[2];
static char chatSeen[64][96];
static int chatSeenPos;
static char emergencyType[16];
static int alertsAcked;
static DWORD lastNewBeep;
static char chatToUids[MAXC + 1][96];
static int chatToN;
static HFONT fBtn, fBtnBig, fListBig;
static HBRUSH brNight, brNightCtl;     /* window background brush of the current theme */

/* theme colors: light (Windows colors), dark, or night (red, overrides both) */
enum { TH_BG, TH_FG, TH_FACE, TH_FACEFG, TH_SEL, TH_SELFG, TH_ON, TH_ONFG, TH_STATUS, TH_SHADOW };
int th_mode(void) { return cfg.night ? 2 : cfg.theme ? 1 : 0; }
COLORREF th(int k)
{
    static const COLORREF dark[] = { RGB(30, 31, 34), RGB(225, 225, 225), RGB(52, 54, 58), RGB(235, 235, 235),
                                     RGB(0, 84, 153), RGB(255, 255, 255), RGB(0, 95, 170), RGB(255, 255, 255),
                                     RGB(45, 47, 50), RGB(90, 92, 98) };
    static const COLORREF night[] = { RGB(0, 0, 0), RGB(255, 70, 70), RGB(25, 0, 0), RGB(255, 80, 80),
                                      RGB(110, 0, 0), RGB(255, 80, 80), RGB(110, 0, 0), RGB(255, 80, 80),
                                      RGB(30, 0, 0), RGB(120, 0, 0) };
    static const int sys[] = { COLOR_WINDOW, COLOR_WINDOWTEXT, COLOR_BTNFACE, COLOR_BTNTEXT, COLOR_HIGHLIGHT,
                               COLOR_HIGHLIGHTTEXT, -1, -1, COLOR_BTNFACE, COLOR_BTNSHADOW };
    int m = th_mode();
    if (m == 2) return night[k];
    if (m == 1) return dark[k];
    if (k == TH_ON) return RGB(255, 215, 110);
    if (k == TH_ONFG) return RGB(0, 0, 0);
    return GetSysColor(sys[k]);
}
static char statusText[5][200];
void status_set(int part, const char *s)
{
    if (part < 0 || part > 4) return;
    scopy(statusText[part], s, sizeof statusText[part]);
    SendMessageA(hStatus, SB_SETTEXTA, (WPARAM)(part | SBT_OWNERDRAW), (LPARAM)statusText[part]);
}
static void draw_status(DRAWITEMSTRUCT *d)
{
    RECT r = d->rcItem;
    HGDIOBJ of = SelectObject(d->hDC, GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, th(TH_FACEFG));
    r.left += 2;
    DrawTextA(d->hDC, (const char *)d->itemData, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(d->hDC, of);
}
static BOOL CALLBACK AboutProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp);
static int markerSeq;
static char overlayFiles[10][MAX_PATH];
static int noverlayFiles;

#define TMR_SA      1
#define TMR_GPS     2
#define TMR_UI      3
#define TMR_ALERT   4
#define TMR_MARKERS 5
#define TMR_BEEP    6
#define TMR_RADIO   7
#define TMR_DIAG    8

static const char *TEAMS[] = { "Cyan", "White", "Yellow", "Orange", "Magenta", "Red",
    "Maroon", "Purple", "Dark Blue", "Blue", "Teal", "Green", "Dark Green", "Brown", NULL };
static const COLORREF TEAMCOL[] = { RGB(0,255,255), RGB(255,255,255), RGB(255,255,0),
    RGB(255,128,0), RGB(255,0,255), RGB(255,0,0), RGB(128,0,0), RGB(128,0,128),
    RGB(0,0,139), RGB(0,0,255), RGB(0,128,128), RGB(0,255,0), RGB(0,100,0), RGB(165,42,42) };
static const char *ROLES[] = { "Team Member", "Team Lead", "HQ", "Sniper", "Medic",
    "Forward Observer", "RTO", "K9", NULL };

COLORREF team_color(const char *t)
{
    int i;
    for (i = 0; TEAMS[i]; i++) if (!lstrcmpiA(TEAMS[i], t)) return TEAMCOL[i];
    return RGB(0, 255, 255);
}


/* ------------------------------------------------------------------ */
/* INI                                                                  */
/* ------------------------------------------------------------------ */
static void ini_gets(const char *k, const char *def, char *out, int n)
{ GetPrivateProfileStringA(APP_NAME, k, def, out, n, iniPath); }
static int ini_geti(const char *k, int def) { return (int)GetPrivateProfileIntA(APP_NAME, k, def, iniPath); }
static double ini_getd(const char *k, double def)
{ char b[40]; ini_gets(k, "", b, sizeof b); return b[0] ? atof(b) : def; }
static void ini_puts(const char *k, const char *v) { WritePrivateProfileStringA(APP_NAME, k, v, iniPath); }
static void ini_puti(const char *k, int v) { char b[20]; sprintf(b, "%d", v); ini_puts(k, b); }
static void ini_putd(const char *k, double v) { char b[40]; sprintf(b, "%.7f", v); ini_puts(k, b); }

/* the PC model for the takv "device" field: the BIOS product name when Windows has it
   (e.g. "CF-18KHHZXBM" -> "CF-18"), otherwise the computer name */
static void default_device(char *out, int n)
{
    HKEY k;
    char v[64] = "";
    DWORD len = sizeof v, type;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\BIOS", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, "SystemProductName", NULL, &type, (BYTE *)v, &len) != ERROR_SUCCESS || type != REG_SZ) v[0] = 0;
        RegCloseKey(k);
    }
    v[sizeof v - 1] = 0;
    if (v[0] == 'C' && v[1] == 'F' && v[2] == '-' && v[3] >= '0' && v[3] <= '9' && v[4] >= '0' && v[4] <= '9') v[5] = 0;  /* Toughbook: keep "CF-nn" */
    if (!v[0]) { len = sizeof v; if (!GetComputerNameA(v, &len)) strcpy(v, "PC"); }
    lstrcpynA(out, v, n);
}

static void cols_capture(void);
void cfg_save(void)
{
    cols_capture();
    int i;
    map_get_center(&cfg.cLat, &cfg.cLon);
    cfg.zoom = mapZoom;
    ini_puts("Callsign", cfg.callsign); ini_puts("Team", cfg.team); ini_puts("Role", cfg.role);
    ini_puts("UID", cfg.uid); ini_puts("Device", cfg.device);
    ini_puti("Mesh", cfg.mesh); ini_puti("TCP", cfg.tcp); ini_puti("TLS", cfg.tls);
    ini_puts("Host", cfg.host); ini_puti("Port", cfg.port);
    ini_puts("CAFile", cfg.caFile); ini_puts("CertFile", cfg.certFile); ini_puts("KeyFile", cfg.keyFile);
    ini_puti("VerifyName", cfg.verifyName); ini_puti("Insecure", cfg.insecure);
    ini_puti("GPS", cfg.gps); ini_puts("COM", cfg.com); ini_puti("Baud", cfg.baud);
    ini_putd("Lat", cfg.lat); ini_putd("Lon", cfg.lon);
    ini_puti("Interval", cfg.interval); ini_puti("Miles", cfg.miles);
    ini_puti("McastTTL", cfg.ttl); ini_puts("McastIface", cfg.iface);
    ini_puti("Layer", cfg.layer); ini_puti("TileMode", cfg.tileMode); ini_puts("ProxyURL", cfg.proxyUrl);
    ini_puts("MapImage", cfg.mapimg);
    ini_putd("MapNorth", cfg.mapN); ini_putd("MapSouth", cfg.mapS);
    ini_putd("MapWest", cfg.mapW); ini_putd("MapEast", cfg.mapE);
    ini_puti("Sounds", cfg.sounds); ini_puti("LogCoT", cfg.logCot); ini_puti("BigButtons", cfg.bigButtons);
    ini_puti("Theme", cfg.theme); ini_puti("ListTab", cfg.listTab);
    {
        int k;
        char key[16];
        for (k = 0; k < A_COUNT; k++) {
            sprintf(key, "Sound%d", k); ini_puti(key, cfg.snd[k]);
            sprintf(key, "Wav%d", k); ini_puts(key, cfg.wav[k]);
        }
        ini_puti("AlertRepeat", cfg.alertRepeat); ini_puti("FenceAll", cfg.fenceAll);
    }
    ini_puti("RouteMode", cfg.routeMode); ini_puts("RouteServer", cfg.routeServer);
    ini_puts("MapDataServer", cfg.mapDataServer); ini_puti("RouteDriving", cfg.routeDriving);
    ini_puti("Night", cfg.night); ini_puti("Follow", cfg.follow); ini_puti("TrackUp", cfg.trackUp);
    ini_puti("Rings", cfg.rings); ini_puti("MapLabels", cfg.mapLabels); ini_puts("ListColumns", cfg.listCols); ini_puti("Trails", cfg.trails); ini_puti("RemoveMin", cfg.removeMin);
    ini_puti("ShowList", cfg.showList); ini_puti("ShowChat", cfg.showChat);
    ini_puti("Zoom", cfg.zoom); ini_putd("ViewLat", cfg.cLat); ini_putd("ViewLon", cfg.cLon);
    ini_puti("ApiPort", cfg.apiPort); ini_puti("ApiTLS", cfg.apiTls);
    ini_puti("ListWidth", cfg.listW); ini_puti("ChatHeight", cfg.chatH);
    ini_puti("GPSClock", cfg.gpsClock); ini_puti("Gateway", cfg.gateway); ini_puti("GatewayAll", cfg.gatewayAll);
    ini_puti("Geofence", cfg.geofence); ini_puti("Hydro", cfg.hydro); ini_puti("PkgPort", cfg.pkgPort);
    ini_puti("Radio", cfg.radioOn); ini_puts("RadioCOM", cfg.radioCom); ini_puti("RadioBaud", cfg.radioBaud);
    ini_puti("RadioHam", cfg.radioHam); ini_puts("RadioCall", cfg.radioCall); ini_puts("RadioDest", cfg.radioDest);
    ini_puts("RadioPath", cfg.radioPath); ini_puti("RadioInterval", cfg.radioInterval);
    ini_puti("RadioFormat", cfg.radioFormat); ini_puti("RadioKissInit", cfg.radioKissInit);
    ini_puti("SmoothLines", cfg.smooth); ini_puti("Tablet", cfg.tablet); ini_puts("QuickReplies", cfg.quick);
    ini_puti("Meshtastic", cfg.meshtOn); ini_puts("MeshtasticCOM", cfg.meshtCom); ini_puti("MeshtasticChannel", cfg.meshtChan);
    ini_puti("MeshtasticInterval", cfg.meshtInterval); ini_puti("MeshtasticNodes", cfg.meshtNodes); ini_puti("MeshtasticText", cfg.meshtText);
    ini_puts("Missions", cfg.missions);
    for (i = 0; i < 10; i++) {
        char k[16];
        sprintf(k, "Overlay%d", i + 1);
        ini_puts(k, i < noverlayFiles ? overlayFiles[i] : NULL);
    }
}

static void cfg_load(void)
{
    char *p;
    int i;
    GetModuleFileNameA(NULL, exeDir, MAX_PATH);
    p = strrchr(exeDir, '\\');
    if (p) p[1] = 0; else exeDir[0] = 0;
    sprintf(iniPath, "%sTAKXP.INI", exeDir);
    if (GetFileAttributesA(iniPath) == INVALID_FILE_ATTRIBUTES) {   /* first run after the rename: keep the WINXPTAK.INI settings */
        char old[MAX_PATH + 16];
        int len;
        unsigned char *d;
        sprintf(old, "%sWINXPTAK.INI", exeDir);
        d = read_file(old, &len);
        if (d) {
            char *s = (char *)realloc(d, len + 1), *p;
            if (s) {
                HANDLE h;
                DWORD w;
                s[len] = 0;
                p = strstr(s, "[WINXPTAK]");
                h = CreateFileA(iniPath, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
                if (h != INVALID_HANDLE_VALUE) {
                    if (p) {
                        WriteFile(h, s, (DWORD)(p - s), &w, NULL);
                        WriteFile(h, "[TAKXP]", 7, &w, NULL);
                        WriteFile(h, p + 10, (DWORD)(len - (p - s) - 10), &w, NULL);
                    } else WriteFile(h, s, len, &w, NULL);
                    CloseHandle(h);
                }
                d = (unsigned char *)s;
            }
            free(d);
        }
    }
    ini_gets("UID", "", cfg.uid, sizeof cfg.uid);
    if (!cfg.uid[0]) {
        DWORD ser = 0;
        GetVolumeInformationA("C:\\", NULL, 0, &ser, NULL, NULL, NULL, 0);
        sprintf(cfg.uid, "TAKXP-%08lX%04X", (unsigned long)(ser ^ GetTickCount()), rand() & 0xffff);
    }
    ini_gets("Callsign", "TAKXP", cfg.callsign, sizeof cfg.callsign);
    ini_gets("Team", "Cyan", cfg.team, sizeof cfg.team);
    ini_gets("Role", "Team Member", cfg.role, sizeof cfg.role);
    ini_gets("Device", "", cfg.device, sizeof cfg.device);
    if (!cfg.device[0] || !strcmp(cfg.device, "CF-27")) default_device(cfg.device, sizeof cfg.device);   /* CF-27 was a TAK98 default */
    cfg.mesh = ini_geti("Mesh", 1);
    cfg.tcp = ini_geti("TCP", 0);
    cfg.tls = ini_geti("TLS", 0);
    ini_gets("Host", "", cfg.host, sizeof cfg.host);
    cfg.port = ini_geti("Port", 8088);
    ini_gets("CAFile", "", cfg.caFile, sizeof cfg.caFile);
    ini_gets("CertFile", "", cfg.certFile, sizeof cfg.certFile);
    ini_gets("KeyFile", "", cfg.keyFile, sizeof cfg.keyFile);
    cfg.verifyName = ini_geti("VerifyName", 1);
    cfg.insecure = ini_geti("Insecure", 0);
    cfg.gps = ini_geti("GPS", 0);
    ini_gets("COM", "COM1", cfg.com, sizeof cfg.com);
    cfg.baud = ini_geti("Baud", 4800);
    cfg.lat = ini_getd("Lat", 39.2311);
    cfg.lon = ini_getd("Lon", -105.9789);
    cfg.interval = ini_geti("Interval", 15);
    if (cfg.interval < 2) cfg.interval = 2;
    cfg.miles = ini_geti("Miles", 1);
    cfg.ttl = ini_geti("McastTTL", 1);
    ini_gets("McastIface", "", cfg.iface, sizeof cfg.iface);
    cfg.layer = ini_geti("Layer", 0);
    cfg.tileMode = ini_geti("TileMode", 0);
    ini_gets("ProxyURL", "", cfg.proxyUrl, sizeof cfg.proxyUrl);
    ini_gets("MapImage", "", cfg.mapimg, sizeof cfg.mapimg);
    cfg.mapN = ini_getd("MapNorth", 0); cfg.mapS = ini_getd("MapSouth", 0);
    cfg.mapW = ini_getd("MapWest", 0);  cfg.mapE = ini_getd("MapEast", 0);
    cfg.sounds = ini_geti("Sounds", 1);
    cfg.logCot = ini_geti("LogCoT", 0);
    cfg.bigButtons = ini_geti("BigButtons", 1);
    cfg.night = ini_geti("Night", 0);
    cfg.theme = ini_geti("Theme", 0) ? 1 : 0;
    cfg.listTab = ini_geti("ListTab", 0) ? 1 : 0;
    {
        int k;
        char key[16];
        for (k = 0; k < A_COUNT; k++) {
            sprintf(key, "Sound%d", k); cfg.snd[k] = ini_geti(key, 1);
            sprintf(key, "Wav%d", k); ini_gets(key, "", cfg.wav[k], sizeof cfg.wav[k]);
        }
        cfg.alertRepeat = ini_geti("AlertRepeat", 1);
        cfg.fenceAll = ini_geti("FenceAll", 1);
    }
    cfg.routeMode = ini_geti("RouteMode", 0);
    if (cfg.routeMode < 0 || cfg.routeMode > 2) cfg.routeMode = 0;
    ini_gets("RouteServer", ROUTE_SERVER_DEFAULT, cfg.routeServer, sizeof cfg.routeServer);
    ini_gets("MapDataServer", MAPDATA_SERVER_DEFAULT, cfg.mapDataServer, sizeof cfg.mapDataServer);
    if (!strcmp(cfg.mapDataServer, MAPDATA_SERVER_OLD)) strcpy(cfg.mapDataServer, MAPDATA_SERVER_DEFAULT);  /* old default: overloaded */
    cfg.routeDriving = ini_geti("RouteDriving", 1);
    cfg.follow = ini_geti("Follow", 0);
    cfg.trackUp = ini_geti("TrackUp", 0);
    cfg.rings = ini_geti("Rings", 0);
    cfg.mapLabels = ini_geti("MapLabels", 0);
    ini_gets("ListColumns", "", cfg.listCols, sizeof cfg.listCols);
    if (cfg.mapLabels < 0 || cfg.mapLabels > 2) cfg.mapLabels = 0;
    cfg.trails = ini_geti("Trails", 1);
    cfg.removeMin = ini_geti("RemoveMin", 10);
    cfg.showList = ini_geti("ShowList", 1);
    cfg.showChat = ini_geti("ShowChat", 1);
    cfg.zoom = ini_geti("Zoom", 12);
    cfg.cLat = ini_getd("ViewLat", cfg.lat);
    cfg.cLon = ini_getd("ViewLon", cfg.lon);
    cfg.apiPort = ini_geti("ApiPort", 8443);
    cfg.apiTls = ini_geti("ApiTLS", 1);
    cfg.listW = ini_geti("ListWidth", 260);
    cfg.chatH = ini_geti("ChatHeight", 120);
    cfg.gpsClock = ini_geti("GPSClock", 0);
    cfg.gateway = ini_geti("Gateway", 0);
    cfg.gatewayAll = ini_geti("GatewayAll", 0);
    cfg.geofence = ini_geti("Geofence", 1);
    cfg.hydro = ini_geti("Hydro", 0);
    cfg.pkgPort = ini_geti("PkgPort", 8080);
    cfg.radioOn = ini_geti("Radio", 0);
    ini_gets("RadioCOM", "COM2", cfg.radioCom, sizeof cfg.radioCom);
    cfg.radioBaud = ini_geti("RadioBaud", 9600);
    cfg.radioHam = ini_geti("RadioHam", 1);
    ini_gets("RadioCall", "", cfg.radioCall, sizeof cfg.radioCall);
    ini_gets("RadioDest", "TAK", cfg.radioDest, sizeof cfg.radioDest);
    ini_gets("RadioPath", "", cfg.radioPath, sizeof cfg.radioPath);
    cfg.radioInterval = ini_geti("RadioInterval", 300);
    cfg.radioFormat = ini_geti("RadioFormat", 0);
    cfg.radioKissInit = ini_geti("RadioKissInit", 0);
    cfg.smooth = ini_geti("SmoothLines", 1);
    cfg.tablet = ini_geti("Tablet", 0);
    ini_gets("QuickReplies", "Copy|Moving|En route|On scene|Need help|RTB", cfg.quick, sizeof cfg.quick);
    cfg.meshtOn = ini_geti("Meshtastic", 0);
    ini_gets("MeshtasticCOM", "COM3", cfg.meshtCom, sizeof cfg.meshtCom);
    cfg.meshtChan = ini_geti("MeshtasticChannel", 0);
    if (cfg.meshtChan < 0 || cfg.meshtChan > 7) cfg.meshtChan = 0;
    cfg.meshtInterval = ini_geti("MeshtasticInterval", 300);
    cfg.meshtNodes = ini_geti("MeshtasticNodes", 1);
    cfg.meshtText = ini_geti("MeshtasticText", 1);
    ini_gets("Missions", "", cfg.missions, sizeof cfg.missions);
    for (i = 0; i < 10; i++) {
        char k[16];
        sprintf(k, "Overlay%d", i + 1);
        ini_gets(k, "", overlayFiles[noverlayFiles], MAX_PATH);
        if (overlayFiles[noverlayFiles][0]) noverlayFiles++;
    }
    cfg_save();
}

/* ------------------------------------------------------------------ */
/* GPS                                                                  */
/* ------------------------------------------------------------------ */
static HANDLE hCom = INVALID_HANDLE_VALUE;
static char nmea[128];
static int nmeaLen, gpsHave, gpsSats;
static DWORD gpsTick;
static double gpsLat, gpsLon, gpsAlt, gpsSpd = -1, gpsCrs = -1, lastHdg;
static DWORD lastClockSet;
static int clockSetOnce, gpsHadFix;
static unsigned selfFenceIn, selfFenceKnown;
static int selfFenceGen;

static void gps_clock(const char *hhmmss, const char *ddmmyy)
{
    SYSTEMTIME now, g;
    FILETIME a, b;
    ULARGE_INTEGER ua, ub;
    double diff;
    if (!cfg.gpsClock || strlen(hhmmss) < 6 || strlen(ddmmyy) != 6) return;
    if (clockSetOnce && GetTickCount() - lastClockSet < 600000) return;
    memset(&g, 0, sizeof g);
    g.wHour = (WORD)((hhmmss[0] - '0') * 10 + hhmmss[1] - '0');
    g.wMinute = (WORD)((hhmmss[2] - '0') * 10 + hhmmss[3] - '0');
    g.wSecond = (WORD)((hhmmss[4] - '0') * 10 + hhmmss[5] - '0');
    g.wDay = (WORD)((ddmmyy[0] - '0') * 10 + ddmmyy[1] - '0');
    g.wMonth = (WORD)((ddmmyy[2] - '0') * 10 + ddmmyy[3] - '0');
    g.wYear = (WORD)(2000 + (ddmmyy[4] - '0') * 10 + ddmmyy[5] - '0');
    /* old receivers with the GPS week rollover bug report dates ~19.6 years back: ignore them */
    if (g.wYear < 2024 || g.wMonth < 1 || g.wMonth > 12 || g.wDay < 1 || g.wDay > 31 || g.wHour > 23 || g.wMinute > 59 || g.wSecond > 60) return;
    GetSystemTime(&now);
    if (!SystemTimeToFileTime(&g, &a) || !SystemTimeToFileTime(&now, &b)) return;
    ua.LowPart = a.dwLowDateTime; ua.HighPart = a.dwHighDateTime;
    ub.LowPart = b.dwLowDateTime; ub.HighPart = b.dwHighDateTime;
    diff = ((double)ua.QuadPart - (double)ub.QuadPart) / 1e7;
    lastClockSet = GetTickCount();
    clockSetOnce = 1;
    if (diff > -2 && diff < 2) return;
    if (SetSystemTime(&g)) {
        char t[120];
        sprintf(t, "PC clock set from GPS (it was off by %.0f seconds).", diff);
        chat_add(APP_NAME, "", t);
        diag("%s", t);
    }
}

int gps_fresh(void) { return gpsHave && (GetTickCount() - gpsTick) < 10000; }

int gps_heading(double *hdg, double *spd)
{
    *spd = (cfg.gps && gps_fresh()) ? gpsSpd : -1;
    if (*spd > 1.0 && gpsCrs >= 0) lastHdg = gpsCrs;     /* > ~2 mph: trust the GPS course */
    *hdg = lastHdg;
    return *spd > 1.0;
}

void my_pos(double *lat, double *lon, const char **how)
{
    if (cfg.gps && gpsHave) {
        *lat = gpsLat; *lon = gpsLon;
        *how = gps_fresh() ? "m-g" : "h-g-i-g-o";
    } else { *lat = cfg.lat; *lon = cfg.lon; *how = "h-e"; }
}

static void gps_stop(void)
{
    if (hCom != INVALID_HANDLE_VALUE) { CloseHandle(hCom); hCom = INVALID_HANDLE_VALUE; }
    gpsHave = 0; nmeaLen = 0;
}

static void gps_start(void)
{
    DCB dcb;
    COMMTIMEOUTS to;
    gps_stop();
    if (!cfg.gps) return;
    hCom = CreateFileA(cfg.com, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (hCom == INVALID_HANDLE_VALUE) return;
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    GetCommState(hCom, &dcb);
    dcb.BaudRate = cfg.baud; dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE; dcb.fParity = FALSE; dcb.fOutxCtsFlow = FALSE; dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE; dcb.fRtsControl = RTS_CONTROL_ENABLE; dcb.fInX = dcb.fOutX = FALSE;
    SetCommState(hCom, &dcb);
    to.ReadIntervalTimeout = MAXDWORD; to.ReadTotalTimeoutMultiplier = 0; to.ReadTotalTimeoutConstant = 0;
    to.WriteTotalTimeoutMultiplier = 0; to.WriteTotalTimeoutConstant = 100;
    SetCommTimeouts(hCom, &to);
    PurgeComm(hCom, PURGE_RXCLEAR);
}

static double nmea_deg(const char *v, const char *hemi)
{
    double x = atof(v), d = floor(x / 100.0), r = d + (x - d * 100.0) / 60.0;
    return (*hemi == 'S' || *hemi == 'W') ? -r : r;
}

static void trail_add_self(void)
{
    double km, b;
    if (!selfTrail) { selfTrail = (double *)malloc(TRAIL_SELF * 2 * sizeof(double)); if (!selfTrail) return; }
    if (selfTn > 0) {
        int last = (selfTpos - 1 + TRAIL_SELF) % TRAIL_SELF;
        dist_brg(selfTrail[last * 2], selfTrail[last * 2 + 1], gpsLat, gpsLon, &km, &b);
        if (km < 0.015) return;
    }
    selfTrail[selfTpos * 2] = gpsLat;
    selfTrail[selfTpos * 2 + 1] = gpsLon;
    selfTpos = (selfTpos + 1) % TRAIL_SELF;
    if (selfTn < TRAIL_SELF) selfTn++;
}

static void nmea_line(char *s)
{
    char *f[24], *star, *q;
    int n = 0;
    if (s[0] != '$') return;
    star = strchr(s, '*');
    if (star) {
        unsigned char ck = 0;
        char *p;
        for (p = s + 1; p < star; p++) ck ^= (unsigned char)*p;
        if (strtol(star + 1, NULL, 16) != ck) return;
        *star = 0;
    }
    q = s + 1;
    f[n++] = q;
    while (*q && n < 24) { if (*q == ',') { *q = 0; f[n++] = q + 1; } q++; }
    if (strlen(f[0]) < 5) return;
    if (!strcmp(f[0] + 2, "GGA") && n >= 10) {
        if (atoi(f[6]) > 0 && f[2][0] && f[4][0]) {
            gpsLat = nmea_deg(f[2], f[3]); gpsLon = nmea_deg(f[4], f[5]);
            gpsSats = atoi(f[7]); gpsAlt = atof(f[9]);
            gpsHave = 1; gpsTick = GetTickCount();
            trail_add_self();
        }
    } else if (!strcmp(f[0] + 2, "RMC") && n >= 9) {
        if (f[2][0] == 'A' && f[3][0] && f[5][0]) {
            gpsLat = nmea_deg(f[3], f[4]); gpsLon = nmea_deg(f[5], f[6]);
            gpsSpd = f[7][0] ? atof(f[7]) * 0.514444 : -1;
            gpsCrs = f[8][0] ? atof(f[8]) : -1;
            gpsHave = 1; gpsTick = GetTickCount();
            trail_add_self();
            if (n >= 10) gps_clock(f[1], f[9]);
        }
    } else if (!strcmp(f[0] + 2, "VTG") && n >= 8) {
        if (f[1][0]) gpsCrs = atof(f[1]);
        if (f[7][0]) gpsSpd = atof(f[7]) / 3.6;
    }
}

static int gps_poll(void)
{
    char b[512];
    DWORD got = 0, i;
    int lines = 0;
    if (hCom == INVALID_HANDLE_VALUE) return 0;
    while (ReadFile(hCom, b, sizeof b, &got, NULL) && got > 0) {
        for (i = 0; i < got; i++) {
            char c = b[i];
            if (c == '$') { nmeaLen = 0; nmea[nmeaLen++] = c; }
            else if (c == '\r' || c == '\n') {
                if (nmeaLen > 6) { nmea[nmeaLen] = 0; nmea_line(nmea); lines++; }
                nmeaLen = 0;
            } else if (nmeaLen > 0 && nmeaLen < (int)sizeof nmea - 1) nmea[nmeaLen++] = c;
        }
        if (got < sizeof b) break;
    }
    return lines;
}

/* ------------------------------------------------------------------ */
/* time                                                                 */
/* ------------------------------------------------------------------ */
void iso_now(char *out, long addSecs)
{
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER u;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, &ft);
    u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    u.QuadPart += (ULONGLONG)(addSecs > 0 ? addSecs : 0) * 10000000ULL;
    ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
    FileTimeToSystemTime(&ft, &st);
    sprintf(out, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", st.wYear, st.wMonth, st.wDay,
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
}

/* ------------------------------------------------------------------ */
/* contacts                                                             */
/* ------------------------------------------------------------------ */
int contact_find(const char *uid)
{
    int i;
    for (i = 0; i < ncon; i++) if (!strcmp(con[i].uid, uid)) return i;
    return -1;
}

static void contact_remove(int i)
{
    if (i < 0 || i >= ncon) return;
    free(con[i].trail);
    memmove(&con[i], &con[i + 1], (ncon - i - 1) * sizeof(CONTACT));
    ncon--;
}

static int contact_put(const EVT *e, char via)
{
    int i = contact_find(e->uid), isNew = 0;
    long st = e->staleSecs;
    DWORD now = GetTickCount();
    CONTACT *c;
    if (!e->haspt) return -1;
    if (e->lat < -90 || e->lat > 90 || e->lon < -180 || e->lon > 180) return -1;
    if (e->lat == 0 && e->lon == 0) return -1;
    if (i < 0) {
        if (ncon < MAXC) i = ncon++;
        else {
            int k;
            i = 0;
            for (k = 1; k < ncon; k++) if (!con[k].own && (long)(con[k].seen - con[i].seen) < 0) i = k;
            free(con[i].trail);
        }
        memset(&con[i], 0, sizeof con[i]);
        scopy(con[i].uid, e->uid, sizeof con[i].uid);
        isNew = 1;
    }
    c = &con[i];
    if (c->trail || (!isNew && cfg.trails)) {
        double km, b;
        dist_brg(c->lat, c->lon, e->lat, e->lon, &km, &b);
        if (km > 0.01) {
            if (!c->trail) c->trail = (double *)malloc(TRAIL_OTHER * 2 * sizeof(double));
            if (c->trail) {
                if (c->tn == 0) { c->trail[0] = c->lat; c->trail[1] = c->lon; c->tpos = 1; c->tn = 1; }
                c->trail[c->tpos * 2] = e->lat;
                c->trail[c->tpos * 2 + 1] = e->lon;
                c->tpos = (c->tpos + 1) % TRAIL_OTHER;
                if (c->tn < TRAIL_OTHER) c->tn++;
            }
        }
    }
    scopy(c->type, e->type, sizeof c->type);
    if (e->cs[0]) scopy(c->cs, e->cs, sizeof c->cs);
    else if (!c->cs[0]) scopy(c->cs, e->uid, sizeof c->cs);
    if (e->team[0]) scopy(c->team, e->team, sizeof c->team);
    if (e->role[0]) scopy(c->role, e->role, sizeof c->role);
    if (e->endpoint[0]) scopy(c->endpoint, e->endpoint, sizeof c->endpoint);
    if (e->remarks[0]) scopy(c->remarks, e->remarks, sizeof c->remarks);
    if (e->hastrack) { c->course = e->course; c->speed = e->speed; c->hastrack = 1; }
    if (e->iconPath[0]) scopy(c->iconPath, e->iconPath, sizeof c->iconPath);
    if (e->hasColor) { c->color = e->color; c->hasColor = 1; }
    if (e->video[0]) { scopy(c->video, e->video, sizeof c->video); video_note(e->video, e->videoName[0] ? e->videoName : c->cs, c->uid); }
    if (!c->photo[0]) photo_for_uid(c->uid, c->photo, sizeof c->photo);
    c->lat = e->lat; c->lon = e->lon;
    c->seen = now;
    if (via == 'I') st = 86400L * 20;
    if (st < 20) st = 20;
    if (st > 86400L * 20) st = 86400L * 20;
    c->stale = now + (DWORD)st * 1000;
    c->expire = c->stale + (DWORD)cfg.removeMin * 60000;
    c->via = via;
    if (cfg.geofence && via != 'I' && via != 'O' && (cfg.fenceAll || contact_is_user(c))) {
        int g = fence_generation();
        if (c->fenceGen != g) { c->fenceGen = g; c->fenceIn = c->fenceKnown = 0; }
        fences_check(c->cs, c->uid, c->lat, c->lon, &c->fenceIn, &c->fenceKnown);
    }
    if (isNew && via != 'I' && via != 'O' && contact_is_user(c) && now - lastNewBeep > 3000) {
        alert_sound(A_USER);
        lastNewBeep = now;
    }
    return i;
}

static void contacts_expire(void)
{
    int i;
    DWORD now = GetTickCount();
    for (i = ncon - 1; i >= 0; i--)
        if (!con[i].own && con[i].via != 'I' && (long)(now - con[i].expire) > 0) contact_remove(i);
}

/* ------------------------------------------------------------------ */
/* chat                                                                 */
/* ------------------------------------------------------------------ */
void chat_add(const char *who, const char *room, const char *text)
{
    char line[700], tmp[600];
    SYSTEMTIME lt;
    int n, i;
    GetLocalTime(&lt);
    scopy(tmp, text, sizeof tmp);
    for (i = 0; tmp[i]; i++) if (tmp[i] == '\r' || tmp[i] == '\n' || tmp[i] == '\t') tmp[i] = ' ';
    if (room && room[0] && strcmp(room, ALLCHAT))
        sprintf(line, "%02d:%02d [%.40s] %.40s: %s", lt.wHour, lt.wMinute, room, who, tmp);
    else
        sprintf(line, "%02d:%02d %.40s: %s", lt.wHour, lt.wMinute, who, tmp);
    n = (int)SendMessageA(hChatList, LB_ADDSTRING, 0, (LPARAM)line);
    while (SendMessageA(hChatList, LB_GETCOUNT, 0, 0) > 500) { SendMessageA(hChatList, LB_DELETESTRING, 0, 0); n--; }
    SendMessageA(hChatList, LB_SETTOPINDEX, n > 0 ? n : 0, 0);
}

static int chat_seen(const char *uid)
{
    int i;
    for (i = 0; i < 64; i++) if (!strcmp(chatSeen[i], uid)) return 1;
    scopy(chatSeen[chatSeenPos], uid, sizeof chatSeen[0]);
    chatSeenPos = (chatSeenPos + 1) % 64;
    return 0;
}

/* ------------------------------------------------------------------ */
/* events in                                                            */
/* ------------------------------------------------------------------ */
static void alert_remove(const char *uid)
{
    int i;
    for (i = 0; i < nalerts; i++) if (!strcmp(alerts[i].uid, uid)) {
        memmove(&alerts[i], &alerts[i + 1], (nalerts - i - 1) * sizeof(ALERT));
        nalerts--;
        return;
    }
}

void handle_event(EVT *e, char via, const char *raw, int rawLen)
{
    int oi;
    if (raw) cot_log("RX", raw, rawLen);
    else if (cfg.logCot) {
        char s[300];
        sprintf(s, "[protobuf] uid=%.90s type=%.30s lat=%.6f lon=%.6f cs=%.40s", e->uid, e->type, e->lat, e->lon, e->cs);
        cot_log("RX", s, (int)strlen(s));
    }
    if (!strcmp(e->type, "t-x-g-c")) {          /* TAK Server: your channels were changed elsewhere */
        if (via == 'S') channels_refresh();
        return;
    }
    if (!strcmp(e->uid, cfg.uid) || !strncmp(e->uid, cfg.uid, strlen(cfg.uid))) return;   /* our echoes */
    if (strstr(e->uid, cfg.uid) && !strncmp(e->uid, "GeoChat.", 8)) return;
    oi = contact_find(e->uid);
    if (oi >= 0 && con[oi].own) return;
    gateway_forward(e, via, raw, rawLen);
    if (!strncmp(e->type, "u-d-", 4) || !strcmp(e->type, "b-m-r") || !strcmp(e->type, "u-rb-a")) {
        shape_put(e, via);
        return;
    }

    if (!strncmp(e->type, "b-a-o-", 6) || !strncmp(e->type, "b-a-g", 5)) {
        if (!strcmp(e->type, "b-a-o-can") || e->emergCancel) {
            alert_remove(e->uid);
            chat_add("ALERT", "", "Alert cancelled.");
        } else {
            int i;
            ALERT *a;
            for (i = 0; i < nalerts; i++) if (!strcmp(alerts[i].uid, e->uid)) break;
            if (i == nalerts) {
                if (nalerts == 16) { memmove(alerts, alerts + 1, 15 * sizeof(ALERT)); nalerts--; i = 15; }
                nalerts++;
                alerts[i].since = GetTickCount();
                alertsAcked = 0;
                alert_sound(A_ALERT);
            }
            a = &alerts[i];
            scopy(a->uid, e->uid, sizeof a->uid);
            a->lat = e->lat; a->lon = e->lon;
            {
                int ci = e->linkUid[0] ? contact_find(e->linkUid) : -1;
                if (ci >= 0) scopy(a->from, con[ci].cs, sizeof a->from);
                else if (e->cs[0]) {
                    char *x;
                    scopy(a->from, e->cs, sizeof a->from);
                    x = strstr(a->from, "-Alert");
                    if (x) *x = 0;
                } else scopy(a->from, "unknown", sizeof a->from);
            }
            if (e->emergency[0] && strcmp(e->emergency, "Alert")) scopy(a->kind, e->emergency, sizeof a->kind);
            else scopy(a->kind, !strcmp(e->type, "b-a-o-tbl") ? "911 Alert" : !strcmp(e->type, "b-a-o-opn") ? "In Contact" :
                                !strcmp(e->type, "b-a-o-pan") ? "Ring The Bell" : !strncmp(e->type, "b-a-g", 5) ? "Geo-fence" : "Alert",
                       sizeof a->kind);
            if (i == nalerts - 1 && GetTickCount() - a->since < 1000) {
                char t[160];
                sprintf(t, "%s from %s", a->kind, a->from);
                chat_add("!! ALERT", "", t);
            }
        }
        map_invalidate();
        return;
    }
    if (!strncmp(e->type, "b-t-f", 5)) {
        if (!strncmp(e->type, "b-t-f-", 6)) return;          /* receipts */
        if (chat_seen(e->uid)) return;
        {
            int direct = !strcmp(e->chatRoom, cfg.callsign) || !strcmp(e->chatId, cfg.uid);
            chat_add(e->chatFrom[0] ? e->chatFrom : (e->cs[0] ? e->cs : "?"),
                     direct ? "DM" : e->chatRoom, e->chatText);
        }
        alert_sound(A_CHAT);
        return;
    }
    if (!strcmp(e->type, "b-f-t-r")) { pkgs_offer(e); return; }
    if (!strncmp(e->type, "b-f-t-", 6)) return;
    if (!strcmp(e->type, "t-x-d-d")) {
        int i = e->linkUid[0] ? contact_find(e->linkUid) : -1;
        if (i >= 0 && !con[i].own) contact_remove(i);
        if (e->linkUid[0]) shape_remove_uid(e->linkUid);
        if (navOn && navUid[0] && !strcmp(navUid, e->linkUid)) navUid[0] = 0;
        return;
    }
    if (!strcmp(e->type, "t-x-m-c")) { missions_on_change(e->mission); return; }
    if (e->type[0] == 't') return;
    if (e->video[0] && (!e->haspt || (e->lat == 0 && e->lon == 0))) {   /* a video alias with no place on the map */
        video_note(e->video, e->videoName[0] ? e->videoName : (e->cs[0] ? e->cs : e->uid), e->uid);
        return;
    }
    contact_put(e, via);
}

/* "Windows XP", "Windows 2000", ... for the takv detail */
static const char *os_name(void)
{
    static char n[32];
    OSVERSIONINFOA v;
    if (n[0]) return n;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    if (v.dwPlatformId != VER_PLATFORM_WIN32_NT) strcpy(n, v.dwMinorVersion >= 90 ? "Windows ME" : v.dwMinorVersion >= 10 ? "Windows 98" : "Windows 95");
    else if (v.dwMajorVersion == 5 && v.dwMinorVersion == 0) strcpy(n, "Windows 2000");
    else if (v.dwMajorVersion == 5) strcpy(n, "Windows XP");
    else if (v.dwMajorVersion < 5) strcpy(n, "Windows NT 4");
    else sprintf(n, "Windows NT %lu.%lu", (unsigned long)v.dwMajorVersion, (unsigned long)v.dwMinorVersion);
    return n;
}


/* ------------------------------------------------------------------ */
/* events out                                                           */
/* ------------------------------------------------------------------ */
static int build_sa(char *out, const char *endpoint)
{
    char t[32], s[32], cs[128], team[64], role[64], dev[96], track[96] = "";
    double lat, lon, hdg, spd;
    const char *how;
    int fresh = cfg.gps && gps_fresh();
    my_pos(&lat, &lon, &how);
    iso_now(t, 0);
    iso_now(s, cfg.interval * 3 + 30);
    xesc(cfg.callsign, cs, sizeof cs);
    xesc(cfg.team, team, sizeof team);
    xesc(cfg.role, role, sizeof role);
    xesc(cfg.device, dev, sizeof dev);
    if (fresh && gpsSpd >= 0) { gps_heading(&hdg, &spd); sprintf(track, "<track course=\"%.1f\" speed=\"%.2f\"/>", hdg, gpsSpd); }
    return sprintf(out,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"a-f-G-U-C\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"%s\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"%.1f\" ce=\"%s\" le=\"9999999.0\"/>"
        "<detail><takv device=\"%s\" platform=\"TAK XP\" os=\"%s\" version=\"" APP_VER "\"/>"
        "<contact callsign=\"%s\" endpoint=\"%s\"/>"
        "<uid Droid=\"%s\"/><__group name=\"%s\" role=\"%s\"/>%s</detail></event>",
        cfg.uid, t, t, s, how, lat, lon, fresh ? gpsAlt : 9999999.0, fresh ? "10.0" : "9999999.0",
        dev, os_name(), cs, endpoint, cs, team, role, track);
}

void send_cot(const char *xml, int n)
{
    mesh_send_sa(xml, n);
    stream_send(xml, n);
    cot_log("TX", xml, n);
}

static void send_sa(void)
{
    static char buf[4096];
    int n;
    char ep[40];
    if (cfg.mesh) {
        if (myIp[0]) sprintf(ep, "%s:%d:tcp", myIp, DM_PORT); else strcpy(ep, "*:-1:stcp");
        n = build_sa(buf, ep);
        mesh_send_sa(buf, n);
    }
    n = build_sa(buf, "*:-1:stcp");
    stream_send(buf, n);
    cot_log("TX", buf, n);
}

static int build_chat(char *out, const char *text, const CONTACT *to, char *evuid)
{
    char t[32], s[32], cs[128], msg[1600], mid[40], toCs[128];
    double lat, lon;
    const char *how;
    my_pos(&lat, &lon, &how);
    iso_now(t, 0);
    iso_now(s, 86400);
    make_guid(mid);
    xesc(cfg.callsign, cs, sizeof cs);
    xesc(text, msg, sizeof msg);
    if (!to) {
        sprintf(evuid, "GeoChat.%s." ALLCHAT ".%s", cfg.uid, mid);
        return sprintf(out,
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<event version=\"2.0\" uid=\"%s\" type=\"b-t-f\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-g-i-g-o\">"
            "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
            "<detail><__chat parent=\"RootContactGroup\" groupOwner=\"false\" messageId=\"%s\" "
            "chatroom=\"" ALLCHAT "\" id=\"" ALLCHAT "\" senderCallsign=\"%s\">"
            "<chatgrp uid0=\"%s\" uid1=\"" ALLCHAT "\" id=\"" ALLCHAT "\"/></__chat>"
            "<link uid=\"%s\" type=\"a-f-G-U-C\" relation=\"p-p\"/>"
            "<remarks source=\"BAO.F.ATAK.%s\" to=\"" ALLCHAT "\" time=\"%s\">%s</remarks>"
            "</detail></event>",
            evuid, t, t, s, lat, lon, mid, cs, cfg.uid, cfg.uid, cfg.uid, t, msg);
    }
    xesc(to->cs, toCs, sizeof toCs);
    sprintf(evuid, "GeoChat.%s.%s.%s", cfg.uid, to->uid, mid);
    return sprintf(out,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"b-t-f\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-g-i-g-o\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
        "<detail><__chat parent=\"RootContactGroup\" groupOwner=\"false\" messageId=\"%s\" "
        "chatroom=\"%s\" id=\"%s\" senderCallsign=\"%s\">"
        "<chatgrp uid0=\"%s\" uid1=\"%s\" id=\"%s\"/></__chat>"
        "<link uid=\"%s\" type=\"a-f-G-U-C\" relation=\"p-p\"/>"
        "<remarks source=\"BAO.F.ATAK.%s\" to=\"%s\" time=\"%s\">%s</remarks>"
        "<marti><dest callsign=\"%s\"/></marti>"
        "</detail></event>",
        evuid, t, t, s, lat, lon, mid, toCs, to->uid, cs, cfg.uid, to->uid, to->uid,
        cfg.uid, cfg.uid, to->uid, t, msg, toCs);
}

static int build_marker(char *out, const CONTACT *m)
{
    char t[32], s[32], cs[128], nm[128], rem[300], ic[400] = "";
    if (m->iconPath[0]) {
        char e[300];
        xesc(m->iconPath, e, sizeof e);
        sprintf(ic, "<usericon iconsetpath=\"%s\"/>", e);
    }
    iso_now(t, 0);
    iso_now(s, 86400);
    xesc(cfg.callsign, cs, sizeof cs);
    xesc(m->cs, nm, sizeof nm);
    xesc(m->remarks, rem, sizeof rem);
    return sprintf(out,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"%s\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-g-i-g-o\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
        "<detail><contact callsign=\"%s\"/><link uid=\"%s\" production_time=\"%s\" type=\"a-f-G-U-C\" "
        "parent_callsign=\"%s\" relation=\"p-p\"/><archive/><remarks>%s</remarks>%s</detail></event>",
        m->uid, m->type, t, t, s, m->lat, m->lon, nm, cfg.uid, t, cs, rem, ic);
}

static int build_delete(char *out, const char *uid, double lat, double lon)
{
    char t[32], s[32], g[40];
    iso_now(t, 0);
    iso_now(s, 60);
    make_guid(g);
    return sprintf(out,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"t-x-d-d\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-g-i-g-o\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
        "<detail><link uid=\"%s\" relation=\"none\" type=\"none\"/><__forcedelete/></detail></event>",
        g, t, t, s, lat, lon, uid);
}

static void send_alert(int cancel)
{
    static char buf[2048];
    char t[32], s[32], cs[128];
    double lat, lon;
    const char *how;
    int n;
    my_pos(&lat, &lon, &how);
    iso_now(t, 0);
    iso_now(s, 120);
    xesc(cfg.callsign, cs, sizeof cs);
    n = sprintf(buf,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s-9-1-1\" type=\"%s\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"%s\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
        "<detail><link uid=\"%s\" type=\"a-f-G-U-C\" relation=\"p-p\"/><contact callsign=\"%s-Alert\"/>"
        "<emergency %s>%s</emergency></detail></event>",
        cfg.uid, cancel ? "b-a-o-can" : emergencyType, t, t, s, how, lat, lon, cfg.uid, cs,
        cancel ? "cancel=\"true\"" : "", cs);
    if (!cancel) {
        /* add type attribute */
        char *p = strstr(buf, "<emergency >");
        if (p) {
            char tail[1024];
            strcpy(tail, p + 12);
            n = (int)(p - buf) + sprintf(p, "<emergency type=\"%s\">%s", emergencyKind, tail);
        }
    }
    send_cot(buf, n);
    {
        double la, lo;
        const char *hw;
        my_pos(&la, &lo, &hw);
        radio_send_alert(cfg.uid, cfg.callsign, cancel ? "b-a-o-can" : emergencyType, la, lo);
    }
}

/* ------------------------------------------------------------------ */
/* own markers (MARKERS.TXT)                                            */
/* ------------------------------------------------------------------ */
static void markers_save(void)
{
    char path[MAX_PATH + 32];
    FILE *f;
    int i;
    sprintf(path, "%sMARKERS.TXT", exeDir);
    f = fopen(path, "w");
    if (!f) return;
    for (i = 0; i < ncon; i++) if (con[i].own)
        fprintf(f, "%s|%s|%.7f|%.7f|%s|%s|%s\n", con[i].uid, con[i].type, con[i].lat, con[i].lon, con[i].cs, con[i].remarks, con[i].iconPath);
    fclose(f);
}

static void markers_load(void)
{
    char path[MAX_PATH + 32], line[600];
    FILE *f;
    sprintf(path, "%sMARKERS.TXT", exeDir);
    f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f) && ncon < MAXC) {
        char *fld[7], *p = line;
        int n = 0;
        CONTACT *c;
        fld[n++] = p;
        while (*p && n < 7) { if (*p == '|') { *p = 0; fld[n++] = p + 1; } p++; }
        if (n < 5) continue;
        p = fld[n - 1] + strlen(fld[n - 1]);
        while (p > fld[n - 1] && (p[-1] == '\n' || p[-1] == '\r')) *--p = 0;
        c = &con[ncon++];
        memset(c, 0, sizeof *c);
        scopy(c->uid, fld[0], sizeof c->uid);
        scopy(c->type, fld[1], sizeof c->type);
        c->lat = atof(fld[2]); c->lon = atof(fld[3]);
        scopy(c->cs, fld[4], sizeof c->cs);
        if (n > 5) scopy(c->remarks, fld[5], sizeof c->remarks);
        if (n > 6) scopy(c->iconPath, fld[6], sizeof c->iconPath);
        c->own = 1; c->via = 'O';
        c->seen = GetTickCount();
        c->stale = c->expire = c->seen + 0x7FFFFFFF;
        markerSeq++;
    }
    fclose(f);
}

static void markers_resend(void)
{
    static char buf[2048];
    int i;
    for (i = 0; i < ncon; i++) if (con[i].own) {
        con[i].seen = GetTickCount();
        send_cot(buf, build_marker(buf, &con[i]));
    }
    shapes_resend();
}

int build_marker_pub(char *out, const CONTACT *m) { return build_marker(out, m); }

static char markName[48], markRem[128], markIcon[160];

static void mark_icon_text(HWND dlg)
{
    const char *b = strrchr(markIcon, '/');
    SetDlgItemTextA(dlg, IDC_MARKICONTXT, markIcon[0] ? (b ? b + 1 : markIcon) : "(standard symbol)");
}

static BOOL CALLBACK MarkProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (m == WM_INITDIALOG) {
        SetDlgItemTextA(dlg, IDC_MARKNAME, markName);
        SendDlgItemMessageA(dlg, IDC_MARKNAME, EM_LIMITTEXT, 40, 0);
        SendDlgItemMessageA(dlg, IDC_MARKREM, EM_LIMITTEXT, 120, 0);
        SendDlgItemMessageA(dlg, IDC_MARKNAME, EM_SETSEL, 0, -1);
        mark_icon_text(dlg);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDC_MARKICON) {
        char pth[160];
        strcpy(pth, markIcon);
        if (icon_pick(dlg, pth, sizeof pth)) { strcpy(markIcon, pth); mark_icon_text(dlg); }
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDOK) {
        GetDlgItemTextA(dlg, IDC_MARKNAME, markName, sizeof markName);
        GetDlgItemTextA(dlg, IDC_MARKREM, markRem, sizeof markRem);
        if (!markName[0]) strcpy(markName, "Marker");
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}

void drop_marker(double lat, double lon, const char *type, const char *name)
{
    static char buf[2048];
    CONTACT *c;
    char g[40];
    const char *pre = !strcmp(type, "a-h-G") ? "H" : !strcmp(type, "a-h-G-E-V") ? "HV" : !strcmp(type, "a-u-G") ? "U" :
                      !strcmp(type, "a-n-G") ? "N" : !strcmp(type, "a-f-G") ? "F" : "WP";
    if (ncon >= MAXC) return;
    sprintf(markName, "%s-%d", pre, ++markerSeq);
    markRem[0] = 0;
    markIcon[0] = 0;
    if (name) scopy(markName, name, sizeof markName);
    else if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_MARK), hMain, (DLGPROC)MarkProc) != IDOK) { markerSeq--; return; }
    c = &con[ncon++];
    memset(c, 0, sizeof *c);
    make_guid(g);
    sprintf(c->uid, "%s-M-%.8s", cfg.uid, g);
    scopy(c->type, type, sizeof c->type);
    scopy(c->cs, markName, sizeof c->cs);
    scopy(c->remarks, markRem, sizeof c->remarks);
    scopy(c->iconPath, markIcon, sizeof c->iconPath);
    c->lat = lat; c->lon = lon;
    c->own = 1; c->via = 'O';
    c->seen = GetTickCount();
    c->stale = c->expire = c->seen + 0x7FFFFFFF;
    send_cot(buf, build_marker(buf, c));
    radio_send_marker(c);
    markers_save();
    diag("marker dropped: %s (%s)", c->cs, c->type);
    ui_refresh_soon();
}

void delete_own_marker(const char *uid)
{
    static char buf[1024];
    int i = contact_find(uid);
    if (i < 0 || !con[i].own) return;
    send_cot(buf, build_delete(buf, uid, con[i].lat, con[i].lon));
    radio_send_delete(uid);
    contact_remove(i);
    markers_save();
    ui_refresh_soon();
}

void start_measure(double lat, double lon)
{
    measA[0] = lat; measA[1] = lon;
    measureState = 2;
    SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0);
    map_invalidate();
}

/* ------------------------------------------------------------------ */
/* overlays                                                             */
/* ------------------------------------------------------------------ */
static void ov_add(void *ctx, const OVITEM *it)
{
    OVERLAY *n;
    (void)ctx;
    n = (OVERLAY *)realloc(ovs, (novs + 1) * sizeof(OVERLAY));
    if (!n) return;
    ovs = n;
    ovs[novs].it = *it;
    ovs[novs].it.pts = (double *)malloc(it->npts * 2 * sizeof(double));
    if (!ovs[novs].it.pts) return;
    memcpy(ovs[novs].it.pts, it->pts, it->npts * 2 * sizeof(double));
    novs++;
}

static void ov_cot(void *ctx, const char *xml)
{
    EVT e;
    (void)ctx;
    if (parse_xml_event(xml, &e) && e.haspt && e.type[0] != 't' && strncmp(e.type, "b-t-f", 5))
        contact_put(&e, 'I');
}

typedef struct { int n; } NESTCTX;
static const unsigned char *nestBuf;
static int nestLen, nestIcons;
static char nestMsg[200];

static int nested_iconsets(void *ctx, const char *name)
{
    size_t l = strlen(name);
    (void)ctx;
    if (l > 4 && !lstrcmpiA(name + l - 4, ".zip")) {
        int n;
        unsigned char *z = zip_get(nestBuf, nestLen, name, &n);
        if (z) {
            int xl;
            unsigned char *x = zip_get(z, n, "iconset.xml", &xl);
            if (x) { free(x); if (iconset_import(z, n, nestMsg)) nestIcons++; }
            free(z);
        }
    }
    return 0;
}

/* overlays, CoT files, data packages and iconsets; returns items shown (+iconsets) or -1 */
int import_any(const char *path, int remember, char *msg)
{
    int len, n = 0, xl, nph;
    unsigned char *d = read_file(path, &len), *x;
    msg[0] = 0;
    if (!d) { strcpy(msg, "could not read the file"); return -1; }
    if (photos_add_file(path)) { free(d); strcpy(msg, "1 photo (File > Photos)"); return 1; }
    if (zip_is(d, len) && (x = zip_get(d, len, "iconset.xml", &xl)) != NULL) {
        free(x);
        n = iconset_import(d, len, msg) ? 1 : -1;
        free(d);
        map_invalidate();
        return n;
    }
    n = ov_load_buffer(path, d, len, ov_add, ov_cot, NULL);
    nestIcons = 0;
    if (zip_is(d, len)) { nestBuf = d; nestLen = len; zip_names(d, len, nested_iconsets, NULL); }
    nph = photos_from_zip(d, len, path);
    free(d);
    if (nestIcons) sprintf(msg, "%d item(s) and %d iconset(s)", n, nestIcons);
    else sprintf(msg, "%d item(s)", n);
    if (nph) sprintf(msg + strlen(msg), ", %d photo(s) (File > Photos)", nph);
    if (n > 0 && remember && noverlayFiles < 10) {
        int i;
        for (i = 0; i < noverlayFiles; i++) if (!lstrcmpiA(overlayFiles[i], path)) break;
        if (i == noverlayFiles) scopy(overlayFiles[noverlayFiles++], path, MAX_PATH);
    }
    return n + nestIcons + nph;
}

static void overlays_clear(void)
{
    int i;
    for (i = 0; i < novs; i++) free(ovs[i].it.pts);
    free(ovs);
    ovs = NULL; novs = 0;
    for (i = ncon - 1; i >= 0; i--) if (con[i].via == 'I') contact_remove(i);
    noverlayFiles = 0;
}

/* ------------------------------------------------------------------ */
/* UI helpers                                                           */
/* ------------------------------------------------------------------ */
/* TAK users (they send SA with a contact endpoint or a team) go in Contacts; everything else is a map item */
int contact_is_user(const CONTACT *c)
{
    if (c->own || c->via == 'I') return 0;
    return c->endpoint[0] || (c->team[0] && !strncmp(c->type, "a-f-G", 5));
}

static void list_refresh(void);

void contact_select(const char *uid)
{
    int r, ci = contact_find(uid);
    LVITEMA it;
    scopy(selUid, uid, sizeof selUid);
    if (ci >= 0 && (contact_is_user(&con[ci]) ? 0 : 1) != cfg.listTab) {   /* show the tab it is on */
        cfg.listTab = !cfg.listTab;
        list_refresh();
        InvalidateRect(hTabU, NULL, FALSE); InvalidateRect(hTabI, NULL, FALSE);
    }
    listBusy = 1;
    for (r = 0; r < listRows; r++) {
        int on = !strcmp(con[sortIdx[r]].uid, uid);
        memset(&it, 0, sizeof it);
        it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        it.state = on ? (LVIS_SELECTED | LVIS_FOCUSED) : 0;
        SendMessageA(hList, LVM_SETITEMSTATE, r, (LPARAM)&it);
        if (on) SendMessageA(hList, LVM_ENSUREVISIBLE, r, FALSE);
    }
    listBusy = 0;
    map_invalidate();
}

static int cmp_cs(const void *a, const void *b)
{
    const CONTACT *x = &con[*(const int *)a], *y = &con[*(const int *)b];
    if (x->own != y->own) return x->own - y->own;
    return lstrcmpiA(x->cs, y->cs);
}

static void lv_set(int row, int col, const char *txt)
{
    LVITEMA it;
    memset(&it, 0, sizeof it);
    it.iSubItem = col;
    it.pszText = (char *)txt;
    SendMessageA(hList, LVM_SETITEMTEXTA, row, (LPARAM)&it);
}

/* ---- contact list columns: shown fields in order, with widths. Drag a heading to move a column,
   right-click the headings (or View > Contact list columns) to show or hide one. ---- */
enum { LC_CS, LC_TEAM, LC_RANGE, LC_BRG, LC_AGE, LC_SPEED, LC_COURSE, LC_GRID, LC_VIA, LC_TYPE, LC_COUNT };
static const char *const LC_NAME[LC_COUNT] = { "Callsign", "Team/Type", "Range", "Brg", "Age", "Speed", "Course", "Grid (MGRS)", "Via", "CoT type" };
static const char *const LC_KEY[LC_COUNT]  = { "cs", "team", "range", "brg", "age", "spd", "crs", "grid", "via", "type" };
static const int LC_W[LC_COUNT] = { 82, 62, 56, 32, 34, 52, 40, 120, 44, 80 };
static int colN, colField[LC_COUNT], colWidth[LC_COUNT], colsBuilt;

static void cols_parse(void)
{
    const char *p = cfg.listCols[0] ? cfg.listCols : "cs,team,range,brg,age";
    int seen[LC_COUNT], k, hasCs = 0;
    memset(seen, 0, sizeof seen);
    colN = 0;
    while (*p && colN < LC_COUNT) {
        char key[12];
        int l = 0, w = 0;
        while (*p == ',' || *p == ' ') p++;
        while (*p && *p != ',' && *p != ':' && l < 11) key[l++] = *p++;
        key[l] = 0;
        if (*p == ':') { p++; w = atoi(p); }
        while (*p && *p != ',') p++;
        for (k = 0; k < LC_COUNT; k++)
            if (!strcmp(key, LC_KEY[k]) && !seen[k]) {
                seen[k] = 1; colField[colN] = k; colWidth[colN] = (w >= 16 && w <= 400) ? w : LC_W[k]; colN++;
                if (k == LC_CS) hasCs = 1;
                break;
            }
    }
    if (!hasCs) {                                   /* the callsign column always stays */
        for (k = colN; k > 0; k--) { colField[k] = colField[k - 1]; colWidth[k] = colWidth[k - 1]; }
        colField[0] = LC_CS; colWidth[0] = LC_W[LC_CS]; colN++;
    }
}

/* store the columns as shown now: display order (after dragging) and widths */
static void cols_capture(void)
{
    int order[LC_COUNT], i, n = 0;
    if (!hList || !colsBuilt) return;
    for (i = 0; i < colN; i++) order[i] = i;
    SendMessageA(hList, LVM_GETCOLUMNORDERARRAY, colN, (LPARAM)order);
    cfg.listCols[0] = 0;
    for (i = 0; i < colN; i++) {
        int sub = order[i], w;
        if (sub < 0 || sub >= colN) continue;
        w = (int)SendMessageA(hList, LVM_GETCOLUMNWIDTH, sub, 0);
        n += sprintf(cfg.listCols + n, "%s%s:%d", n ? "," : "", LC_KEY[colField[sub]], w > 0 ? w : colWidth[sub]);
    }
}

static void list_refresh(void);
static void cols_build(void)
{
    LVCOLUMNA col;
    int i;
    cols_parse();
    SendMessageA(hList, WM_SETREDRAW, FALSE, 0);
    SendMessageA(hList, LVM_DELETEALLITEMS, 0, 0);
    while (SendMessageA(hList, LVM_DELETECOLUMN, 0, 0)) ;
    for (i = 0; i < colN; i++) {
        int f = colField[i];
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        col.fmt = (f == LC_RANGE || f == LC_BRG || f == LC_AGE || f == LC_SPEED || f == LC_COURSE) && i ? LVCFMT_RIGHT : LVCFMT_LEFT;
        col.cx = colWidth[i];
        col.pszText = (char *)LC_NAME[f];
        col.iSubItem = i;
        SendMessageA(hList, LVM_INSERTCOLUMNA, i, (LPARAM)&col);
    }
    colsBuilt = 1;
    listRows = 0;
    SendMessageA(hList, WM_SETREDRAW, TRUE, 0);
    list_refresh();
}

/* the show/hide menu: on the headings' right-click and in View */
static void cols_menu(int x, int y)
{
    HMENU m = CreatePopupMenu();
    int k, i, on, cmd;
    cols_capture();
    for (k = 0; k < LC_COUNT; k++) {
        for (on = 0, i = 0; i < colN; i++) if (colField[i] == k) on = 1;
        AppendMenuA(m, MF_STRING | (on ? MF_CHECKED : 0) | (k == LC_CS ? MF_GRAYED : 0), 1 + k, LC_NAME[k]);
    }
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, 100, "Reset columns");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING | MF_GRAYED, 0, "Drag a heading to move a column");
    cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, hMain, NULL);
    DestroyMenu(m);
    if (cmd == 100) cfg.listCols[0] = 0;
    else if (cmd >= 1 && cmd <= LC_COUNT && cmd - 1 != LC_CS) {
        int f = cmd - 1, n = (int)strlen(cfg.listCols);
        char out[sizeof cfg.listCols], key[16];
        const char *p = cfg.listCols;
        for (on = 0, i = 0; i < colN; i++) if (colField[i] == f) on = 1;
        if (!on) {                                  /* show: add it at the end */
            if (n + 16 < (int)sizeof cfg.listCols) sprintf(cfg.listCols + n, ",%s:%d", LC_KEY[f], LC_W[f]);
        } else {                                    /* hide: drop it from the list */
            out[0] = 0;
            sprintf(key, "%s:", LC_KEY[f]);
            while (*p) {
                const char *e = strchr(p, ',');
                int l = e ? (int)(e - p) : (int)strlen(p);
                if (strncmp(p, key, strlen(key))) {
                    if (out[0]) strcat(out, ",");
                    strncat(out, p, l);
                }
                p += l + (e ? 1 : 0);
            }
            strcpy(cfg.listCols, out);
        }
    } else return;
    cols_build();
    cfg_save();
}

static void list_refresh(void)
{
    int r, cur, k;
    double lat, lon, km, brg;
    const char *how;
    char d[24], b[16], age[16];
    DWORD now = GetTickCount();
    LVITEMA it;
    int rows = 0, cnt[2] = { 0, 0 };
    my_pos(&lat, &lon, &how);
    for (r = 0; r < ncon; r++) {
        int tab = contact_is_user(&con[r]) ? 0 : 1;
        cnt[tab]++;
        if (tab == cfg.listTab) sortIdx[rows++] = r;
    }
    qsort(sortIdx, rows, sizeof(int), cmp_cs);
    if (cnt[0] != tabCount[0] || cnt[1] != tabCount[1]) {
        tabCount[0] = cnt[0]; tabCount[1] = cnt[1];
        InvalidateRect(hTabU, NULL, FALSE); InvalidateRect(hTabI, NULL, FALSE);
    }
    listBusy = 1;
    SendMessageA(hList, WM_SETREDRAW, FALSE, 0);
    cur = (int)SendMessageA(hList, LVM_GETITEMCOUNT, 0, 0);
    for (r = 0; r < rows; r++) {
        CONTACT *c = &con[sortIdx[r]];
        long s = (long)(now - c->seen) / 1000;
        const char *t;
        dist_brg(lat, lon, c->lat, c->lon, &km, &brg);
        fmt_dist(km, cfg.miles, d);
        sprintf(b, "%03.0f", brg);
        if (c->own) strcpy(age, "mine");
        else if (c->via == 'I') strcpy(age, "file");
        else if (s < 60) sprintf(age, "%lds", s);
        else if (s < 3600) sprintf(age, "%ldm", s / 60);
        else sprintf(age, "%ldh", s / 3600);
        t = c->team[0] ? c->team : (c->type[0] == 'a' && c->type[1] == '-' ?
            (c->type[2] == 'h' ? "HOSTILE" : c->type[2] == 'n' ? "neutral" : c->type[2] == 'u' ? "unknown" : "friend") :
            !strncmp(c->type, "b-m-p", 5) ? "waypoint" : c->type);
        for (k = 0; k < colN; k++) {
            const char *v;
            char tmp[48];
            switch (colField[k]) {
            case LC_CS: v = c->cs; break;
            case LC_TEAM: v = t; break;
            case LC_RANGE: v = d; break;
            case LC_BRG: v = b; break;
            case LC_AGE: v = age; break;
            case LC_SPEED:
                if (c->hastrack) sprintf(tmp, "%.0f %s", cfg.miles ? c->speed * 2.23694 : c->speed * 3.6, cfg.miles ? "mph" : "km/h");
                else strcpy(tmp, "-");
                v = tmp; break;
            case LC_COURSE: if (c->hastrack) sprintf(tmp, "%03.0f", c->course); else strcpy(tmp, "-"); v = tmp; break;
            case LC_GRID: to_mgrs(c->lat, c->lon, tmp); v = tmp; break;
            case LC_VIA:
                v = c->via == 'M' ? "mesh" : c->via == 'S' ? "server" : c->via == 'R' ? "radio" : c->via == 'T' ? "Meshtastic" : c->via == 'I' ? "file" : "mine";
                break;
            default: v = c->type; break;
            }
            if (k == 0 && r >= cur) {
                memset(&it, 0, sizeof it);
                it.mask = LVIF_TEXT;
                it.iItem = r;
                it.pszText = (char *)v;
                SendMessageA(hList, LVM_INSERTITEMA, 0, (LPARAM)&it);
            } else lv_set(r, k, v);
        }
        memset(&it, 0, sizeof it);
        it.stateMask = LVIS_SELECTED;
        it.state = !strcmp(c->uid, selUid) ? LVIS_SELECTED : 0;
        SendMessageA(hList, LVM_SETITEMSTATE, r, (LPARAM)&it);
    }
    while (cur > rows) SendMessageA(hList, LVM_DELETEITEM, --cur, 0);
    listRows = rows;
    SendMessageA(hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hList, NULL, FALSE);
    listBusy = 0;
}

static void chatto_refresh(void)
{
    char sel[96];
    int i, k, cur = (int)SendMessageA(hChatTo, CB_GETCURSEL, 0, 0), want = 0;
    if (SendMessageA(hChatTo, CB_GETDROPPEDSTATE, 0, 0)) return;
    strcpy(sel, cur >= 0 && cur < chatToN ? chatToUids[cur] : "");
    SendMessageA(hChatTo, CB_RESETCONTENT, 0, 0);
    SendMessageA(hChatTo, CB_ADDSTRING, 0, (LPARAM)"All Chat Rooms");
    strcpy(chatToUids[0], "");
    chatToN = 1;
    for (k = 0; k < ncon; k++) {
        CONTACT *c = &con[k];
        if (!contact_is_user(c)) continue;
        SendMessageA(hChatTo, CB_ADDSTRING, 0, (LPARAM)c->cs);
        scopy(chatToUids[chatToN], c->uid, sizeof chatToUids[0]);
        if (!strcmp(c->uid, sel)) want = chatToN;
        chatToN++;
    }
    i = want;
    SendMessageA(hChatTo, CB_SETCURSEL, i, 0);
}

/* warn when the client certificate is close to expiring (once a day while running) */
static void cert_expiry_check(void)
{
    static long warnedDay = -1;
    long days;
    char t[240];
    if (!cfg.tcp || !cfg.tls || !cfg.certFile[0] || !conn_cert_days_left(cfg.certFile, &days)) return;
    if (days > 30 || warnedDay == (long)(GetTickCount() / 86400000UL)) return;
    warnedDay = (long)(GetTickCount() / 86400000UL);
    if (days < 0) sprintf(t, "Your client certificate EXPIRED %ld day%s ago. Get a new one: File > Get certificate from server.", -days, days == -1 ? "" : "s");
    else if (days == 0) strcpy(t, "Your client certificate expires TODAY. Get a new one: File > Get certificate from server.");
    else sprintf(t, "Your client certificate expires in %ld day%s.", days, days == 1 ? "" : "s");
    chat_add(APP_NAME, "", t);
    diag("client certificate: %ld days left", days);
}

static char noteText[120];              /* status_note() */
static DWORD noteUntil;

static void status_update(void)
{
    char s[200];
    if (!cfg.mesh) strcpy(s, "Mesh: off");
    else sprintf(s, "Mesh: %s%s", meshOk ? "on" : "ERROR", cfg.gateway ? " +GW" : "");
    radio_status(s + strlen(s));
    mesht_status(s + strlen(s));
    status_set(0, s);
    if (!cfg.tcp) strcpy(s, "Server: off");
    else if (streamState == 2) {
        char chs[24];
        channels_status(chs);
        sprintf(s, "Server: %s %.50s:%d%s%s", cfg.tls ? "TLS" : "TCP", cfg.host, cfg.port, chs[0] ? "   " : "", chs);
    }
    else if (streamState == 1) sprintf(s, "Server: connecting %.40s:%d", cfg.host, cfg.port);
    else sprintf(s, "Server: down %.90s", streamErr);
    status_set(1, s);
    if (!cfg.gps) strcpy(s, "GPS: manual");
    else if (hCom == INVALID_HANDLE_VALUE) sprintf(s, "GPS: %s not open", cfg.com);
    else if (gps_fresh()) sprintf(s, "GPS: fix %d sats", gpsSats);
    else sprintf(s, "GPS: %s no fix", cfg.com);
    status_set(2, s);
    if (noteUntil && (long)(GetTickCount() - noteUntil) < 0) scopy(s, noteText, sizeof s);
    else tiles_status(s);
    status_set(3, s);
}

void ui_status_refresh(void) { status_update(); }
void update_buttons_soon(void) { PostMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0); }

/* a short message in the status bar's last part for 10 seconds ("" clears it) */
void status_note(const char *s)
{
    scopy(noteText, s, sizeof noteText);
    noteUntil = s[0] ? GetTickCount() + 10000 : 0;
    status_update();
}

void ui_refresh_soon(void)
{
    list_refresh();
    map_invalidate();
}

/* ------------------------------------------------------------------ */
/* dialogs                                                              */
/* ------------------------------------------------------------------ */
static void combo_fill(HWND dlg, int id, const char **items, const char *sel)
{
    int i;
    HWND c = GetDlgItem(dlg, id);
    for (i = 0; items[i]; i++) SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)items[i]);
    if (SendMessageA(c, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)sel) == CB_ERR) SendMessageA(c, CB_SETCURSEL, 0, 0);
}

static void dlg_setd(HWND dlg, int id, double v) { char b[40]; sprintf(b, "%.6f", v); SetDlgItemTextA(dlg, id, b); }

static int dlg_getd(HWND dlg, int id, double *v, double lo, double hi)
{
    char b[40], *end;
    GetDlgItemTextA(dlg, id, b, sizeof b);
    *v = pdouble(b, &end);
    return b[0] && end != b && *v >= lo && *v <= hi;
}

int browse(HWND owner, const char *filter, char *file, int n)
{
    OPENFILENAMEA of;
    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = owner;
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = n;
    of.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    return GetOpenFileNameA(&of);
}

static BOOL CALLBACK TlsProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static const char *PEMF = "PEM files (*.pem;*.crt;*.key)\0*.pem;*.crt;*.key;*.cer\0All files\0*.*\0";
    char f[MAX_PATH];
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SetDlgItemTextA(dlg, IDC_CAFILE, cfg.caFile);
        SetDlgItemTextA(dlg, IDC_CERTFILE, cfg.certFile);
        SetDlgItemTextA(dlg, IDC_KEYFILE, cfg.keyFile);
        CheckDlgButton(dlg, IDC_VERIFYNAME, cfg.verifyName ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_INSECURE, cfg.insecure ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemInt(dlg, IDC_APIPORT, cfg.apiPort, FALSE);
        CheckDlgButton(dlg, IDC_APIHTTPS, cfg.apiTls ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_CABROWSE: case IDC_CERTBROWSE: case IDC_KEYBROWSE: {
            int id = LOWORD(wp) - 1;
            GetDlgItemTextA(dlg, id, f, sizeof f);
            if (browse(dlg, PEMF, f, sizeof f)) SetDlgItemTextA(dlg, id, f);
            return TRUE; }
        case IDOK:
            GetDlgItemTextA(dlg, IDC_CAFILE, cfg.caFile, sizeof cfg.caFile);
            GetDlgItemTextA(dlg, IDC_CERTFILE, cfg.certFile, sizeof cfg.certFile);
            GetDlgItemTextA(dlg, IDC_KEYFILE, cfg.keyFile, sizeof cfg.keyFile);
            cfg.verifyName = IsDlgButtonChecked(dlg, IDC_VERIFYNAME) == BST_CHECKED;
            cfg.insecure = IsDlgButtonChecked(dlg, IDC_INSECURE) == BST_CHECKED;
            {
                BOOL ok;
                int v = GetDlgItemInt(dlg, IDC_APIPORT, &ok, FALSE);
                if (ok && v > 0 && v < 65536) cfg.apiPort = v;
            }
            cfg.apiTls = IsDlgButtonChecked(dlg, IDC_APIHTTPS) == BST_CHECKED;
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
        }
    }
    return FALSE;
}

static BOOL CALLBACK SettingsProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static const char *UNITS[] = { "Miles / feet", "Kilometers / meters", NULL };
    static const char *COMS[] = { "COM1", "COM2", "COM3", "COM4", NULL };
    static const char *BAUDS[] = { "4800", "9600", "19200", "38400", NULL };
    char b[64];
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SetDlgItemTextA(dlg, IDC_CALLSIGN, cfg.callsign);
        SetDlgItemTextA(dlg, IDC_DEVICE, cfg.device);
        SendDlgItemMessageA(dlg, IDC_CALLSIGN, EM_LIMITTEXT, 30, 0);
        combo_fill(dlg, IDC_TEAM, TEAMS, cfg.team);
        combo_fill(dlg, IDC_ROLE, ROLES, cfg.role);
        SetDlgItemInt(dlg, IDC_INTERVAL, cfg.interval, FALSE);
        combo_fill(dlg, IDC_UNITS, UNITS, cfg.miles ? UNITS[0] : UNITS[1]);
        CheckDlgButton(dlg, IDC_MESH, cfg.mesh ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_TCP, cfg.tcp ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_USETLS, cfg.tls ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextA(dlg, IDC_HOST, cfg.host);
        SetDlgItemInt(dlg, IDC_PORT, cfg.port, FALSE);
        CheckRadioButton(dlg, IDC_POSMAN, IDC_POSGPS, cfg.gps ? IDC_POSGPS : IDC_POSMAN);
        dlg_setd(dlg, IDC_LAT, cfg.lat);
        dlg_setd(dlg, IDC_LON, cfg.lon);
        combo_fill(dlg, IDC_COM, COMS, cfg.com);
        sprintf(b, "%d", cfg.baud);
        combo_fill(dlg, IDC_BAUD, BAUDS, b);
        CheckDlgButton(dlg, IDC_SOUNDS, cfg.sounds ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_DARKTHEME, cfg.theme ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_LOGCOT, cfg.logCot ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemInt(dlg, IDC_REMOVEMIN, cfg.removeMin, FALSE);
        CheckDlgButton(dlg, IDC_GPSCLOCK, cfg.gpsClock ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_GATEWAY, cfg.gateway ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_GATEWAYALL, cfg.gatewayAll ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_GEOFENCE, cfg.geofence ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_USETLS && HIWORD(wp) == BN_CLICKED) {
            BOOL ok;
            int p = GetDlgItemInt(dlg, IDC_PORT, &ok, FALSE);
            int on = IsDlgButtonChecked(dlg, IDC_USETLS) == BST_CHECKED;
            if (on && (!ok || p == 8088 || p == 8087)) SetDlgItemInt(dlg, IDC_PORT, 8089, FALSE);
            if (!on && ok && p == 8089) SetDlgItemInt(dlg, IDC_PORT, 8088, FALSE);
            return TRUE;
        }
        if (LOWORD(wp) == IDC_ALERTSET) { alerts_dialog(dlg); return TRUE; }
        if (LOWORD(wp) == IDC_CERTS) {
            DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_TLS), dlg, (DLGPROC)TlsProc);
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) {
            CONFIG n = cfg;
            BOOL ok;
            int v;
            GetDlgItemTextA(dlg, IDC_CALLSIGN, n.callsign, sizeof n.callsign);
            GetDlgItemTextA(dlg, IDC_DEVICE, n.device, sizeof n.device);
            if (!n.device[0]) default_device(n.device, sizeof n.device);
            if (!n.callsign[0]) { MessageBoxA(dlg, "Enter a callsign.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
            GetDlgItemTextA(dlg, IDC_TEAM, n.team, sizeof n.team);
            GetDlgItemTextA(dlg, IDC_ROLE, n.role, sizeof n.role);
            v = GetDlgItemInt(dlg, IDC_INTERVAL, &ok, FALSE);
            if (!ok || v < 2 || v > 3600) { MessageBoxA(dlg, "SA interval must be 2 to 3600 seconds.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
            n.interval = v;
            n.miles = SendDlgItemMessageA(dlg, IDC_UNITS, CB_GETCURSEL, 0, 0) == 0;
            n.mesh = IsDlgButtonChecked(dlg, IDC_MESH) == BST_CHECKED;
            n.tcp = IsDlgButtonChecked(dlg, IDC_TCP) == BST_CHECKED;
            n.tls = IsDlgButtonChecked(dlg, IDC_USETLS) == BST_CHECKED;
            GetDlgItemTextA(dlg, IDC_HOST, n.host, sizeof n.host);
            v = GetDlgItemInt(dlg, IDC_PORT, &ok, FALSE);
            if (n.tcp && (!n.host[0] || !ok || v < 1 || v > 65535)) {
                MessageBoxA(dlg, "Enter the server host and a port (1-65535).", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            if (ok && v >= 1 && v <= 65535) n.port = v;
            n.gps = IsDlgButtonChecked(dlg, IDC_POSGPS) == BST_CHECKED;
            if (!dlg_getd(dlg, IDC_LAT, &n.lat, -90, 90) || !dlg_getd(dlg, IDC_LON, &n.lon, -180, 180)) {
                MessageBoxA(dlg, "Latitude must be -90 to 90 and longitude -180 to 180 (decimal degrees, west is negative).",
                            APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            GetDlgItemTextA(dlg, IDC_COM, n.com, sizeof n.com);
            GetDlgItemTextA(dlg, IDC_BAUD, b, sizeof b);
            n.baud = atoi(b);
            n.sounds = IsDlgButtonChecked(dlg, IDC_SOUNDS) == BST_CHECKED;
            n.theme = IsDlgButtonChecked(dlg, IDC_DARKTHEME) == BST_CHECKED;
            n.logCot = IsDlgButtonChecked(dlg, IDC_LOGCOT) == BST_CHECKED;
            v = GetDlgItemInt(dlg, IDC_REMOVEMIN, &ok, FALSE);
            n.removeMin = (ok && v >= 0 && v <= 1440) ? v : 10;
            n.gpsClock = IsDlgButtonChecked(dlg, IDC_GPSCLOCK) == BST_CHECKED;
            n.gateway = IsDlgButtonChecked(dlg, IDC_GATEWAY) == BST_CHECKED;
            n.gatewayAll = IsDlgButtonChecked(dlg, IDC_GATEWAYALL) == BST_CHECKED;
            n.geofence = IsDlgButtonChecked(dlg, IDC_GEOFENCE) == BST_CHECKED;
            /* certificate fields may have been changed in the sub-dialog */
            memcpy(n.caFile, cfg.caFile, sizeof n.caFile);
            memcpy(n.certFile, cfg.certFile, sizeof n.certFile);
            memcpy(n.keyFile, cfg.keyFile, sizeof n.keyFile);
            n.verifyName = cfg.verifyName;
            n.insecure = cfg.insecure;
            /* alert settings may have been changed in their sub-dialog */
            memcpy(n.snd, cfg.snd, sizeof n.snd);
            memcpy(n.wav, cfg.wav, sizeof n.wav);
            n.alertRepeat = cfg.alertRepeat;
            n.fenceAll = cfg.fenceAll;
            cfg = n;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}

static BOOL CALLBACK MapSetProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static const char *LAY[] = { "USGS Topo", "USGS Imagery", "None (lat/lon grid)", "USGS Shaded Relief", NULL };
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        combo_fill(dlg, IDC_LAYER, LAY, LAY[cfg.layer < 0 || cfg.layer > 3 ? 0 : cfg.layer]);
        CheckDlgButton(dlg, IDC_HYDRO, cfg.hydro ? BST_CHECKED : BST_UNCHECKED);
        CheckRadioButton(dlg, IDC_SRC_DIRECT, IDC_SRC_OFFLINE, IDC_SRC_DIRECT + (cfg.tileMode < 0 || cfg.tileMode > 2 ? 0 : cfg.tileMode));
        SetDlgItemTextA(dlg, IDC_PROXYURL, cfg.proxyUrl);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            char u[256];
            int mode = IsDlgButtonChecked(dlg, IDC_SRC_PROXY) == BST_CHECKED ? 1 :
                       IsDlgButtonChecked(dlg, IDC_SRC_OFFLINE) == BST_CHECKED ? 2 : 0;
            GetDlgItemTextA(dlg, IDC_PROXYURL, u, sizeof u);
            if (mode == 1 && strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) {
                MessageBoxA(dlg, "The proxy URL must start with http:// (or https://) and use {z} {x} {y}.", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            cfg.layer = (int)SendDlgItemMessageA(dlg, IDC_LAYER, CB_GETCURSEL, 0, 0);
            cfg.hydro = IsDlgButtonChecked(dlg, IDC_HYDRO) == BST_CHECKED;
            cfg.tileMode = mode;
            scopy(cfg.proxyUrl, u, sizeof cfg.proxyUrl);
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

static double bulkN, bulkS, bulkW, bulkE;
static int bulkRoute;                   /* 1: the dialog downloads tiles along the active route */
static const double BWKM[] = { 0.5, 1.0, 2.0, 5.0 };
static const char *const BWTXT[] = { "0.3 mi / 0.5 km", "0.6 mi / 1 km", "1.2 mi / 2 km", "3 mi / 5 km" };
typedef struct { int *v; long n; } TLIST;
static void tl_add(int z, int x, int y, void *ctx)
{
    TLIST *t = (TLIST *)ctx;
    t->v[t->n * 3] = z; t->v[t->n * 3 + 1] = x; t->v[t->n * 3 + 2] = y;
    t->n++;
}
static double bulk_width(HWND dlg)
{
    int i = (int)SendDlgItemMessageA(dlg, IDC_BULKWIDTH, CB_GETCURSEL, 0, 0);
    return BWKM[i >= 0 && i < 4 ? i : 1];
}

static void bulk_estimate(HWND dlg)
{
    char t[200];
    int z0 = (int)SendDlgItemMessageA(dlg, IDC_BULKZ0, CB_GETCURSEL, 0, 0) + 3;
    int z1 = (int)SendDlgItemMessageA(dlg, IDC_BULKZ1, CB_GETCURSEL, 0, 0) + 3;
    long n;
    if (z1 < z0) { int x = z0; z0 = z1; z1 = x; }
    if (bulkRoute) {
        n = routeOn ? route_tiles(rtAct.pts, rtAct.npts, bulk_width(dlg), z0, z1, 30000, NULL, NULL) : 0;
        if (n < 0) n = 30001;
    } else n = bulk_count(bulkN, bulkS, bulkW, bulkE, z0, z1);
    sprintf(t, "About %ld tiles, roughly %ld MB on disk.%s", n, n * 32 / 1024 + 1,
            n > 30000 ? (bulkRoute ? "  Too many - lower the top level or the width." : "  Too many - zoom in or lower the top level.") : "");
    SetDlgItemTextA(dlg, IDC_BULKEST, t);
}

static void bulk_progress(HWND dlg)
{
    char t[160];
    if (bulk_running()) sprintf(t, "Downloading: %ld of %ld (%ld failed)", bulk_done(), bulk_total(), bulk_failed());
    else if (bulk_total()) sprintf(t, "Finished %ld of %ld (%ld failed).", bulk_done(), bulk_total(), bulk_failed());
    else t[0] = 0;
    SetDlgItemTextA(dlg, IDC_BULKPROG, t);
    EnableWindow(GetDlgItem(dlg, IDC_BULKSTART), !bulk_running());
    EnableWindow(GetDlgItem(dlg, IDC_BULKSTOP), bulk_running());
}

static BOOL CALLBACK BulkProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    int z;
    char t[200];
    RECT rc;
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        double la, lo;
        GetClientRect(hMap, &rc);
        merc_latlon(mapCx - rc.right / 2.0, mapCy - rc.bottom / 2.0, mapZoom, &bulkN, &bulkW);
        merc_latlon(mapCx + rc.right / 2.0, mapCy + rc.bottom / 2.0, mapZoom, &bulkS, &bulkE);
        if (cfg.trackUp) {        /* rotated view: take a square around the center */
            double half = (rc.right > rc.bottom ? rc.right : rc.bottom) / 2.0;
            merc_latlon(mapCx - half, mapCy - half, mapZoom, &bulkN, &bulkW);
            merc_latlon(mapCx + half, mapCy + half, mapZoom, &bulkS, &bulkE);
        }
        sprintf(t, "N %.4f  S %.4f  W %.4f  E %.4f", bulkN, bulkS, bulkW, bulkE);
        SetDlgItemTextA(dlg, IDC_BULKAREA, t);
        for (z = 0; z < 4; z++) SendDlgItemMessageA(dlg, IDC_BULKWIDTH, CB_ADDSTRING, 0, (LPARAM)BWTXT[z]);
        SendDlgItemMessageA(dlg, IDC_BULKWIDTH, CB_SETCURSEL, 1, 0);
        ShowWindow(GetDlgItem(dlg, IDC_BULKWIDTH), bulkRoute ? SW_SHOW : SW_HIDE);
        ShowWindow(GetDlgItem(dlg, IDC_BULKWLBL), bulkRoute ? SW_SHOW : SW_HIDE);
        if (bulkRoute) {
            char km[24];
            fmt_dist(rtAct.totalM / 1000.0, cfg.miles, km);
            SetWindowTextA(dlg, "Download Maps Along the Route");
            SetDlgItemTextA(dlg, IDC_BULKHEAD, "Area: a strip along the route you are following.");
            sprintf(t, "%.40s - %s", rtAct.name[0] ? rtAct.name : rtAct.destName, km);
            SetDlgItemTextA(dlg, IDC_BULKAREA, t);
        }
        sprintf(t, "%s%s", cfg.layer == 1 ? "USGS Imagery" : cfg.layer == 3 ? "USGS Shaded Relief" : "USGS Topo",
                cfg.hydro ? " + hydrography" : "");
        SetDlgItemTextA(dlg, IDC_BULKLAYER, t);
        for (z = 3; z <= 16; z++) {  /* USGS tiles stop at 16 */
            sprintf(t, "%d", z);
            SendDlgItemMessageA(dlg, IDC_BULKZ0, CB_ADDSTRING, 0, (LPARAM)t);
            SendDlgItemMessageA(dlg, IDC_BULKZ1, CB_ADDSTRING, 0, (LPARAM)t);
        }
        SendDlgItemMessageA(dlg, IDC_BULKZ0, CB_SETCURSEL, (mapZoom < 3 ? 3 : mapZoom > 16 ? 16 : mapZoom) - 3, 0);
        SendDlgItemMessageA(dlg, IDC_BULKZ1, CB_SETCURSEL, (mapZoom + 3 > 16 ? 16 : mapZoom + 3) - 3, 0);
        bulk_estimate(dlg);
        bulk_progress(dlg);
        SetTimer(dlg, 1, 1000, NULL);
        (void)la; (void)lo;
        return TRUE; }
    case WM_TIMER: bulk_progress(dlg); return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BULKZ0: case IDC_BULKZ1: case IDC_BULKWIDTH:
            if (HIWORD(wp) == CBN_SELCHANGE) bulk_estimate(dlg);
            return TRUE;
        case IDC_BULKSTART: {
            int z0 = (int)SendDlgItemMessageA(dlg, IDC_BULKZ0, CB_GETCURSEL, 0, 0) + 3;
            int z1 = (int)SendDlgItemMessageA(dlg, IDC_BULKZ1, CB_GETCURSEL, 0, 0) + 3;
            long n;
            if (z1 < z0) { int x = z0; z0 = z1; z1 = x; }
            if (cfg.layer == 2) { MessageBoxA(dlg, "Pick a USGS map under File > Map source first.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
            if (cfg.tileMode == 2) { MessageBoxA(dlg, "Map source is set to Offline. Pick USGS direct or a proxy first.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
            if (bulkRoute) {
                TLIST tl;
                if (!routeOn) { MessageBoxA(dlg, "There is no route any more.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
                n = route_tiles(rtAct.pts, rtAct.npts, bulk_width(dlg), z0, z1, 30000, NULL, NULL);
                if (n < 0) { MessageBoxA(dlg, "That is more than 30,000 tiles. Lower the top level or the width.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
                tl.n = 0;
                tl.v = (int *)malloc((size_t)(n + 1) * 3 * sizeof(int));
                if (!tl.v) return TRUE;
                route_tiles(rtAct.pts, rtAct.npts, bulk_width(dlg), z0, z1, 30000, tl_add, &tl);
                bulk_start_list(cfg.layer, tl.v, tl.n);
            } else {
                n = bulk_count(bulkN, bulkS, bulkW, bulkE, z0, z1);
                if (n > 30000) { MessageBoxA(dlg, "That is more than 30,000 tiles. Zoom the map in or lower the top level.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
                bulk_start(cfg.layer, bulkN, bulkS, bulkW, bulkE, z0, z1);
            }
            bulk_progress(dlg);
            return TRUE; }
        case IDC_BULKSTOP: bulk_cancel(); bulk_progress(dlg); return TRUE;
        case IDCANCEL: KillTimer(dlg, 1); EndDialog(dlg, IDCANCEL); return TRUE;
        }
    }
    return FALSE;
}

static BOOL CALLBACK MapImgProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SetDlgItemTextA(dlg, IDC_MAPPATH, cfg.mapimg);
        if (cfg.mapN != cfg.mapS) {
            dlg_setd(dlg, IDC_MAPN, cfg.mapN); dlg_setd(dlg, IDC_MAPS, cfg.mapS);
            dlg_setd(dlg, IDC_MAPW, cfg.mapW); dlg_setd(dlg, IDC_MAPE, cfg.mapE);
        }
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BROWSE: {
            char file[MAX_PATH];
            GetDlgItemTextA(dlg, IDC_MAPPATH, file, sizeof file);
            if (browse(dlg, "Bitmaps (*.bmp)\0*.bmp\0All files\0*.*\0", file, sizeof file)) SetDlgItemTextA(dlg, IDC_MAPPATH, file);
            return TRUE; }
        case IDC_MAPCLEAR: cfg.mapimg[0] = 0; EndDialog(dlg, IDOK); return TRUE;
        case IDOK: {
            char file[MAX_PATH];
            double n, s, w, e;
            GetDlgItemTextA(dlg, IDC_MAPPATH, file, sizeof file);
            if (!file[0]) { cfg.mapimg[0] = 0; EndDialog(dlg, IDOK); return TRUE; }
            if (!dlg_getd(dlg, IDC_MAPN, &n, -90, 90) || !dlg_getd(dlg, IDC_MAPS, &s, -90, 90) ||
                !dlg_getd(dlg, IDC_MAPW, &w, -180, 180) || !dlg_getd(dlg, IDC_MAPE, &e, -180, 180) || n <= s || e <= w) {
                MessageBoxA(dlg, "Enter the four edges in decimal degrees.\nNorth must be greater than South, East greater than West.",
                            APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            scopy(cfg.mapimg, file, sizeof cfg.mapimg);
            cfg.mapN = n; cfg.mapS = s; cfg.mapW = w; cfg.mapE = e;
            EndDialog(dlg, IDOK);
            return TRUE; }
        case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
        }
    }
    return FALSE;
}

static BOOL CALLBACK RadioProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static const char *COMS[] = { "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", NULL };
    static const char *BAUDS[] = { "1200", "4800", "9600", "19200", "38400", "57600", NULL };
    static const char *FMT[] = { "Compact (TAK98, DOS TAK, TAK XP)", "Full CoT XML (slow, any TAK)", NULL };
    char b[64];
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        CheckDlgButton(dlg, IDC_RDON, cfg.radioOn ? BST_CHECKED : BST_UNCHECKED);
        combo_fill(dlg, IDC_RDCOM, COMS, cfg.radioCom);
        sprintf(b, "%d", cfg.radioBaud);
        combo_fill(dlg, IDC_RDBAUD, BAUDS, b);
        CheckRadioButton(dlg, IDC_RDHAM, IDC_RDGOV, cfg.radioHam ? IDC_RDHAM : IDC_RDGOV);
        SetDlgItemTextA(dlg, IDC_RDCALL, cfg.radioCall);
        SetDlgItemTextA(dlg, IDC_RDDEST, cfg.radioDest);
        SetDlgItemTextA(dlg, IDC_RDPATH, cfg.radioPath);
        SetDlgItemInt(dlg, IDC_RDINT, cfg.radioInterval, FALSE);
        combo_fill(dlg, IDC_RDFMT, FMT, FMT[cfg.radioFormat ? 1 : 0]);
        CheckDlgButton(dlg, IDC_RDKISS, cfg.radioKissInit ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            CONFIG n = cfg;
            BOOL ok;
            int v;
            n.radioOn = IsDlgButtonChecked(dlg, IDC_RDON) == BST_CHECKED;
            GetDlgItemTextA(dlg, IDC_RDCOM, n.radioCom, sizeof n.radioCom);
            GetDlgItemTextA(dlg, IDC_RDBAUD, b, sizeof b);
            n.radioBaud = atoi(b);
            n.radioHam = IsDlgButtonChecked(dlg, IDC_RDHAM) == BST_CHECKED;
            GetDlgItemTextA(dlg, IDC_RDCALL, n.radioCall, sizeof n.radioCall);
            GetDlgItemTextA(dlg, IDC_RDDEST, n.radioDest, sizeof n.radioDest);
            GetDlgItemTextA(dlg, IDC_RDPATH, n.radioPath, sizeof n.radioPath);
            CharUpperA(n.radioCall); CharUpperA(n.radioDest); CharUpperA(n.radioPath);
            v = GetDlgItemInt(dlg, IDC_RDINT, &ok, FALSE);
            n.radioInterval = ok ? v : 300;
            if (n.radioInterval != 0 && n.radioInterval < 30) n.radioInterval = 30;
            n.radioFormat = SendDlgItemMessageA(dlg, IDC_RDFMT, CB_GETCURSEL, 0, 0) == 1;
            n.radioKissInit = IsDlgButtonChecked(dlg, IDC_RDKISS) == BST_CHECKED;
            if (n.radioOn && n.gps && !lstrcmpiA(n.radioCom, n.com)) {
                MessageBoxA(dlg, "The GPS already uses that COM port. Pick the TNC's port.", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            if (n.radioOn && n.radioHam && !n.radioCall[0]) {
                MessageBoxA(dlg, "Amateur mode needs your callsign (it identifies every transmission).", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            cfg = n;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

/* the serial ports Windows has right now (USB radios come and go), else COM1..COM12 */
static void com_ports_fill(HWND dlg, int id, const char *sel)
{
    HKEY k;
    int n = 0, i;
    char name[128], val[16];
    HWND cb = GetDlgItem(dlg, id);
    SendMessageA(cb, CB_RESETCONTENT, 0, 0);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        for (i = 0; i < 64; i++) {
            DWORD nl = sizeof name, vl = sizeof val, type;
            if (RegEnumValueA(k, i, name, &nl, NULL, &type, (BYTE *)val, &vl) != ERROR_SUCCESS) break;
            if (type != REG_SZ) continue;
            val[sizeof val - 1] = 0;
            SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)val);
            n++;
        }
        RegCloseKey(k);
    }
    if (!n) for (i = 1; i <= 12; i++) { sprintf(val, "COM%d", i); SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)val); }
    if (SendMessageA(cb, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)sel) == CB_ERR) SetWindowTextA(cb, sel);
}

static BOOL CALLBACK MeshtProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static const char *CH[] = { "0 (primary)", "1", "2", "3", "4", "5", "6", "7", NULL };
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        CheckDlgButton(dlg, IDC_MT_ON, cfg.meshtOn ? BST_CHECKED : BST_UNCHECKED);
        com_ports_fill(dlg, IDC_MT_COM, cfg.meshtCom);
        combo_fill(dlg, IDC_MT_CHAN, CH, CH[cfg.meshtChan]);
        SetDlgItemInt(dlg, IDC_MT_INT, cfg.meshtInterval, FALSE);
        CheckDlgButton(dlg, IDC_MT_NODES, cfg.meshtNodes ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_MT_TEXT, cfg.meshtText ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            CONFIG n = cfg;
            BOOL ok;
            int v;
            n.meshtOn = IsDlgButtonChecked(dlg, IDC_MT_ON) == BST_CHECKED;
            GetDlgItemTextA(dlg, IDC_MT_COM, n.meshtCom, sizeof n.meshtCom);
            CharUpperA(n.meshtCom);
            v = (int)SendDlgItemMessageA(dlg, IDC_MT_CHAN, CB_GETCURSEL, 0, 0);
            n.meshtChan = v < 0 ? 0 : v;
            v = GetDlgItemInt(dlg, IDC_MT_INT, &ok, FALSE);
            n.meshtInterval = ok ? v : 300;
            if (n.meshtInterval != 0 && n.meshtInterval < 60) n.meshtInterval = 60;     /* LoRa airtime is precious */
            n.meshtNodes = IsDlgButtonChecked(dlg, IDC_MT_NODES) == BST_CHECKED;
            n.meshtText = IsDlgButtonChecked(dlg, IDC_MT_TEXT) == BST_CHECKED;
            if (n.meshtOn && strncmp(n.meshtCom, "COM", 3)) {
                MessageBoxA(dlg, "Pick the radio's COM port (Device Manager > Ports shows it when the radio is plugged in).", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            if (n.meshtOn && n.gps && !lstrcmpiA(n.meshtCom, n.com)) {
                MessageBoxA(dlg, "The GPS already uses that COM port. Pick the Meshtastic radio's port.", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            if (n.meshtOn && n.radioOn && !lstrcmpiA(n.meshtCom, n.radioCom)) {
                MessageBoxA(dlg, "The packet radio TNC already uses that COM port.", APP_NAME, MB_ICONEXCLAMATION);
                return TRUE;
            }
            cfg = n;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

static BOOL CALLBACK GotoProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static char last[80];
    (void)lp;
    if (m == WM_INITDIALOG) {
        SetDlgItemTextA(dlg, IDC_GOTOTEXT, last);
        SendDlgItemMessageA(dlg, IDC_GOTOTEXT, EM_SETSEL, 0, -1);
        CheckDlgButton(dlg, IDC_GOTONAV, BST_UNCHECKED);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDOK) {
        char t[80], mg[40];
        double lat, lon;
        GetDlgItemTextA(dlg, IDC_GOTOTEXT, t, sizeof t);
        if (!parse_coord(t, &lat, &lon)) {
            MessageBoxA(dlg, "Enter an MGRS grid (13S DD 15508 42880) or lat, lon in decimal degrees (39.2311, -105.9789).",
                        APP_NAME, MB_ICONEXCLAMATION);
            return TRUE;
        }
        scopy(last, t, sizeof last);
        cfg.follow = 0;
        map_set_center(lat, lon);
        to_mgrs(lat, lon, mg);
        if (IsDlgButtonChecked(dlg, IDC_GOTOMARK) == BST_CHECKED) drop_marker(lat, lon, "b-m-p-w", mg);
        if (IsDlgButtonChecked(dlg, IDC_GOTONAV) == BST_CHECKED) nav_set(lat, lon, mg, NULL);
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}

void goto_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_GOTO), owner, (DLGPROC)GotoProc);
    update_buttons_pub();
}

/* ------------------------------------------------------------------ */
/* main window                                                          */
/* ------------------------------------------------------------------ */
static const char *TBLABEL[IDC_TB_COUNT] = { "+", "-", "FOLLOW", "TRK UP", "NIGHT", "RINGS", "R & B", "TRAIL", "DRAW", "MARK", "GO TO", "911" };

static int tb_on(int i)
{
    switch (i + IDC_TB_FIRST) {
    case IDC_TB_FOLLOW: return cfg.follow;
    case IDC_TB_TRACK: return cfg.trackUp;
    case IDC_TB_NIGHT: return cfg.night;
    case IDC_TB_RINGS: return cfg.rings;
    case IDC_TB_MEASURE: return measureState != 0;
    case IDC_TB_TRAILS: return cfg.trails;
    case IDC_TB_DRAW: return drawMode != 0;
    case IDC_TB_911: return emergencyOn;
    }
    return 0;
}

static void update_buttons(void);
void update_buttons_pub(void) { update_buttons(); }
static void update_buttons(void)
{
    HMENU m = GetMenu(hMain);
    int i;
    for (i = 0; i < IDC_TB_COUNT; i++) InvalidateRect(tb[i], NULL, FALSE);
    CheckMenuItem(m, IDM_FOLLOW, cfg.follow ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_TRACKUP, cfg.trackUp ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_NIGHT, cfg.night ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_RINGS, cfg.rings ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuRadioItem(m, IDM_LABELS_ALL, IDM_LABELS_OFF, IDM_LABELS_ALL + cfg.mapLabels, MF_BYCOMMAND);
    CheckMenuItem(m, IDM_TRAILS, cfg.trails ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_MEASURE, measureState ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_BIGBTN, cfg.bigButtons ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_TABLET, cfg.tablet ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_SMOOTH, cfg.smooth && aa_available() ? MF_CHECKED : MF_UNCHECKED);
    EnableMenuItem(m, IDM_SMOOTH, aa_available() ? MF_ENABLED : MF_GRAYED);
    CheckMenuItem(m, IDM_SHOWLIST, cfg.showList ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_SHOWCHAT, cfg.showChat ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_HYDRO, cfg.hydro ? MF_CHECKED : MF_UNCHECKED);
    EnableMenuItem(m, IDM_NAV_STOP, navOn ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_ROUTE_STOP, routeOn ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_ROUTE_TILES, routeOn ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_ROUTE_LIST, routeOn ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_ALERT_CANCEL, emergencyOn ? MF_ENABLED : MF_GRAYED);
}

static WNDPROC listOrigProc;
static LRESULT CALLBACK ListSubProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NOTIFY) {
        NMHDR *nh = (NMHDR *)lp;
        HWND hdr = (HWND)SendMessageA(w, LVM_GETHEADER, 0, 0);
        if (nh->hwndFrom == hdr && nh->code == NM_RCLICK) {
            POINT pt;
            GetCursorPos(&pt);
            cols_menu(pt.x, pt.y);
            return 1;
        }
        if (nh->hwndFrom == hdr && (nh->code == HDN_ENDDRAG || nh->code == HDN_ENDTRACKA || nh->code == HDN_ENDTRACKW))
            PostMessageA(hMain, WM_APP_COLS, 0, 0);       /* the new order is set after this returns */
    }
    if (msg == WM_NOTIFY && th_mode()) {
        NMCUSTOMDRAW *cd = (NMCUSTOMDRAW *)lp;
        HWND hdr = (HWND)SendMessageA(w, LVM_GETHEADER, 0, 0);
        if (cd->hdr.hwndFrom == hdr && cd->hdr.code == NM_CUSTOMDRAW) {
            if (cd->dwDrawStage == CDDS_PREPAINT) {
                RECT rc; GetClientRect(hdr, &rc);
                FillRect(cd->hdc, &rc, brNight);
                return CDRF_NOTIFYITEMDRAW;
            }
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                char t[64] = "";
                HDITEMA hi;
                RECT r = cd->rc;
                HBRUSH b = CreateSolidBrush(th(TH_FACE));
                memset(&hi, 0, sizeof hi);
                hi.mask = HDI_TEXT | HDI_FORMAT; hi.pszText = t; hi.cchTextMax = sizeof t;
                SendMessageA(hdr, HDM_GETITEMA, cd->dwItemSpec, (LPARAM)&hi);
                FillRect(cd->hdc, &r, b);
                DeleteObject(b);
                DrawEdge(cd->hdc, &r, (cd->uItemState & CDIS_SELECTED) ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT);
                SetBkMode(cd->hdc, TRANSPARENT);
                SetTextColor(cd->hdc, th(TH_FACEFG));
                r.left += 6; r.right -= 6;
                DrawTextA(cd->hdc, t, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS |
                          ((hi.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT : DT_LEFT));
                return CDRF_SKIPDEFAULT;
            }
        }
    }
    return CallWindowProcA(listOrigProc, w, msg, wp, lp);
}

static void apply_theme(void)
{
    COLORREF bk = th(TH_BG);
    COLORREF fg = th(TH_FG);
    if (brNight) DeleteObject(brNight);
    if (brNightCtl) DeleteObject(brNightCtl);
    brNight = CreateSolidBrush(bk);
    brNightCtl = CreateSolidBrush(bk);
    SendMessageA(hList, LVM_SETBKCOLOR, 0, bk);
    SendMessageA(hList, LVM_SETTEXTBKCOLOR, 0, bk);
    SendMessageA(hList, LVM_SETTEXTCOLOR, 0, fg);
    SendMessageA(hStatus, SB_SETBKCOLOR, 0, th_mode() ? th(TH_STATUS) : CLR_DEFAULT);
    SendMessageA(hList, WM_SETFONT, (WPARAM)(cfg.bigButtons ? fListBig : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    SendMessageA(hChatList, WM_SETFONT, (WPARAM)(cfg.bigButtons ? fListBig : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    SendMessageA(hChatEdit, WM_SETFONT, (WPARAM)(cfg.bigButtons ? fListBig : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    InvalidateRect(hMain, NULL, TRUE);
    InvalidateRect(hList, NULL, TRUE);
    InvalidateRect((HWND)SendMessageA(hList, LVM_GETHEADER, 0, 0), NULL, TRUE);
    InvalidateRect(hChatList, NULL, TRUE);
    InvalidateRect(hChatTo, NULL, TRUE);
    InvalidateRect(hSend, NULL, TRUE);
    InvalidateRect(hStatus, NULL, TRUE);
    InvalidateRect(hTabU, NULL, TRUE);
    InvalidateRect(hTabI, NULL, TRUE);
    update_buttons();
    map_invalidate();
}

static RECT rcSplitV, rcSplitH;          /* list | map,  map / chat */
static int splitDrag;                    /* 0 none, 1 list width, 2 chat height */
static int splitOrigin, splitStart;

static int split_size(void) { return cfg.bigButtons ? 9 : 5; }

static HWND hKbd, hQuick[QUICK_MAX];
static int nQuick;

/* chat area: messages, then (tablet mode) a row of quick replies, then To / text / Keyboard / Send */
static void layout_chat(int x0, int y, int Wd, int CH)
{
    int inH = cfg.bigButtons ? 30 : 24, qH = 0, i, kbW = cfg.tablet ? 80 : 0;
    int showQ = cfg.tablet && nQuick > 0;
    if (showQ) qH = cfg.bigButtons ? 34 : 28;
    MoveWindow(hChatList, x0, y, Wd, CH - inH - qH - 2, TRUE);
    y += CH - inH - qH - 1;
    for (i = 0; i < QUICK_MAX; i++) {
        int on = showQ && i < nQuick;
        ShowWindow(hQuick[i], on ? SW_SHOW : SW_HIDE);
        if (on) {
            int qw = Wd / nQuick;
            MoveWindow(hQuick[i], x0 + i * qw, y, (i == nQuick - 1 ? Wd - i * qw : qw) - 2, qH - 2, TRUE);
        }
    }
    y += qH;
    MoveWindow(hChatTo, x0, y, 140, 200, TRUE);
    MoveWindow(hChatEdit, x0 + 142, y, Wd - 142 - 76 - kbW, inH - 2, TRUE);
    ShowWindow(hKbd, cfg.tablet ? SW_SHOW : SW_HIDE);
    if (cfg.tablet) MoveWindow(hKbd, x0 + Wd - 74 - kbW, y, kbW - 2, inH - 2, TRUE);
    MoveWindow(hSend, x0 + Wd - 74, y, 72, inH - 2, TRUE);
}

static void chat_show(int on)
{
    int i;
    ShowWindow(hChatList, on ? SW_SHOW : SW_HIDE);
    ShowWindow(hChatEdit, on ? SW_SHOW : SW_HIDE);
    ShowWindow(hChatTo, on ? SW_SHOW : SW_HIDE);
    ShowWindow(hSend, on ? SW_SHOW : SW_HIDE);
    if (!on) { ShowWindow(hKbd, SW_HIDE); for (i = 0; i < QUICK_MAX; i++) ShowWindow(hQuick[i], SW_HIDE); }
}

static void layout(void)
{
    RECT rc, sr;
    int W, H, sbH, tbW, bh, i, LW, CH, mapH, y, SPL = split_size(), mapW, availH;
    int parts[5], portrait;
    GetClientRect(hMain, &rc);
    W = rc.right; H = rc.bottom;
    if (W < 10 || H < 10) return;
    SendMessageA(hStatus, WM_SIZE, 0, 0);
    GetWindowRect(hStatus, &sr);
    sbH = sr.bottom - sr.top;
    portrait = H > W + 40 && W >= 300;          /* tablet turned on its side (CF-18 screen rotation) */
    tbW = cfg.bigButtons ? 78 : 60;
    bh = cfg.bigButtons ? 46 : 30;
    if (portrait) {
        /* buttons in a row across the top, map, contact list, chat - all full width */
        int bw2 = W / IDC_TB_COUNT, LH, top = bh;
        for (i = 0; i < IDC_TB_COUNT; i++) MoveWindow(tb[i], i * bw2 + 1, 2, bw2 - 2, bh - 4, TRUE);
        availH = H - sbH - top;
        if (cfg.chatH < 60) cfg.chatH = 60;
        if (cfg.chatH > availH / 2) cfg.chatH = availH / 2;
        CH = cfg.showChat ? cfg.chatH : 0;
        LH = cfg.showList ? availH * 28 / 100 : 0;
        mapH = availH - CH - (CH ? SPL : 0) - LH;
        if (mapH < 80) mapH = 80;
        MoveWindow(hMap, 0, top, W, mapH, TRUE);
        ShowWindow(hList, cfg.showList ? SW_SHOW : SW_HIDE);
        ShowWindow(hTabU, cfg.showList ? SW_SHOW : SW_HIDE);
        ShowWindow(hTabI, cfg.showList ? SW_SHOW : SW_HIDE);
        y = top + mapH;
        if (LH) {
            int th_ = cfg.bigButtons ? 30 : 22;
            MoveWindow(hTabU, 0, y, W / 2, th_, TRUE);
            MoveWindow(hTabI, W / 2, y, W - W / 2, th_, TRUE);
            MoveWindow(hList, 0, y + th_, W, LH - th_, TRUE);
            y += LH;
        }
        SetRectEmpty(&rcSplitV);
        chat_show(cfg.showChat);
        SetRect(&rcSplitH, 0, y, CH ? W : 0, CH ? y + SPL : y);
        if (CH) layout_chat(0, y + SPL, W, CH);
    } else {
        if (bh * IDC_TB_COUNT > H - sbH) bh = (H - sbH) / IDC_TB_COUNT;
        for (i = 0; i < IDC_TB_COUNT; i++) MoveWindow(tb[i], 2, 2 + i * bh, tbW - 4, bh - 3, TRUE);
        /* clamp the user-sized panes so the map always keeps room */
        if (cfg.listW < 120) cfg.listW = 120;
        if (cfg.listW > (W - tbW) * 2 / 3) cfg.listW = (W - tbW) * 2 / 3;
        availH = H - sbH;
        if (cfg.chatH < 60) cfg.chatH = 60;
        if (cfg.chatH > availH * 2 / 3) cfg.chatH = availH * 2 / 3;
        LW = cfg.showList ? cfg.listW : 0;
        CH = cfg.showChat ? cfg.chatH : 0;
        mapH = availH - CH - (CH ? SPL : 0);
        if (mapH < 80) mapH = 80;
        mapW = W - tbW - LW - (LW ? SPL : 0);
        MoveWindow(hMap, tbW, 0, mapW, mapH, TRUE);
        ShowWindow(hList, cfg.showList ? SW_SHOW : SW_HIDE);
        ShowWindow(hTabU, cfg.showList ? SW_SHOW : SW_HIDE);
        ShowWindow(hTabI, cfg.showList ? SW_SHOW : SW_HIDE);
        if (LW) {
            int th_ = cfg.bigButtons ? 30 : 22;
            MoveWindow(hTabU, W - LW, 0, LW / 2, th_, TRUE);
            MoveWindow(hTabI, W - LW + LW / 2, 0, LW - LW / 2, th_, TRUE);
            MoveWindow(hList, W - LW, th_, LW, mapH - th_, TRUE);
        }
        SetRect(&rcSplitV, tbW + mapW, 0, LW ? W - LW : 0, LW ? mapH : 0);
        chat_show(cfg.showChat);
        SetRect(&rcSplitH, tbW, mapH, CH ? W : tbW, CH ? mapH + SPL : mapH);
        if (CH) layout_chat(tbW, mapH + SPL, W - tbW, CH);
    }
    parts[0] = W * 12 / 100; parts[1] = W * 42 / 100; parts[2] = W * 58 / 100; parts[3] = W * 76 / 100; parts[4] = -1;
    SendMessageA(hStatus, SB_SETPARTS, 5, (LPARAM)parts);
    InvalidateRect(hMain, &rcSplitV, TRUE);
    InvalidateRect(hMain, &rcSplitH, TRUE);
}

static int split_hit(int x, int y)
{
    POINT pt;
    pt.x = x; pt.y = y;
    if (PtInRect(&rcSplitV, pt)) return 1;
    if (PtInRect(&rcSplitH, pt)) return 2;
    return 0;
}

static void apply_settings(void)
{
    cfg_save();
    diag("settings applied: mesh %d server %d %s:%d tls %d gps %d gateway %d", cfg.mesh, cfg.tcp, cfg.host, cfg.port, cfg.tls, cfg.gps, cfg.gateway);
    mesh_start();
    stream_start();
    gps_start();
    tiles_config_changed();
    KillTimer(hMain, TMR_SA);
    SetTimer(hMain, TMR_SA, cfg.interval * 1000, NULL);
    send_sa();
    status_update();
    list_refresh();
    apply_theme();
    map_invalidate();
}

static void do_send_chat(void)
{
    static char buf[4096];
    char text[300], evuid[200];
    int n, sel = (int)SendMessageA(hChatTo, CB_GETCURSEL, 0, 0);
    CONTACT *to = NULL;
    GetWindowTextA(hChatEdit, text, sizeof text);
    if (!text[0]) return;
    if (sel > 0 && sel < chatToN) {
        int ci = contact_find(chatToUids[sel]);
        if (ci < 0) { MessageBoxA(hMain, "That contact is gone.", APP_NAME, MB_ICONEXCLAMATION); return; }
        to = &con[ci];
    }
    if (!(cfg.mesh && meshOk) && streamState != 2 && !radioOk && !meshtOk) {
        MessageBoxA(hMain, "Not connected: turn on Mesh, a radio, Meshtastic, or connect to a server first.", APP_NAME, MB_ICONEXCLAMATION);
        return;
    }
    n = build_chat(buf, text, to, evuid);
    chat_seen(evuid);
    if (!to) {
        mesh_send_chat(buf, n);
        stream_send(buf, n);
        if (radioOk) radio_send_chat(evuid + strlen(evuid) - 12, NULL, text);
        if (meshtOk) mesht_send_chat(text, NULL, NULL);
        chat_add(cfg.callsign, ALLCHAT, text);
    } else {
        int sent = 0;
        if (to->via == 'R') {
            if (!radioOk) { MessageBoxA(hMain, "The radio is not running.", APP_NAME, MB_ICONEXCLAMATION); return; }
            radio_send_chat(evuid + strlen(evuid) - 12, to->uid, text);
            sent = 1;
        }
        if (to->via == 'T') {
            if (!meshtOk) { MessageBoxA(hMain, "The Meshtastic radio is not connected.", APP_NAME, MB_ICONEXCLAMATION); return; }
            mesht_send_chat(text, to->uid, to->cs);
            sent = 1;
        }
        if (streamState == 2 && to->via == 'S') { stream_send(buf, n); sent = 1; }
        if (to->via == 'M' && to->endpoint[0] && to->endpoint[0] != '*') { dm_send(to->endpoint, buf, n); sent = 1; }
        if (!sent && to->via != 'R' && to->via != 'T' && streamState == 2) { stream_send(buf, n); sent = 1; }
        if (!sent) { MessageBoxA(hMain, "No route to that contact (it did not share a direct-message address).", APP_NAME, MB_ICONEXCLAMATION); return; }
        {
            char room[64];
            sprintf(room, "to %.40s", to->cs);
            chat_add(cfg.callsign, room, text);
        }
    }
    cot_log("TX", buf, n);
    SetWindowTextA(hChatEdit, "");
}

static LRESULT CALLBACK EditProc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CHAR && wp == VK_RETURN) { do_send_chat(); return 0; }
    return CallWindowProcA(oldEditProc, hw, m, wp, lp);
}

static HWND mkchild(const char *cls, const char *txt, DWORD st, DWORD ex, int id)
{
    HWND h = CreateWindowExA(ex, cls, txt, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, hMain, (HMENU)(INT_PTR)id, hInst, NULL);
    SendMessageA(h, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    return h;
}

static void quick_labels(void)
{
    int i;
    char q[64];
    nQuick = 0;
    for (i = 0; i < QUICK_MAX; i++) {
        if (quick_get(i, q, sizeof q)) { SetWindowTextA(hQuick[i], q); nQuick = i + 1; }
        else SetWindowTextA(hQuick[i], "");
        InvalidateRect(hQuick[i], NULL, FALSE);
    }
}

static void create_children(void)
{
    int i;
    fBtn = CreateFontA(-12, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, DEFAULT_QUALITY, FF_SWISS, "Arial");
    fBtnBig = CreateFontA(-16, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, DEFAULT_QUALITY, FF_SWISS, "Arial");
    fListBig = CreateFontA(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, DEFAULT_QUALITY, FF_SWISS, "Arial");
    brNight = CreateSolidBrush(RGB(0, 0, 0));
    brNightCtl = CreateSolidBrush(RGB(0, 0, 0));
    for (i = 0; i < IDC_TB_COUNT; i++)
        tb[i] = mkchild("BUTTON", TBLABEL[i], BS_OWNERDRAW, 0, IDC_TB_FIRST + i);
    hMap = mkchild("TAKXPMap", "", WS_TABSTOP, WS_EX_CLIENTEDGE, IDC_MAP);
    hList = mkchild(WC_LISTVIEWA, "", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, WS_EX_CLIENTEDGE, IDC_LIST);
    hChatList = mkchild("LISTBOX", "", LBS_NOINTEGRALHEIGHT | LBS_NOSEL | WS_VSCROLL | WS_HSCROLL, WS_EX_CLIENTEDGE, IDC_CHATLIST);
    hChatTo = mkchild("COMBOBOX", "", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, 0, IDC_CHATTO);
    hChatEdit = mkchild("EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, IDC_CHATEDIT);
    hSend = mkchild("BUTTON", "Send", BS_OWNERDRAW | WS_TABSTOP, 0, IDC_SEND);
    hKbd = mkchild("BUTTON", "Keyboard", BS_OWNERDRAW, 0, IDC_KBD);
    for (i = 0; i < QUICK_MAX; i++) hQuick[i] = mkchild("BUTTON", "", BS_OWNERDRAW, 0, IDC_QUICK0 + i);
    quick_labels();
    hTabU = mkchild("BUTTON", "Contacts", BS_OWNERDRAW, 0, IDC_TAB_USERS);
    hTabI = mkchild("BUTTON", "Map items", BS_OWNERDRAW, 0, IDC_TAB_ITEMS);
    hStatus = CreateStatusWindowA(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, "", hMain, IDC_STATUS);
    SendMessageA(hChatEdit, EM_LIMITTEXT, 255, 0);
    SendMessageA(hChatList, LB_SETHORIZONTALEXTENT, 2000, 0);
    SendMessageA(hChatTo, CB_ADDSTRING, 0, (LPARAM)"All Chat Rooms");
    SendMessageA(hChatTo, CB_SETCURSEL, 0, 0);
    chatToN = 1;
    oldEditProc = (WNDPROC)SetWindowLongA(hChatEdit, GWL_WNDPROC, (LONG)(INT_PTR)EditProc);
    SendMessageA(hList, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT | LVS_EX_HEADERDRAGDROP,
                 LVS_EX_FULLROWSELECT | LVS_EX_HEADERDRAGDROP);
    listOrigProc = (WNDPROC)SetWindowLongA(hList, GWL_WNDPROC, (LONG)(INT_PTR)ListSubProc);
    cols_build();
}

static void draw_send(DRAWITEMSTRUCT *d)
{
    int down = (d->itemState & ODS_SELECTED) != 0;
    RECT r = d->rcItem;
    COLORREF bg = th(TH_FACE);
    COLORREF fg = th(TH_FACEFG);
    HBRUSH b = CreateSolidBrush(down && th_mode() ? th(TH_SEL) : bg);
    FillRect(d->hDC, &r, b);
    DeleteObject(b);
    DrawEdge(d->hDC, &r, down ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, fg);
    SelectObject(d->hDC, GetStockObject(DEFAULT_GUI_FONT));
    if (down) OffsetRect(&r, 1, 1);
    {
        char lab[64];
        GetWindowTextA(d->hwndItem, lab, sizeof lab);
        DrawTextA(d->hDC, lab, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if ((d->itemState & ODS_FOCUS) && !th_mode()) { InflateRect(&r, -4, -4); DrawFocusRect(d->hDC, &r); }
}

/* Contacts | Map items tabs above the list */
static void draw_tab(DRAWITEMSTRUCT *d)
{
    int tab = d->CtlID == IDC_TAB_ITEMS, sel = tab == cfg.listTab;
    RECT r = d->rcItem;
    char t[40];
    HBRUSH b = CreateSolidBrush(sel ? th(TH_BG) : th(TH_FACE));
    FillRect(d->hDC, &r, b);
    DeleteObject(b);
    if (sel) DrawEdge(d->hDC, &r, EDGE_RAISED, BF_LEFT | BF_TOP | BF_RIGHT);
    else DrawEdge(d->hDC, &r, EDGE_ETCHED, BF_RECT);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, sel ? th(TH_FG) : (th_mode() ? th(TH_FACEFG) : GetSysColor(COLOR_GRAYTEXT)));
    SelectObject(d->hDC, cfg.bigButtons ? fListBig : GetStockObject(DEFAULT_GUI_FONT));
    sprintf(t, "%s (%d)", tab ? "Map items" : "Contacts", tabCount[tab]);
    DrawTextA(d->hDC, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void draw_combo(DRAWITEMSTRUCT *d)
{
    char t[200] = "";
    RECT r = d->rcItem;
    int sel = (d->itemState & ODS_SELECTED) != 0;
    COLORREF bg, fg;
    HBRUSH b;
    if (d->itemID != (UINT)-1) SendMessageA(d->hwndItem, CB_GETLBTEXT, d->itemID, (LPARAM)t);
    bg = th(sel ? TH_SEL : TH_BG); fg = th(sel ? TH_SELFG : TH_FG);
    b = CreateSolidBrush(bg);
    FillRect(d->hDC, &r, b);
    DeleteObject(b);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, fg);
    r.left += 2;
    DrawTextA(d->hDC, t, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if ((d->itemState & ODS_FOCUS) && !th_mode()) { r.left -= 2; DrawFocusRect(d->hDC, &r); }
}

static void draw_tb(DRAWITEMSTRUCT *d)
{
    int i = d->CtlID - IDC_TB_FIRST, on = tb_on(i), down = (d->itemState & ODS_SELECTED) != 0;
    COLORREF bg, fg;
    HBRUSH b;
    RECT r = d->rcItem;
    const char *label = TBLABEL[i];
    char t[16];
    bg = th(on ? TH_ON : TH_FACE);
    fg = on ? th(TH_ONFG) : (th_mode() ? th(TH_FACEFG) : RGB(0, 0, 0));
    if (i + IDC_TB_FIRST == IDC_TB_911) {
        bg = emergencyOn ? RGB(255, 0, 0) : (cfg.night ? RGB(70, 0, 0) : RGB(200, 30, 30));
        fg = RGB(255, 255, 255);
        if (emergencyOn) { strcpy(t, "911 ON"); label = t; }
    }
    if (down) { COLORREF x = bg; bg = fg; fg = x; }
    b = CreateSolidBrush(bg);
    FillRect(d->hDC, &r, b);
    DeleteObject(b);
    DrawEdge(d->hDC, &r, down ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, fg);
    SelectObject(d->hDC, cfg.bigButtons ? fBtnBig : fBtn);
    if (!strcmp(label, "+") || !strcmp(label, "-")) {
        HFONT f = CreateFontA(cfg.bigButtons ? -30 : -22, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, DEFAULT_QUALITY, FF_SWISS, "Arial");
        HFONT o = (HFONT)SelectObject(d->hDC, f);
        DrawTextA(d->hDC, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(d->hDC, o);
        DeleteObject(f);
    } else DrawTextA(d->hDC, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void alert_start(const char *kind, const char *type)
{
    char t[160];
    sprintf(t, "Send a %s to everyone with your position?", kind);
    if (MessageBoxA(hMain, t, APP_TITLE " Alert", MB_YESNO | MB_ICONEXCLAMATION | MB_DEFBUTTON2) != IDYES) return;
    scopy(emergencyKind, kind, sizeof emergencyKind);
    scopy(emergencyType, type, sizeof emergencyType);
    emergencyOn = 1;
    send_alert(0);
    SetTimer(hMain, TMR_ALERT, 30000, NULL);
    chat_add(cfg.callsign, "", "*** ALERT SENT ***");
    update_buttons();
    map_invalidate();
}

static void alert_cancel(void)
{
    if (!emergencyOn) return;
    send_alert(1);
    emergencyOn = 0;
    KillTimer(hMain, TMR_ALERT);
    chat_add(cfg.callsign, "", "Alert cancelled.");
    update_buttons();
    map_invalidate();
}

static void popup_at_button(int id, HMENU m)
{
    RECT r;
    int cmd;
    GetWindowRect(GetDlgItem(hMain, id), &r);
    cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, r.right, r.top, 0, hMain, NULL);
    DestroyMenu(m);
    if (cmd) SendMessageA(hMain, WM_COMMAND, cmd, 0);
}

static const char *DROPTYPES[6] = { "a-h-G", "a-h-G-E-V", "a-u-G", "a-n-G", "a-f-G", "b-m-p-w" };
static const char *DROPNAMES[6] = { "&Hostile", "Hostile &vehicle", "&Unknown", "&Neutral", "&Friendly", "&Waypoint" };

static LRESULT CALLBACK MainProc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        hMain = hw;
        aa_start();
        create_children();
        mapZoom = cfg.zoom < 3 ? 3 : cfg.zoom > 18 ? 18 : cfg.zoom;
        map_set_center(cfg.cLat, cfg.cLon);
        map_load_image();
        icons_load_all();
        markers_load();
        shapes_load();
        photos_load();
        {
            int i, n = noverlayFiles;
            noverlayFiles = 0;
            for (i = 0; i < n; i++) {
                char keep[MAX_PATH];
                scopy(keep, overlayFiles[i], MAX_PATH);
                char m2[200];
                if (import_any(keep, 1, m2) < 0) chat_add(APP_NAME, "", "An overlay file could not be reloaded.");
            }
        }
        tiles_start();
        net_start();
        gps_start();
        SetTimer(hw, TMR_SA, cfg.interval * 1000, NULL);
        SetTimer(hw, TMR_GPS, 250, NULL);
        SetTimer(hw, TMR_UI, 1000, NULL);
        SetTimer(hw, TMR_MARKERS, 300000, NULL);
        SetTimer(hw, TMR_BEEP, 10000, NULL);
        SetTimer(hw, TMR_RADIO, 150, NULL);
        SetTimer(hw, TMR_DIAG, 600000, NULL);
        radio_start();
        mesht_start();
        chat_add(APP_NAME, "", APP_TITLE " " APP_VER " started.");
        cert_expiry_check();
        if (cfg.mesh && !meshOk) chat_add(APP_NAME, "", "Could not open the mesh sockets. Is TCP/IP installed and an adapter up?");
        send_sa();
        markers_resend();
        apply_theme();
        status_update();
        return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) layout();
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = 560;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = 400;
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        HBRUSH b = CreateSolidBrush(cfg.night ? RGB(0, 0, 0) : th(TH_FACE));
        GetClientRect(hw, &r);
        FillRect((HDC)wp, &r, b);
        DeleteObject(b);
        /* grip dots so the splitters can be found by touch */
        {
            HBRUSH g = CreateSolidBrush(th(TH_SHADOW));
            int k;
            for (k = -2; k <= 2; k++) {
                RECT d;
                if (rcSplitV.right > rcSplitV.left) {
                    int cx = (rcSplitV.left + rcSplitV.right) / 2, cy = (rcSplitV.top + rcSplitV.bottom) / 2 + k * 8;
                    SetRect(&d, cx - 1, cy - 1, cx + 2, cy + 2); FillRect((HDC)wp, &d, g);
                }
                if (rcSplitH.bottom > rcSplitH.top) {
                    int cx = (rcSplitH.left + rcSplitH.right) / 2 + k * 8, cy = (rcSplitH.top + rcSplitH.bottom) / 2;
                    SetRect(&d, cx - 1, cy - 1, cx + 2, cy + 2); FillRect((HDC)wp, &d, g);
                }
            }
            DeleteObject(g);
        }
        return 1; }
    case WM_SETCURSOR:
        if ((HWND)wp == hw && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            int h;
            GetCursorPos(&pt);
            ScreenToClient(hw, &pt);
            h = splitDrag ? splitDrag : split_hit(pt.x, pt.y);
            if (h) { SetCursor(LoadCursorA(NULL, h == 1 ? IDC_SIZEWE : IDC_SIZENS)); return TRUE; }
        }
        break;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        splitDrag = split_hit(x, y);
        if (splitDrag) {
            SetCapture(hw);
            splitOrigin = splitDrag == 1 ? x : y;
            splitStart = splitDrag == 1 ? cfg.listW : cfg.chatH;
        }
        return 0; }
    case WM_MOUSEMOVE:
        if (splitDrag) {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            if (splitDrag == 1) cfg.listW = splitStart - (x - splitOrigin);
            else cfg.chatH = splitStart - (y - splitOrigin);
            layout();
            UpdateWindow(hw);
        }
        return 0;
    case WM_LBUTTONUP:
        if (splitDrag) { ReleaseCapture(); splitDrag = 0; cfg_save(); }
        return 0;
    case WM_CAPTURECHANGED:
        splitDrag = 0;
        return 0;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        if (th_mode()) {
            SetTextColor((HDC)wp, th(TH_FG));
            SetBkColor((HDC)wp, th(TH_BG));
            return (LRESULT)brNightCtl;
        }
        break;
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
        if (mi->CtlType == ODT_COMBOBOX) { mi->itemHeight = 16; return TRUE; }
        break; }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)lp;
        if (d->hwndItem == hStatus) { draw_status(d); return TRUE; }
        if (d->CtlType == ODT_COMBOBOX) { draw_combo(d); return TRUE; }
        if (d->CtlType == ODT_BUTTON) {
            if (d->CtlID == IDC_SEND || d->CtlID == IDC_KBD || (d->CtlID >= IDC_QUICK0 && d->CtlID < IDC_QUICK0 + QUICK_MAX)) draw_send(d);
            else if (d->CtlID == IDC_TAB_USERS || d->CtlID == IDC_TAB_ITEMS) draw_tab(d);
            else draw_tb(d);
            return TRUE;
        }
        break; }
    case WM_TIMER:
        switch (wp) {
        case TMR_SA: send_sa(); break;
        case TMR_GPS:
            if (gps_poll() && cfg.follow) map_follow_update();
            break;
        case TMR_UI:
            uiTick++;
            route_tick();
            if (cfg.follow && !cfg.gps) map_follow_update();
            if (uiTick % 2 == 0) {
                contacts_expire();
                list_refresh();
                chatto_refresh();
                map_invalidate();
            }
            status_update();
            if (cfg.gps && hCom == INVALID_HANDLE_VALUE && uiTick % 10 == 0) gps_start();
            if (cfg.gps) {
                int fresh = gps_fresh();
                if (fresh != gpsHadFix) { diag("GPS %s", fresh ? "fix" : "fix lost"); gpsHadFix = fresh; }
            }
            if (cfg.radioOn && !radioOk && uiTick % 30 == 0) radio_start();
            if (cfg.meshtOn && !meshtOk && uiTick % 30 == 15) mesht_start();
            missions_tick(streamState == 2);
            if (uiTick % 2 == 0) {
                double la, lo;
                const char *hw2;
                int g = fence_generation();
                shapes_expire();
                my_pos(&la, &lo, &hw2);
                if (selfFenceGen != g) { selfFenceGen = g; selfFenceIn = selfFenceKnown = 0; }
                fences_check("You", cfg.uid, la, lo, &selfFenceIn, &selfFenceKnown);
            }
            break;
        case TMR_ALERT: if (emergencyOn) send_alert(0); break;
        case TMR_MARKERS: markers_resend(); break;
        case TMR_BEEP: if (nalerts && !alertsAcked && cfg.alertRepeat) alert_sound(A_ALERT); break;
        case TMR_RADIO: radio_poll(); mesht_poll(); break;
        case TMR_DIAG: diag_memory(); break;
        }
        return 0;
    case WM_SOCK_SA:
    case WM_SOCK_CHAT:
        if (WSAGETSELECTEVENT(lp) == FD_READ) mesh_read((SOCKET)wp);
        return 0;
    case WM_SOCK_DM:
        if (WSAGETSELECTEVENT(lp) == FD_ACCEPT) dm_on_accept();
        return 0;
    case WM_SOCK_DMC:
        dm_on_sock((SOCKET)wp, lp);
        return 0;
    case WM_SOCK_HTTPD:
        if (WSAGETSELECTEVENT(lp) == FD_ACCEPT) httpd_on_accept();
        return 0;
    case WM_DM_RESULT:
        if (lp) { chat_add(APP_NAME, "", (char *)lp); free((char *)lp); }
        return 0;
    case WM_STREAM_DATA:
        stream_on_data(0, (char *)lp);
        return 0;
    case WM_STREAM_STATE: {
        long gen = (long)(wp >> 4);
        int st = (int)(wp & 15);
        char *err = (char *)lp;
        if (gen == stream_generation()) {
            int was = streamState;
            streamState = st;
            if (st != was) diag("server %s:%d %s %s", cfg.host, cfg.port, st == 2 ? "connected" : st == 1 ? "connecting" : "down", err ? err : "");
            if (st == 2) {
                streamErr[0] = 0;
                chat_add(APP_NAME, "", cfg.tls ? "Connected to server (TLS)." : "Connected to server.");
                cert_expiry_check();
                channels_refresh();
                send_sa();
                markers_resend();
                if (emergencyOn) send_alert(0);
            } else if (st == 0) {
                if (err) scopy(streamErr, err, sizeof streamErr);
                if (was == 2) chat_add(APP_NAME, "", "Server connection lost. Reconnecting...");
                else if (err && was == 1) {
                    char t[220];
                    sprintf(t, "Server: %.180s", err);
                    chat_add(APP_NAME, "", t);
                }
            }
            status_update();
        }
        free(err);
        return 0; }
    case WM_FETCH_DONE:
        pkgs_on_fetch(lp);
        return 0;
    case WM_MISSION_DONE:
        missions_on_done(lp);
        return 0;
    case WM_CHAN_DONE:
        channels_on_done(lp);
        return 0;
    case WM_APP_COLS: cols_capture(); cfg_save(); return 0;
    case WM_ROUTE_DONE:
        route_on_done(lp);
        return 0;
    case WM_PKG_OFFER:
        pkgs_on_offer();
        return 0;
    case WM_TILE_READY:
        tiles_on_ready(lp);
        return 0;
    case WM_BULK_STATE:
        status_update();
        if (wp == 1) chat_add(APP_NAME, "", "Map area download finished.");
        return 0;
    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)lp;
        if (nh->idFrom == IDC_STATUS && nh->code == NM_CLICK && ((NMMOUSE *)lp)->dwItemSpec == 1
            && streamState == 2 && cfg.tls) {
            channels_dialog(hw);                 /* click "Server ... CH 3/5" for the channels */
            return 0;
        }
        if (nh->idFrom == IDC_LIST) {
            if (nh->code == LVN_ITEMCHANGED && !listBusy) {
                NMLISTVIEW *nl = (NMLISTVIEW *)lp;
                if ((nl->uNewState & LVIS_SELECTED) && nl->iItem >= 0 && nl->iItem < listRows) {
                    scopy(selUid, con[sortIdx[nl->iItem]].uid, sizeof selUid);
                    map_invalidate();
                }
            } else if (nh->code == NM_DBLCLK) {
                SendMessageA(hw, WM_COMMAND, IDM_CENTERSEL, 0);
            } else if (nh->code == NM_RCLICK) {
                int ci = contact_find(selUid), cmd;
                HMENU pm;
                POINT pt;
                if (ci < 0) return 0;
                pm = CreatePopupMenu();
                AppendMenuA(pm, MF_STRING, IDM_LIST_CENTER, "&Center on map");
                if (!strncmp(con[ci].type, "a-f-G-U-C", 9) && !con[ci].own && con[ci].via != 'I')
                    AppendMenuA(pm, MF_STRING, IDM_LIST_CHAT, "C&hat with...");
                AppendMenuA(pm, MF_STRING, IDM_LIST_MEASURE, "&Range && bearing from me");
                AppendMenuA(pm, MF_STRING, IDM_LIST_NAV, "&Navigate to (straight line)");
                AppendMenuA(pm, MF_STRING, IDM_LIST_ROUTE, "Road &directions to");
                if (con[ci].video[0]) AppendMenuA(pm, MF_STRING, IDM_LIST_WATCH, "&Watch video");
                if (con[ci].photo[0]) AppendMenuA(pm, MF_STRING, IDM_LIST_PHOTO, "View &photo");
                if (con[ci].own) AppendMenuA(pm, MF_STRING, IDM_LIST_DELETE, "&Delete marker");
                GetCursorPos(&pt);
                cmd = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hw, NULL);
                DestroyMenu(pm);
                if (cmd == IDM_LIST_CENTER) SendMessageA(hw, WM_COMMAND, IDM_CENTERSEL, 0);
                else if (cmd == IDM_LIST_CHAT) SendMessageA(hw, WM_COMMAND, IDM_CHAT_WITH, 0);
                else if (cmd == IDM_LIST_DELETE) delete_own_marker(con[ci].uid);
                else if (cmd == IDM_LIST_NAV) nav_set(con[ci].lat, con[ci].lon, con[ci].cs, con[ci].uid);
                else if (cmd == IDM_LIST_ROUTE) route_to(con[ci].lat, con[ci].lon, con[ci].cs);
                else if (cmd == IDM_LIST_WATCH) video_watch(hw, con[ci].video, con[ci].cs);
                else if (cmd == IDM_LIST_PHOTO) photos_dialog(hw, con[ci].photo);
                else if (cmd == IDM_LIST_MEASURE) {
                    const char *how;
                    my_pos(&measA[0], &measA[1], &how);
                    measB[0] = con[ci].lat; measB[1] = con[ci].lon;
                    measureState = 3;
                    update_buttons();
                    map_invalidate();
                }
            } else if (nh->code == NM_CUSTOMDRAW) {
                NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lp;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    int r = (int)cd->nmcd.dwItemSpec;
                    if (r >= 0 && r < listRows && r < ncon) {
                        CONTACT *c = &con[sortIdx[r]];
                        int stale = !c->own && c->via != 'I' && (long)(GetTickCount() - c->stale) > 0;
                        if (stale) cd->clrText = RGB(128, 128, 128);
                        else if (cfg.night) cd->clrText = RGB(255, 70, 70);
                        else if (th_mode() && c->type[0] == 'a' && c->type[1] == '-' && c->type[2] == 'h') cd->clrText = RGB(255, 110, 110);
                        else if (c->type[0] == 'a' && c->type[1] == '-' && c->type[2] == 'h') cd->clrText = RGB(200, 0, 0);
                    }
                    return CDRF_DODEFAULT;
                }
            }
        }
        return 0; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_SEND: do_send_chat(); SetFocus(hChatEdit); break;
        case IDC_QUICK0: case IDC_QUICK0 + 1: case IDC_QUICK0 + 2: case IDC_QUICK0 + 3: case IDC_QUICK0 + 4: case IDC_QUICK0 + 5: {
            char q[64];
            if (quick_get(LOWORD(wp) - IDC_QUICK0, q, sizeof q)) {
                SetWindowTextA(hChatEdit, q);
                do_send_chat();
            }
            break; }
        case IDC_TAB_USERS: case IDC_TAB_ITEMS:
            cfg.listTab = LOWORD(wp) == IDC_TAB_ITEMS;
            list_refresh();
            InvalidateRect(hTabU, NULL, FALSE); InvalidateRect(hTabI, NULL, FALSE);
            break;
        case IDM_ALERTSET: if (alerts_dialog(hw)) cfg_save(); break;
        case IDM_UPDATE_BUTTONS: update_buttons(); break;
        case IDM_ZOOMIN: case IDC_TB_ZIN: map_zoom_by(1); map_follow_update(); break;
        case IDM_ZOOMOUT: case IDC_TB_ZOUT: map_zoom_by(-1); map_follow_update(); break;
        case IDM_CENTERME: {
            double lat, lon; const char *how;
            my_pos(&lat, &lon, &how);
            map_set_center(lat, lon);
            break; }
        case IDM_CENTERSEL: {
            int i = contact_find(selUid);
            if (i >= 0) { cfg.follow = 0; map_set_center(con[i].lat, con[i].lon); update_buttons(); }
            break; }
        case IDM_FOLLOW: case IDC_TB_FOLLOW:
            cfg.follow = !cfg.follow; map_follow_update(); update_buttons(); map_invalidate(); break;
        case IDM_TRACKUP: case IDC_TB_TRACK:
            cfg.trackUp = !cfg.trackUp;
            if (cfg.trackUp && !cfg.gps)
                chat_add(APP_NAME, "", "Track-up needs a GPS with motion; the map stays north-up until then.");
            map_follow_update(); update_buttons(); map_invalidate(); break;
        case IDM_NIGHT: case IDC_TB_NIGHT: cfg.night = !cfg.night; apply_theme(); break;
        case IDM_RINGS: case IDC_TB_RINGS: cfg.rings = !cfg.rings; update_buttons(); map_invalidate(); break;
        case IDM_LABELS_ALL: case IDM_LABELS_AUTO: case IDM_LABELS_OFF: case IDM_LABELS_NEXT:
            cfg.mapLabels = LOWORD(wp) == IDM_LABELS_NEXT ? (cfg.mapLabels + 1) % 3 : LOWORD(wp) - IDM_LABELS_ALL;
            {
                static const char *const LN[] = { "Map labels: all names", "Map labels: auto (overlapping names hidden)", "Map labels: off" };
                status_note(LN[cfg.mapLabels]);
            }
            update_buttons(); map_invalidate(); break;
        case IDM_TRAILS: case IDC_TB_TRAILS: cfg.trails = !cfg.trails; update_buttons(); map_invalidate(); break;
        case IDM_MEASURE: case IDC_TB_MEASURE:
            measureState = measureState ? 0 : 1; update_buttons(); map_invalidate(); break;
        case IDC_TB_MARK: {
            HMENU pm = CreatePopupMenu(), me = CreatePopupMenu(), ct = CreatePopupMenu();
            int i;
            for (i = 0; i < 6; i++) {
                AppendMenuA(me, MF_STRING, IDM_DROP_ME_BASE + i, DROPNAMES[i]);
                AppendMenuA(ct, MF_STRING, IDM_DROP_CTR_BASE + i, DROPNAMES[i]);
            }
            AppendMenuA(pm, MF_POPUP, (UINT_PTR)me, "At &my position");
            AppendMenuA(pm, MF_POPUP, (UINT_PTR)ct, "At map &center");
            popup_at_button(IDC_TB_MARK, pm);
            break; }
        case IDC_TB_911: {
            HMENU pm = CreatePopupMenu();
            AppendMenuA(pm, MF_STRING, IDM_ALERT_911, "Send &911 Alert...");
            AppendMenuA(pm, MF_STRING, IDM_ALERT_TIC, "Send &In Contact...");
            AppendMenuA(pm, MF_STRING, IDM_ALERT_RING, "Send &Ring The Bell...");
            AppendMenuA(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuA(pm, MF_STRING | (emergencyOn ? 0 : MF_GRAYED), IDM_ALERT_CANCEL, "&Cancel my alert");
            if (nalerts) AppendMenuA(pm, MF_STRING, IDM_ACK_ALERTS, "&Acknowledge received alerts");
            popup_at_button(IDC_TB_911, pm);
            break; }
        case IDC_TB_DRAW: {
            HMENU pm = CreatePopupMenu();
            if (drawMode) {
                AppendMenuA(pm, MF_STRING, IDM_DRAW_FINISH, "&Finish drawing");
                AppendMenuA(pm, MF_STRING, IDM_DRAW_CANCEL, "&Cancel drawing");
            } else {
                AppendMenuA(pm, MF_STRING, IDM_DRAW_LINE, "&Line / route");
                AppendMenuA(pm, MF_STRING, IDM_DRAW_AREA, "&Area (polygon)");
                AppendMenuA(pm, MF_STRING, IDM_DRAW_BOX, "&Box (rectangle)");
                AppendMenuA(pm, MF_STRING, IDM_DRAW_CIRCLE, "&Circle");
                AppendMenuA(pm, MF_SEPARATOR, 0, NULL);
                AppendMenuA(pm, MF_STRING, IDM_DRAW_ROUTE, "&Route (tap waypoints)");
            }
            popup_at_button(IDC_TB_DRAW, pm);
            break; }
        case IDM_DRAW_LINE: map_start_draw(1); break;
        case IDM_DRAW_AREA: map_start_draw(2); break;
        case IDM_DRAW_BOX: map_start_draw(3); break;
        case IDM_DRAW_CIRCLE: map_start_draw(4); break;
        case IDM_DRAW_ROUTE: map_start_draw(5); break;
        case IDM_ROUTE_SEL: {
            int ci = contact_find(selUid);
            if (ci < 0) MessageBoxA(hw, "Select a contact or map item in the list first.", APP_NAME, MB_ICONINFORMATION);
            else route_to(con[ci].lat, con[ci].lon, con[ci].cs);
            break; }
        case IDM_ROUTE_STOP: route_stop(); break;
        case IDM_ROUTE_TILES:
            if (!routeOn) break;
            if (cfg.layer == 2 || cfg.tileMode == 2) { MessageBoxA(hw, "Pick a USGS map and a map source other than Offline first (File > Map source).", APP_NAME, MB_ICONEXCLAMATION); break; }
            bulkRoute = 1;
            DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_BULK), hw, (DLGPROC)BulkProc);
            bulkRoute = 0;
            break;
        case IDM_ROUTE_LIST: route_list_dialog(hw); break;
        case IDM_ROADS_DL: roads_dialog(hw); break;
        case IDM_ROUTE_SET: route_settings_dialog(hw); break;
        case IDM_DRAW_FINISH: map_finish_draw(); break;
        case IDM_DRAW_CANCEL: map_cancel_draw(); break;
        case IDM_GOTO: case IDC_TB_GOTO: goto_dialog(hw); break;
        case IDM_NAV_STOP: nav_clear(); update_buttons(); break;
        case IDM_HYDRO: cfg.hydro = !cfg.hydro; cfg_save(); update_buttons(); map_invalidate(); break;
        case IDM_SENDPKG: pkgs_send_dialog(hw); break;
        case IDM_RADIO:
            if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_RADIO), hw, (DLGPROC)RadioProc) == IDOK) { cfg_save(); radio_start(); status_update(); }
            break;
        case IDM_ALERT_911: alert_start("911 Alert", "b-a-o-tbl"); break;
        case IDM_ALERT_TIC: alert_start("In Contact", "b-a-o-opn"); break;
        case IDM_ALERT_RING: alert_start("Ring The Bell", "b-a-o-pan"); break;
        case IDM_ALERT_CANCEL: alert_cancel(); break;
        case IDM_ACK_ALERTS: alertsAcked = 1; nalerts = 0; map_invalidate(); break;
        case IDM_BIGBTN: cfg.bigButtons = !cfg.bigButtons; apply_theme(); layout(); break;
        case IDM_TABLET:
            cfg.tablet = !cfg.tablet;
            if (cfg.tablet) { cfg.bigButtons = 1; cfg.showChat = 1; }
            cfg_save(); apply_theme(); layout(); update_buttons();
            break;
        case IDM_KEYBOARD: case IDC_KBD: tablet_keyboard(hw); SetFocus(hChatEdit); break;
        case IDM_QUICKSET: if (quick_dialog(hw)) { cfg_save(); quick_labels(); layout(); } break;
        case IDM_SMOOTH: cfg.smooth = !cfg.smooth; cfg_save(); update_buttons(); map_invalidate(); break;
        case IDM_PHOTOS: photos_dialog(hw, NULL); break;
        case IDM_VIDEOS: videos_dialog(hw); break;
        case IDM_WATCH: {
            int ci = contact_find(selUid);
            if (ci >= 0 && con[ci].video[0]) video_watch(hw, con[ci].video, con[ci].cs);
            else videos_dialog(hw);
            break; }
        case IDM_MISSIONS: missions_dialog(hw); break;
        case IDM_MESHT:
            if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_MESHT), hw, (DLGPROC)MeshtProc) == IDOK) { cfg_save(); mesht_start(); status_update(); }
            break;
        case IDM_SHOWLIST: cfg.showList = !cfg.showList; update_buttons(); layout(); break;
        case IDM_LISTCOLS: {
            RECT rc;
            GetWindowRect(hList, &rc);
            if (!cfg.showList) { cfg.showList = 1; update_buttons(); layout(); }
            cols_menu(rc.left + 10, rc.top + 10);
            break; }
        case IDM_SHOWCHAT: cfg.showChat = !cfg.showChat; update_buttons(); layout(); break;
        case IDM_CHAT_WITH: {
            int i;
            if (!cfg.showChat) { cfg.showChat = 1; layout(); update_buttons(); }
            chatto_refresh();
            for (i = 1; i < chatToN; i++) if (!strcmp(chatToUids[i], selUid)) { SendMessageA(hChatTo, CB_SETCURSEL, i, 0); break; }
            SetFocus(hChatEdit);
            break; }
        case IDM_SETTINGS:
            if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_SETTINGS), hw, (DLGPROC)SettingsProc) == IDOK) apply_settings();
            break;
        case IDM_TLS:
            if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_TLS), hw, (DLGPROC)TlsProc) == IDOK) apply_settings();
            break;
        case IDM_ENROLL:
            if (enroll_dialog(hw)) apply_settings();
            break;
        case IDM_MAPSET:
            if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_MAPSET), hw, (DLGPROC)MapSetProc) == IDOK) {
                cfg_save(); tiles_config_changed(); map_invalidate(); status_update();
            }
            break;
        case IDM_BULK:
            bulkRoute = 0;
            DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_BULK), hw, (DLGPROC)BulkProc);
            break;
        case IDM_IMPORT: {
            char f[MAX_PATH] = "";
            if (browse(hw, "Overlays, packages, iconsets (*.kml;*.kmz;*.zip;*.cot;*.xml)\0*.kml;*.kmz;*.zip;*.cot;*.xml\0All files\0*.*\0", f, sizeof f)) {
                char m2[200], t[420];
                int n = import_any(f, 1, m2);
                if (n < 0) sprintf(t, "Could not import %.200s: %s", f, m2);
                else if (n == 0) sprintf(t, "Nothing to show in %.200s", f);
                else sprintf(t, "Imported %s from %.200s", m2, f);
                chat_add(APP_NAME, "", t);
                cfg_save();
                ui_refresh_soon();
            }
            break; }
        case IDM_CLEAROV: overlays_clear(); cfg_save(); ui_refresh_soon(); break;
        case IDM_CHANNELS:
            if (!cfg.host[0]) { MessageBoxA(hw, "Set the TAK Server host in File > Settings first.", APP_NAME, MB_ICONEXCLAMATION); break; }
            channels_dialog(hw);
            break;
        case IDM_PKGS:
            if (!cfg.host[0]) { MessageBoxA(hw, "Set the TAK Server host in File > Settings first.", APP_NAME, MB_ICONEXCLAMATION); break; }
            pkgs_dialog(hw);
            break;
        case IDM_ICONIMPORT: {
            char f[MAX_PATH] = "", m2[200], t[420];
            if (browse(hw, "ATAK iconsets (*.zip)\0*.zip\0All files\0*.*\0", f, sizeof f)) {
                int len;
                unsigned char *d = read_file(f, &len);
                if (d && iconset_import(d, len, m2)) sprintf(t, "Imported %s", m2);
                else sprintf(t, "Could not import %.200s: %s", f, d ? m2 : "cannot read file");
                free(d);
                chat_add(APP_NAME, "", t);
                map_invalidate();
            }
            break; }
        case IDM_MAPIMG:
            if (DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_MAPIMG), hw, (DLGPROC)MapImgProc) == IDOK) {
                cfg_save();
                map_load_image();
                if (cfg.mapimg[0] && !map_image_loaded())
                    MessageBoxA(hw, "Could not load that bitmap. Use a .BMP small enough for this PC's memory.", APP_NAME, MB_ICONEXCLAMATION);
                else if (map_image_loaded()) map_set_center((cfg.mapN + cfg.mapS) / 2, (cfg.mapW + cfg.mapE) / 2);
                map_invalidate();
            }
            break;
        case IDM_CLEARCHAT: SendMessageA(hChatList, LB_RESETCONTENT, 0, 0); break;
        case IDM_ABOUT: DialogBoxParamA(hInst, MAKEINTRESOURCEA(IDD_ABOUT), hw, AboutProc, 0); break;
        case IDM_EXIT: DestroyWindow(hw); break;
        default: {
            int id = LOWORD(wp);
            if (id >= IDM_DROP_ME_BASE && id < IDM_DROP_ME_BASE + 6) {
                double lat, lon; const char *how;
                my_pos(&lat, &lon, &how);
                drop_marker(lat, lon, DROPTYPES[id - IDM_DROP_ME_BASE], NULL);
            } else if (id >= IDM_DROP_CTR_BASE && id < IDM_DROP_CTR_BASE + 6) {
                double lat, lon;
                map_get_center(&lat, &lon);
                drop_marker(lat, lon, DROPTYPES[id - IDM_DROP_CTR_BASE], NULL);
            }
        }
        }
        return 0;
    case WM_DESTROY:
        cfg_save();
        markers_save();
        shapes_save();
        radio_stop();
        mesht_stop();
        aa_stop();
        diag("exit");
        net_stop();
        tiles_stop();
        gps_stop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hw, m, wp, lp);
}

/* ---- About box and startup splash (logo art, night version in night mode) ---- */
static HBITMAP logo_load(void)
{
    return (HBITMAP)LoadImageA(hInst, MAKEINTRESOURCEA(cfg.night ? IDB_LOGON : IDB_LOGO), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
}

static BOOL CALLBACK AboutProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static HBITMAP bmp;
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        char t[700];
        bmp = logo_load();
        if (bmp) SendDlgItemMessageA(dlg, IDC_ABOUTLOGO, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)bmp);
        sprintf(t, APP_TITLE " " APP_VER "\nA TAK client for Windows XP.\n\nUID: %s\nSettings: %s\nIconsets loaded: %d\n\n"
                   "Mesh SA 239.2.3.1:6969, chat 224.10.10.1:17012, direct messages TCP %d.\n"
                   "Maps: USGS The National Map (public domain).\n"
                   "Road data and directions: (c) OpenStreetMap contributors (ODbL).\n"
                   "Includes BearSSL (MIT) and stb_image (public domain).",
                cfg.uid, iniPath, iconset_count(), DM_PORT);
        SetDlgItemTextA(dlg, IDC_ABOUTTXT, t);
        return TRUE; }
    case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
        if (cfg.night) {
            SetTextColor((HDC)wp, RGB(255, 70, 70));
            SetBkColor((HDC)wp, RGB(0, 0, 0));
            return (BOOL)(INT_PTR)brNight;
        }
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) EndDialog(dlg, 0);
        return TRUE;
    case WM_DESTROY:
        if (bmp) { DeleteObject(bmp); bmp = NULL; }
        return FALSE;
    }
    return FALSE;
}

static HBITMAP splashBmp;
static LRESULT CALLBACK SplashProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps), mdc = CreateCompatibleDC(dc);
        BITMAP bm; RECT r; HGDIOBJ old;
        GetObjectA(splashBmp, sizeof bm, &bm);
        GetClientRect(w, &r);
        FillRect(dc, &r, (HBRUSH)GetStockObject(cfg.night ? BLACK_BRUSH : LTGRAY_BRUSH));
        old = SelectObject(mdc, splashBmp);
        BitBlt(dc, 8, 8, bm.bmWidth, bm.bmHeight, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, old); DeleteDC(mdc);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, cfg.night ? RGB(200, 40, 40) : RGB(0, 0, 0));
        r.top = bm.bmHeight + 10;
        DrawTextA(dc, APP_TITLE " " APP_VER, -1, &r, DT_CENTER | DT_SINGLELINE | DT_TOP);
        EndPaint(w, &ps);
        return 0; }
    case WM_TIMER: case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_KEYDOWN:
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        KillTimer(w, 1);
        if (splashBmp) { DeleteObject(splashBmp); splashBmp = NULL; }
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void splash_show(HWND owner)
{
    WNDCLASSA sc; BITMAP bm; HWND w; int cw, ch;
    splashBmp = logo_load();
    if (!splashBmp) return;
    memset(&sc, 0, sizeof sc);
    sc.lpfnWndProc = SplashProc; sc.hInstance = hInst;
    sc.hCursor = LoadCursorA(NULL, IDC_ARROW); sc.lpszClassName = "TAKXPSplash";
    RegisterClassA(&sc);
    GetObjectA(splashBmp, sizeof bm, &bm);
    cw = bm.bmWidth + 16 + 2; ch = bm.bmHeight + 34 + 2;
    w = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "TAKXPSplash", "", WS_POPUP | WS_BORDER,
                        (GetSystemMetrics(SM_CXSCREEN) - cw) / 2, (GetSystemMetrics(SM_CYSCREEN) - ch) / 2,
                        cw, ch, owner, NULL, hInst, NULL);
    if (!w) { DeleteObject(splashBmp); splashBmp = NULL; return; }
    ShowWindow(w, SW_SHOWNOACTIVATE);
    UpdateWindow(w);
    SetTimer(w, 1, 1500, NULL);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    WNDCLASSA wc;
    MSG msg;
    HWND hw;
    (void)hp; (void)cmd; (void)show;
    hInst = hi;
    srand(GetTickCount());
    InitCommonControls();
    if (!conn_global_init()) {
        MessageBoxA(NULL, APP_TITLE " needs Winsock 2.", APP_NAME, MB_ICONSTOP);
        return 1;
    }
    cfg_load();
    diag_start();
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hi;
    wc.hIcon = LoadIconA(hi, MAKEINTRESOURCEA(IDI_APP));
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszMenuName = MAKEINTRESOURCEA(IDM_MAIN);
    wc.lpszClassName = "TAKXPMain";
    RegisterClassA(&wc);
    map_register(hi);
    hw = CreateWindowExA(0, "TAKXPMain", APP_TITLE " - " APP_VER, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, 800, 580, NULL, NULL, hi, NULL);
    if (!hw) return 1;
    ShowWindow(hw, SW_SHOWMAXIMIZED);
    UpdateWindow(hw);
    SendMessageA(hw, WM_SETICON, ICON_SMALL,
                 (LPARAM)LoadImageA(hi, MAKEINTRESOURCEA(IDI_APP), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    splash_show(hw);
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    WSACleanup();
    return (int)msg.wParam;
}

void __stdcall TakEntry(void)
{
    ExitProcess((UINT)WinMain(GetModuleHandleA(NULL), NULL, GetCommandLineA(), SW_SHOWDEFAULT));
}
