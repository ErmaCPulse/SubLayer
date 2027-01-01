/* GPL-3.0. Ver update.h. O pedido HTTPS segue o exemplo http2_get do
 * ps5-payload-sdk (GPL-3.0). */
#include "update.h"
#include "common.h"
#include "log.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

long update_version_key(const char *v) {
    char *end;
    if (*v == 'v') v++;
    if (!isdigit((unsigned char)*v)) return -1;
    long major = strtol(v, &end, 10);
    if (*end != '.' || !isdigit((unsigned char)end[1])) return -1;
    long minor = strtol(end + 1, &end, 10);
    long letter = 0;
    if (*end >= 'a' && *end <= 'z') letter = *end++ - 'a' + 1;
    if (*end || major > 999 || minor > 999) return -1;
    return major * 1000000L + minor * 1000L + letter;
}

static void sha_block(uint32_t h[8], const unsigned char *p) {
    static const uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 |
               (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i-16] + w[i-7] +
               (ROR(w[i-15], 7) ^ ROR(w[i-15], 18) ^ (w[i-15] >> 3)) +
               (ROR(w[i-2], 17) ^ ROR(w[i-2], 19) ^ (w[i-2] >> 10));
    memcpy(v, h, sizeof(v));
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = v[7] + (ROR(v[4], 6) ^ ROR(v[4], 11) ^ ROR(v[4], 25)) +
                      ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
        uint32_t t2 = (ROR(v[0], 2) ^ ROR(v[0], 13) ^ ROR(v[0], 22)) +
                      ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof(v[0]));
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
#undef ROR
}

void update_sha256_hex(const unsigned char *data, size_t n, char out[65]) {
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                     0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    size_t i = 0;
    for (; i + 64 <= n; i += 64) sha_block(h, data + i);
    unsigned char tail[128] = {0};
    size_t r = n - i, len = r < 56 ? 64 : 128;
    memcpy(tail, data + i, r);
    tail[r] = 0x80;
    for (int b = 0; b < 8; b++)
        tail[len - 1 - b] = (unsigned char)((uint64_t)n * 8 >> (8 * b));
    sha_block(h, tail);
    if (len == 128) sha_block(h, tail + 64);
    for (int k = 0; k < 8; k++) snprintf(out + 8 * k, 9, "%08x", (unsigned)h[k]);
}

static int write_atomic(const char *path, const unsigned char *data, size_t n) {
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(data, 1, n, f) == n;
    if (fclose(f) != 0) ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

int update_replace(const char *dir, int depth, const unsigned char *data, size_t n) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0) count += update_replace(path, depth - 1, data, n);
            continue;
        }
        size_t l = strlen(e->d_name);
        if (l < 12 || strncasecmp(e->d_name, "SubLayer", 8) ||
            strcasecmp(e->d_name + l - 4, ".elf"))
            continue;
        if (write_atomic(path, data, n) == 0) {
            log_msg("[update] substituido: %s", path);
            count++;
        } else {
            log_msg("[update] AVISO: nao consegui substituir %s (errno %d)", path, errno);
        }
    }
    closedir(d);
    return count;
}

#ifdef SUBLAYER_PS5
int sceNetPoolCreate(const char *, int, int);
int sceNetPoolDestroy(int);
int sceSslInit(size_t);
int sceSslTerm(int);
int sceHttp2Init(int, int, size_t, int);
int sceHttp2Term(int);
int sceHttp2CreateTemplate(int, const char *, int, int);
int sceHttp2DeleteTemplate(int);
int sceHttp2CreateRequestWithURL(int, const char *, const char *, uint64_t);
int sceHttp2DeleteRequest(int);
int sceHttp2SendRequest(int, const void *, size_t);
int sceHttp2GetStatusCode(int, int *);
int sceHttp2ReadData(int, void *, size_t);
int sceHttp2SetAutoRedirect(int, int);
int sceHttp2SetTimeOut(int, uint32_t);

