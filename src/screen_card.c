#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "screen_card.h"
#include "../third_party/qrcodegen/qrcodegen.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* "Ligar" um socket UDP nao envia nada: so escolhe a interface de saida,
 * de onde se le o endereco local. */
int screen_card_local_ip(char *out, size_t n) {
    static const char *probe[] = {"8.8.8.8", "192.168.1.1", "192.168.0.1", "10.0.0.1"};
    for (size_t i = 0; i < sizeof(probe) / sizeof(probe[0]); i++) {
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return -1;
        struct sockaddr_in a, me;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_port = htons(53);
        a.sin_addr.s_addr = inet_addr(probe[i]);
        socklen_t len = sizeof(me);
        int ok = connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0 &&
                 getsockname(fd, (struct sockaddr *)&me, &len) == 0;
        close(fd);
        if (!ok) continue;
        unsigned long ip = ntohl(me.sin_addr.s_addr);
        if (ip == 0 || (ip >> 24) == 127) continue;
        snprintf(out, n, "%lu.%lu.%lu.%lu", ip >> 24, (ip >> 16) & 255,
                 (ip >> 8) & 255, ip & 255);
        return 0;
    }
    return -1;
}

typedef struct { char *p; size_t n, len; int bad; } Out;

static void put(Out *o, const char *fmt, ...) {
    if (o->bad) return;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(o->p + o->len, o->n - o->len, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= o->n - o->len) o->bad = 1;
    else o->len += (size_t)w;
}

static const char *hint_for(const char *lang) {
    static const char *t[][2] = {
        {"pt-PT", "Aponta o telem\xc3\xb3vel para aceder."},
        {"pt-BR", "Aponte o celular para acessar."},
        {"en", "Scan with your phone to open."},
        {"es", "Apunta el m\xc3\xb3vil para acceder."},
        {"fr", "Scannez avec votre t\xc3\xa9l\xc3\xa9phone."},
        {"de", "Mit dem Handy scannen."},
        {"it", "Inquadra con il telefono."}};
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (lang && !strcmp(lang, t[i][0])) return t[i][1];
    return t[2][1];
}

int screen_card_build(const char *url, const char *lang, char *out, size_t n) {
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(5)], tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(5)];
    if (!qrcodegen_encodeText(url, tmp, qr, qrcodegen_Ecc_LOW, 1, 5,
                              qrcodegen_Mask_AUTO, true))
        return -1;
    Out o = {out, n, 0, 0};
    put(&o, "C %d %d %d %d\n", 1920 - CARD_W - 29, 29, CARD_W, CARD_H);
    put(&o, "R 0 0 %d %d 0a0a10e0\n", CARD_W, CARD_H);

    /* Nome da app, sem ícone: o ícone aparecia com baixa resolução no
     * ecrã (os widgets do sistema não o conseguem desenhar em
     * resolução máxima) e o nome sozinho fica nítido. "Sub" (branco)
     * e "Layer" (ciano) lado a lado, como uma só palavra, centrados
     * no cartão. "Layer" é mais largo que "Sub", por isso a junção
     * fica à direita do meio: metade da diferença das larguras a 35
     * (cerca de 65 e 93). */
    {
        int join = CARD_W / 2 - (93 - 65) / 2;
        put(&o, "T %d 18 100 35 2 ffffffff Sub\n", join - 100);
        put(&o, "T %d 18 140 35 0 1fd0f5ff Layer\n", join);
    }

    /* QR: fundo branco com margem, um retangulo por sequencia de modulos.
     * Área do QR e caixa a 70% do tamanho original. */
    int size = qrcodegen_getSize(qr);
    int m = 175 / size;
    int box = 190, bx = (CARD_W - box) / 2, by = 83;
    int off = (box - m * size) / 2;
    put(&o, "R %d %d %d %d ffffffff\n", bx, by, box, box);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size;) {
            if (!qrcodegen_getModule(qr, x, y)) { x++; continue; }
            int e = x;
            while (e < size && qrcodegen_getModule(qr, e, y)) e++;
            put(&o, "R %d %d %d %d 000000ff\n", bx + off + x * m, by + off + y * m,
                (e - x) * m, m);
            x = e;
        }
    }
    put(&o, "T 0 290 %d 18 1 ffffffff %s\n", CARD_W, hint_for(lang));
    put(&o, "T 0 319 %d 18 1 1fd0f5ff %s\n", CARD_W, url);
    return o.bad ? -1 : (int)o.len;
}
