#ifndef SUBLAYER_SRT_H
#define SUBLAYER_SRT_H

#include "common.h"
#include <stddef.h>

/* Parser SRT completo (v1):
 * - UTF-8 com ou sem BOM; Windows-1252 / ISO-8859-1 convertido para UTF-8
 *   (acentos portugueses: ç, ã, õ, é, etc.)
 * - Tempos hh:mm:ss,ms e hh:mm:ss.ms
 * - Índices numéricos (toleram-se índices em falta ou fora de ordem)
 * - Texto com várias linhas (guardado com '\n' entre linhas)
 * - CRLF e LF; blocos mal formados são contados em skipped_blocks e ignorados
 */

typedef struct {
    long start_ms;
    long end_ms;
    int index; /* índice do bloco no ficheiro, -1 se não houver */
    char text[SUBLAYER_MAX_TEXT];
} SrtCue;

typedef struct {
    SrtCue *cues;
    size_t count;
    size_t cap;
    int skipped_blocks;
    char source[SUBLAYER_MAX_PATH];
} SrtFile;

/* Lê um ficheiro .srt do disco. Devolve 0 se leu (mesmo que 0 cues),
 * -1 se não conseguiu abrir/ler. */
int srt_parse_file(const char *path, SrtFile *out);

/* Faz parse de um buffer em memória (usado pelos testes). */
int srt_parse_buffer(const unsigned char *data, size_t len, SrtFile *out);

void srt_free(SrtFile *f);

/* UTF-8 (sem BOM) a partir de UTF-8 ou Windows-1252. malloc'd. */
char *srt_to_utf8(const unsigned char *data, size_t len, size_t *out_len);

/* Converte "hh:mm:ss,ms" (ou com '.') para ms. Devolve 0 se ok, -1 se inválido. */
int srt_parse_timestamp(const char *s, long *out_ms);

/* Formata ms como "hh:mm:ss,ms" (buffer com pelo menos 16 bytes). */
void srt_format_ms(long ms, char *buf, size_t n);

#endif /* SUBLAYER_SRT_H */
