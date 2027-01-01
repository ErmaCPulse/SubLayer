#ifndef SUBLAYER_OVERLAY_H
#define SUBLAYER_OVERLAY_H

/* Overlay — interface.
 *
 * Modelo SEMPRE-ATIVO no SceShellUI (decisão de arquitetura de
 * 27 de dezembro de 2026, após o teste na consola 11.00):
 *
 *  - PrefBar e fps-monitor-panel NÃO aparecem por cima de vídeo de
 *    USB: são ativados por jogos — a consola pede para fechar o jogo
 *    para correr o vídeo e o overlay desaparece com o jogo.
 *  - O Shell Menu do AniketosHEN (L1+R3) ABRE por cima do vídeo a
 *    correr. Isto prova que um overlay do SceShellUI consegue
 *    desenhar por cima de vídeo.
 *  - Conclusão: o overlay do SubLayer NÃO pode ser ativado por
 *    jogos, como os de FPS. Tem de ser sempre ativo no ShellUI,
 *    como o menu do Aniketos: um módulo carregado no SceShellUI,
 *    com os widgets próprios do sistema, que desenha quando há
 *    legenda para mostrar — haja ou não um jogo a correr.
 *    Não há deteção de jogo em lado nenhum deste ficheiro.
 *    ov_is_available() na PS5 significa "módulo ShellUI carregado",
 *    nunca "jogo a correr".
 *
 * O que está implementado aqui (host e PS5, sem consola):
 *  - máquina de estados (ligado/desligado, visível/escondido),
 *    idempotente: mostrar a mesma linha duas vezes não redesenha;
 *  - cálculo de layout puro (ov_layout_for): divisão em linhas,
 *    posição baixo/top, margem, tamanho de fonte, caixa de fundo;
 *  - validação/clamping do estilo vindo da configuração web;
 *  - sonda do ShellUI (ov_probe_shellui, só PS5): encontra o PID
 *    do SceShellUI por sysctl e regista-o — é o passo 0 do renderer.
 *
 * Renderer (implementado 27 dez 2026, POR TESTAR NA CONSOLA):
 *  - módulo injetado no SceShellUI (src/shellui_module.c), sempre
 *    ativo, com Label + Panel semi-transparente em baixo ao centro;
 *  - injetor (src/shellui_inject.c): ptrace attach, pthread_create
 *    e malloc por NID, carregador ELF próprio, stager remoto,
 *    guarda anti-crash (3 falhas seguidas);
 *  - IPC por ficheiro JSON (src/shellui_ipc.c): o payload principal
 *    publica a legenda ativa; o módulo lê-a a cada tick;
 *  - cena: Home primeiro (por cima de vídeo), Game depois
 *    (src/shellui_scene.c) — correção de 27 dez 2026: o overlay TEM
 *    de aparecer por cima de vídeo; só o AniketosHEN o conseguiu;
 *    fps-monitor e PrefBar só se ativam com jogos;
 *  - detour mínimo de Application.Update (src/shellui_detour.c):
 *    só prólogos reconhecidos, o resto é recusado (fail closed);
 *  - símbolos externos por firmware (src/shellui_symbols.c):
 *    resolvidos POR NOME, sem endereços fixos; 11.00 e 14.42 ainda
 *    por validar — nenhum símbolo está validado até ao primeiro
 *    teste na consola.
 *  Fonte principal do mecanismo: AniketosHEN (GPL-3.0-or-later);
 *  secundária: fps-monitor-panel (GPL-3.0). Nenhum ficheiro deles
 *  foi copiado para o projeto — o código é novo, escrito de raiz,
 *  com créditos em THIRD_PARTY_LICENSES.md. O projeto é GPL-3.0
 *  (ver LICENSE).
 *  Até ao primeiro teste na consola, ov_show() na PS5 publica no
 *  IPC e devolve -1 enquanto o módulo não sinalizar ready — sem
 *  fingir que desenhou. No host, ov_show() regista no log o que
 *  seria desenhado (stub), o que
 *  permite testar o ciclo completo (posição -> legenda -> overlay)
 *  sem consola.
 */

