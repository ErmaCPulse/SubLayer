/* GPL-3.0. GET por HTTPS com verificacao do certificado (mbedTLS). */
#ifndef SUBLAYER_HTTPS_H
#define SUBLAYER_HTTPS_H
#include <stddef.h>

/* Segue redirecionamentos (so https). "ca" e um PEM terminado em \0.
 * Devolve os bytes do corpo em out, ou -1 com o motivo em err. */
long https_get(const char *url, const unsigned char *ca, size_t ca_len,
               unsigned char *out, size_t max, char *err, size_t err_len);
#endif
