/* TAK98 - TAK Server data packages: browse /Marti/sync/search, download /content, accept sent packages */
#include "takxp.h"

typedef struct {
    int kind;                         /* 0 search, 1 download, 2 upload */
    char url[520], sha[72], name[160];
    unsigned char *body;
    int blen;
    char ctype[100];
    int tls, verifyName, insecure;
    char ca[MAX_PATH], cert[MAX_PATH], key[MAX_PATH];
} JOB;

typedef struct {
    int kind, status;
    char err[160], sha[72], name[160];
    unsigned char *data;
    int len;
} JOBRES;

#define MAXPKG 200
static PKGINFO pk[MAXPKG];
static int npk;
static HWND hDlg;
static int busy;
static EVT offers[8];
static int noffers;

static void api_base(char *out)
{
    sprintf(out, "%s://%s:%d", cfg.apiTls ? "https" : "http", cfg.host, cfg.apiPort);
}

/* server-issued /Marti URLs go to the server we are configured for (its own hostname may not resolve here) */
static void fix_url(const char *in, char *out, int n)
{
    int tls, port;
    char host[128], path[400];
    if (url_split(in, &tls, host, sizeof host, &port, path, sizeof path) && !strncmp(path, "/Marti/", 7) && cfg.host[0]) {
        char base[200];
        api_base(base);
        _snprintf(out, n, "%s%s", base, path);
        out[n - 1] = 0;
    } else scopy(out, in, n);
}

static DWORD WINAPI job_thread(LPVOID p)
{
    JOB *j = (JOB *)p;
    JOBRES *r = (JOBRES *)calloc(1, sizeof(JOBRES));
    char host[128], path[400];
    int tls, port, ka;
    CONN *c;
    CONNOPT o;
    if (!r) { free(j); return 0; }
    r->kind = j->kind;
    scopy(r->sha, j->sha, sizeof r->sha);
    scopy(r->name, j->name, sizeof r->name);
    if (!url_split(j->url, &tls, host, sizeof host, &port, path, sizeof path)) {
        strcpy(r->err, "bad URL");
    } else {
        memset(&o, 0, sizeof o);
        o.tls = tls;
        o.verifyName = j->verifyName;
        o.insecure = j->insecure;
        if (tls) { o.caFile = j->ca; o.certFile = j->cert; o.keyFile = j->key; }
        o.connectTimeoutMs = 15000;
        c = conn_open(host, port, &o, r->err, sizeof r->err);
        if (c) {
            if (j->kind == 2) {
                r->status = http_request(c, "POST", host, path, j->ctype, j->body, j->blen, &r->data, &r->len, &ka);
                if (r->status < 0) strcpy(r->err, "upload failed");
            } else {
                r->status = http_get(c, host, path, &r->data, &r->len, &ka);
                if (r->status < 0) strcpy(r->err, "download failed");
            }
            conn_close(c);
        }
    }
    if (!PostMessageA(hMain, WM_FETCH_DONE, 0, (LPARAM)r)) { free(r->data); free(r); }
    free(j->body);
    free(j);
    return 0;
}

static int start_job2(int kind, const char *url, const char *sha, const char *name,
                      unsigned char *body, int blen, const char *ctype);
static int start_job(int kind, const char *url, const char *sha, const char *name)
{ return start_job2(kind, url, sha, name, NULL, 0, NULL); }

static int start_job2(int kind, const char *url, const char *sha, const char *name,
                      unsigned char *body, int blen, const char *ctype)
{
    JOB *j = (JOB *)calloc(1, sizeof(JOB));
    DWORD id;
    HANDLE h;
    if (!j) return 0;
    j->kind = kind;
    scopy(j->url, url, sizeof j->url);
    if (sha) scopy(j->sha, sha, sizeof j->sha);
    if (name) scopy(j->name, name, sizeof j->name);
    j->body = body; j->blen = blen;
    if (ctype) scopy(j->ctype, ctype, sizeof j->ctype);
    j->verifyName = cfg.verifyName;
    j->insecure = cfg.insecure;
    scopy(j->ca, cfg.caFile, sizeof j->ca);
    scopy(j->cert, cfg.certFile, sizeof j->cert);
    scopy(j->key, cfg.keyFile, sizeof j->key);
    h = CreateThread(NULL, 0, job_thread, j, 0, &id);
    if (!h) { free(j->body); free(j); return 0; }
    CloseHandle(h);
    return 1;
}

