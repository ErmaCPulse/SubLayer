/* SubLayer PS5 — payload principal.
 *
 * Arranque (igual no host e na PS5):
 *   0. criar as pastas de dados (/data/SubLayer e /data/SubLayer/subs
 *      na PS5) — sem isto, numa consola nova, a config e o log falham
 *      em silêncio porque a pasta não existe (bug do teste de 27 dez
 *      2026). Na PS5 isto é DEPOIS de sair da jail de rootdir: antes
 *      disso, /data seria a jail, não o /data real da consola.
 *   1. ler configuração (/data/SubLayer/config.json; defaults se não existir)
 *   2. carregar a legenda ativa (.srt)
 *   3. arrancar o servidor web (porta 8081, SceNet na PS5)
 *   4. arrancar o leitor de posição (validado na 11.00; 14.42 com disco TODO_DISCOVERY — ver position_reader.h)
 *   5. arrancar o overlay sempre-ativo no SceShellUI
 *      (renderer implementado 27 dez 2026 — ver overlay.h)
 *   6. loop: ler posição 10x/segundo -> legenda ativa -> overlay
 *
 * O firmware é lido do kernel na PS5 (fw_detect(), kernel_get_fw_version
 * do SDK) — nunca assumido. Se a leitura falhar, o perfil fica
 * desconhecido e a posição não assume nenhum processo.
 *
 * Build de host (SUBLAYER_HOST): corre em Linux para testar a lógica
 * e o servidor web. A posição vem sempre como "sem posição" (stub).
 *
 * Build PS5 (SUBLAYER_PS5, ps5-payload-sdk): este main() é o entry
 * point do payload (como nos exemplos do SDK). Arranque sem HEN:
 * jailbreak + Kstuff + Kraken Mount, elfldr na porta 9021. O payload
 * fica residente até a consola desligar; não há signal() na PS5, por
 * isso o loop corre até ao fim da consola. Para chegar a /data, o
 * payload sai da jail de rootdir (kernel_set_proc_rootdir, como no
 * exemplo list_files do SDK) — best effort, registado no log.
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#ifdef SUBLAYER_HOST
#include <signal.h>
#endif
#ifdef SUBLAYER_PS5
#include <ps5/kernel.h>
int sceSystemServiceParamGetInt(int id, int *value);
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Dormir N ms. nanosleep() em vez de usleep(): o usleep() não é
 * declarado nos headers do SDK da PS5 com -std=c11, e está
 * obsoleto no POSIX desde 2008. */
static void sleep_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

#include "common.h"
#include "config.h"
#include "datadirs.h"
#include "firmware.h"
#include "home_icon.h"
#include "log.h"
#include "overlay.h"
#include "position_reader.h"
#include "screen_card.h"
#include "shellui_ipc.h"
#include "srt.h"
#include "subs_formats.h"
#include "sync.h"
#include "webserver.h"

static volatile int g_stop = 0;

#ifdef SUBLAYER_HOST
static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}
#endif

#ifdef SUBLAYER_PS5
/* Na PS5 não há sinais para parar o payload: ele fica residente
 * até a consola desligar. g_stop fica sempre a 0. */
static intptr_t g_saved_rootdir = 0;
static int g_rootdir_escaped = 0;
#endif

static const char *default_path(const char *env, const char *ps5_path,
                                const char *host_path) {
#ifdef SUBLAYER_HOST
    const char *e = getenv(env);
    return e ? e : host_path;
#else
    (void)env;
    (void)host_path;
    return ps5_path;
#endif
}

