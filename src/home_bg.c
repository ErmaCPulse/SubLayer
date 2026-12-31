/* GPL-3.0. Fundo 3840x2160 em DDS BC7 (o ecra inicial da PS5 ignora
 * PNG para o fundo). So o modo 6 do BC7: um par de cores por bloco de
 * 4x4 e 16 niveis entre elas. O logotipo vem ja codificado
 * (assets/logo_bc7.bin); o gradiente e o QR sao codificados aqui. */
#include "home_bg.h"
#include "home_bg_data.h"
#include "../third_party/qrcodegen/qrcodegen.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define QR_CX 2780
#define QR_TOP 1384
#define QR_BOX 600 /* referencia; o cartao fica a 80% disto */

static void put_bits(unsigned char *blk, int *at, unsigned v, int n) {
    for (int i = 0; i < n; i++, (*at)++)
        if ((v >> i) & 1u) blk[*at >> 3] |= (unsigned char)(1u << (*at & 7));
}

/* 16 pixeis RGB -> um bloco. Extremos: o pixel mais escuro e o mais claro
 * (chega para o gradiente e para o preto/branco do QR). */
static void bc7_block(unsigned char px[16][3], unsigned char *blk) {
    static const int weight[16] = {0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64};
    int lo = 0, hi = 0, lum[16], q[2][3], idx[16];
    for (int i = 0; i < 16; i++) {
        lum[i] = px[i][0] + px[i][1] + px[i][2];
        if (lum[i] < lum[lo]) lo = i;
        if (lum[i] > lum[hi]) hi = i;
    }
    for (int c = 0; c < 3; c++) { /* valor = 2q+1: p-bit 1, alfa 255 */
        q[0][c] = px[lo][c] >> 1;
        q[1][c] = px[hi][c] >> 1;
    }
    for (int i = 0; i < 16; i++) {
        int best = 0, err = 1 << 30;
        for (int k = 0; k < 16; k++) {
            int e = 0;
            for (int c = 0; c < 3; c++) {
                int v = ((64 - weight[k]) * (2 * q[0][c] + 1) +
                         weight[k] * (2 * q[1][c] + 1) + 32) >> 6;
                e += (v - px[i][c]) * (v - px[i][c]);
            }
            if (e < err) { err = e; best = k; }
        }
        idx[i] = best;
    }
    int first = idx[0] > 7; /* o 1.o indice so tem 3 bits: trocar extremos */
    memset(blk, 0, 16);
    int at = 0;
    put_bits(blk, &at, 1u << 6, 7);
    for (int c = 0; c < 3; c++) {
        put_bits(blk, &at, (unsigned)q[first][c], 7);
        put_bits(blk, &at, (unsigned)q[!first][c], 7);
    }
    put_bits(blk, &at, 127, 7);
    put_bits(blk, &at, 127, 7);
    put_bits(blk, &at, 3, 2);
    for (int i = 0; i < 16; i++)
        put_bits(blk, &at, (unsigned)(first ? 15 - idx[i] : idx[i]), i ? 4 : 3);
}

static void le32(unsigned char *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i));
}

static void dds_header(unsigned char *p) {
    memset(p, 0, 148);
    memcpy(p, "DDS ", 4);
    le32(p + 4, 124);
    le32(p + 8, 0x000A1007u);             /* caps, tamanho, formato, mips */
    le32(p + 12, HOME_BG_H);
    le32(p + 16, HOME_BG_W);
    le32(p + 20, HOME_BG_W * HOME_BG_H);  /* bytes da imagem */
    le32(p + 24, 1);
    le32(p + 28, 1);
    le32(p + 76, 32);                     /* pixel format */
    le32(p + 80, 4);                      /* FOURCC */
    memcpy(p + 84, "DX10", 4);
    le32(p + 108, 0x1000);
    le32(p + 128, 98);                    /* DXGI_FORMAT_BC7_UNORM */
    le32(p + 132, 3);                     /* textura 2D */
    le32(p + 140, 1);
}

int home_bg_dds(const char *url, unsigned char **out, size_t *len) {
    static const int top[3] = {20, 41, 74}, bot[3] = {6, 11, 22};
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    int size = 0, scale = 0, box = 0;
    if (url && url[0] &&
        qrcodegen_encodeText(url, tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 10,
                             qrcodegen_Mask_AUTO, true)) {
        size = qrcodegen_getSize(qr);
        /* o bloco guarda preto e branco exatos, por isso o modulo nao
         * precisa de ser multiplo de 4 pixeis */
        scale = (QR_BOX / (size + 8) / 4 * 4 * 4 + 2) / 5;
        box = scale * (size + 8);
    }
    unsigned char *p = malloc(HOME_BG_DDS_LEN);
    if (!p) return -1;
    dds_header(p);
    int qr_x = (QR_CX - box / 2) / 4 * 4;
    unsigned char *o = p + 148;
    for (int y = 0; y < HOME_BG_H; y += 4) {
        unsigned char px[16][3], plain[16];
        for (int i = 0; i < 16; i++)
            for (int c = 0; c < 3; c++)
                px[i][c] = (unsigned char)(top[c] -
                    (top[c] - bot[c]) * (y + i / 4) / (HOME_BG_H - 1));
        bc7_block(px, plain); /* o gradiente e igual em toda a linha */
        for (int x = 0; x < HOME_BG_W; x += 4, o += 16) {
            if (y >= HOME_BG_LOGO_Y && y < HOME_BG_LOGO_Y + HOME_BG_LOGO_H &&
                x >= HOME_BG_LOGO_X && x < HOME_BG_LOGO_X + HOME_BG_LOGO_W) {
                size_t n = (size_t)((y - HOME_BG_LOGO_Y) / 4) * (HOME_BG_LOGO_W / 4) +
                           (size_t)((x - HOME_BG_LOGO_X) / 4);
                memcpy(o, home_bg_logo + n * 16, 16);
            } else if (y + 3 >= QR_TOP && y < QR_TOP + box &&
                       x + 3 >= qr_x && x < qr_x + box) {
                unsigned char mix[16][3];
                for (int i = 0; i < 16; i++) {
                    int rx = x + i % 4 - qr_x, ry = y + i / 4 - QR_TOP;
                    if (rx < 0 || ry < 0 || rx >= box || ry >= box) {
                        memcpy(mix[i], px[i], 3);
                        continue;
                    }
                    int mx = rx / scale - 4, my = ry / scale - 4;
                    int dark = mx >= 0 && mx < size && my >= 0 && my < size &&
                               qrcodegen_getModule(qr, mx, my);
                    memset(mix[i], dark ? 1 : 255, 3);
                }
                bc7_block(mix, o);
            } else {
                memcpy(o, plain, 16);
            }
        }
    }
    *out = p;
    *len = HOME_BG_DDS_LEN;
    return 0;
}
