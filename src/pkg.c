/* TAK98 - parse TAK Server /Marti/sync/search JSON (portable, no JSON library) */
#include "portable.h"

/* skip a JSON string starting at the opening quote; returns pointer after closing quote */
static const char *skip_str(const char *p, const char *end)
{
    p++;
    while (p < end && *p != '"') { if (*p == '\\' && p + 1 < end) p++; p++; }
    return p < end ? p + 1 : end;
}

/* find the matching close of { or [ starting at p */
static const char *match_close(const char *p, const char *end)
{
    int depth = 0;
    while (p < end) {
        if (*p == '"') { p = skip_str(p, end); continue; }
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') { if (--depth == 0) return p; }
        p++;
    }
    return NULL;
}

/* value of "key" at the top level of object [o, oe) */
static const char *find_key(const char *o, const char *oe, const char *key)
{
    size_t kl = strlen(key);
    const char *p = o + 1;
    int depth = 0;
    while (p < oe) {
        if (*p == '"') {
            const char *s = p + 1, *e = skip_str(p, oe);
            if (depth == 0 && (size_t)(e - 1 - s) == kl && !strncmp(s, key, kl)) {
                const char *v = e;
                while (v < oe && (*v == ' ' || *v == ':' || *v == '\t' || *v == '\r' || *v == '\n')) v++;
                return v;
            }
            p = e;
            continue;
        }
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') depth--;
        p++;
    }
    return NULL;
}

static void get_str(const char *o, const char *oe, const char *key, char *out, int n)
{
    const char *v = find_key(o, oe, key);
    int i = 0;
    out[0] = 0;
    if (!v || *v != '"') return;
    v++;
    while (v < oe && *v != '"' && i < n - 1) {
        if (*v == '\\' && v + 1 < oe) {
            v++;
            if (*v == 'n') out[i++] = ' ';
            else if (*v == 'u' && v + 4 < oe) { out[i++] = '?'; v += 4; }
            else out[i++] = *v;
            v++;
            continue;
        }
        out[i++] = *v++;
    }
    out[i] = 0;
}

int parse_pkg_search(const char *json, PKGINFO *out, int max)
{
    const char *end = json + strlen(json), *r, *arr, *arrEnd, *p;
    int n = 0;
    r = strstr(json, "\"results\"");
    if (!r) return -1;
    arr = strchr(r, '[');
    if (!arr) return -1;
    arrEnd = match_close(arr, end);
    if (!arrEnd) return -1;
    p = arr + 1;
    while (p < arrEnd && n < max) {
        const char *oe, *v;
        if (*p != '{') { p++; continue; }
        oe = match_close(p, arrEnd + 1);
        if (!oe) break;
        memset(&out[n], 0, sizeof out[n]);
        get_str(p, oe, "Name", out[n].name, sizeof out[n].name);
        get_str(p, oe, "Hash", out[n].hash, sizeof out[n].hash);
        get_str(p, oe, "SubmissionUser", out[n].user, sizeof out[n].user);
        get_str(p, oe, "SubmissionDateTime", out[n].date, sizeof out[n].date);
        get_str(p, oe, "MIMEType", out[n].mime, sizeof out[n].mime);
        v = find_key(p, oe, "Size");
        if (v) out[n].size = (long)pdouble(v, NULL);
        if (out[n].hash[0]) n++;
        p = oe + 1;
    }
    return n;
}

/* ---------- channels (TAK Server groups) ---------- */
/* Each group comes once per direction (IN and OUT). We keep the server's own JSON object so the PUT
   sends back exactly what the server gave us, with only "active" changed. */
int parse_groups(const char *json, CHANINFO *out, int max)
{
    const char *end = json + strlen(json), *r, *arr, *arrEnd, *p;
    int n = 0;
    r = strstr(json, "\"data\"");
    arr = r ? strchr(r, '[') : (json[0] == '[' ? json : NULL);
    if (!arr) return -1;
    arrEnd = match_close(arr, end);
    if (!arrEnd) return -1;
    p = arr + 1;
    while (p < arrEnd && n < max) {
        const char *oe, *v;
        char dir[8];
        if (*p != '{') { p++; continue; }
        oe = match_close(p, arrEnd + 1);
        if (!oe) break;
        memset(&out[n], 0, sizeof out[n]);
        get_str(p, oe, "name", out[n].name, sizeof out[n].name);
        get_str(p, oe, "description", out[n].desc, sizeof out[n].desc);
        get_str(p, oe, "direction", dir, sizeof dir);
        out[n].out = strcmp(dir, "IN") != 0;
        v = find_key(p, oe, "active");
        out[n].active = v && !strncmp(v, "true", 4);
        if (out[n].name[0] && oe - p + 1 < (int)sizeof out[n].raw) {
            memcpy(out[n].raw, p, oe - p + 1);
            out[n].raw[oe - p + 1] = 0;
            n++;
        }
        p = oe + 1;
    }
    return n;
}