static void dlg_status(const char *s) { if (hDlg) SetDlgItemTextA(hDlg, IDC_PKGSTATUS, s); }

static void fmt_size(long n, char *out)
{
    if (n >= 1048576) sprintf(out, "%.1f MB", n / 1048576.0);
    else if (n >= 1024) sprintf(out, "%ld KB", n / 1024);
    else sprintf(out, "%ld B", n);
}

static void fill_list(void)
{
    HWND lv;
    int i;
    if (!hDlg) return;
    lv = GetDlgItem(hDlg, IDC_PKGLIST);
    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
    for (i = 0; i < npk; i++) {
        LVITEMA it;
        char sz[24], date[24];
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = i;
        it.pszText = pk[i].name[0] ? pk[i].name : pk[i].hash;
        it.lParam = i;
        SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
        fmt_size(pk[i].size, sz);
        scopy(date, pk[i].date, 17);
        if (date[10] == 'T') date[10] = ' ';
        memset(&it, 0, sizeof it);
        it.iSubItem = 1; it.pszText = sz;
        SendMessageA(lv, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        it.iSubItem = 2; it.pszText = pk[i].user;
        SendMessageA(lv, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        it.iSubItem = 3; it.pszText = date;
        SendMessageA(lv, LVM_SETITEMTEXTA, i, (LPARAM)&it);
    }
}

static void refresh(void)
{
    char url[300], base[200];
    if (!cfg.host[0]) { dlg_status("Set the server host in File > Settings first."); return; }
    api_base(base);
    sprintf(url, "%s/Marti/sync/search?keywords=missionpackage&tool=public", base);
    if (start_job(0, url, NULL, NULL)) { busy = 1; dlg_status("Asking the server for its data packages..."); }
}

static void safe_filename(const char *in, char *out, int n)
{
    int i, k = 0;
    for (i = 0; in[i] && k < n - 5; i++) {
        char c = in[i];
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
        out[k++] = c;
    }
    out[k] = 0;
    if (!k) strcpy(out, "package");
    if (k < 4 || lstrcmpiA(out + k - 4, ".zip")) strcat(out, ".zip");
}

/* ---------------- sending packages ---------------- */
static struct {
    char sha[72], file[MAX_PATH * 2], name[160];
    long size;
    int nrec;
    char recUid[24][96], recCs[24][48];
} up;

static int build_fileshare(char *out, int max, const char *url, const char *file, const char *name,
                           const char *sha, long size, const char *toCs)
{
    char t[32], s[32], g[40], g2[40], cs[128], f[300], nm[200], u[700], dest[200] = "";
    double lat, lon;
    const char *how;
    my_pos(&lat, &lon, &how);
    iso_now(t, 0); iso_now(s, 600);
    make_guid(g); make_guid(g2);
    xesc(cfg.callsign, cs, sizeof cs);
    xesc(file, f, sizeof f);
    xesc(name, nm, sizeof nm);
    xesc(url, u, sizeof u);
    if (toCs) { char d[100]; xesc(toCs, d, sizeof d); sprintf(dest, "<marti><dest callsign=\"%s\"/></marti>", d); }
    return _snprintf(out, max,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"b-f-t-r\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-e\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
        "<detail><fileshare filename=\"%s\" senderUrl=\"%s\" sizeInBytes=\"%ld\" sha256=\"%s\" "
        "senderUid=\"%s\" senderCallsign=\"%s\" name=\"%s\"/>"
        "<ackrequest uid=\"%s\" ackrequested=\"true\" tag=\"%s\"/>%s</detail></event>",
        g, t, t, s, lat, lon, f, u, size, sha, cfg.uid, cs, nm, g2, nm, dest);
}

static void upload_done(JOBRES *r)
{
    char t[300], url[400], base[200], fn[200];
    static char buf[4096];
    int i, n;
    if (r->status != 200 && r->status != 201) {
        if (r->status > 0) sprintf(t, "Upload of \"%.80s\" failed: HTTP %d", up.name, r->status);
        else sprintf(t, "Upload of \"%.80s\" failed: %.150s", up.name, r->err);
        chat_add(APP_NAME, "", t);
        diag("%s", t);
        return;
    }
    api_base(base);
    sprintf(url, "%s/Marti/sync/content?hash=%s", base, up.sha);
    sprintf(fn, "%.150s.zip", up.name);
    for (i = 0; i < up.nrec; i++) {
        n = build_fileshare(buf, sizeof buf, url, fn, up.name, up.sha, up.size, up.recCs[i]);
        if (n > 0) stream_send(buf, n);
    }
    sprintf(t, "Package \"%.80s\" uploaded to the server%s.", up.name, up.nrec ? " and sent" : "");
    chat_add(APP_NAME, "", t);
    diag("%s (%d recipients)", t, up.nrec);
}

static int ownMarkers(void) { int i, n = 0; for (i = 0; i < ncon; i++) if (con[i].own) n++; return n; }
static int ownShapes(void) { int i, n = 0; for (i = 0; i < nshapes; i++) if (shapes[i].own) n++; return n; }

static BOOL CALLBACK SendProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static int seq;
    int i;
    char t[300];
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        sprintf(t, "%s package %d", cfg.callsign, ++seq);
        SetDlgItemTextA(dlg, IDC_SPNAME, t);
        sprintf(t, "My markers (%d)", ownMarkers());
        SetDlgItemTextA(dlg, IDC_SPMARKERS, t);
        CheckDlgButton(dlg, IDC_SPMARKERS, ownMarkers() ? BST_CHECKED : BST_UNCHECKED);
        sprintf(t, "My drawings (%d)", ownShapes());
        SetDlgItemTextA(dlg, IDC_SPSHAPES, t);
        CheckDlgButton(dlg, IDC_SPSHAPES, ownShapes() ? BST_CHECKED : BST_UNCHECKED);
        for (i = 0; i < ncon; i++) {
            CONTACT *c = &con[i];
            int idx;
            if (strncmp(c->type, "a-f-G-U-C", 9) || c->own || c->via == 'I' || c->via == 'R') continue;
            sprintf(t, "%.40s  (%s)", c->cs, c->via == 'S' ? "server" : "mesh");
            idx = (int)SendDlgItemMessageA(dlg, IDC_SPRECIP, LB_ADDSTRING, 0, (LPARAM)t);
            SendDlgItemMessageA(dlg, IDC_SPRECIP, LB_SETITEMDATA, idx, (LPARAM)i);
        }
        CheckDlgButton(dlg, IDC_SPSERVER, (cfg.tcp && cfg.host[0]) ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(dlg, IDC_SPSERVER), cfg.tcp && cfg.host[0]);
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_SPBROWSE: {
            OPENFILENAMEA of;
            char f[MAX_PATH] = "";
            memset(&of, 0, sizeof of);
            of.lStructSize = sizeof of; of.hwndOwner = dlg;
            of.lpstrFilter = "All files\0*.*\0";
            of.lpstrFile = f; of.nMaxFile = sizeof f;
            of.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameA(&of)) SetDlgItemTextA(dlg, IDC_SPFILE, f);
            return TRUE; }
        case IDOK: {
            static char cot[16384];
            ZIPW z;
            char name[160], file[MAX_PATH], g[40], man[16384], path[MAX_PATH * 2], fn[200], dir[MAX_PATH + 32];
            unsigned char *zipd;
            int zlen, sel[64], nsel, k, items = 0, toServer, mo = 0;
            HANDLE h;
            DWORD w;
            GetDlgItemTextA(dlg, IDC_SPNAME, name, sizeof name);
            GetDlgItemTextA(dlg, IDC_SPFILE, file, sizeof file);
            if (!name[0]) { MessageBoxA(dlg, "Give the package a name.", APP_NAME, MB_ICONEXCLAMATION); return TRUE; }
            nsel = (int)SendDlgItemMessageA(dlg, IDC_SPRECIP, LB_GETSELITEMS, 64, (LPARAM)sel);
            if (nsel < 0) nsel = 0;
            toServer = IsDlgButtonChecked(dlg, IDC_SPSERVER) == BST_CHECKED;
            memset(&z, 0, sizeof z);
            make_guid(g);
            {
                char nmx[400];
                xesc(name, nmx, sizeof nmx);
                mo = sprintf(man, "<MissionPackageManifest version=\"2\"><Configuration>"
                                  "<Parameter name=\"uid\" value=\"%s\"/><Parameter name=\"name\" value=\"%s\"/>"
                                  "</Configuration><Contents>", g, nmx);
            }
            if (IsDlgButtonChecked(dlg, IDC_SPMARKERS) == BST_CHECKED)
                for (k = 0; k < ncon; k++) if (con[k].own) {
                    int n = build_marker_pub(cot, &con[k]);
                    sprintf(fn, "%.90s/%.90s.cot", con[k].uid, con[k].uid);
                    zipw_add(&z, fn, (unsigned char *)cot, n);
                    if (mo < (int)sizeof man - 400)
                        mo += _snprintf(man + mo, sizeof man - mo, "<Content ignore=\"false\" zipEntry=\"%s\"><Parameter name=\"uid\" value=\"%s\"/></Content>", fn, con[k].uid);
                    items++;
                }
            if (IsDlgButtonChecked(dlg, IDC_SPSHAPES) == BST_CHECKED)
                for (k = 0; k < nshapes; k++) if (shapes[k].own) {
                    int n = build_shape(cot, sizeof cot, &shapes[k]);
                    if (n <= 0) continue;
                    sprintf(fn, "%.90s/%.90s.cot", shapes[k].uid, shapes[k].uid);
                    zipw_add(&z, fn, (unsigned char *)cot, n);
                    if (mo < (int)sizeof man - 400)
                        mo += _snprintf(man + mo, sizeof man - mo, "<Content ignore=\"false\" zipEntry=\"%s\"><Parameter name=\"uid\" value=\"%s\"/></Content>", fn, shapes[k].uid);
                    items++;
                }
            if (file[0]) {
                int fl;
                unsigned char *fd = read_file(file, &fl);
                const char *bn = strrchr(file, '\\');
                bn = bn ? bn + 1 : file;
                if (!fd) { MessageBoxA(dlg, "That file cannot be read.", APP_NAME, MB_ICONEXCLAMATION); free(zipw_finish(&z, &zlen)); return TRUE; }
                if (fl > 16 * 1024 * 1024) { free(fd); MessageBoxA(dlg, "That file is over 16 MB - too big to send from here.", APP_NAME, MB_ICONEXCLAMATION); free(zipw_finish(&z, &zlen)); return TRUE; }
                zipw_add(&z, bn, fd, fl);
                if (mo < (int)sizeof man - 400) mo += _snprintf(man + mo, sizeof man - mo, "<Content ignore=\"false\" zipEntry=\"%.200s\"/>", bn);
                free(fd);
                items++;
            }
            if (!items) { MessageBoxA(dlg, "Nothing to send: tick your markers or drawings, or add a file.", APP_NAME, MB_ICONEXCLAMATION); free(zipw_finish(&z, &zlen)); return TRUE; }
            if (!nsel && !toServer) { MessageBoxA(dlg, "Pick who gets it, or tick \"Put it on the server\".", APP_NAME, MB_ICONEXCLAMATION); free(zipw_finish(&z, &zlen)); return TRUE; }
            mo += sprintf(man + mo, "</Contents></MissionPackageManifest>");
            zipw_add(&z, "MANIFEST/manifest.xml", (unsigned char *)man, mo);
            zipd = zipw_finish(&z, &zlen);
            if (!zipd) return TRUE;
            sprintf(dir, "%sPACKAGES", exeDir);
            CreateDirectoryA(dir, NULL);
            safe_filename(name, fn, sizeof fn);
            sprintf(path, "%s\\%s", dir, fn);
            h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h != INVALID_HANDLE_VALUE) { WriteFile(h, zipd, zlen, &w, NULL); CloseHandle(h); }
            memset(&up, 0, sizeof up);
            sha256_hex(zipd, zlen, up.sha);
            scopy(up.name, name, sizeof up.name);
            scopy(up.file, path, sizeof up.file);
            up.size = zlen;
            httpd_register(up.sha, path);
            /* mesh recipients: straight to them, they fetch from our package server */
            {
                int meshSent = 0;
                for (k = 0; k < nsel; k++) {
                    int ci = (int)SendDlgItemMessageA(dlg, IDC_SPRECIP, LB_GETITEMDATA, sel[k], 0);
                    if (ci < 0 || ci >= ncon) continue;
                    if (con[ci].via == 'S') {
                        if (up.nrec < 24) { scopy(up.recUid[up.nrec], con[ci].uid, 96); scopy(up.recCs[up.nrec], con[ci].cs, 48); up.nrec++; }
                    } else if (con[ci].endpoint[0] && con[ci].endpoint[0] != '*' && myIp[0]) {
                        static char fs[4096];
                        char url[200];
                        int n;
                        sprintf(url, "http://%s:%d/getfile?hash=%s", myIp, cfg.pkgPort, up.sha);
                        n = build_fileshare(fs, sizeof fs, url, fn, name, up.sha, up.size, NULL);
                        if (n > 0) { dm_send(con[ci].endpoint, fs, n); meshSent++; }
                    }
                }
                if (meshSent) { sprintf(t, "Package \"%.80s\" offered to %d mesh user(s).", name, meshSent); chat_add(APP_NAME, "", t); }
            }
            if (up.nrec || toServer) {
                char url[800], base[200], ctype[100], bnd[48], hdr[600], efn[600];
                unsigned char *body;
                int hl, bl;
                if (!cfg.host[0]) { chat_add(APP_NAME, "", "No server set - package not uploaded."); free(zipd); EndDialog(dlg, IDOK); return TRUE; }
                api_base(base);
                {
                    int o = 0;
                    for (k = 0; fn[k] && o < (int)sizeof efn - 4; k++) {
                        unsigned char ch = (unsigned char)fn[k];
                        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')
                            efn[o++] = (char)ch;
                        else o += sprintf(efn + o, "%%%02X", ch);
                    }
                    efn[o] = 0;
                }
                _snprintf(url, sizeof url, "%s/Marti/sync/missionupload?hash=%s&filename=%s&creatorUid=%s", base, up.sha, efn, cfg.uid);
                url[sizeof url - 1] = 0;
                sprintf(bnd, "TAKXP-%08lx%08lx", (unsigned long)rand() * 65536UL + rand(), (unsigned long)GetTickCount());
                sprintf(ctype, "multipart/form-data; boundary=%s", bnd);
                hl = sprintf(hdr, "--%s\r\nContent-Disposition: form-data; name=\"assetfile\"; filename=\"%s\"\r\n"
                                  "Content-Type: application/x-zip-compressed\r\n\r\n", bnd, fn);
                bl = hl + zlen + (int)strlen(bnd) + 8;
                body = (unsigned char *)malloc(bl + 1);
                if (body) {
                    memcpy(body, hdr, hl);
                    memcpy(body + hl, zipd, zlen);
                    bl = hl + zlen + sprintf((char *)body + hl + zlen, "\r\n--%s--\r\n", bnd);
                    if (start_job2(2, url, up.sha, name, body, bl, ctype)) chat_add(APP_NAME, "", "Uploading package to the server...");
                    else free(body);
                }
            }
            free(zipd);
            EndDialog(dlg, IDOK);
            return TRUE; }
        case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
        }
    }
    return FALSE;
}

