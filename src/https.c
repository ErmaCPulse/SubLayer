/* GPL-3.0. Ver https.h. */
#include "https.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define URL_MAX 2048
#define HEAD_MAX 16384
#define TOTAL_SECONDS 90

static int tcp_connect(const char *host, const char *port, char *err, size_t n) {
    struct addrinfo hints, *res = NULL, *a;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(host, port, &hints, &res);
    if (rc) {
        snprintf(err, n, "DNS nao resolveu %s (%d)", host, rc);
        return -1;
    }
    int fd = -1;
    for (a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int ok = connect(fd, a->ai_addr, a->ai_addrlen) == 0;
        if (!ok && errno == EINPROGRESS) {
            struct pollfd p = {fd, POLLOUT, 0};
            int soerr = 0;
            socklen_t l = sizeof(soerr);
            ok = poll(&p, 1, 15000) == 1 &&
                 getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &l) == 0 && !soerr;
        }
        if (ok) {
            fcntl(fd, F_SETFL, flags);
            struct timeval tv = {20, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) snprintf(err, n, "sem ligacao a %s", host);
    return fd;
}

static int bio_send(void *ctx, const unsigned char *buf, size_t len) {
    ssize_t r = send(*(int *)ctx, buf, len, MSG_NOSIGNAL);
    return r >= 0 ? (int)r : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len) {
    ssize_t r = recv(*(int *)ctx, buf, len, 0);
    return r >= 0 ? (int)r : MBEDTLS_ERR_SSL_TIMEOUT;
}

static int ssl_read_some(mbedtls_ssl_context *ssl, unsigned char *buf, size_t n) {
    int r;
    do r = mbedtls_ssl_read(ssl, buf, n);
    while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ||
           r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);
    return r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : r;
}

/* Valor do cabecalho "name" (com os dois pontos) em head. */
static int header(const char *head, const char *name, char *out, size_t n) {
    size_t l = strlen(name);
    for (const char *p = strstr(head, "\r\n"); p; p = strstr(p, "\r\n")) {
        p += 2;
        if (strncasecmp(p, name, l)) continue;
        p += l;
        while (*p == ' ') p++;
        size_t v = strcspn(p, "\r\n");
        if (v >= n) return -1;
        memcpy(out, p, v);
        out[v] = '\0';
        return 0;
    }
    return -1;
}