int build_groups_put(const CHANINFO *g, int n, char *out, int outn)
{
    int i, len = 0;
    if (outn < 3) return -1;
    out[len++] = '[';
    for (i = 0; i < n; i++) {
        const char *o = g[i].raw, *oe = o + strlen(o) - 1, *v = find_key(o, oe, "active");
        const char *val = g[i].active ? "true" : "false";
        int need;
        if (i) { if (len + 1 >= outn) return -1; out[len++] = ','; }
        if (v && (!strncmp(v, "true", 4) || !strncmp(v, "false", 5))) {
            int pre = (int)(v - o), old = !strncmp(v, "true", 4) ? 4 : 5;
            need = (int)strlen(o) - old + (int)strlen(val);
            if (len + need >= outn) return -1;
            memcpy(out + len, o, pre); len += pre;
            memcpy(out + len, val, strlen(val)); len += (int)strlen(val);
            strcpy(out + len, v + old); len += (int)strlen(v + old);
        } else {                                   /* no "active" key: add one before the closing brace */
            need = (int)strlen(o) + 16;
            if (len + need >= outn) return -1;
            memcpy(out + len, o, oe - o); len += (int)(oe - o);
            len += sprintf(out + len, "%s\"active\":%s}", oe > o + 1 ? "," : "", val);
        }
    }
    if (len + 2 > outn) return -1;
    out[len++] = ']';
    out[len] = 0;
    return len;
}

/* ---------- Data Sync missions ---------- */
static int arr_count(const char *o, const char *oe, const char *key)
{
    const char *v = find_key(o, oe, key), *ve, *p;
    int n = 0;
    if (!v || *v != '[') return 0;
    ve = match_close(v, oe + 1);
    if (!ve) return 0;
    for (p = v + 1; p < ve; p++) {
        if (*p == '"') { p = skip_str(p, ve) - 1; if (p[0] == '"') n++; continue; }   /* uid strings (older servers) */
        if (*p == '{') { const char *e = match_close(p, ve + 1); if (!e) break; n++; p = e; }
    }
    return n;
}

/* {"data":[{"name":..,"description":..,"creatorUid":..,"tool":..,"uids":[..],"contents":[..]}]} */
int parse_missions(const char *json, MISSIONINFO *out, int max)
{
    const char *end = json + strlen(json), *r, *arr, *arrEnd, *p;
    int n = 0;
    r = strstr(json, "\"data\"");
    if (!r) return -1;
    arr = strchr(r, '[');
    if (!arr) return -1;
    arrEnd = match_close(arr, end);
    if (!arrEnd) return -1;
    p = arr + 1;
    while (p < arrEnd && n < max) {
        const char *oe, *v;
        if (*p != '{') { p++; continue; }
        oe = match_close(p, arrEnd + 1);
        if (!oe) break;
        memset(&out[n], 0, sizeof out[n]);
        get_str(p, oe, "name", out[n].name, sizeof out[n].name);
        get_str(p, oe, "description", out[n].desc, sizeof out[n].desc);
        get_str(p, oe, "creatorUid", out[n].creator, sizeof out[n].creator);
        get_str(p, oe, "tool", out[n].tool, sizeof out[n].tool);
        out[n].nuids = arr_count(p, oe, "uids");
        out[n].ncontents = arr_count(p, oe, "contents");
        v = find_key(p, oe, "passwordProtected");
        if (v && *v == 't') out[n].locked = 1;
        v = find_key(p, oe, "inviteOnly");
        if (v && *v == 't') out[n].locked = 1;
        if (out[n].name[0]) n++;
        p = oe + 1;
    }
    return n;
}

/* the files of one mission: "contents":[{"data":{"hash":..,"name":..,"filename":..,"size":..}}] */
int parse_mission_contents(const char *json, MCONTENT *out, int max)
{
    const char *end = json + strlen(json), *r, *arr, *arrEnd, *p;
    int n = 0;
    r = strstr(json, "\"contents\"");
    if (!r) return 0;
    arr = strchr(r, '[');
    if (!arr) return 0;
    arrEnd = match_close(arr, end);
    if (!arrEnd) return 0;
    p = arr + 1;
    while (p < arrEnd && n < max) {
        const char *oe, *d, *de, *v;
        if (*p != '{') { p++; continue; }
        oe = match_close(p, arrEnd + 1);
        if (!oe) break;
        d = find_key(p, oe, "data");
        if (d && *d == '{' && (de = match_close(d, oe + 1)) != NULL) {
            memset(&out[n], 0, sizeof out[n]);
            get_str(d, de, "hash", out[n].hash, sizeof out[n].hash);
            get_str(d, de, "filename", out[n].name, sizeof out[n].name);
            if (!out[n].name[0]) get_str(d, de, "name", out[n].name, sizeof out[n].name);
            v = find_key(d, de, "size");
            if (v) out[n].size = (long)pdouble(v, NULL);
            if (out[n].hash[0]) n++;
        }
        p = oe + 1;
    }
    return n;
}
