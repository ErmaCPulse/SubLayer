#ifndef SUBLAYER_SYNC_H
#define SUBLAYER_SYNC_H

#include "srt.h"

/* Motor de sincronização.
 *
 * Convenção (igual à da especificação, secção 3.3):
 *   tempo_efetivo = tempo_do_leitor + atraso_manual
 * com a correção de fps aplicada aos tempos das legendas no carregamento.
 *
 * - atraso_ms > 0: as legendas aparecem MAIS CEDO (adiantadas).
 *   atraso_ms < 0: as legendas aparecem MAIS TARDE (atrasadas).
 *   O browser mostra isto por extenso, para não haver confusão.
 * - Correção de fps: uma legenda feita a fps_src para um filme a
 *   fps_film tem os seus tempos multiplicados por fps_src / fps_film.
 *   Exemplo: feita a 25 fps, filme a 23,976 fps -> fator 1,0427:
 *   uma legenda aos 60,000 s passa a aparecer aos 62,562 s.
 *   Sem fps_src/fps_film (0), o fator é 1.0 (sem correção).
 *
 * A procura é linear e devolve a PRIMEIRA legenda cujo intervalo
 * contém o tempo efetivo (início <= t <= fim). Legendas sobrepostas:
 * fica a primeira. Sem legenda ativa, devolve NULL.
 */

double sync_fps_factor(double fps_src, double fps_film);

/* Reescala os tempos de todas as legendas pelo fator (arredonda a ms).
 * Devolve o fator aplicado. Chamar uma só vez, no carregamento. */
double sync_rescale(SrtFile *subs, double factor);

/* Legenda ativa para uma posição do leitor (ms) e um atraso manual (ms). */
const SrtCue *sync_lookup(const SrtFile *subs, long player_ms, long delay_ms);

#endif /* SUBLAYER_SYNC_H */
