/* SubLayer / SubLayer — IPC entre o payload principal e o módulo
 * injetado no SceShellUI.
 *
 * O módulo do ShellUI vive noutro processo (SceShellUI) e não pode
 * receber o texto da legenda por chamada direta. A comunicação é por
 * ficheiro: o payload principal escreve a legenda ativa num ficheiro
 * JSON pequeno, de forma atómica (ficheiro temporário + rename), e o
 * módulo lê-o a cada tick e reconcilia os widgets.
 *
 * Ficheiro na PS5: /data/SubLayer/shellui_cue.json
 * Ficheiro no host (testes): /tmp/sublayer_test_shellui_cue.json
 *
 * Formato (uma linha, sem dependências externas):
 *   {"seq":12,"visible":1,"font_size":36,"margin_bottom":80,
 *    "box_opacity":60,"text":"linha 1\nlinha 2"}
 *
 * O "seq" cresce a cada escrita; o módulo só reconcilia quando o
 * seq muda. O "visible" a 0 esconde a legenda (sem texto no ecrã).
 * O texto é UTF-8, com \n entre linhas (máx. 2 linhas, como no
 * overlay.h). O parser é mínimo e tolerante: campos em falta usam
 * os valores por omissão; JSON mal formado é rejeitado sem crash.
 *
 * Código novo, escrito de raiz para o SubLayer, sem cópia de
 * ficheiros de terceiros. Licença do projeto: GPL-3.0 (ver LICENSE).
 */
#ifndef SUBLAYER_SHELLUI_IPC_H
#define SUBLAYER_SHELLUI_IPC_H

#include <stddef.h>
#include <stdint.h>

#define SHELLUI_IPC_MAX_TEXT 512
#define SHELLUI_IPC_MAX_LINE 256

/* Caminho do ficheiro de IPC. Na PS5 é /data/...; no host é /tmp/...
 * (os testes usam o caminho de host).
 *
 * IMPORTANTE: o módulo corre DENTRO do SceShellUI, cujo sandbox vê a
 * partição de dados como /user/data/..., enquanto o payload host a vê
 * como /data/... — é o MESMO ficheiro subjacente, prefixo diferente por
 * sandbox (confirmado no AniketosHEN: "ShellUI names the HEN's files as
 * /user/data/..., util reads /data/..."). Por isso o módulo
 * (SUBLAYER_SHELLUI_MODULE) usa /user/data/... e o host usa /data/...,
 * para lerem/escreverem o mesmo cue e o mesmo marcador de ready. */
#ifdef SUBLAYER_PS5
#  ifdef SUBLAYER_SHELLUI_MODULE
#define SHELLUI_IPC_PATH "/user/data/SubLayer/shellui_cue.json"
#define SHELLUI_IPC_TMP_PATH "/user/data/SubLayer/shellui_cue.json.tmp"
#define SHELLUI_IPC_READY_PATH "/user/data/SubLayer/shellui_ready"
#define SHELLUI_IPC_CLAIM_DIR "/system_tmp/sublayer"
#  else
#define SHELLUI_IPC_PATH "/data/SubLayer/shellui_cue.json"
#define SHELLUI_IPC_TMP_PATH "/data/SubLayer/shellui_cue.json.tmp"
#define SHELLUI_IPC_READY_PATH "/data/SubLayer/shellui_ready"
#define SHELLUI_IPC_CLAIM_DIR "/system_tmp/sublayer"
#  endif
#else
#define SHELLUI_IPC_PATH "/tmp/sublayer_test_shellui_cue.json"
#define SHELLUI_IPC_TMP_PATH "/tmp/sublayer_test_shellui_cue.json.tmp"
#define SHELLUI_IPC_READY_PATH "/tmp/sublayer_test_shellui_ready"
#define SHELLUI_IPC_CLAIM_DIR "/tmp/sublayer_test_claim"
#endif

/* ID de compilação, igual para o payload e para o módulo embutido (o
 * Makefile injeta -DSUBLAYER_BUILD_ID=<timestamp> nos dois). Serve para
 * o payload saber se o módulo VIVO no ShellUI é desta build ou de uma
 * anterior: se for antigo, re-injeta (e o módulo antigo reforma-se). No
 * host (testes) não está definido — fica 0. */
#ifndef SUBLAYER_BUILD_ID
#define SUBLAYER_BUILD_ID 0ULL
#endif

typedef struct {
    uint64_t seq;      /* nº de sequência, cresce a cada escrita */
    int visible;       /* 1 = mostrar legenda, 0 = esconder */
    int font_size;     /* 14..96, por omissão 40 */
    int margin_bottom; /* 0..400, por omissão 48 */
    int box_opacity;   /* 0..100, por omissão 0 (sem fundo) */
    int box_enabled;   /* 1 = faixa de fundo, 0 = só texto */
    int position_bottom; /* 1 = em baixo, 0 = em cima */
    int font_weight;   /* 400 (normal) ou 900 (negrito) — ver config.h */
    int text_effect;   /* 0 nenhum, 1 contorno, 2 sombra, 3 ambos */
    int qr;            /* 1 = mostrar o cartao com o QR code */
    char text_color[8]; /* "#RRGGBB", por omissão #FFFFFF */
    char toast[128];   /* confirmacao no ecra, "" = nenhuma */
    char text[SHELLUI_IPC_MAX_TEXT];
} ShelluiCue;

/* Valores por omissão de uma legenda. */
ShelluiCue shellui_cue_default(void);

/* Serializa uma legenda para JSON numa linha. Devolve nº de bytes
 * escritos (sem o '\0'), ou -1 em erro (buffer pequeno). */
int shellui_cue_serialize(const ShelluiCue *cue, char *out, size_t out_len);

/* Deserializa JSON de uma linha para uma legenda. Devolve 0 se ok,
 * -1 se o JSON estiver mal formado ou faltar o campo "seq".
 * Campos em falta usam os valores por omissão. O texto é
 * des-escapado (\" \\ \n \uXXXX básico ASCII). */
int shellui_cue_parse(const char *json, ShelluiCue *out);

/* Escreve a legenda no ficheiro de IPC, de forma atómica
 * (tmp + rename). Devolve 0 se ok, -1 em erro. */
int shellui_ipc_write(const ShelluiCue *cue);

/* Lê a legenda do ficheiro de IPC. Devolve 0 se ok, -1 se o ficheiro
 * não existir ou estiver mal formado. */
int shellui_ipc_read(ShelluiCue *out);

/* 1 se a legenda a é igual à b (mesmo seq e mesmo texto), 0 se não. */
int shellui_cue_equal(const ShelluiCue *a, const ShelluiCue *b);

#endif /* SUBLAYER_SHELLUI_IPC_H */