/* Idioma da consola (parametro de sistema 1). */
static const char *console_lang(void) {
#ifdef SUBLAYER_PS5
    static const char *map[] = {
        "ja", "en", "fr", "es", "de", "it", "nl", "pt-PT", "ru", "ko",
        "zh", "zh", "fi", "sv", "da", "no", "pl", "pt-BR", "en", "tr",
        "es", "ar", "fr"};
    int v = -1;
    int rc = sceSystemServiceParamGetInt(1, &v);
    log_msg("[main] idioma da consola: rc 0x%08x, id %d", (unsigned)rc, v);
    if (rc == 0 && v >= 0 && v < (int)(sizeof(map) / sizeof(map[0])))
        return map[v];
    return "";
#else
    const char *e = getenv("SUBLAYER_LANG");
    return e ? e : "";
#endif
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* O modulo le este ficheiro UMA SO VEZ, ao construir o cartao na
 * primeira passagem da thread de UI (logo a seguir a injecao); o
 * texto fica fixo nos widgets Mono dai em diante (so a legenda e a
 * visibilidade do cartao mudam em tempo real). Por isso o idioma tem
 * de estar certo JA aqui, antes da injecao: mesma logica do browser
 * (lang() em index.html) — a lingua escolhida manualmente no browser
 * (ui_lang, persistida na config) se nao for "auto", senao a lingua
 * selecionada pelo utilizador na propria consola (console_lang()). */
static void write_screen_card(const SubConfig *cfg) {
    static char card[24000];
    char ip[32], url[64];
    const char *lang = strcmp(cfg->ui_lang, "auto") ? cfg->ui_lang : console_lang();
    remove(SHELLUI_IPC_READY_PATH "_card");
    if (screen_card_local_ip(ip, sizeof(ip)) != 0) {
        log_msg("[main] sem endereco de rede; cartao QR desativado");
        return;
    }
    snprintf(url, sizeof(url), "http://%s:%d", ip, cfg->port);
    int len = screen_card_build(url, lang, card, sizeof(card));
    if (len < 0) {
        log_msg("[main] nao consegui gerar o cartao QR");
        return;
    }
    FILE *f = fopen(SHELLUI_IPC_READY_PATH "_card", "w");
    if (!f) return;
    fwrite(card, 1, (size_t)len, f);
    fclose(f);
    log_msg("[main] endereco: %s (cartao QR pronto, %d bytes)", url, len);
}

int main(int argc, char **argv) {
    const char *config_path = default_path("SUBLAYER_CONFIG",
                                           SUBLAYER_PS5_CONFIG, "config.json");
    const char *log_path = default_path("SUBLAYER_LOG",
                                        SUBLAYER_PS5_LOG, "sublayer.log");
    const char *subs_dir = default_path("SUBLAYER_SUBS_DIR",
                                        SUBLAYER_PS5_SUBS_DIR, "testdata/subs");
#ifdef SUBLAYER_PS5
    /* Firmware real, lido do kernel (kernel_get_fw_version, SDK):
     * nunca assumido. Se a leitura falhar, fw = "unknown" e o perfil
     * fica desconhecido — a posição não assume nenhum processo.
     * (Sem registo ainda: o log só tem ficheiro depois de
     * log_init(), mais abaixo.) */
    const char *fw = fw_detect();
#else
    const char *fw = getenv("SUBLAYER_FW");
    if (!fw) fw = "14.42";
#endif

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) config_path = argv[++i];
        else if (strcmp(argv[i], "--subs-dir") == 0 && i + 1 < argc) subs_dir = argv[++i];
        else if (strcmp(argv[i], "--fw") == 0 && i + 1 < argc) fw = argv[++i];
        else if (strcmp(argv[i], "--help") == 0) {
            printf("sublayer " SUBLAYER_VERSION "\n"
                   "Uso: sublayer [--config FICHEIRO] [--subs-dir PASTA] [--fw VERSAO]\n"
                   "Env: SUBLAYER_CONFIG, SUBLAYER_LOG, SUBLAYER_SUBS_DIR, SUBLAYER_FW\n");
            return 0;
        }
    }

    /* ORDEM DO ARRANQUE (27 dez 2026): a fuga da jail de rootdir e a
     * criação das pastas de dados correm ANTES de log_init() — e os
     * passos só são registados DEPOIS, com o ficheiro de log já a
     * funcionar. Antes desta correção, log_init() corria antes de
     * as pastas existirem: os primeiros registos ("arranque
     * standalone", "rootdir", avisos do datadirs) tentavam abrir
     * /data/SubLayer/sublayer.log numa pasta que ainda não
     * existia, falhavam em silêncio e perdiam-se — foi por isso que
     * o log do 2.º teste na consola começa a meio do arranque, na
     * linha "a arrancar (firmware 11.00...)". Os avisos internos do
     * datadir_ensure_all() antes de log_init() vão só para o stderr;
     * o resultado fica registado abaixo, já no ficheiro. */
#ifdef SUBLAYER_PS5
    int rootdir_rc = -1;
    g_saved_rootdir = kernel_get_proc_rootdir(getpid());
    rootdir_rc = kernel_set_proc_rootdir(getpid(), kernel_get_root_vnode());
    g_rootdir_escaped = (rootdir_rc == 0);
#else
    int rootdir_rc = 0;