void pkgs_send_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_SENDPKG), owner, (DLGPROC)SendProc);
}

void pkgs_on_fetch(LPARAM lp)
{
    JOBRES *r = (JOBRES *)lp;
    char t[400];
    if (r->kind == 2) { upload_done(r); free(r->data); free(r); return; }
    if (r->kind == 0) {
        busy = 0;
        if (r->status == 200 && r->data) {
            npk = parse_pkg_search((char *)r->data, pk, MAXPKG);
            if (npk < 0) { npk = 0; dlg_status("The server's answer was not understood."); }
            else { sprintf(t, "%d data package(s) on the server.", npk); dlg_status(t); }
            fill_list();
        } else {
            if (r->status > 0) sprintf(t, "Server answered HTTP %d (check the API port and that your certificate is allowed).", r->status);
            else sprintf(t, "Could not reach the server API: %.150s", r->err);
            dlg_status(t);
        }
    } else {
        busy = 0;
        if (r->status == 200 && r->data && r->len > 0) {
            char hex[65];
            sha256_hex(r->data, r->len, hex);
            if (r->sha[0] && lstrcmpiA(hex, r->sha)) {
                sprintf(t, "Package \"%.80s\" failed its SHA-256 check - not imported.", r->name);
                chat_add(APP_NAME, "", t);
                dlg_status(t);
            } else {
                char dir[MAX_PATH + 32], file[MAX_PATH * 2], fn[128], msg[200];
                HANDLE h;
                DWORD w;
                int n;
                sprintf(dir, "%sPACKAGES", exeDir);
                CreateDirectoryA(dir, NULL);
                safe_filename(r->name, fn, sizeof fn);
                sprintf(file, "%s\\%s", dir, fn);
                h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                if (h != INVALID_HANDLE_VALUE) { WriteFile(h, r->data, r->len, &w, NULL); CloseHandle(h); }
                n = import_any(file, 1, msg);
                sprintf(t, "Package \"%.80s\": %s", r->name, n > 0 ? msg : (n == 0 ? "saved in PACKAGES, nothing TAK XP can show" : msg));
                chat_add(APP_NAME, "", t);
                dlg_status(t);
                ui_refresh_soon();
            }
        } else {
            if (r->status > 0) sprintf(t, "Package \"%.80s\" download failed: HTTP %d", r->name, r->status);
            else sprintf(t, "Package \"%.80s\" download failed: %.120s", r->name, r->err);
            chat_add(APP_NAME, "", t);
            dlg_status(t);
        }
    }
    free(r->data);
    free(r);
}

