#ifndef SUBLAYER_CONFIG_H
#define SUBLAYER_CONFIG_H

#include "common.h"

/* Configuração persistente (/data/SubLayer/config.json na consola).
 * Parser JSON feito à mão, sem dependências externas: só são lidos os
 * campos conhecidos; campos desconhecidos são ignorados e valores
 * fora dos limites são rejeitados (mantém-se o valor anterior).
 *
 * 29 dez 2026: removido o itálico (font_italic) — não existe nenhum
 * exemplo, em nenhum dos projetos de overlay PS5 consultados
 * (AniketosHEN incluído), de um estilo de fonte além de 0 (normal) e
 * 1 (negrito) no construtor do UIFont do sistema; o bit que
 * supúnhamos ser "itálico" nunca teve qualquer efeito confirmado — só
 * não fazia nada, daí o utilizador o reportar como quebrado. E o
 * "peso" deixou de ter 3 valores (400/700/900): o sistema só expõe
 * mesmo dois resultados visuais distintos (normal/negrito, por um
 * único bit) — 700 e 900 produziam sempre o mesmo visual que 900
 * (ambos acima do limiar que liga o bit de negrito), daí parecer que
 * "o peso não funciona". Ficam só 400 (normal) e 900 (negrito). */

typedef struct {
    char active_subtitle[SUBLAYER_MAX_PATH]; /* nome do .srt ativo, "" = nenhum */
    int delay_ms;        /* -10000..10000. >0 adianta as legendas (ver sync.h). */
    double fps_src;      /* fps a que as legendas foram feitas (0 = sem correção) */
    double fps_film;     /* fps do filme (0 = sem correção) */
    int font_size;       /* px, 14..96 */
    int font_weight;     /* 400 (normal) ou 900 (negrito); ver nota abaixo */
    int text_effect;     /* 0 nenhum, 1 contorno, 2 sombra, 3 ambos */
    char ui_lang[8];     /* "auto" ou "pt-PT", "en", ... */
    char position[16];   /* "bottom" ou "top" */
    int margin_bottom;   /* px, 0..400 */
    char text_color[16]; /* "#FFFFFF" */
    int brightness;      /* brilho da legenda, 10..100 (%) */
    int box_enabled;     /* 0/1 */
    int box_opacity;     /* 0..100 */
    int qr_enabled;      /* cartao com QR quando um video comeca */
    int overlay_enabled; /* 0/1 */
    int port;            /* 1..65535, por defeito 8081 */
    char subs_dir[SUBLAYER_MAX_PATH];
} SubConfig;

void config_defaults(SubConfig *cfg);

/* Devolve 0 se carregou, 1 se o ficheiro não existe (usa defaults),
 * -1 em erro de leitura/parse (usa defaults, não apaga o ficheiro). */
int config_load(const char *path, SubConfig *cfg);
int config_save(const char *path, const SubConfig *cfg);

/* Fator de correção de fps: fps_src / fps_film, ou 1.0 se algum for 0
 * ou inválido. Ver sync.h para o significado. */
double config_fps_factor(const SubConfig *cfg);

/* Aplica um campo vindo do formulário web ("delay_ms", "fps_src", ...).
 * Devolve 0 se aceite, -1 se chave desconhecida ou valor inválido. */
int config_set_field(SubConfig *cfg, const char *key, const char *value);

#endif /* SUBLAYER_CONFIG_H */