#endif
    /* Criar as pastas de dados ANTES de ler a config e de arrancar o
     * servidor web — e, na PS5, DEPOIS de sair da jail (ver o passo 0
     * no cabeçalho): criar /data antes da fuga era criar a pasta
     * dentro da jail, não no /data real. No host, cria as pastas-pai
     * dos caminhos configurados. */
    int dd_rc = datadir_ensure_all(config_path, log_path, subs_dir);

    log_init(log_path);
    log_msg("[main] firmware detetado: %s", fw);
    log_msg("[main] SubLayer %s — arranque standalone, sem HEN "
            "(jailbreak + Kstuff + Kraken Mount, elfldr 9021)",
            SUBLAYER_VERSION);
#ifdef SUBLAYER_PS5
    if (rootdir_rc == 0)
        log_msg("[main] rootdir: acesso a /data desbloqueado");
    else
        log_msg("[main] AVISO: nao consegui sair da jail de rootdir "
                "(rc %d); /data pode estar inacessivel", rootdir_rc);
#else
    (void)rootdir_rc;
#endif
    if (dd_rc != 0)
        log_msg("[main] AVISO: nem todas as pastas de dados foram criadas; ver o log acima");
#ifdef SUBLAYER_HOST
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#endif

    const FwProfile *prof = fw_profile_for(fw);
    log_msg("[main] SubLayer %s a arrancar (firmware %s, perfil: %s)",
            SUBLAYER_VERSION, fw, prof ? prof->range : "desconhecido (fora das gamas documentadas)");
    if (prof && !prof->offsets_known)
        log_msg("[main] AVISO: offsets do leitor por descobrir neste firmware "
                "(TODO_DISCOVERY)");
    if (!prof)
        /* 29 dez 2026: "sem perfil conhecido" e so sobre esta tabela de
         * notas (ferramenta de jailbreak/kstuff usada, documentada a
         * dedo); NAO significa que a deteccao da posicao desiste —
         * pr_player_process_for() tenta SceMediaCoreServer em
         * qualquer firmware reconhecivel, validado so na 11.00 (ver
         * position_reader.h). Isto cobre firmwares com jailbreak
         * ainda nao documentados aqui, sem bloquear nada. */
        log_msg("[main] AVISO: firmware sem notas documentadas nesta tabela "
                "(ferramentas de jailbreak desconhecidas aqui); a deteccao da "
                "posicao tenta SceMediaCoreServer na mesma, por melhor "
                "esforco e nao validado fora da 11.00");

    SubConfig cfg;
    int lrc = config_load(config_path, &cfg);
    if (lrc == 1) {
        log_msg("[main] sem config em %s; a usar valores por defeito", config_path);
        if (config_save(config_path, &cfg) != 0)
            log_msg("[main] AVISO: nao consegui guardar a config em %s (ver stderr)",
                    config_path);
    } else if (lrc != 0) {
        log_msg("[main] config em %s com erro; a usar valores por defeito", config_path);
    }
    snprintf(cfg.subs_dir, sizeof(cfg.subs_dir), "%s", subs_dir);

    SrtFile subs;
    memset(&subs, 0, sizeof(subs));
    pr_set_firmware(fw);
    pr_init();
    ov_init();
    log_msg("[main] ov_init concluido; a arrancar servidor web na porta %d",
            cfg.port);

    int wrc = webserver_start(&cfg, &subs, config_path);
    webserver_set_console_lang(console_lang());
    log_msg("[main] webserver_start devolveu %d", wrc);
    if (wrc != 0)
        log_msg("[main] servidor web indisponivel; o payload continua sem configuracao por browser");
    webserver_reload_subs();

    log_msg("[main] pronto. Configurar em http://<IP-da-PS5>:%d/", cfg.port);
    log_msg("[main] legenda ativa: %s",
            cfg.active_subtitle[0] ? cfg.active_subtitle : "(nenhuma)");

    /* Injeção do overlay UMA VEZ, no arranque (27 dez 2026, correção
     * do kernel panic de 23h40): nunca a meio da reprodução. O vídeo
     * ainda não está a correr nesta altura — o payload lança-se
     * antes da reprodução — por isso o SceShellUI pára só o tempo
     * do carregamento do módulo. Se falhar, o payload continua a
     * ler a posição e a servir o menu, sem overlay desenhado.
     *
     * 29 dez 2026 (endurecimento): pequena pausa antes da 1ª
     * tentativa. O payload é lançado pelo elfldr logo no arranque da
     * sessão, quando o SceShellUI pode ainda estar a inicializar-se
     * (threads/estado interno a formar-se); um ptrace attach nesse
     * momento é mais frágil. Dar-lhe um instante para assentar, antes
     * do 1º attach, custa pouco (a reprodução ainda não começou) e
     * reduz a janela onde um attach prematuro provoca uma falha ou
     * instabilidade aleatória. */
