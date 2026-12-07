/* TAK98 - TAK Server certificate enrollment (port 8446), portable part:
   RSA key, certificate signing request, and reading the server's answer. */
#include "portable.h"
#include "bearssl.h"

static int ci_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        int x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y) return x - y;
        a++; b++;
    }
    return *a - *b;
}

/* ---------- tiny DER writer ---------- */
typedef struct { unsigned char *b; size_t n, cap; int bad; } DER;

static void d_put(DER *d, const void *p, size_t n)
{
    if (d->bad) return;
    if (d->n + n > d->cap) {
        size_t c = (d->n + n) * 2 + 64;
        unsigned char *nb = (unsigned char *)realloc(d->b, c);
        if (!nb) { d->bad = 1; return; }
        d->b = nb; d->cap = c;
    }
    memcpy(d->b + d->n, p, n);
    d->n += n;
}

static void d_tlv(DER *d, int tag, const void *v, size_t n)
{
    unsigned char h[6];
    int k = 0;
    h[k++] = (unsigned char)tag;
    if (n < 128) h[k++] = (unsigned char)n;
    else if (n < 256) { h[k++] = 0x81; h[k++] = (unsigned char)n; }
    else { h[k++] = 0x82; h[k++] = (unsigned char)(n >> 8); h[k++] = (unsigned char)n; }
    d_put(d, h, k);
    d_put(d, v, n);
}

/* wrap the whole buffer in a tag */
static void d_wrap(DER *d, int tag)
{
    DER o = { NULL, 0, 0, d->bad };
    d_tlv(&o, tag, d->b, d->n);
    free(d->b);
    *d = o;
}

static void d_uint(DER *d, const unsigned char *v, size_t n)
{
    unsigned char z = 0;
    DER t = { NULL, 0, 0, 0 };
    while (n > 1 && v[0] == 0) { v++; n--; }
    if (v[0] & 0x80) d_put(&t, &z, 1);
    d_put(&t, v, n);
    d_tlv(d, 0x02, t.b, t.n);
    if (t.bad) d->bad = 1;
    free(t.b);
}

static const struct { const char *name; unsigned char oid; } RDN[] = {
    { "C", 6 }, { "ST", 8 }, { "L", 7 }, { "O", 10 }, { "OU", 11 }, { "CN", 3 }
};

static int add_rdn(DER *name, const char *type, const char *value)
{
    unsigned char oid[3] = { 0x55, 0x04, 0 };
    DER atv = { NULL, 0, 0, 0 }, set = { NULL, 0, 0, 0 };
    int i, found = 0;
    for (i = 0; i < (int)(sizeof RDN / sizeof RDN[0]); i++)
        if (!ci_cmp(type, RDN[i].name)) { oid[2] = RDN[i].oid; found = 1; }
    if (!found) return 0;
    d_tlv(&atv, 0x06, oid, 3);
    d_tlv(&atv, oid[2] == 6 ? 0x13 : 0x0C, value, strlen(value));    /* C: PrintableString, others UTF8 */
    d_wrap(&atv, 0x30);
    d_tlv(&set, 0x31, atv.b, atv.n);
    d_put(name, set.b, set.n);
    if (atv.bad || set.bad) name->bad = 1;
    free(atv.b); free(set.b);
    return 1;
}

