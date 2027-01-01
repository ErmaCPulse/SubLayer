/* Overlay — modelo SEMPRE-ATIVO no SceShellUI (ver overlay.h).
 *
 * Implementado: máquina de estados, validação de estilo, cálculo
 * de layout puro (testável no host, sem consola) e sonda do
 * SceShellUI na PS5 (ov_probe_shellui).
 *
 * Renderer (implementado 27 dez 2026, por testar na consola):
 * módulo injetado no SceShellUI (src/shellui_module.c), injetor
 * (src/shellui_inject.c), IPC por ficheiro JSON (src/shellui_ipc.c)
 * e símbolos por firmware (src/shellui_symbols.c). ov_show() na PS5
 * publica a legenda no IPC e verifica o ready — NUNCA injeta (a
 * injeção é única, no arranque, por ov_try_inject_startup; antes
 * era na primeira legenda, com o vídeo a correr, e a primeira
 * tentativa de ptrace attach falhou deixando o SceShellUI parado —
 * kernel panic de 27 dez 2026, 23h40). Enquanto o módulo não
 * sinalizar ready, devolve -1, sem fingir que desenhou. No host,
 * ov_show() regista no log o que seria desenhado.
 */
#include "overlay.h"

#include "log.h"
#include "ps5_proc.h"
#include "shellui_inject.h"
#include "shellui_ipc.h"
#include <stdio.h>
#include <string.h>
#ifdef SUBLAYER_PS5
#include <unistd.h>
#endif

static int g_enabled = 0;
static int g_qr = 0;
static char g_toast[128] = "";
static int g_visible = 0;
static char g_current[OV_MAX_LINE_LEN * OV_MAX_LINES] = "";
static unsigned long g_shows = 0, g_hides = 0;
static int g_shellui_pid = -1;
static ShelluiInjectState g_inject;
static unsigned long long g_ipc_seq = 0;

/* Brilho da legenda: escurece a cor do texto "#RRGGBB" (o contorno e a
 * sombra sao pretos, nao mudam). Em HDR o branco do ecra de sistema pode
 * ficar demasiado forte; baixar o RGB reduz-lhe a luminancia. Feito aqui
 * para o modulo do ShellUI nao precisar de mudar. */
static void ov_scale_color(char *hex, int percent) {
    unsigned r, g, b;
    if (percent <= 0 || percent >= 100) return;
    if (percent < 10) percent = 10;
    if (sscanf(hex, "#%2x%2x%2x", &r, &g, &b) != 3) return;
    snprintf(hex, 8, "#%02X%02X%02X", (r * percent + 50) / 100,
             (g * percent + 50) / 100, (b * percent + 50) / 100);
}

/* Publica a legenda ativa no ficheiro de IPC para o módulo do
 * ShellUI. Devolve 0 se ok. */
static int ov_publish_ipc(const char *text, const OverlayStyle *style,
                          int visible) {
    ShelluiCue cue = shellui_cue_default();
    cue.seq = ++g_ipc_seq;
    cue.visible = visible ? 1 : 0;
    cue.font_size = style ? style->font_size : 48;
    cue.margin_bottom = style ? style->margin_bottom : 70;
    if (style) {
        cue.font_weight = style->font_weight ? style->font_weight : 900;
        cue.text_effect = style->text_effect;
    }
    cue.box_opacity = style ? style->box_opacity : 0;
    cue.box_enabled = style ? style->box_enabled : 0;
    cue.position_bottom = style ? style->position_bottom : 1;
    snprintf(cue.text_color, sizeof(cue.text_color), "%s",
             (style && style->text_color[0]) ? style->text_color : "#FFFFFF");
    ov_scale_color(cue.text_color, style ? style->brightness : 100);
    cue.qr = g_qr;
    snprintf(cue.toast, sizeof(cue.toast), "%s", g_toast);
    if (text) snprintf(cue.text, sizeof(cue.text), "%s", text);
    return shellui_ipc_write(&cue);
}

