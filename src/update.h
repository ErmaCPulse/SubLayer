/* GPL-3.0. Atualizacao a pedido do utilizador: descarrega o .elf de uma
 * release do repositorio do SubLayer, confirma o SHA-256 e substitui as
 * copias do Payload Manager. So tem efeito no proximo arranque. */
#ifndef SUBLAYER_UPDATE_H
#define SUBLAYER_UPDATE_H

#include <stddef.h>

#define UPDATE_REPO "https://github.com/ErmaCPulse/SubLayer"
#define UPDATE_MAX (8 * 1024 * 1024)

/* "v0.7", "v0.7b"... -> numero comparavel; -1 se o formato nao serve. */
long update_version_key(const char *v);
void update_sha256_hex(const unsigned char *data, size_t n, char out[65]);
/* Substitui os SubLayer*.elf em dir e nas subpastas (ate "depth").
 * Devolve quantos substituiu. */
int update_replace(const char *dir, int depth, const unsigned char *data, size_t n);

/* NULL se correu bem (saved = copia guardada, *replaced = substituidos),
 * senao: "version", "download", "verify", "write". */
const char *update_install(const char *tag, const char *sha256,
                           const char *data_dir, char *saved, size_t saved_len,
                           int *replaced);
#endif