/* Um pedido. Devolve bytes do corpo, -1 em erro, -2 se redirecionado (url). */
static long one_get(char *url, mbedtls_ssl_config *conf, unsigned char *out,
                    size_t max, char *err, size_t n) {
    char host[256], port[8] = "443";
    if (strncmp(url, "https://", 8)) {
        snprintf(err, n, "endereco sem https");
        return -1;
    }
    const char *h = url + 8;
    size_t hl = strcspn(h, ":/");
    if (!hl || hl >= sizeof(host)) {
        snprintf(err, n, "endereco invalido");
        return -1;
    }
    memcpy(host, h, hl);
    host[hl] = '\0';
    const char *path = h + hl;
    if (*path == ':') {
        size_t pl = strcspn(++path, "/");
        if (pl >= sizeof(port)) return -1;
        memcpy(port, path, pl);
        port[pl] = '\0';
        path += pl;
    }
    if (!*path) path = "/";

    int fd = tcp_connect(host, port, err, n);
    if (fd < 0) return -1;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_init(&ssl);
    char *head = malloc(HEAD_MAX), *req = malloc(URL_MAX + 512);
    long result = -1;
    int r;
    time_t start = time(NULL);
    if (!head || !req || mbedtls_ssl_setup(&ssl, conf) ||
        mbedtls_ssl_set_hostname(&ssl, host)) {
        snprintf(err, n, "sem memoria");
        goto out;
    }
    mbedtls_ssl_set_bio(&ssl, &fd, bio_send, bio_recv, NULL);
    do r = mbedtls_ssl_handshake(&ssl);
    while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (r) {
        char why[100];
        mbedtls_strerror(r, why, sizeof(why));
        snprintf(err, n, "TLS com %s falhou: -0x%04x %s (certificado 0x%x)", host,
                 (unsigned)-r, why, (unsigned)mbedtls_ssl_get_verify_result(&ssl));
        goto out;
    }
    int len = snprintf(req, URL_MAX + 512,
                       "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: SubLayer\r\n"
                       "Accept: application/octet-stream\r\nConnection: close\r\n\r\n",
                       path, host);
    for (int sent = 0; sent < len;) {
        r = mbedtls_ssl_write(&ssl, (unsigned char *)req + sent, (size_t)(len - sent));
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) {
            snprintf(err, n, "envio falhou");
            goto out;
        }
        sent += r;
    }
    size_t got = 0;
    char *end = NULL;
    while (!end && got < HEAD_MAX - 1) {
        r = ssl_read_some(&ssl, (unsigned char *)head + got, HEAD_MAX - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
        head[got] = '\0';
        end = strstr(head, "\r\n\r\n");
    }
    int status = 0;
    if (!end || sscanf(head, "HTTP/%*d.%*d %d", &status) != 1) {
        snprintf(err, n, "resposta invalida de %s", host);
        goto out;
    }
    size_t extra = got - (size_t)(end + 4 - head);
    end[2] = '\0';
    if (status >= 301 && status <= 308) {
        char loc[URL_MAX];
        if (header(head, "Location:", loc, sizeof(loc)) || strncmp(loc, "https://", 8)) {
            snprintf(err, n, "redirecionamento invalido");
            goto out;
        }
        memcpy(url, loc, strlen(loc) + 1);
        result = -2;
        goto out;
    }
    if (status != 200) {
        snprintf(err, n, "%s respondeu %d", host, status);
        goto out;
    }
    char cl[24];
    long want = header(head, "Content-Length:", cl, sizeof(cl)) ? -1 : atol(cl);
    if (extra > max || want > (long)max) {
        snprintf(err, n, "ficheiro demasiado grande");
        goto out;
    }
    memcpy(out, end + 4, extra);
    got = extra;
    while (got < max && (want < 0 || got < (size_t)want)) {
        if (time(NULL) - start > TOTAL_SECONDS) break;
        r = ssl_read_some(&ssl, out + got, max - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    /* sem Content-Length nao ha como saber; o SHA-256 decide depois */
    if (want >= 0 && got != (size_t)want) {
        snprintf(err, n, "descarga incompleta (%zu de %ld)", got, want);
        goto out;
    }
    result = (long)got;
out:
    mbedtls_ssl_free(&ssl);
    close(fd);
    free(head);
    free(req);
    return result;
}

long https_get(const char *url, const unsigned char *ca, size_t ca_len,
               unsigned char *out, size_t max, char *err, size_t err_len) {
    char cur[URL_MAX];
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_x509_crt roots;
    mbedtls_ssl_config conf;
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_x509_crt_init(&roots);
    mbedtls_ssl_config_init(&conf);
    long result = -1;
    snprintf(cur, sizeof(cur), "%s", url);
    if (psa_crypto_init() != PSA_SUCCESS ||
        mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                              (const unsigned char *)"sublayer", 8) ||
        /* > 0: algumas entradas nao foram lidas, as restantes servem */
        mbedtls_x509_crt_parse(&roots, ca, ca_len) < 0 ||
        mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT)) {
        snprintf(err, err_len, "nao consegui preparar o TLS");
    } else {
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&conf, &roots, NULL);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
        for (int hop = 0; hop < 5; hop++) {
            result = one_get(cur, &conf, out, max, err, err_len);
            if (result != -2) break;
        }
        if (result == -2) {
            snprintf(err, err_len, "demasiados redirecionamentos");
            result = -1;
        }
    }
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&roots);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    return result;
}