int ov_probe_shellui(void) {
#ifdef SUBLAYER_PS5
    int pid = ps5_find_pid("SceShellUI");
    g_shellui_pid = pid;
    if (pid > 0)
        log_msg("[overlay] SceShellUI encontrado (PID %d); renderer "
                "por modulo injetado (por testar na consola)", pid);
    else
        log_msg("[overlay] SceShellUI nao encontrado (sonda)");
    return pid;
#else
    (void)g_shellui_pid;
    return -1;
#endif
}

int ov_init(void) {
    g_enabled = 1;
    g_visible = 0;
    g_current[0] = '\0';
    g_shows = g_hides = 0;
    shellui_inject_state_init(&g_inject);
#ifdef SUBLAYER_PS5
    log_msg("[overlay] modelo sempre-ativo SceShellUI: renderer por "
            "modulo injetado (AniketosHEN como referencia principal, "
            "fps-monitor como secundaria); ver THIRD_PARTY_LICENSES.md");
    ov_probe_shellui();
#else
    log_msg("[overlay] stub ativo (host): modelo sempre-ativo, sem jogo a correr");
#endif
    return 0;
}

int ov_is_available(void) {
    /* Disponível só quando o módulo do ShellUI sinalizou ready.
     * NUNCA depende de haver um jogo a correr. */
    return shellui_inject_ready() ? 1 : 0;
}

void ov_set_enabled(int enabled) {
    g_enabled = enabled ? 1 : 0;
    if (!g_enabled && g_visible) {
        g_visible = 0;
        g_current[0] = '\0';
        g_hides++;
        log_msg("[overlay] desligado: linha escondida");
    }
}

int ov_is_enabled(void) {
    return g_enabled;
}

/* Injeção ÚNICA no arranque (27 dez 2026, correção do kernel panic
 * de 23h40): antes, ov_show() tentava injetar na PRIMEIRA legenda,
 * com o vídeo já a correr — e a primeira tentativa de ptrace
 * attach falhou deixando o SceShellUI parado (imagem congelada,
 * interface sem responder, áudio a continuar), com as tentativas
 * seguintes a falharem com EEXIST (já traced). Agora a injeção só
 * corre aqui, uma vez por sessão, antes da reprodução: o ShellUI
 * é parado só o tempo do carregamento do módulo e retomado
 * (detach) ANTES da espera pelo ready. ov_show() nunca injeta. */
int ov_try_inject_startup(void) {
#ifdef SUBLAYER_PS5
    /* NÃO saltar por causa de um marcador ready existente: o ficheiro
     * ready vive em /data e SOBREVIVE ao reboot da consola, por isso num
     * arranque novo (ShellUI acabado de nascer, SEM módulo) o marcador
     * velho faria-nos crer que já estava injetado e saltávamos a injeção
     * — ficando sem overlay. Como a injeção corre uma vez, no arranque,
     * ANTES de haver vídeo, injetar sempre é seguro: shellui_inject_once
     * limpa os marcadores velhos e injeta de fresco o módulo embutido
     * (sempre o desta build).
     *
     * 29 dez 2026 (endurecimento): tentativas repetidas com pausa, em
     * vez de uma única tentativa. O SceShellUI pode ainda estar a
     * inicializar-se mesmo quando o payload arranca (lançado pelo
     * elfldr logo no início da sessão), o que torna o 1º ptrace
     * attach mais frágil — um dos suspeitos para os crashes
     * intermitentes relatados. Cada tentativa falhada já repõe o
     * alvo (shellui_inject_once nunca sai com o ShellUI parado); por
     * isso repetir é seguro, até à guarda de
     * SHELLUI_INJECT_MAX_FAILURES falhas seguidas, que já existia
     * mas nunca chegava a ser exercida com uma única tentativa. */
    int rc = -1;
    for (int tent = 1; tent <= SHELLUI_INJECT_MAX_FAILURES; tent++) {
        if (g_inject.consecutive_failures >= SHELLUI_INJECT_MAX_FAILURES) {
            log_msg("[overlay] arranque: guarda anti-crash ativa (%d falhas "
                    "seguidas); sem injeção", SHELLUI_INJECT_MAX_FAILURES);
            return -1;
        }
        log_msg("[overlay] arranque: a tentar injetar o modulo no "
                "SceShellUI (antes da reproducao; tentativa %d/%d)",
                tent, SHELLUI_INJECT_MAX_FAILURES);
        rc = shellui_inject_once(&g_inject);
        if (rc == 0) {
            log_msg("[overlay] arranque: modulo ShellUI ready");
            return 0;
        }
        log_msg("[overlay] arranque: injecao falhou (%s)",
                g_inject.last_error);
        if (tent < SHELLUI_INJECT_MAX_FAILURES) {
            log_msg("[overlay] arranque: nova tentativa em 2 s");
            usleep(2000 * 1000);
        }
    }
    log_msg("[overlay] arranque: todas as tentativas falharam; o payload "
            "continua sem overlay desenhado");
    return rc;
#else
    return -1; /* host: sem consola, sem injeção */
#endif
}