/* ---------- /Marti/api/tls/config: <nameEntry name="O" value="TAK"/> ... ---------- */
static int en_attr(const char *tag, const char *tagEnd, const char *attr, char *out, int n)
{
    const char *p = tag;
    size_t al = strlen(attr);
    while ((p = strstr(p, attr)) && p < tagEnd) {
        if ((p == tag || p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\n') && p[al] == '=' && (p[al + 1] == '"' || p[al + 1] == '\'')) {
            char q = p[al + 1];
            const char *v = p + al + 2, *e = strchr(v, q);
            int k;
            if (!e || e > tagEnd) return 0;
            k = (int)(e - v) < n - 1 ? (int)(e - v) : n - 1;
            memcpy(out, v, k); out[k] = 0;
            return 1;
        }
        p += al;
    }
    return 0;
}

int enroll_parse_config(const char *xml, char names[][2][64], int max)
{
    const char *p = xml;
    int n = 0;
    while (n < max && (p = strstr(p, "nameEntry")) != NULL) {
        const char *e = strchr(p, '>');
        if (!e) break;
        if (p > xml && p[-1] == '<' &&
            en_attr(p, e, "name", names[n][0], 64) && en_attr(p, e, "value", names[n][1], 64)) n++;
        p = e;
    }
    return n;
}

/* ---------- key + CSR ---------- */
static char *pem(const void *der, size_t n, const char *banner)
{
    size_t len = br_pem_encode(NULL, der, n, banner, BR_PEM_LINE64 | BR_PEM_CRLF);
    char *out = (char *)malloc(len + 1);
    if (out) br_pem_encode(out, der, n, banner, BR_PEM_LINE64 | BR_PEM_CRLF);
    return out;
}

/* Makes a 2048-bit RSA key and a CSR whose subject is the server's required entries plus CN=user.
   Returns 1 with malloc'd PEM text in *csrPem and *keyPem. Slow on old CPUs: run it in a thread. */
int enroll_make_csr(const char *user, char names[][2][64], int nn, char **csrPem, char **keyPem, char *err, int errn)
{
    static unsigned char kpriv[BR_RSA_KBUF_PRIV_SIZE(2048)], kpub[BR_RSA_KBUF_PUB_SIZE(2048)], dexp[512];
    br_rsa_private_key sk;
    br_rsa_public_key pk;
    unsigned char seed[48], hash[32], sig[256], zero = 0;
    br_hmac_drbg_context rng;
    DER name = { NULL, 0, 0, 0 }, spki = { NULL, 0, 0, 0 }, rsapub = { NULL, 0, 0, 0 };
    DER cri = { NULL, 0, 0, 0 }, csr = { NULL, 0, 0, 0 }, alg = { NULL, 0, 0, 0 }, bits = { NULL, 0, 0, 0 };
    static const unsigned char rsaEnc[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01 };
    static const unsigned char sha256Rsa[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B };
    br_sha256_context h;
    size_t dlen, klen;
    unsigned char *kder;
    int i, ok = 0;
    *csrPem = *keyPem = NULL;

    conn_random(seed, sizeof seed);
    br_hmac_drbg_init(&rng, &br_sha256_vtable, seed, sizeof seed);
    if (!br_rsa_keygen_get_default()(&rng.vtable, &sk, kpriv, &pk, kpub, 2048, 65537)) {
        scopy(err, "could not make a key", errn); goto out;
    }
    dlen = br_rsa_compute_privexp_get_default()(dexp, &sk, 65537);
    if (!dlen) { scopy(err, "could not make a key", errn); goto out; }

    /* subject: server's required entries in its order, then CN */
    for (i = 0; i < nn; i++) if (ci_cmp(names[i][0], "CN")) add_rdn(&name, names[i][0], names[i][1]);
    add_rdn(&name, "CN", user);
    d_wrap(&name, 0x30);

    /* SubjectPublicKeyInfo */
    d_uint(&rsapub, pk.n, pk.nlen);
    d_uint(&rsapub, pk.e, pk.elen);
    d_wrap(&rsapub, 0x30);
    d_tlv(&alg, 0x06, rsaEnc, sizeof rsaEnc);
    d_tlv(&alg, 0x05, NULL, 0);
    d_wrap(&alg, 0x30);
    d_put(&bits, &zero, 1);
    d_put(&bits, rsapub.b, rsapub.n);
    d_put(&spki, alg.b, alg.n);
    d_tlv(&spki, 0x03, bits.b, bits.n);
    d_wrap(&spki, 0x30);

    /* CertificationRequestInfo: version 0, subject, key, no attributes */
    d_tlv(&cri, 0x02, &zero, 1);
    d_put(&cri, name.b, name.n);
    d_put(&cri, spki.b, spki.n);
    d_tlv(&cri, 0xA0, NULL, 0);
    d_wrap(&cri, 0x30);
    if (name.bad || spki.bad || cri.bad) { scopy(err, "out of memory", errn); goto out; }

    br_sha256_init(&h);
    br_sha256_update(&h, cri.b, cri.n);
    br_sha256_out(&h, hash);
    if (!br_rsa_pkcs1_sign_get_default()(BR_HASH_OID_SHA256, hash, sizeof hash, &sk, sig)) {
        scopy(err, "could not sign the request", errn); goto out;
    }

    free(alg.b); alg.b = NULL; alg.n = alg.cap = 0;
    d_tlv(&alg, 0x06, sha256Rsa, sizeof sha256Rsa);
    d_tlv(&alg, 0x05, NULL, 0);
    d_wrap(&alg, 0x30);
    free(bits.b); bits.b = NULL; bits.n = bits.cap = 0;
    d_put(&bits, &zero, 1);
    d_put(&bits, sig, sizeof sig);
    d_put(&csr, cri.b, cri.n);
    d_put(&csr, alg.b, alg.n);
    d_tlv(&csr, 0x03, bits.b, bits.n);
    d_wrap(&csr, 0x30);
    if (csr.bad) { scopy(err, "out of memory", errn); goto out; }

    klen = br_encode_rsa_raw_der(NULL, &sk, &pk, dexp, dlen);
    kder = (unsigned char *)malloc(klen);
    if (!kder) { scopy(err, "out of memory", errn); goto out; }
    br_encode_rsa_raw_der(kder, &sk, &pk, dexp, dlen);
    *keyPem = pem(kder, klen, "RSA PRIVATE KEY");
    memset(kder, 0, klen);
    free(kder);
    *csrPem = pem(csr.b, csr.n, "CERTIFICATE REQUEST");
    ok = *keyPem && *csrPem;
    if (!ok) { free(*keyPem); free(*csrPem); *keyPem = *csrPem = NULL; scopy(err, "out of memory", errn); }
out:
    memset(kpriv, 0, sizeof kpriv); memset(dexp, 0, sizeof dexp); memset(seed, 0, sizeof seed);
    memset(&rng, 0, sizeof rng);
    free(name.b); free(spki.b); free(rsapub.b); free(cri.b); free(csr.b); free(alg.b); free(bits.b);
    return ok;
}

/* ---------- signClient/v2 answer: {"signedCert":"MII...","ca0":"MII...",...} ---------- */
static int b64val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* JSON string value of key -> DER (base64 decoded, escapes and line breaks skipped). malloc'd. */
static unsigned char *json_b64(const char *json, const char *key, size_t *outn)
{
    char k[40];
    const char *p, *v;
    unsigned char *out;
    size_t n = 0;
    unsigned acc = 0;
    int bitsN = 0;
    sprintf(k, "\"%s\"", key);
    p = strstr(json, k);
    if (!p) return NULL;
    v = strchr(p + strlen(k), '"');
    if (!v) return NULL;
    v++;
    out = (unsigned char *)malloc(strlen(v) * 3 / 4 + 4);
    if (!out) return NULL;
    for (; *v && *v != '"'; v++) {
        int x;
        if (*v == '\\') { if (v[1]) v++; continue; }      /* \n, \r, \/ */
        x = b64val((unsigned char)*v);
        if (x < 0) continue;
        acc = (acc << 6) | (unsigned)x;
        bitsN += 6;
        if (bitsN >= 8) { bitsN -= 8; out[n++] = (unsigned char)(acc >> bitsN); }
    }
    if (!n) { free(out); return NULL; }
    *outn = n;
    return out;
}

/* Returns 1 with malloc'd PEM text: the signed client certificate, and the CA chain (ca0, ca1, ...) */
int enroll_parse_result(const char *json, char **certPem, char **caPem)
{
    size_t n, total = 0;
    unsigned char *der = json_b64(json, "signedCert", &n);
    int i;
    *certPem = *caPem = NULL;
    if (!der) return 0;
    *certPem = pem(der, n, "CERTIFICATE");
    free(der);
    for (i = 0; i < 8; i++) {
        char key[8], *one, *grown;
        sprintf(key, "ca%d", i);
        der = json_b64(json, key, &n);
        if (!der) break;
        one = pem(der, n, "CERTIFICATE");
        free(der);
        if (!one) break;
        grown = (char *)realloc(*caPem, total + strlen(one) + 1);
        if (!grown) { free(one); break; }
        *caPem = grown;
        strcpy(*caPem + total, one);
        total += strlen(one);
        free(one);
    }
    return *certPem != NULL;
}

/* ---------- the whole enrollment ---------- */
static void b64enc(const unsigned char *in, int n, char *out)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int i, k = 0;
    for (i = 0; i < n; i += 3) {
        unsigned v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[k++] = T[v >> 18 & 63]; out[k++] = T[v >> 12 & 63];
        out[k++] = i + 1 < n ? T[v >> 6 & 63] : '=';
        out[k++] = i + 2 < n ? T[v & 63] : '=';
    }
    out[k] = 0;
}