#ifdef SUBLAYER_PS5
    sleep_ms(1500);
#endif
    write_screen_card(&cfg);
    ov_try_inject_startup();
#ifdef SUBLAYER_PS5
    /* Depois da injecao e com o servidor ja a escutar; um falhanco aqui
     * nao afeta as legendas. */
    if (wrc == 0) {
        char ip[32], url[64] = "";
        if (screen_card_local_ip(ip, sizeof(ip)) == 0)
            snprintf(url, sizeof(url), "http://%s:%d", ip, cfg.port);
        home_icon_install_ps5(cfg.port, url);
    }
#endif
    unsigned locks_seen = 0;
    long qr_until = 0, qr_last = 0, toast_until = 0;

    OverlayStyle style;
    memset(&style, 0, sizeof(style));
    const SrtCue *shown = NULL;

    while (!g_stop) {
        /* Servidor web na thread principal (sem threads, 27 dez 2026):
         * atende os pedidos HTTP pendentes antes de ler a posição,
         * para a 8081 responder sem atrasar a legenda. */
        webserver_poll();

        /* O overlay segue a config em cada volta: desligar no browser
         * esconde a linha logo, sem ser preciso mudar de legenda. */
        ov_set_enabled(cfg.overlay_enabled);

        PositionSample sample;
        pr_poll(&sample);

        const SrtCue *cue = NULL;
        if (sample.ok && cfg.overlay_enabled && subs.count > 0)
            cue = sync_lookup(&subs, sample.position_ms, cfg.delay_ms);

        style.font_size = cfg.font_size;
        style.position_bottom = strcmp(cfg.position, "bottom") == 0;
        style.margin_bottom = cfg.margin_bottom;
        snprintf(style.text_color, sizeof(style.text_color), "%s", cfg.text_color);
        style.box_enabled = cfg.box_enabled;
        style.box_opacity = cfg.box_opacity;
        style.font_weight = cfg.font_weight;
        style.text_effect = cfg.text_effect;
        style.brightness = cfg.brightness;

        /* Cartao QR: 10 s quando um video comeca. Uma nova fixacao a meio do
         * mesmo filme (recuar, por exemplo) nao o repete durante 10 min. */
        long now = now_ms();
        if (sample.ok && pr_lock_count() != locks_seen) {
            locks_seen = pr_lock_count();
            if (cfg.qr_enabled && cfg.overlay_enabled &&
                (!qr_last || sample.position_ms < 90000 || now - qr_last > 600000)) {
                qr_until = now + 10000;
                qr_last = now;
            }
        }
        if (qr_until && (now >= qr_until || !sample.ok)) qr_until = 0;
        ov_set_qr(qr_until != 0, &style);

        /* Confirmacao de uma alteracao feita no browser: 3 s. */
        char toast[128];
        if (webserver_take_toast(toast, sizeof(toast))) {
            ov_set_toast(toast, &style);
            toast_until = now + 3000;
        } else if (toast_until && now >= toast_until) {
            ov_set_toast("", &style);
            toast_until = 0;
        }

        if (cue) {
            /* Chamado em cada volta: ov_show é idempotente (só republica
             * se o texto OU o estilo mudarem), por isso uma alteração de
             * definição no browser a meio da MESMA legenda reflete-se já
             * no ecrã. */
            char fitted[SUBLAYER_MAX_TEXT];
            subs_fit_two_lines(cue->text, style.font_size, fitted, sizeof(fitted));
            ov_show(fitted, &style);
            shown = cue;
        } else if (!cue && shown) {
            ov_hide();
            shown = NULL;
        }
        webserver_update_status(&sample, cue ? cue->text : "");
        sleep_ms(100); /* 10x por segundo, como na especificação */
    }

    log_msg("[main] a terminar");
    ov_hide();
    ov_shutdown();
    pr_shutdown();
    webserver_stop();
    srt_free(&subs);
#ifdef SUBLAYER_PS5
    if (g_rootdir_escaped)
        kernel_set_proc_rootdir(getpid(), g_saved_rootdir);
#endif
    log_close();
    return 0;
}