static void download_sel(void)
{
    int sel = (int)SendDlgItemMessageA(hDlg, IDC_PKGLIST, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    char url[400], base[200], t[200];
    if (sel < 0 || sel >= npk) { dlg_status("Pick a package first."); return; }
    api_base(base);
    sprintf(url, "%s/Marti/sync/content?hash=%s", base, pk[sel].hash);
    if (start_job(1, url, pk[sel].hash, pk[sel].name[0] ? pk[sel].name : pk[sel].hash)) {
        busy = 1;
        sprintf(t, "Downloading \"%.80s\"...", pk[sel].name);
        dlg_status(t);
    }
}

static BOOL CALLBACK PkgProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    static const char *hdr[] = { "Name", "Size", "From", "Date (UTC)" };
    static const int wid[] = { 180, 60, 90, 100 };
    int i;
    switch (m) {
    case WM_INITDIALOG: {
        LVCOLUMNA col;
        HWND lv = GetDlgItem(dlg, IDC_PKGLIST);
        hDlg = dlg;
        SendMessageA(lv, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
        for (i = 0; i < 4; i++) {
            memset(&col, 0, sizeof col);
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            col.cx = wid[i];
            col.pszText = (char *)hdr[i];
            col.iSubItem = i;
            SendMessageA(lv, LVM_INSERTCOLUMNA, i, (LPARAM)&col);
        }
        fill_list();
        refresh();
        return TRUE; }
    case WM_NOTIFY:
        if (((NMHDR *)lp)->idFrom == IDC_PKGLIST && ((NMHDR *)lp)->code == NM_DBLCLK) download_sel();
        break;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_PKGREFRESH: refresh(); return TRUE;
        case IDC_PKGGET: download_sel(); return TRUE;
        case IDCANCEL: hDlg = NULL; EndDialog(dlg, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}

void pkgs_dialog(HWND owner)
{
    DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_PKGS), owner, (DLGPROC)PkgProc);
    hDlg = NULL;
}

/* someone sent us a package (b-f-t-r); ask outside the network handler */
void pkgs_offer(const EVT *e)
{
    int i;
    if (!e->fsUrl[0]) return;
    for (i = 0; i < noffers; i++) if (!strcmp(offers[i].uid, e->uid)) return;
    if (noffers == 8) return;
    offers[noffers++] = *e;
    PostMessageA(hMain, WM_PKG_OFFER, 0, 0);
}

void pkgs_on_offer(void)
{
    static int showing;
    EVT e;
    char t[400], sz[24], url[520];
    const char *nm;
    if (showing || noffers == 0) return;
    e = offers[0];
    memmove(offers, offers + 1, (noffers - 1) * sizeof(EVT));
    noffers--;
    nm = e.fsName[0] ? e.fsName : e.fsFile;
    fmt_size(e.fsSize, sz);
    alert_sound(A_PKG);
    sprintf(t, "%.40s sent you a data package:\n\n  %.100s  (%s)\n\nDownload and import it now?",
            e.fsFrom[0] ? e.fsFrom : "Someone", nm, sz);
    showing = 1;
    if (MessageBoxA(hMain, t, APP_TITLE " - Data package", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        fix_url(e.fsUrl, url, sizeof url);
        if (start_job(1, url, e.fsSha, e.fsFile[0] ? e.fsFile : nm))
            chat_add(APP_NAME, "", "Downloading data package...");
    } else {
        sprintf(t, "Declined data package \"%.80s\".", nm);
        chat_add(APP_NAME, "", t);
    }
    showing = 0;
    if (noffers) PostMessageA(hMain, WM_PKG_OFFER, 0, 0);
}