/* Bytes descarregados, ou -1. O certificado e verificado pela consola. */
static long download(const char *url, unsigned char *out, size_t max) {
    int pool = -1, ssl = -1, http = -1, tmpl = -1, req = -1, status = 0, rc = 0;
    long total = -1;
    if ((pool = sceNetPoolCreate("sublayer-up", 32 * 1024, 0)) < 0 ||
        (ssl = sceSslInit(256 * 1024)) < 0 ||
        (http = sceHttp2Init(pool, ssl, 256 * 1024, 1)) < 0 ||
        (tmpl = sceHttp2CreateTemplate(http, "SubLayer/" SUBLAYER_VERSION, 3, 1)) < 0)
        goto out;
    sceHttp2SetAutoRedirect(tmpl, 1); /* o GitHub redireciona o ficheiro */
    sceHttp2SetTimeOut(tmpl, 20u * 1000u * 1000u);
    if ((req = sceHttp2CreateRequestWithURL(tmpl, "GET", url, 0)) < 0 ||
        (rc = sceHttp2SendRequest(req, NULL, 0)) != 0 ||
        (rc = sceHttp2GetStatusCode(req, &status)) != 0 || status != 200)
        goto out;
    size_t got = 0;
    int n = 0;
    while (got < max && (n = sceHttp2ReadData(req, out + got, max - got)) > 0)
        got += (size_t)n;
    if (n == 0) total = (long)got;
out:
    if (total < 0)
        log_msg("[update] descarga falhou (ssl %d, http %d, pedido %d, rc 0x%08x, estado %d)",
                ssl, http, req, (unsigned)rc, status);
    if (req >= 0) sceHttp2DeleteRequest(req);
    if (tmpl >= 0) sceHttp2DeleteTemplate(tmpl);
    if (http >= 0) sceHttp2Term(http);
    if (ssl >= 0) sceSslTerm(ssl);
    if (pool >= 0) sceNetPoolDestroy(pool);
    return total;
}
#else
/* Testes no PC: o "descarregado" e o ficheiro SUBLAYER_UPDATE_FILE. */
static long download(const char *url, unsigned char *out, size_t max) {
    const char *p = getenv("SUBLAYER_UPDATE_FILE");
    FILE *f = p ? fopen(p, "rb") : NULL;
    log_msg("[update] host: %s", url);
    if (!f) return -1;
    long n = (long)fread(out, 1, max, f);
    fclose(f);
    return n;
}
#endif

const char *update_install(const char *tag, const char *sha256,
                           const char *data_dir, char *saved, size_t saved_len,
                           int *replaced) {
    *replaced = 0;
    saved[0] = '\0';
    /* So versoes mais recentes, e sempre do repositorio do SubLayer. */
    long k = update_version_key(tag);
    if (k < 0 || tag[0] != 'v' || k <= update_version_key(SUBLAYER_VERSION))
        return "version";
    if (strlen(sha256) != 64) return "verify";
    char url[256];
    snprintf(url, sizeof(url), UPDATE_REPO "/releases/download/%s/SubLayer-%s.elf",
             tag, tag + 1);
    unsigned char *buf = malloc(UPDATE_MAX);
    if (!buf) return "write";
    const char *err = NULL;
    long n = download(url, buf, UPDATE_MAX);
    char hex[65];
    if (n <= 0 || n >= UPDATE_MAX) err = "download";
    else {
        update_sha256_hex(buf, (size_t)n, hex);
        if (strcasecmp(hex, sha256) || n < 4 || memcmp(buf, "\x7f" "ELF", 4))
            err = "verify";
    }
    if (!err) {
        char dir[900];
        snprintf(dir, sizeof(dir), "%supdate", data_dir);
        mkdir(dir, 0755);
        snprintf(saved, saved_len, "%s/SubLayer-%s.elf", dir, tag + 1);
        if (write_atomic(saved, buf, (size_t)n) != 0) err = "write";
    }
    if (!err) {
#ifdef SUBLAYER_PS5
        /* payloads/{local,repo}/<pasta>/SubLayer*.elf do Payload Manager */
        *replaced = update_replace("/data/pldmgr", 4, buf, (size_t)n);
#else
        const char *p = getenv("SUBLAYER_PLDMGR");
        if (p) *replaced = update_replace(p, 4, buf, (size_t)n);
#endif
        log_msg("[update] %s descarregada e verificada (%ld bytes), %d copia(s) substituida(s)",
                tag, n, *replaced);
    }
    free(buf);
    return err;
}
