#ifndef SUBLAYER_SCREEN_CARD_H
#define SUBLAYER_SCREEN_CARD_H

/* Cartao mostrado no ecra quando um video comeca: logotipo, QR code e
 * endereco. O payload descreve-o em retangulos e textos (ficheiro
 * <ready>_card) e o modulo do ShellUI limita-se a desenha-los.
 *   C x y w h            cartao (coordenadas 1920x1080)
 *   R x y w h RRGGBBAA   retangulo, relativo ao cartao
 *   T x y w tam alinh RRGGBBAA texto
 */
#include <stddef.h>

/* 29 dez 2026: cartao e QR reduzidos para 70% do tamanho original
 * (534x510), a pedido — ficava grande demais no ecra. */
#define CARD_W 374
#define CARD_H 357

/* Devolve o numero de bytes escritos, ou -1. */
int screen_card_build(const char *url, const char *lang, char *out, size_t n);

/* Endereco IPv4 da consola na rede local. 0 se ok. */
int screen_card_local_ip(char *out, size_t n);

#endif