static int save_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f) return 0;
    ok = fwrite(text, 1, strlen(text), f) == strlen(text);
    if (fclose(f)) ok = 0;
    return ok;
}

static int call(const ENROLLOPT *o, const char *method, const char *path, const char *auth, const char *body,
                char **resp, char *err, int errn)
{
    CONNOPT co;
    CONN *c;
    unsigned char *r = NULL;
    int rl = 0, ka, st;
    char extra[400];
    memset(&co, 0, sizeof co);
    co.tls = 1;
    co.verifyName = o->verifyName;
    co.insecure = o->caFile[0] ? 0 : 1;          /* no CA yet: trust this server for enrollment only */
    co.caFile = o->caFile[0] ? o->caFile : NULL;
    co.connectTimeoutMs = 15000;
    *resp = NULL;
    c = conn_open(o->host, o->port, &co, err, errn);
    if (!c) return -1;
    sprintf(extra, "Authorization: Basic %s\r\nAccept: application/json, application/xml\r\n", auth);
    st = http_request_ex(c, method, o->host, path, body ? "text/plain" : NULL, extra,
                         (const unsigned char *)body, body ? (int)strlen(body) : 0, &r, &rl, &ka);
    conn_close(c);
    if (st < 0) { scopy(err, "no answer from the server", errn); free(r); return -1; }
    *resp = (char *)malloc(rl + 1);
    if (*resp) { memcpy(*resp, r, rl); (*resp)[rl] = 0; }
    free(r);
    return st;
}