#define OV_MAX_LINES 2
#define OV_MAX_LINE_LEN 512

typedef struct {
    int font_size;      /* px, 14..96 */
    int position_bottom; /* 1 = em baixo, 0 = em cima */
    int margin_bottom;  /* px, 0..400 */
    char text_color[16];
    int box_enabled;
    int box_opacity;    /* 0..100 */
    int font_weight;    /* 400 (normal) ou 900 (negrito) — ver config.h */
    int text_effect;    /* 0..3 */
    int brightness;     /* 10..100 (%); 0 = nao definido = 100 */
} OverlayStyle;

typedef struct {
    int visible;        /* 1 se há algo para desenhar */
    int enabled;        /* 1 se o overlay está ligado na config */
    int has_position;   /* 1 se há posição válida do leitor */
    char reason[64];    /* "ok" | "disabled" | "no-position" | "no-cue" */
    char lines[OV_MAX_LINES][OV_MAX_LINE_LEN];
    int n_lines;        /* 0..2 */
    int font_size;
    int position_bottom;
    int margin_bottom;
    int box_enabled;
    int box_opacity;
    char text_color[16];
} OvLayout;

/* Estado interno (para o servidor web e para testes). */
typedef struct {
    int enabled;        /* ligado/desligado (config overlay_enabled) */
    int available;      /* 1 se o overlay real está ativo, 0 se é stub */
    int visible;        /* 1 se há uma linha a ser mostrada neste momento */
    char current_text[OV_MAX_LINE_LEN * OV_MAX_LINES];
    unsigned long shows;  /* nº de vezes que uma linha foi mostrada */
    unsigned long hides;  /* nº de vezes que o overlay foi escondido */
} OvState;

int ov_init(void);
int ov_is_available(void); /* 1 se o overlay real está ativo, 0 se é stub */
/* Sonda do ShellUI (só PS5; no host devolve -1): encontra o PID do
 * SceShellUI por sysctl e regista-o no log. É o passo 0 do renderer
 * — encontrar o processo-alvo da injeção.
 * Devolve o PID, ou -1 se não o encontrar. Nunca injeta nada. */
int ov_probe_shellui(void);
/* Liga/desliga o overlay sem jogo a correr (config overlay_enabled).
 * Desligar esconde a linha atual. */
void ov_set_enabled(int enabled);
int ov_is_enabled(void);
/* Tentativa ÚNICA de injeção no arranque (chamada pelo main, uma
 * vez por sessão, ANTES de haver vídeo a correr — ver ov_show):
 * a injeção NUNCA acontece a meio da reprodução. Devolve 0 se o
 * módulo sinalizou ready, -1 se não. Depois disto, ov_show() só
 * publica no IPC e verifica o ready — nunca volta a injetar. */
int ov_try_inject_startup(void);
void ov_get_state(OvState *out);
/* Valida e corrige um estilo (clamping aos limites da config).
 * Devolve 0 se o estilo já era válido, 1 se foi corrigido. */
int ov_validate_style(OverlayStyle *style);
/* Cálculo puro de layout: que linhas desenhar, onde, e com que caixa.
 * Não toca no renderer — é testável no host. text pode ser NULL
 * (sem legenda) ou "" (sem legenda). has_position=0 -> "no-position"
 * e visible=0: sem posição do leitor, não há legenda. */
OvLayout ov_layout_for(const char *text, const OverlayStyle *style,
                       int enabled, int has_position);
/* Mostra uma linha (texto já com '\n' entre linhas, se houver).
 * Devolve 0 se aceite, -1 se o overlay estiver desligado/indisponível. */
int ov_show(const char *text, const OverlayStyle *style);
int ov_hide(void);
/* Mostra/esconde o cartao do QR code (independente das legendas). */
void ov_set_qr(int on, const OverlayStyle *style);
/* Confirmacao curta no lado oposto ao da legenda ("" = esconder). */
void ov_set_toast(const char *text, const OverlayStyle *style);
void ov_shutdown(void);

#endif /* SUBLAYER_OVERLAY_H */
