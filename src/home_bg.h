/* Fundo 4K do atalho no ecra inicial: logotipo + QR do menu. GPL-3.0. */
#ifndef SUBLAYER_HOME_BG_H
#define SUBLAYER_HOME_BG_H

#include <stddef.h>

#define HOME_BG_W 3840
#define HOME_BG_H 2160

#define HOME_BG_DDS_LEN (148 + HOME_BG_W * HOME_BG_H)

/* Gera o DDS BC7 (o chamador faz free). url NULL ou vazio: sem QR.
 * Devolve 0 se ok. */
int home_bg_dds(const char *url, unsigned char **out, size_t *len);

#endif
