#ifndef SUBLAYER_SUBS_FORMATS_H
#define SUBLAYER_SUBS_FORMATS_H

/* Formatos de legenda: SRT, ASS/SSA e SUB (MicroDVD, texto). O VobSub
 * (.sub binario com .idx, imagens) nao e suportado. */
#include "srt.h"

#define SUBS_ERR_READ  (-1)
#define SUBS_ERR_IMAGE (-2) /* VobSub: imagens, nao texto */

int subs_has_ext(const char *name);

/* fps_video/fps_subs so interessam ao MicroDVD (tempos em fotogramas):
 * usa-se fps_video, senao o indicado no ficheiro, senao fps_subs,
 * senao 23.976. Devolve 0, SUBS_ERR_READ ou SUBS_ERR_IMAGE. */
int subs_parse_file(const char *path, double fps_video, double fps_subs,
                    SrtFile *out);
int subs_parse_buffer(const char *name, const unsigned char *data, size_t len,
                      double fps_video, double fps_subs, SrtFile *out);
int subs_is_frame_based(const char *name);

/* Garante no maximo duas linhas, equilibradas, para o tamanho de letra. */
void subs_fit_two_lines(const char *in, int font_size, char *out, size_t n);

#endif