/* Gets a client certificate from TAK Server's enrollment port (normally 8446) with a username and
   password, and writes CA.PEM, CLIENT.PEM and CLIENT.KEY into o->outDir (old ones kept as .BAK).
   progress(step) is called with 1 = signing in, 2 = making the key, 3 = getting the certificate. */
int enroll_run(const ENROLLOPT *o, void (*progress)(int step), char *err, int errn)
{
    char up[260], auth[360], path[300], names[12][2][64], *resp = NULL, *csr = NULL, *key = NULL;
    char *cert = NULL, *ca = NULL, f1[300], f2[300], f3[300], b[300];
    int st, nn, ok = 0;
    if (strlen(o->user) + strlen(o->pass) + 2 > sizeof up) { scopy(err, "username or password too long", errn); return 0; }
    sprintf(up, "%s:%s", o->user, o->pass);
    b64enc((const unsigned char *)up, (int)strlen(up), auth);
    memset(up, 0, sizeof up);

    if (progress) progress(1);
    st = call(o, "GET", "/Marti/api/tls/config", auth, NULL, &resp, err, errn);
    if (st == 401 || st == 403) { scopy(err, "wrong username or password", errn); goto out; }
    if (st != 200 || !resp) { if (st > 0) sprintf(err, "server answered HTTP %d (is this the enrollment port?)", st); goto out; }
    nn = enroll_parse_config(resp, names, 12);
    free(resp); resp = NULL;

    if (progress) progress(2);
    if (!enroll_make_csr(o->user, names, nn, &csr, &key, err, errn)) goto out;

    if (progress) progress(3);
    sprintf(path, "/Marti/api/tls/signClient/v2?clientUid=%s&version=%s", o->uid, APP_VER);
    st = call(o, "POST", path, auth, csr, &resp, err, errn);
    if (st != 200 || !resp) {
        if (st == 401 || st == 403) scopy(err, "wrong username or password", errn);
        else if (st > 0) sprintf(err, "server refused the request (HTTP %d)", st);
        goto out;
    }
    if (!enroll_parse_result(resp, &cert, &ca)) { scopy(err, "could not read the server's answer", errn); goto out; }

    sprintf(f1, "%sCLIENT.KEY", o->outDir); sprintf(f2, "%sCLIENT.PEM", o->outDir); sprintf(f3, "%sCA.PEM", o->outDir);
    sprintf(b, "%sCLIENT.KBK", o->outDir); remove(b); rename(f1, b);
    sprintf(b, "%sCLIENT.BAK", o->outDir); remove(b); rename(f2, b);
    if (ca) { sprintf(b, "%sCA.BAK", o->outDir); remove(b); rename(f3, b); }
    if (!save_text(f1, key) || !save_text(f2, cert) || (ca && !save_text(f3, ca))) {
        scopy(err, "could not write the certificate files", errn); goto out;
    }
    ok = 1;
out:
    memset(auth, 0, sizeof auth);
    if (key) { memset(key, 0, strlen(key)); free(key); }
    free(resp); free(csr); free(cert); free(ca);
    return ok;
}