void ov_get_state(OvState *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->enabled = g_enabled;
    out->available = ov_is_available();
    out->visible = g_visible;
    snprintf(out->current_text, sizeof(out->current_text), "%s", g_current);
    out->shows = g_shows;
    out->hides = g_hides;
}

int ov_validate_style(OverlayStyle *style) {
    if (!style) return -1;
    int fixed = 0;
    if (style->font_size < 14) { style->font_size = 14; fixed = 1; }
    if (style->font_size > 96) { style->font_size = 96; fixed = 1; }
    if (style->margin_bottom < 0) { style->margin_bottom = 0; fixed = 1; }
    if (style->margin_bottom > 400) { style->margin_bottom = 400; fixed = 1; }
    if (style->box_opacity < 0) { style->box_opacity = 0; fixed = 1; }
    if (style->box_opacity > 100) { style->box_opacity = 100; fixed = 1; }
    if (style->position_bottom != 0 && style->position_bottom != 1) {
        style->position_bottom = 1; fixed = 1;
    }
    if (style->box_enabled != 0 && style->box_enabled != 1) {
        style->box_enabled = 1; fixed = 1;
    }
    if (!style->text_color[0]) {
        snprintf(style->text_color, sizeof(style->text_color), "#FFFFFF");
        fixed = 1;
    }
    return fixed;
}

OvLayout ov_layout_for(const char *text, const OverlayStyle *style,
                       int enabled, int has_position) {
    OvLayout lay;
    memset(&lay, 0, sizeof(lay));
    lay.enabled = enabled ? 1 : 0;
    lay.has_position = has_position ? 1 : 0;

    OverlayStyle st;
    if (style) {
        st = *style;
    } else {
        memset(&st, 0, sizeof(st));
        st.font_size = 36;
        st.position_bottom = 1;
        st.margin_bottom = 80;
        snprintf(st.text_color, sizeof(st.text_color), "#FFFFFF");
        st.box_enabled = 1;
        st.box_opacity = 60;
    }
    ov_validate_style(&st);
    lay.font_size = st.font_size;
    lay.position_bottom = st.position_bottom;
    lay.margin_bottom = st.margin_bottom;
    lay.box_enabled = st.box_enabled;
    lay.box_opacity = st.box_opacity;
    snprintf(lay.text_color, sizeof(lay.text_color), "%s", st.text_color);

    if (!enabled) {
        snprintf(lay.reason, sizeof(lay.reason), "disabled");
        return lay;
    }
    if (!has_position) {
        /* Sem posição do leitor, não há legenda — nunca inventar. */
        snprintf(lay.reason, sizeof(lay.reason), "no-position");
        return lay;
    }
    if (!text || !text[0]) {
        snprintf(lay.reason, sizeof(lay.reason), "no-cue");
        return lay;
    }

    /* Dividir em até 2 linhas pelo '\n' do SRT. Linhas a mais são
     * cortadas (v1: uma legenda, no máximo duas linhas). */
    const char *p = text;
    int n = 0;
    while (n < OV_MAX_LINES && p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= OV_MAX_LINE_LEN) len = OV_MAX_LINE_LEN - 1;
        memcpy(lay.lines[n], p, len);
        lay.lines[n][len] = '\0';
        n++;
        p = nl ? nl + 1 : NULL;
    }
    lay.n_lines = n;
    lay.visible = n > 0 ? 1 : 0;
    snprintf(lay.reason, sizeof(lay.reason), "ok");
    return lay;
}

static OverlayStyle g_current_style;
static int g_have_style = 0;

int ov_show(const char *text, const OverlayStyle *style) {
    if (!g_enabled || !text) return -1;
    /* Idempotente: só salta se o texto E o estilo forem iguais ao que já
     * está no ecrã. Assim, mudar uma definição no browser (tamanho, cor,
     * posição, fundo) durante a MESMA legenda força uma nova publicação e
     * o módulo aplica em tempo real. */
    if (g_visible && strcmp(g_current, text) == 0 && g_have_style && style &&
        memcmp(&g_current_style, style, sizeof(*style)) == 0)
        return 0;
    OverlayStyle st;
    if (style) st = *style;
    else {
        memset(&st, 0, sizeof(st));
        st.font_size = 36; st.position_bottom = 1; st.margin_bottom = 80;
        snprintf(st.text_color, sizeof(st.text_color), "#FFFFFF");
        st.box_enabled = 1; st.box_opacity = 60;
    }
    ov_validate_style(&st);
    OvLayout lay = ov_layout_for(text, &st, g_enabled, 1);
    if (!lay.visible) return -1;
    snprintf(g_current, sizeof(g_current), "%s", text);
    g_current_style = st;
    g_have_style = 1;
    g_visible = 1;
    g_shows++;
    /* Publicar a legenda no IPC para o módulo do ShellUI. */
    ov_publish_ipc(text, &st, 1);
#ifdef SUBLAYER_PS5
    /* NUNCA injetar aqui (27 dez 2026, correção do kernel panic de
     * 23h40): a injeção só corre uma vez, no arranque, via
     * ov_try_inject_startup(), antes de haver vídeo a correr.
     * Aqui só se verifica se o módulo já sinalizou ready. */
    if (!shellui_inject_ready()) {
        log_msg("[overlay] modulo ShellUI ainda sem ready: linha "
                "publicada no IPC (%d linha(s)) mas NAO desenhada: %s",
                lay.n_lines, text);
        return -1;
    }
    return 0;
#else
    log_msg("[overlay-stub] SHOW (%d linha(s), %s, fonte %d, margem %d): %s",
            lay.n_lines, lay.position_bottom ? "baixo" : "topo",
            lay.font_size, lay.margin_bottom, text);
    return 0;
#endif
}

void ov_set_qr(int on, const OverlayStyle *style) {
    on = on ? 1 : 0;
    if (on == g_qr) return;
    g_qr = on;
    log_msg("[overlay] cartao QR %s", on ? "mostrado" : "escondido");
    ov_publish_ipc(g_visible ? g_current : "",
                   g_have_style ? &g_current_style : style, g_visible);
}

void ov_set_toast(const char *text, const OverlayStyle *style) {
    if (!g_enabled || (!text[0] && !g_toast[0])) return;
    snprintf(g_toast, sizeof(g_toast), "%s", text);
    ov_publish_ipc(g_visible ? g_current : "",
                   g_have_style && g_visible ? &g_current_style : style,
                   g_visible);
}

int ov_hide(void) {
    if (!g_enabled) return -1;
    if (!g_visible) return 0;
    g_visible = 0;
    g_current[0] = '\0';
    g_hides++;
    ov_publish_ipc("", g_have_style ? &g_current_style : NULL, 0);
    log_msg("[overlay] legenda escondida");
    return 0;
}

void ov_shutdown(void) {
    g_enabled = 0;
    g_visible = 0;
    g_current[0] = '\0';
}
