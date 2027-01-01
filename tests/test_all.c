/* Testes unitários do SubLayer (host, sem consola).
 * Correr com: make test
 * Cada teste imprime PASS/FAIL e o programa devolve 0 se todos passarem.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/config.h"
#include "../src/datadirs.h"
#include "../src/firmware.h"
#include "../src/home_bg.h"
#include "../src/home_icon.h"
#include "../src/log.h"
#include "../src/overlay.h"
#include "../src/position_reader.h"
#include "../src/ps5_proc.h"
#include "../src/shellui_detour.h"
#include "../src/shellui_inject.h"
#include "../src/shellui_ipc.h"
#include "../src/shellui_scene.h"
#include "../src/shellui_symbols.h"
#include "../src/srt.h"
#include "../src/subs_import.h"
#include "../src/sync.h"
#include "../src/webserver.h"
#include "../src/subs_formats.h"
#include "../src/screen_card.h"
#include "../src/profiles.h"
#include "../src/update.h"

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, ...) do { \
    if (cond) { g_pass++; printf("  PASS: " __VA_ARGS__); printf("\n"); } \
    else { g_fail++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } \
} while (0)

/* ---------- SRT ---------- */

static const char *SRT_BASICO =
    "1\n"
    "00:00:01,000 --> 00:00:04,000\n"
    "Olá, mundo.\n"
    "\n"
    "2\n"
    "00:00:05,500 --> 00:00:08,000\n"
    "Segunda linha\n"
    "com duas linhas.\n"
    "\n"
    "3\n"
    "00:01:00.250 --> 00:01:02,000\n"
    "Ponto em vez de vírgula.\n";

static void test_srt_basico(void) {
    printf("[srt basico]\n");
    SrtFile f;
    CHECK(srt_parse_buffer((const unsigned char *)SRT_BASICO,
                           strlen(SRT_BASICO), &f) == 0, "parse ok");
    CHECK(f.count == 3, "3 legendas (tem %zu)", f.count);
    CHECK(f.skipped_blocks == 0, "0 blocos ignorados");
    CHECK(f.cues[0].start_ms == 1000 && f.cues[0].end_ms == 4000,
          "tempos da 1a legenda 1000-4000");
    CHECK(strcmp(f.cues[0].text, "Olá, mundo.") == 0,
          "texto da 1a legenda");
    CHECK(strcmp(f.cues[1].text, "Segunda linha\ncom duas linhas.") == 0,
          "texto com duas linhas guardado com \\n");
    CHECK(f.cues[2].start_ms == 60250, "separador '.' aceite (60250 ms)");
    CHECK(f.cues[2].index == 3, "índice 3");
    srt_free(&f);
}

static void test_srt_bom_e_win1252(void) {
    printf("[srt BOM + Windows-1252]\n");
    /* BOM + ficheiro legacy (não UTF-8): "Olá, ção" em Windows-1252,
     * onde á=0xE1, ç=0xE7, ã=0xE3. Um ficheiro real é UTF-8 OU legacy,
     * nunca misturado — o caminho UTF-8 já é testado em test_srt_basico. */
    unsigned char data[] = {
        0xEF, 0xBB, 0xBF,
        '1', '\n',
        '0', '0', ':', '0', '0', ':', '0', '1', ',', '0', '0', '0',
        ' ', '-', '-', '>', ' ',
        '0', '0', ':', '0', '0', ':', '0', '2', ',', '0', '0', '0', '\n',
        'O', 'l', 0xE1, ',', ' ', 0xE7, 0xE3, 'o', '\n',
        '\n',
        /* 0x80 = € em Windows-1252 */
        '2', '\n',
        '0', '0', ':', '0', '0', ':', '0', '3', ',', '0', '0', '0',
        ' ', '-', '-', '>', ' ',
        '0', '0', ':', '0', '0', ':', '0', '4', ',', '0', '0', '0', '\n',
        '1', '0', 0x80, '\n',
    };
    SrtFile f;
    CHECK(srt_parse_buffer(data, sizeof(data), &f) == 0, "parse ok");
    CHECK(f.count == 2, "2 legendas (tem %zu)", f.count);
    CHECK(strcmp(f.cues[0].text, "Olá, ção") == 0,
          "acentos Windows-1252 convertidos (\"%s\")", f.cues[0].text);
    CHECK(strstr(f.cues[1].text, "\xE2\x82\xAC") != NULL,
          "0x80 convertido em € (UTF-8)");
    srt_free(&f);
}

static void test_srt_malformado(void) {
    printf("[srt malformado]\n");
    const char *bad =
        "1\n"
        "00:00:01,000 --> 00:00:04,000\n"
        "Boa.\n"
        "\n"
        "isto não é um bloco válido\n"
        "nem isto\n"
        "\n"
        "2\n"
        "00:00:05,000 --> 00:00:03,000\n" /* fim antes do início */
        "Tempo invertido.\n"
        "\n"
        "3\n"
        "00:00:06,000 --> 00:00:07,000\n"
        "Boa outra vez.\n";
    SrtFile f;
    CHECK(srt_parse_buffer((const unsigned char *)bad, strlen(bad), &f) == 0,
          "parse não rebenta com blocos maus");
    CHECK(f.count == 2, "só as 2 boas (tem %zu)", f.count);
    CHECK(f.skipped_blocks == 2, "2 blocos ignorados (tem %d)", f.skipped_blocks);
    srt_free(&f);

    long ms = 0;
    CHECK(srt_parse_timestamp("01:02:03,456", &ms) == 0 && ms == 3723456,
          "timestamp 01:02:03,456 = 3723456 ms");
    CHECK(srt_parse_timestamp("00:00:01,000", &ms) == 0 && ms == 1000,
          "timestamp 00:00:01,000 = 1000 ms");
    CHECK(srt_parse_timestamp("banana", &ms) != 0, "timestamp inválido rejeitado");
    CHECK(srt_parse_timestamp("00:61:00,000", &ms) != 0, "minutos 61 rejeitados");
    char buf[16];
    srt_format_ms(3723456, buf, sizeof(buf));
    CHECK(strcmp(buf, "01:02:03,456") == 0, "formatar 3723456 -> 01:02:03,456");
}

/* ---------- sincronização ---------- */

static SrtFile make_subs(void) {
    SrtFile f;
    srt_parse_buffer((const unsigned char *)SRT_BASICO, strlen(SRT_BASICO), &f);
    return f;
}

static void test_sync(void) {
    printf("[sync]\n");
    SrtFile f = make_subs();
    const SrtCue *c;

    c = sync_lookup(&f, 2000, 0);
    CHECK(c && c->index == 1, "pos 2000 ms -> legenda 1");
    c = sync_lookup(&f, 1000, 0);
    CHECK(c && c->index == 1, "fronteira inicial 1000 ms -> legenda 1");
    c = sync_lookup(&f, 4000, 0);
    CHECK(c && c->index == 1, "fronteira final 4000 ms -> legenda 1");
    c = sync_lookup(&f, 4001, 0);
    CHECK(c == NULL, "4001 ms -> sem legenda");
    c = sync_lookup(&f, 4500, 0);
    CHECK(c == NULL, "4500 ms (intervalo) -> sem legenda");
    c = sync_lookup(&f, 6000, 0);
    CHECK(c && c->index == 2, "6000 ms -> legenda 2");

    /* atraso: +500 adianta (mostra mais cedo), -500 atrasa */
    c = sync_lookup(&f, 500, 500);
    CHECK(c && c->index == 1, "pos 500 + atraso 500 -> legenda 1 (adiantada)");
    c = sync_lookup(&f, 1000, -500);
    CHECK(c == NULL, "pos 1000 + atraso -500 -> ainda sem legenda");
    c = sync_lookup(&f, 1500, -500);
    CHECK(c && c->index == 1, "pos 1500 + atraso -500 -> legenda 1");

    /* fps: 25 -> 23,976 = fator 1,0427 */
    double fac = sync_fps_factor(25, 23.976);
    CHECK(fabs(fac - 1.04271) < 0.0005, "fator 25/23,976 = %.5f", fac);
    CHECK(sync_fps_factor(0, 25) == 1.0, "fps_src 0 -> fator 1.0");
    CHECK(sync_fps_factor(25, 0) == 1.0, "fps_film 0 -> fator 1.0");
    CHECK(sync_fps_factor(25, 25) == 1.0, "25/25 -> fator 1.0");

    SrtFile g = make_subs();
    sync_rescale(&g, fac);
    CHECK(g.cues[0].start_ms == 1043 && g.cues[0].end_ms == 4171,
          "rescale 25->23,976: 1000-4000 passa a 1043-4171 (tem %ld-%ld)",
          g.cues[0].start_ms, g.cues[0].end_ms);
    c = sync_lookup(&g, 1043, 0);
    CHECK(c && c->index == 1, "depois do rescale, 1043 ms -> legenda 1");
    c = sync_lookup(&g, 1000, 0);
    CHECK(c == NULL, "depois do rescale, 1000 ms -> sem legenda");

    srt_free(&f);
    srt_free(&g);
}

/* ---------- config ---------- */

static void test_config(void) {
    printf("[config]\n");
    SubConfig cfg;
    config_defaults(&cfg);
    CHECK(cfg.port == 8081, "porta por defeito 8081");
    CHECK(cfg.delay_ms == 0, "atraso por defeito 0");
    CHECK(cfg.font_size == 48, "fonte por defeito 48");
    CHECK(strcmp(cfg.position, "bottom") == 0, "posição por defeito bottom");
    CHECK(cfg.box_enabled == 0, "fundo desligado por defeito (so texto)");
    CHECK(cfg.overlay_enabled == 1, "overlay ligado por defeito");
    CHECK(config_fps_factor(&cfg) == 1.0, "sem fps -> fator 1.0");

    CHECK(config_set_field(&cfg, "delay_ms", "250") == 0 && cfg.delay_ms == 250,
          "delay_ms 250 aceite");
    CHECK(config_set_field(&cfg, "delay_ms", "99999") != 0,
          "delay_ms 99999 rejeitado");
    CHECK(config_set_field(&cfg, "fps_src", "25") == 0 &&
          fabs(config_fps_factor(&cfg) - 1.0) < 0.001,
          "só fps_src, sem fps_film -> fator continua 1.0");
    CHECK(config_set_field(&cfg, "fps_film", "23.976") == 0 &&
          fabs(config_fps_factor(&cfg) - 1.04271) < 0.0005,
          "fps_src 25 + fps_film 23,976 -> fator 1,0427");
    CHECK(config_set_field(&cfg, "position", "top") == 0 &&
          strcmp(cfg.position, "top") == 0, "position top aceite");
    CHECK(config_set_field(&cfg, "position", "meio") != 0,
          "position inválida rejeitada");
    CHECK(config_set_field(&cfg, "campo_que_nao_existe", "1") != 0,
          "campo desconhecido rejeitado");

    const char *tmp = "/tmp/sublayer-test-config.json";
    CHECK(config_save(tmp, &cfg) == 0, "guardar config");
    SubConfig cfg2;
    CHECK(config_load(tmp, &cfg2) == 0, "carregar config");
    CHECK(cfg2.delay_ms == 250 && strcmp(cfg2.position, "top") == 0,
          "round-trip: delay 250 e position top preservados");
    CHECK(fabs(cfg2.fps_src - 25) < 0.001 &&
          fabs(cfg2.fps_film - 23.976) < 0.001,
          "round-trip: fps preservados");

    SubConfig cfg3;
    CHECK(config_load("/tmp/ficheiro-que-nao-existe.json", &cfg3) == 1,
          "ficheiro inexistente -> defaults, código 1");
    CHECK(cfg3.port == 8081, "defaults após ficheiro inexistente");
    remove(tmp);
}

/* ---------- firmware ---------- */

static void test_firmware(void) {
    printf("[firmware]\n");
    const FwProfile *p;
    CHECK(fw_profile_count() == 7, "7 perfis (11.00 separado da gama)");
    p = fw_profile_for("14.42");
    CHECK(p && strcmp(p->jailbreak, "ElNino") == 0, "14.42 -> ElNino");
    CHECK(p && p->offsets_known == 0, "14.42: posicao com disco ainda por validar");
    p = fw_profile_for("11.00");
    CHECK(p && strcmp(p->range, "11.00") == 0, "11.00 -> perfil proprio");
    CHECK(p && p->offsets_known == 1, "11.00: processo+formato validados");
    CHECK(p && strcmp(p->player_process, "SceMediaCoreServer") == 0,
          "11.00: processo SceMediaCoreServer");
    CHECK(p && strcmp(p->position_format, "sec-double") == 0,
          "11.00: formato sec-double");
    p = fw_profile_for("10.50");
    CHECK(p && strcmp(p->range, "10.20-10.99") == 0, "10.50 -> gama 10.20-10.99");
    p = fw_profile_for("12.00");
    CHECK(p && strcmp(p->range, "11.01-13.60") == 0, "12.00 -> gama 11.01-13.60");
    p = fw_profile_for("4.51");
    CHECK(p && strcmp(p->range, "1.00-4.51") == 0, "4.51 -> gama 1.00-4.51");
    CHECK(fw_profile_for("99.99") == NULL, "99.99 -> sem perfil");
    int known = 0;
    for (int i = 0; i < fw_profile_count(); i++)
        if (fw_profile_at(i)->offsets_known) known++;
    CHECK(known == 1, "so o perfil 11.00 tem offsets conhecidos (tem %d)", known);
}

static void test_firmware_decode_raw(void) {
    printf("[firmware decode raw]\n");
    char out[16];
    /* Codificação BCD verificada: byte alto = major, byte seguinte
     * = minor, bytes baixos = build (ignorados). */
    CHECK(fw_decode_raw(0x11000000u, out, sizeof(out)) == 0 &&
          strcmp(out, "11.00") == 0, "0x11000000 -> 11.00 (tem %s)", out);
    CHECK(fw_decode_raw(0x14420000u, out, sizeof(out)) == 0 &&
          strcmp(out, "14.42") == 0, "0x14420000 -> 14.42 (tem %s)", out);
    CHECK(fw_decode_raw(0x12000043u, out, sizeof(out)) == 0 &&
          strcmp(out, "12.00") == 0, "0x12000043 -> 12.00 (build ignorado)");
    CHECK(fw_decode_raw(0x13600007u, out, sizeof(out)) == 0 &&
          strcmp(out, "13.60") == 0, "0x13600007 -> 13.60");
    CHECK(fw_decode_raw(0x07000000u, out, sizeof(out)) == 0 &&
          strcmp(out, "7.00") == 0, "0x07000000 -> 7.00");
    CHECK(fw_decode_raw(0x10010000u, out, sizeof(out)) == 0 &&
          strcmp(out, "10.01") == 0, "0x10010000 -> 10.01");
    CHECK(fw_decode_raw(0, out, sizeof(out)) != 0,
          "raw 0 rejeitado (falha conhecida do SDK)");
    CHECK(fw_decode_raw(0xFFFFFFFFu, out, sizeof(out)) != 0,
          "0xFFFFFFFF rejeitado (nibbles > 9)");
    CHECK(fw_decode_raw(0x11000000u, NULL, 0) != 0,
          "buffer nulo rejeitado");
    /* A versão descodificada tem de bater no perfil certo. */
    CHECK(fw_decode_raw(0x11000000u, out, sizeof(out)) == 0 &&
          fw_profile_for(out) &&
          strcmp(fw_profile_for(out)->player_process, "SceMediaCoreServer") == 0,
          "11.00 descodificado -> perfil SceMediaCoreServer");
    CHECK(fw_detect() && strcmp(fw_detect(), "unknown") == 0,
          "no host, fw_detect() = unknown (sem consola)");
}

/* ---------- overlay (modelo sempre-ativo, sem jogo) ---------- */

static OverlayStyle make_style(void) {
    OverlayStyle st;
    memset(&st, 0, sizeof(st));
    st.font_size = 36;
    st.position_bottom = 1;
    st.margin_bottom = 80;
    snprintf(st.text_color, sizeof(st.text_color), "#FFFFFF");
    st.box_enabled = 1;
    st.box_opacity = 60;
    return st;
}

static void test_overlay(void) {
    printf("[overlay]\n");
    CHECK(ov_init() == 0, "ov_init ok");
    CHECK(ov_is_enabled() == 1, "overlay ligado por defeito (sem jogo)");
    /* Injeção só no arranque (27 dez 2026): no host não há consola,
     * por isso a tentativa de arranque falha sem tocar em nada. */
    CHECK(ov_try_inject_startup() != 0,
          "sem consola, a injecao de arranque falha (host)");
    CHECK(ov_is_available() == 0, "sem overlay real no host (stub honesto)");

    OverlayStyle st = make_style();
    st.font_size = 5;
    st.margin_bottom = -10;
    st.box_opacity = 150;
    {
        SubConfig bc;
        config_defaults(&bc);
        CHECK(bc.brightness == 100, "brilho por omissao 100");
        CHECK(config_set_field(&bc, "brightness", "50") == 0 && bc.brightness == 50, "brilho 50 aceite");
        CHECK(config_set_field(&bc, "brightness", "5") != 0 && config_set_field(&bc, "brightness", "101") != 0, "brilho fora de 10..100 recusado");
    }
    CHECK(ov_validate_style(&st) == 1, "estilo fora dos limites é corrigido");
    CHECK(st.font_size == 14 && st.margin_bottom == 0 && st.box_opacity == 100,
          "clamping: fonte 14, margem 0, opacidade 100");
    st = make_style();
    CHECK(ov_validate_style(&st) == 0, "estilo válido não é alterado");

    OvLayout lay;
    st = make_style();
    lay = ov_layout_for("Olá.", &st, 0, 1);
    CHECK(!lay.visible && strcmp(lay.reason, "disabled") == 0,
          "desligado -> sem desenho, razão disabled");
    lay = ov_layout_for("Olá.", &st, 1, 0);
    CHECK(!lay.visible && strcmp(lay.reason, "no-position") == 0,
          "sem posição -> sem desenho, razão no-position");
    lay = ov_layout_for("", &st, 1, 1);
    CHECK(!lay.visible && strcmp(lay.reason, "no-cue") == 0,
          "sem legenda -> sem desenho, razão no-cue");
    lay = ov_layout_for("Primeira linha\nSegunda linha", &st, 1, 1);
    CHECK(lay.visible && lay.n_lines == 2 &&
          strcmp(lay.lines[0], "Primeira linha") == 0 &&
          strcmp(lay.lines[1], "Segunda linha") == 0,
          "duas linhas divididas pelo \\n");
    CHECK(lay.font_size == 36 && lay.position_bottom == 1 &&
          lay.margin_bottom == 80 && lay.box_enabled == 1,
          "layout herda o estilo (fonte 36, baixo, margem 80, caixa)");
    st.position_bottom = 0;
    lay = ov_layout_for("Topo.", &st, 1, 1);
    CHECK(lay.visible && lay.position_bottom == 0, "posição top aceite");
    lay = ov_layout_for("A\nB\nC", &st, 1, 1);
    CHECK(lay.n_lines == 2, "v1: no máximo 2 linhas (3ª cortada)");

    OvState s1, s2;
    ov_get_state(&s1);
    CHECK(ov_show("Olá.", &st) == 0, "ov_show aceite no host (stub)");
    ov_get_state(&s2);
    CHECK(s2.visible == 1 && s2.shows == s1.shows + 1,
          "mostrar incrementa o contador de shows");
    CHECK(ov_show("Olá.", &st) == 0, "mostrar a mesma linha é idempotente");
    ov_get_state(&s2);
    CHECK(s2.shows == s1.shows + 1, "idempotente: não conta duas vezes");
    CHECK(ov_hide() == 0, "ov_hide ok");
    ov_get_state(&s2);
    CHECK(s2.visible == 0 && s2.hides == s1.hides + 1, "esconder conta hides");
    CHECK(ov_show("Olá.", &st) == 0, "mostrar outra vez ok");
    ov_set_enabled(0);
    CHECK(ov_is_enabled() == 0, "ov_set_enabled(0) desliga");
    ov_get_state(&s2);
    CHECK(s2.visible == 0, "desligar esconde a linha atual");
    CHECK(ov_show("Olá.", &st) != 0, "desligado -> ov_show rejeitado");
    ov_set_enabled(1);
    CHECK(ov_is_enabled() == 1, "ov_set_enabled(1) volta a ligar");
    ov_shutdown();
}

/* ---------- leitor de posição: formatos, varrimento, validação ---------- */

static void test_position_formats(void) {
    printf("[position formatos]\n");
    unsigned char buf[16];
    long ms = 0;
    PrFormat fmts[] = { PR_FMT_MS_U32, PR_FMT_MS_U64, PR_FMT_MS_I64,
                        PR_FMT_SEC_FLOAT, PR_FMT_SEC_DOUBLE, PR_FMT_90KHZ_U64 };
    const char *names[] = { "ms-u32", "ms-u64", "ms-i64",
                            "sec-float", "sec-double", "90khz-u64" };
    for (int i = 0; i < 6; i++) {
        CHECK(pr_format_size(fmts[i]) == 4 || pr_format_size(fmts[i]) == 8,
              "formato %s tem tamanho %zu", names[i], pr_format_size(fmts[i]));
        CHECK(pr_encode_value(fmts[i], 120000, buf, sizeof(buf)) > 0,
              "codificar 120000 ms em %s", names[i]);
        CHECK(pr_decode_value(fmts[i], buf, sizeof(buf), &ms) == 0 &&
              ms == 120000, "descodificar %s -> 120000 ms (tem %ld)",
              names[i], ms);
        CHECK(pr_value_matches(fmts[i], buf, sizeof(buf), 120000, 0),
              "valor 120000 casa exato em %s", names[i]);
        CHECK(!pr_value_matches(fmts[i], buf, sizeof(buf), 150000, 1000),
              "valor 120000 não casa com 150000 em %s", names[i]);
        CHECK(pr_value_matches(fmts[i], buf, sizeof(buf), 120500, 1000),
              "tolerância 1000 ms aceite em %s", names[i]);
    }
    /* 90 kHz: 120 s = 10 800 000 ticks */
    CHECK(pr_encode_value(PR_FMT_90KHZ_U64, 120000, buf, sizeof(buf)) == 8,
          "90 kHz codifica em 8 bytes");
    CHECK(pr_decode_value(PR_FMT_MS_U32, buf, 2, &ms) != 0,
          "buffer curto rejeitado");
    CHECK(pr_encode_value(PR_FMT_UNKNOWN, 1000, buf, sizeof(buf)) != 0,
          "formato desconhecido rejeitado");
    CHECK(strcmp(pr_format_name(PR_FMT_SEC_FLOAT), "sec-float") == 0,
          "nome do formato sec-float");
    CHECK(pr_format_size(PR_FMT_UNKNOWN) == 0, "formato desconhecido: tamanho 0");

    PrSignature sig = pr_signature_unknown();
    CHECK(sig.discovered == 0 && sig.format == PR_FMT_UNKNOWN &&
          sig.pattern_len == 0,
          "assinatura desconhecida: não descoberta, sem padrão");
    PrPlayerInfo pl = pr_player_unknown();
    CHECK(pl.found == 0 && pl.pid == -1, "leitor desconhecido: pid -1");
    CHECK(pr_find_player(&pl) != 0 && pl.found == 0,
          "no host, pr_find_player não encontra leitor (honesto)");
    PositionSample sample;
    CHECK(pr_poll(&sample) == 0 && sample.ok == 0,
          "pr_poll sem descoberta devolve ok=0 (sem posição inventada)");
    CHECK(pr_state_name(PR_STATE_PLAYING) != NULL &&
          strcmp(pr_state_name(PR_STATE_PAUSED), "paused") == 0,
          "nomes de estado");
}

static void test_position_scan(void) {
    printf("[position varrimento]\n");
    /* Buffer de 4096 bytes com o tempo 120000 ms (ms-u32) em 0x100
     * e 0x800, e um valor "decoy" 999999 em 0x400. */
    unsigned char buf1[4096], buf2[4096];
    memset(buf1, 0, sizeof(buf1));
    memset(buf2, 0, sizeof(buf2));
    unsigned char enc[8];
    pr_encode_value(PR_FMT_MS_U32, 120000, enc, sizeof(enc));
    memcpy(buf1 + 0x100, enc, 4);
    memcpy(buf1 + 0x800, enc, 4);
    pr_encode_value(PR_FMT_MS_U32, 999999, enc, sizeof(enc));
    memcpy(buf1 + 0x400, enc, 4);
    /* Segundo tempo: 150000 ms nos mesmos sítios (o decoy fica). */
    pr_encode_value(PR_FMT_MS_U32, 150000, enc, sizeof(enc));
    memcpy(buf2 + 0x100, enc, 4);
    memcpy(buf2 + 0x800, enc, 4);
    pr_encode_value(PR_FMT_MS_U32, 999999, enc, sizeof(enc));
    memcpy(buf2 + 0x400, enc, 4); /* decoy continua nos 999999 */

    PrCandidate cands[16];
    int n = pr_scan_buffer(buf1, sizeof(buf1), 0x100000000ULL,
                           PR_FMT_MS_U32, 120000, 0, cands, 16);
    CHECK(n == 2, "varrimento a 120000 ms encontra 2 candidatos (tem %d)", n);
    CHECK(cands[0].address == 0x100000100ULL &&
          cands[1].address == 0x100000800ULL,
          "endereços dos candidatos corretos (base + offset)");
    CHECK(cands[0].value_t1_ms == 120000, "valor do candidato = 120000 ms");
    int kept = pr_scan_filter(buf2, sizeof(buf2), 0x100000000ULL,
                              cands, n, 150000, 0);
    CHECK(kept == 2, "filtro a 150000 ms mantém os 2 (tem %d)", kept);
    CHECK(cands[0].value_t2_ms == 150000 && cands[0].confidence == 40,
          "candidato filtrado: valor 150000, confiança 40");
    /* Um terceiro tempo que só um dos dois tem: filtrar a 180000 com
     * só o primeiro a avançar. */
    unsigned char buf3[4096];
    memset(buf3, 0, sizeof(buf3));
    pr_encode_value(PR_FMT_MS_U32, 180000, enc, sizeof(enc));
    memcpy(buf3 + 0x100, enc, 4);
    pr_encode_value(PR_FMT_MS_U32, 150000, enc, sizeof(enc));
    memcpy(buf3 + 0x800, enc, 4);
    kept = pr_scan_filter(buf3, sizeof(buf3), 0x100000000ULL,
                          cands, 2, 180000, 0);
    CHECK(kept == 1 && cands[0].address == 0x100000100ULL,
          "terceiro filtro isola 1 candidato (o que avançou)");

    /* Validação pausa / retoma / salto */
    CHECK(pr_validate_progress(120000, 150000, 30000, 0, 1000),
          "a reproduzir: +30000 em 30000 ms passa");
    CHECK(pr_validate_progress(120000, 120500, 30000, 0, 1000) == 0,
          "a reproduzir: +500 em 30000 ms falha (valor parado)");
    CHECK(pr_validate_progress(120000, 120000, 30000, 1, 1000),
          "em pausa: valor parado passa");
    CHECK(pr_validate_progress(120000, 125000, 30000, 1, 1000) == 0,
          "em pausa: valor a mexer falha");
    CHECK(pr_validate_seek(120000, 180000, 60000),
          "salto de +60000 passa (>= 60000)");
    CHECK(pr_validate_seek(120000, 121000, 60000) == 0,
          "salto de +1000 falha (< 60000)");
    CHECK(pr_validate_seek(180000, 120000, 60000),
          "salto para trás também conta");
}


/* ---------- posição validada na 11.00: Double em segundos ---------- */

/* Duração do vídeo de teste (Big Buck Bunny): 596,48 s = 596480 ms. */
#define BBB_DURATION_MS 596480L

static void test_position_double_validated(void) {
    printf("[position Double validado 11.00]\n");
    unsigned char buf[16];
    long ms = 0;
    /* Valores reais medidos a 27 dez 2026 (SceMediaCoreServer, PID 65):
     * 120.583 s aos 2:00, 152.671 s aos 2:32, 180.375 s aos 3:00,
     * 233.625 s pausado aos 3:53, 300.350 s pausado aos 5:00. */
    long reais[] = { 120583, 152671, 180375, 233625, 300350 };
    for (int i = 0; i < 5; i++) {
        CHECK(pr_encode_value(PR_FMT_SEC_DOUBLE, reais[i], buf, sizeof(buf)) == 8,
              "codificar %ld ms em Double", reais[i]);
        CHECK(pr_decode_double_seconds(buf, 8, BBB_DURATION_MS, &ms) == 0 &&
              ms == reais[i], "descodificar Double -> %ld ms (tem %ld)",
              reais[i], ms);
        CHECK(pr_double_seconds_plausible((double)reais[i] / 1000.0,
                                          BBB_DURATION_MS),
              "%.3f s plausivel dentro da duracao", (double)reais[i] / 1000.0);
    }
    /* Bytes brutos da sessão (u32 low/high LE, tal como lidos no
     * PS5Debug Studio): aos 2:00 os dois u32 eram 1079911765;
     * aos 3:00 eram 1080461555 (low) e 1080462336 (high);
     * aos 5:00 eram 1081263514 nos dois. */
    unsigned char raw[8];
    uint32_t lo, hi;
    lo = hi = 1079911765u;
    memcpy(raw, &lo, 4); memcpy(raw + 4, &hi, 4);
    CHECK(pr_decode_double_seconds(raw, 8, BBB_DURATION_MS, &ms) == 0 &&
          ms == 120583, "bytes brutos 2:00 -> 120583 ms (tem %ld)", ms);
    lo = 1080461555u; hi = 1080462336u;
    memcpy(raw, &lo, 4); memcpy(raw + 4, &hi, 4);
    CHECK(pr_decode_double_seconds(raw, 8, BBB_DURATION_MS, &ms) == 0 &&
          ms == 180375, "bytes brutos 3:00 -> 180375 ms (tem %ld)", ms);
    lo = hi = 1081263514u;
    memcpy(raw, &lo, 4); memcpy(raw + 4, &hi, 4);
    CHECK(pr_decode_double_seconds(raw, 8, BBB_DURATION_MS, &ms) == 0 &&
          ms == 300350, "bytes brutos 5:00 -> 300350 ms (tem %ld)", ms);

    /* Rejeições: as duas metades NÃO são dois Doubles. A segunda
     * metade sozinha (high u32 + 4 bytes a zero) dá um denormal
     * 5.34e-315 — tem de ser rejeitada, não lida como 0 ms. */
    CHECK(pr_double_seconds_plausible(5.34035e-315, BBB_DURATION_MS) == 0,
          "denormal 5.34e-315 rejeitado (metade alta como Double)");
    hi = 1080898560u;
    memcpy(raw, &hi, 4);
    memset(raw + 4, 0, 4);
    CHECK(pr_decode_double_seconds(raw, 8, BBB_DURATION_MS, &ms) != 0,
          "metade alta sozinha como Double rejeitada");
    CHECK(pr_double_seconds_plausible(700.0, BBB_DURATION_MS) == 0,
          "700 s rejeitado: passa a duracao de 596,48 s");
    CHECK(pr_double_seconds_plausible(-1.0, BBB_DURATION_MS) == 0,
          "segundos negativos rejeitados");
    double nanv = 0.0 / 0.0;
    CHECK(pr_double_seconds_plausible(nanv, BBB_DURATION_MS) == 0,
          "NaN rejeitado");
    CHECK(pr_decode_double_seconds(buf, 4, BBB_DURATION_MS, &ms) != 0,
          "buffer curto (4 bytes) rejeitado para Double");

    /* Assinatura validada e processo conhecido. */
    PrSignature sig1100 = pr_signature_1100();
    CHECK(sig1100.discovered == 1 && sig1100.format == PR_FMT_SEC_DOUBLE &&
          sig1100.pattern_len == 0 &&
          strcmp(sig1100.firmware_range, "11.00") == 0,
          "assinatura 11.00: descoberta, Double, sem padrao de bytes");
    CHECK(pr_player_process_for("11.00") &&
          strcmp(pr_player_process_for("11.00"), "SceMediaCoreServer") == 0,
          "processo 11.00 = SceMediaCoreServer");
    /* 29 dez 2026: ja nao ha uma lista de gamas de firmware aceites —
     * SceMediaCoreServer e o servico de media partilhado do sistema,
     * nao algo que um firmware concreto ative, por isso tenta-se o
     * mesmo nome em QUALQUER firmware com jailbreak (qualquer versao
     * reconhecivel), por melhor esforco e claramente registado como
     * nao validado fora da 11.00 (ver position_reader.h) — em vez de
     * desistir sem sequer tentar, e sem precisar de atualizar uma
     * lista a cada novo firmware com jailbreak. */
    CHECK(pr_player_process_for("14.42") &&
          strcmp(pr_player_process_for("14.42"), "SceMediaCoreServer") == 0,
          "processo 14.42: tentativa por melhor esforco (nao validado)");
    CHECK(pr_player_process_for("14.00") &&
          strcmp(pr_player_process_for("14.00"), "SceMediaCoreServer") == 0,
          "processo 14.00: tentativa por melhor esforco (nao validado)");
    CHECK(pr_player_process_for("13.50") &&
          strcmp(pr_player_process_for("13.50"), "SceMediaCoreServer") == 0,
          "processo 13.50: tentativa por melhor esforco (nao validado)");
    CHECK(pr_player_process_for("11.01") &&
          strcmp(pr_player_process_for("11.01"), "SceMediaCoreServer") == 0,
          "processo 11.01: tentativa por melhor esforco (nao validado)");
    CHECK(pr_player_process_for("1.00") &&
          strcmp(pr_player_process_for("1.00"), "SceMediaCoreServer") == 0,
          "processo 1.00: tentativa por melhor esforco (firmware futuro/antigo nao listado)");
    CHECK(pr_player_process_for("") == NULL,
          "string vazia nao parece uma versao: nao inventar um nome");
    CHECK(pr_player_process_for("lixo") == NULL,
          "string sem formato MM.mm: nao inventar um nome");

    /* Varrimento de descoberta: um Double 180.375 s no meio de lixo. */
    unsigned char big[4096];
    /* 0xFF = NaN como Double, por isso não é plausível: o buffer
     * começa sem nenhum candidato, só o Double colocado conta. */
    memset(big, 0xFF, sizeof(big));
    pr_encode_value(PR_FMT_SEC_DOUBLE, 180375, buf, sizeof(buf));
    memcpy(big + 0x200, buf, 8);
    /* Decoy: um float 120.0 e um u32 120000 — não são Doubles plausíveis
     * com este valor/duração no offset certo, por isso não contam. */
    PrCandidate dcands[16];
    int dn = pr_scan_double_seconds(big, sizeof(big), 0x7EE5F4000ULL,
                                    BBB_DURATION_MS, dcands, 16);
    CHECK(dn >= 1, "varrimento Double encontra pelo menos 1 (tem %d)", dn);
    int achou = 0;
    for (int i = 0; i < dn; i++)
        if (dcands[i].address == 0x7EE5F4200ULL &&
            dcands[i].format == PR_FMT_SEC_DOUBLE &&
            dcands[i].value_t1_ms == 180375) achou = 1;
    CHECK(achou, "varrimento Double encontra 180375 ms em 0x7EE5F4200");

    /* Verificação combinada com a sequência real de 27 dez 2026:
     * 120583 (pausa), 152671, 180375 (a andar), 233625 (pausa),
     * 300350 (pausa após seek para os 5:00). */
    long seq[] = { 120583, 152671, 180375, 233625, 300350 };
    int paused[] = { 1, 0, 0, 1, 1 };
    CHECK(pr_discovery_check(seq, paused, 5, 1000, 60000),
          "sequencia real 27 dez passa: sobe a andar, para na pausa, salta no seek");
    long parado[] = { 120583, 125000 };
    int parado_p[] = { 1, 1 };
    CHECK(pr_discovery_check(parado, parado_p, 2, 1000, 60000) == 0,
          "em pausa o valor a mexer (+4417) falha");
    long sem_subida[] = { 120000, 120000, 120000 };
    int sem_subida_p[] = { 1, 0, 0 };
    CHECK(pr_discovery_check(sem_subida, sem_subida_p, 3, 1000, 60000) == 0,
          "sem aumento a reproduzir falha");
    long sem_salto[] = { 120583, 130000, 140000 };
    int sem_salto_p[] = { 1, 0, 0 };
    CHECK(pr_discovery_check(sem_salto, sem_salto_p, 3, 1000, 60000) == 0,
          "sem salto >= 60000 falha");
    long para_tras[] = { 180375, 170000 };
    int para_tras_p[] = { 0, 0 };
    CHECK(pr_discovery_check(para_tras, para_tras_p, 2, 1000, 0) == 0,
          "a reproduzir o valor nao pode andar para tras");
}

static void test_position_progress_ok(void) {
    printf("[position progresso]\n");
    /* Amostras a 100 ms de um vídeo a andar: +100 ms por amostra. */
    long andar[] = { 120000, 120100, 120200, 120300, 120400, 120500 };
    CHECK(pr_candidate_progress_ok(andar, 6, 100, 50),
          "a andar (+100 ms/amostra) passa");
    long parado[] = { 120000, 120000, 120000, 120000 };
    CHECK(!pr_candidate_progress_ok(parado, 4, 100, 50),
          "estatico falha (nao e posicao a andar)");
    long tras[] = { 120500, 120400, 120300, 120200 };
    CHECK(!pr_candidate_progress_ok(tras, 4, 100, 50),
          "a andar para tras falha");
    long salto[] = { 120000, 120100, 300000, 300100, 300200 };
    CHECK(!pr_candidate_progress_ok(salto, 5, 100, 50),
          "salto de 180 s no meio falha (nao e progresso continuo)");
    long jitter[] = { 120000, 120090, 120210, 120290, 120410, 120500 };
    CHECK(pr_candidate_progress_ok(jitter, 6, 100, 50),
          "jitter de leitura (+-20 ms) passa");
    CHECK(!pr_candidate_progress_ok(andar, 2, 100, 50),
          "menos de 3 amostras nao chega");
    CHECK(!pr_candidate_progress_ok(NULL, 6, 100, 50),
          "amostras nulas rejeitadas");
    /* No host não há consola: pr_find_player devolve -1 e pr_poll
     * devolve ok=0 sem inventar posição. */
    PrPlayerInfo info;
    pr_set_firmware("11.00");
    CHECK(pr_find_player(&info) != 0 && info.found == 0 && info.pid == -1,
          "no host, pr_find_player nao encontra leitor");
    PositionSample s;
    CHECK(pr_poll(&s) == 0 && s.ok == 0,
          "no host, pr_poll devolve sem posicao (ok=0)");
    pr_set_firmware("14.42");
    CHECK(pr_find_player(&info) != 0,
          "14.42: sem processo validado, nao procura nada");
    pr_set_firmware(NULL);
    CHECK(pr_find_player(&info) != 0,
          "firmware desconhecido: nao procura nada");
}

static void test_position_discovery_rise(void) {
    printf("[position descoberta diferencial]\n");
    unsigned char buf[8];
    long ms = 0;

    /* Passo 1 (pr_scan_double_seconds_min): piso de 1 s, teto de
     * 24 h, passo de 4 bytes. Buffer de 0xFF (NaN) sem candidatos. */
    unsigned char big[4096];
    memset(big, 0xFF, sizeof(big));
    pr_encode_value(PR_FMT_SEC_DOUBLE, 180375, buf, sizeof(buf));
    memcpy(big + 0x200, buf, 8);
    PrCandidate mc[16];
    int total = pr_scan_double_seconds_min(big, sizeof(big), 0x7EE5F4000ULL,
                                           1000, 86400000, mc, 16);
    CHECK(total >= 1, "passo 1 encontra 180375 ms (total %d)", total);
    int achou = 0;
    for (int i = 0; i < total && i < 16; i++)
        if (mc[i].address == 0x7EE5F4200ULL && mc[i].value_t1_ms == 180375)
            achou = 1;
    CHECK(achou, "passo 1 encontra 180375 ms em 0x7EE5F4200");
    /* Abaixo do piso de 1 s: 500 ms não é candidato. */
    pr_encode_value(PR_FMT_SEC_DOUBLE, 500, buf, sizeof(buf));
    memcpy(big + 0x300, buf, 8);
    total = pr_scan_double_seconds_min(big, sizeof(big), 0x7EE5F4000ULL,
                                       1000, 86400000, mc, 16);
    int achou500 = 0;
    for (int i = 0; i < total && i < 16; i++)
        if (mc[i].address == 0x7EE5F4300ULL) achou500 = 1;
    CHECK(!achou500, "500 ms abaixo do piso de 1 s nao e candidato");
    /* Exatamente 1000 ms: está no piso, é candidato. */
    pr_encode_value(PR_FMT_SEC_DOUBLE, 1000, buf, sizeof(buf));
    memcpy(big + 0x400, buf, 8);
    total = pr_scan_double_seconds_min(big, sizeof(big), 0x7EE5F4000ULL,
                                       1000, 86400000, mc, 16);
    int achou1000 = 0;
    for (int i = 0; i < total && i < 16; i++)
        if (mc[i].address == 0x7EE5F4400ULL && mc[i].value_t1_ms == 1000)
            achou1000 = 1;
    CHECK(achou1000, "1000 ms no piso e candidato");
    /* Acima do teto de 24 h: 90000 s não é candidato. */
    pr_encode_value(PR_FMT_SEC_DOUBLE, 90000000, buf, sizeof(buf));
    memcpy(big + 0x500, buf, 8);
    total = pr_scan_double_seconds_min(big, sizeof(big), 0x7EE5F4000ULL,
                                       1000, 86400000, mc, 16);
    int achou90k = 0;
    for (int i = 0; i < total && i < 16; i++)
        if (mc[i].address == 0x7EE5F4500ULL) achou90k = 1;
    CHECK(!achou90k, "90000 s acima do teto de 24 h nao e candidato");
    /* Offset ímpar (0x201): o passo de 4 bytes não o vê. */
    pr_encode_value(PR_FMT_SEC_DOUBLE, 120500, buf, sizeof(buf));
    memcpy(big + 0x201, buf, 8);
    total = pr_scan_double_seconds_min(big, sizeof(big), 0x7EE5F4000ULL,
                                       1000, 86400000, mc, 16);
    int achou_impar = 0;
    for (int i = 0; i < total && i < 16; i++)
        if (mc[i].address == 0x7EE5F4201ULL) achou_impar = 1;
    CHECK(!achou_impar, "offset impar (0x201) nao e visto pelo passo de 4 bytes");
    /* Total vs guardados: 5 Doubles, max_out 2 -> total 5, guarda 2. */
    memset(big, 0xFF, sizeof(big));
    long vals5[] = { 10000, 20000, 30000, 40000, 50000 };
    for (int i = 0; i < 5; i++) {
        pr_encode_value(PR_FMT_SEC_DOUBLE, vals5[i], buf, sizeof(buf));
        memcpy(big + 0x100 + i * 0x100, buf, 8);
    }
    total = pr_scan_double_seconds_min(big, sizeof(big), 0x7EE5F4000ULL,
                                       1000, 86400000, mc, 2);
    CHECK(total == 5, "total 5 com max_out 2 (total %d)", total);
    CHECK(mc[0].address == 0x7EE5F4100ULL && mc[1].address == 0x7EE5F4200ULL,
          "com max_out 2 guardam-se os 2 primeiros");

    /* Passo 2 (pr_rise_ok): subida de pelo menos 40% de dt_ms,
     * sem teto superior. O teto de 250% foi retirado a 27 dez 2026:
     * no log da consola o passo 1 demorou ~12 s (46 MB a 1 MB/poll),
     * por isso o t1 de um candidato pode ter sido lido há ~14 s e
     * a sua subida real é ~14 s — rejeitá-la era matar a posição.
     * O ritmo exato valida-se no passo 4, amostra a amostra. */
    CHECK(pr_rise_ok(120000, 122000, 2000),
          "subida de 2000 ms em 2000 ms passa");
    CHECK(pr_rise_ok(120000, 120800, 2000),
          "subida de 800 ms (40%% de 2000) passa");
    CHECK(pr_rise_ok(120000, 125000, 2000),
          "subida de 5000 ms (250%% de 2000) passa");
    CHECK(pr_rise_ok(120000, 134000, 2000),
          "subida de 14000 ms passa: t1 lido no inicio do passo 1 (~14 s antes)");
    CHECK(!pr_rise_ok(120000, 120799, 2000),
          "subida de 799 ms (< 40%%) falha");
    CHECK(!pr_rise_ok(120000, 120000, 2000),
          "valor parado falha (nao e posicao a andar)");
    CHECK(!pr_rise_ok(120000, 119000, 2000),
          "valor a andar para tras falha");
    CHECK(!pr_rise_ok(120000, 122000, 0),
          "dt 0 rejeitado");

    /* O filtro antigo era fraco: em 32 KB de lixo pseudo-aleatório
     * (LCG determinístico), o varrimento antigo satura o teto de
     * 4096, enquanto o passo 1 com piso de 1 s fica muito abaixo.
     * É a prova, em números, do loop infinito do log de 27 dez
     * 2026 (sempre 64 candidatos no primeiro mapa). */
    static unsigned char lixo[32768];
    uint32_t x = 0x12345678u;
    for (size_t i = 0; i < sizeof(lixo); i++) {
        x = x * 1664525u + 1013904223u;
        lixo[i] = (unsigned char)(x >> 24);
    }
    PrCandidate *cands = malloc(sizeof(PrCandidate) * 4096);
    CHECK(cands != NULL, "malloc para o teste de lixo");
    if (cands) {
        int antigo = pr_scan_double_seconds(lixo, sizeof(lixo), 0x1000000ULL,
                                            86400000, cands, 4096);
        int novo = pr_scan_double_seconds_min(lixo, sizeof(lixo), 0x1000000ULL,
                                              1000, 86400000, cands, 4096);
        CHECK(antigo == 4096,
              "varrimento antigo satura 4096 em 32 KB de lixo (tem %d)", antigo);
        CHECK(novo < 500 && novo < antigo / 5,
              "passo 1 com piso de 1 s: %d candidatos (<< %d)", novo, antigo);
        free(cands);
    }

    /* Pipeline completa em memória sintética: dois buffers iguais
     * (lixo) exceto a posição real em 0x1000, que sobe de 120 s
     * para 122 s, e um decoy estático em 0x2000 (300 s nos dois).
     * O passo 1 encontra a posição, o passo 2 (subida) deixa-a
     * sobreviver e mata o decoy, e a validação de progresso passa. */
    static unsigned char t1[65536], t2[65536];
    memcpy(t1, lixo, sizeof(lixo));
    memcpy(t1 + 32768, lixo, sizeof(lixo));
    memcpy(t2, t1, sizeof(t1));
    pr_encode_value(PR_FMT_SEC_DOUBLE, 120000, buf, sizeof(buf));
    memcpy(t1 + 0x1000, buf, 8);
    pr_encode_value(PR_FMT_SEC_DOUBLE, 122000, buf, sizeof(buf));
    memcpy(t2 + 0x1000, buf, 8);
    pr_encode_value(PR_FMT_SEC_DOUBLE, 300000, buf, sizeof(buf));
    memcpy(t1 + 0x2000, buf, 8);
    memcpy(t2 + 0x2000, buf, 8);
    PrCandidate *pc = malloc(sizeof(PrCandidate) * 4096);
    CHECK(pc != NULL, "malloc para o teste do pipeline");
    if (pc) {
        int n1 = pr_scan_double_seconds_min(t1, sizeof(t1), 0x7000000ULL,
                                            1000, 86400000, pc, 4096);
        CHECK(n1 >= 1, "pipeline: passo 1 encontra candidatos (tem %d)", n1);
        int surv = 0, achou_real = 0, achou_decoy = 0;
        for (int i = 0; i < n1 && i < 4096; i++) {
            size_t off = (size_t)(pc[i].address - 0x7000000ULL);
            long v2 = 0;
            if (pr_decode_double_seconds(t2 + off, 8, 86400000, &v2) != 0)
                continue;
            if (!pr_rise_ok(pc[i].value_t1_ms, v2, 2000)) continue;
            surv++;
            if (pc[i].address == 0x7001000ULL) achou_real = 1;
            if (pc[i].address == 0x7002000ULL) achou_decoy = 1;
        }
        CHECK(achou_real, "pipeline: a posicao real (0x7001000) sobrevive ao passo 2");
        CHECK(!achou_decoy, "pipeline: o decoy estatico (0x7002000) morre no passo 2");
        CHECK(surv <= 5, "pipeline: poucos sobreviventes apos o passo 2 (tem %d)", surv);
        long amostras[20];
        for (int i = 0; i < 20; i++) amostras[i] = 122000 + i * 100;
        CHECK(pr_candidate_progress_ok(amostras, 20, 100, 50),
              "pipeline: 20 amostras a +100 ms passam a validacao");
        free(pc);
    }
    (void)ms;
}

static void test_ps5_proc_host(void) {
    printf("[ps5_proc host]\n");
    CHECK(ps5_find_pid("SceMediaCoreServer") == -1,
          "no host, ps5_find_pid = -1");
    CHECK(ps5_find_pid(NULL) == -1, "nome nulo = -1");
    Ps5VmEntry maps[4];
    CHECK(ps5_vmmap(65, maps, 4) == -1, "no host, ps5_vmmap = -1");
    unsigned char buf[8];
    CHECK(ps5_read_mem(65, 0x7EE5F48FCULL, buf, sizeof(buf)) == -1,
          "no host, ps5_read_mem = -1 (nunca le memoria nenhuma)");
    CHECK(ov_probe_shellui() == -1,
          "no host, ov_probe_shellui = -1 (sem SceShellUI)");
}

static void write_test_file(const char *path, const char *content) {
    FILE *f = fopen(path, "w");
    if (f) { fputs(content, f); fclose(f); }
}

static void test_subs_import(void) {
    printf("[subs import USB]\n");
    const char *usb = "/tmp/sublayer_test_usb";
    const char *subs = "/tmp/sublayer_test_subs";
    /* Limpar corridas anteriores: os testes têm de ser herméticos,
     * senão uma segunda corrida encontra os ficheiros já importados. */
    remove("/tmp/sublayer_test_usb/Videos/O Filme (2024).pt.srt");
    remove("/tmp/sublayer_test_usb/Videos/Maiusculas.SRT");
    remove("/tmp/sublayer_test_usb/Videos/notas.txt");
    remove("/tmp/sublayer_test_usb/Subs/Outro Filme.srt");
    remove("/tmp/sublayer_test_usb/Subs/O Filme (2024).pt.srt");
    remove("/tmp/sublayer_test_subs/O Filme (2024).pt.srt");
    remove("/tmp/sublayer_test_subs/Outro Filme.srt");
    remove("/tmp/sublayer_test_subs/Maiusculas.SRT");
    mkdir(usb, 0777);
    mkdir("/tmp/sublayer_test_usb/Videos", 0777);
    mkdir("/tmp/sublayer_test_usb/Subs", 0777);
    mkdir(subs, 0777);
    write_test_file("/tmp/sublayer_test_usb/Videos/O Filme (2024).pt.srt",
                    "1\n00:00:01,000 --> 00:00:04,000\nOla.\n");
    write_test_file("/tmp/sublayer_test_usb/Subs/Outro Filme.srt",
                    "1\n00:00:02,000 --> 00:00:05,000\nBoas.\n");
    /* Mesmo nome, pasta diferente, conteúdo diferente: conta as DUAS
     * vezes (cada ficheiro físico é uma entrada distinta — o
     * utilizador escolhe pelo caminho; ver subs_import.h). */
    write_test_file("/tmp/sublayer_test_usb/Subs/O Filme (2024).pt.srt",
                    "conteudo diferente, mesmo nome — conta as duas vezes\n");
    /* Extensão em maiúsculas também é .srt. */
    write_test_file("/tmp/sublayer_test_usb/Videos/Maiusculas.SRT",
                    "1\n00:00:03,000 --> 00:00:06,000\nTeste.\n");
    write_test_file("/tmp/sublayer_test_usb/Videos/notas.txt",
                    "isto nao e uma legenda\n");
    setenv("SUBLAYER_USB0", usb, 1);
    unsetenv("SUBLAYER_USB1");

    SubsImportFile files[SUBS_IMPORT_MAX_FILES];
    int n = subs_import_scan(files, SUBS_IMPORT_MAX_FILES, subs);
    CHECK(n == 4, "scan encontra 4 legendas (tem %d), .txt ignorado", n);
    int achou_filme = 0, achou_outro = 0, achou_mai = 0;
    for (int i = 0; i < n; i++) {
        if (strcmp(files[i].name, "O Filme (2024).pt.srt") == 0) achou_filme = 1;
        if (strcmp(files[i].name, "Outro Filme.srt") == 0) achou_outro = 1;
        if (strcmp(files[i].name, "Maiusculas.SRT") == 0) achou_mai = 1;
    }
    CHECK(achou_filme && achou_outro && achou_mai,
          "nomes dos tres .srt encontrados");
    int achou_dois_caminhos = 0;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (!strcmp(files[i].name, files[j].name) &&
                strcmp(files[i].usb_path, files[j].usb_path) != 0)
                achou_dois_caminhos = 1;
    CHECK(achou_dois_caminhos,
          "duas legendas com o mesmo nome em pastas diferentes ficam "
          "ambas na lista, com caminhos distintos");

    CHECK(subs_import_copy_file("/tmp/sublayer_test_usb/Videos/O Filme (2024).pt.srt",
                                subs) == 0, "copiar a legenda escolhida");
    FILE *f = fopen("/tmp/sublayer_test_subs/O Filme (2024).pt.srt", "r");
    CHECK(f != NULL, "o .srt do filme ficou em subs_dir");
    if (f) fclose(f);
    CHECK(subs_import_path_allowed("/tmp/sublayer_test_usb/Subs/Outro Filme.srt"),
          "caminho dentro da pen aceite");
    CHECK(!subs_import_path_allowed("/etc/passwd.srt") &&
          !subs_import_path_allowed("/tmp/sublayer_test_usb/../x.srt"),
          "caminhos fora da pen recusados");
    CHECK(subs_import_copy_file("/tmp/sublayer_test_usb/Videos/notas.txt",
                                subs) != 0,
          "copiar um .txt e rejeitado");
    CHECK(subs_import_copy_file("/tmp/sublayer_test_usb/Videos/inexistente.srt",
                                subs) != 0,
          "copiar ficheiro inexistente falha");
    unsetenv("SUBLAYER_USB0");
    CHECK(subs_import_scan(files, SUBS_IMPORT_MAX_FILES, subs) == 0,
          "sem pen (sem env), scan encontra 0");
}

/* ---------- ShellUI: IPC ---------- */

static void test_shellui_ipc(void) {
    printf("[shellui ipc]\n");
    ShelluiCue c = shellui_cue_default();
    CHECK(c.font_size == 48 && c.margin_bottom == 70 && c.box_opacity == 0 &&
              c.box_enabled == 0 && c.position_bottom == 1 &&
              strcmp(c.text_color, "#FFFFFF") == 0,
          "ipc: valores por omissao");
    c.seq = 12;
    c.visible = 1;
    c.font_size = 52; c.margin_bottom = 120; c.box_enabled = 1;
    c.box_opacity = 80; c.position_bottom = 0;
    snprintf(c.text_color, sizeof(c.text_color), "#FFCC00");
    snprintf(c.text, sizeof(c.text), "Não sei se vou conseguir\nchegar a tempo.");
    char buf[1024];
    CHECK(shellui_cue_serialize(&c, buf, sizeof(buf)) > 0,
          "ipc: serializa");
    CHECK(strstr(buf, "\"seq\":12") != NULL && strstr(buf, "\\n") != NULL,
          "ipc: JSON tem seq e \\n escapado");
    ShelluiCue d;
    CHECK(shellui_cue_parse(buf, &d) == 0, "ipc: parse do proprio JSON");
    CHECK(d.seq == 12 && d.visible == 1 &&
              strcmp(d.text, "Não sei se vou conseguir\nchegar a tempo.") == 0,
          "ipc: round-trip preserva texto com acentos e \\n");
    CHECK(d.font_size == 52 && d.margin_bottom == 120 && d.box_enabled == 1 &&
              d.box_opacity == 80 && d.position_bottom == 0 &&
              strcmp(d.text_color, "#FFCC00") == 0,
          "ipc: round-trip preserva estilo (fonte/margem/caixa/cor/posicao)");
    CHECK(shellui_cue_equal(&c, &d), "ipc: equal apos round-trip");
    d.seq = 13;
    CHECK(!shellui_cue_equal(&c, &d), "ipc: seq diferente nao e igual");
    CHECK(shellui_cue_parse("nao e json", &d) != 0,
          "ipc: JSON invalido rejeitado");
    CHECK(shellui_cue_parse("{\"visible\":1}", &d) != 0,
          "ipc: sem seq rejeitado");
    ShelluiCue e;
    CHECK(shellui_cue_parse("{\"seq\":1,\"font_size\":500,\"box_opacity\":-3}",
                            &e) == 0 &&
              e.font_size == 96 && e.box_opacity == 0,
          "ipc: valores fora de gama sao limitados");
    CHECK(shellui_ipc_write(&c) == 0, "ipc: escrita atomica no ficheiro");
    ShelluiCue f;
    CHECK(shellui_ipc_read(&f) == 0 && shellui_cue_equal(&c, &f),
          "ipc: leitura do ficheiro igual a escrita");
    remove(SHELLUI_IPC_PATH);
    CHECK(shellui_ipc_read(&f) != 0, "ipc: ficheiro em falta devolve erro");
}

/* ---------- ShellUI: cena ---------- */

static void test_shellui_scene(void) {
    printf("[shellui cena]\n");
    CHECK(strcmp(shellui_scene_name(0), "Home") == 0,
          "cena: primeira preferencia e Home (video)");
    CHECK(strcmp(shellui_scene_name(1), "Game") == 0,
          "cena: segunda e Game");
    CHECK(shellui_scene_name(3) == NULL, "cena: indice fora devolve NULL");
    CHECK(shellui_scene_id_for("Home") == SHELLUI_SCENE_HOME_ID,
          "cena: id Home");
    CHECK(shellui_scene_id_for("Xpto") == SHELLUI_SCENE_NONE,
          "cena: nome desconhecido e NONE");
    CHECK(shellui_scene_pick(0x3) == SHELLUI_SCENE_GAME_ID,
          "cena: Home+Game -> Game (preferir Game, como o AniketosHEN)");
    CHECK(shellui_scene_pick(0x2) == SHELLUI_SCENE_GAME_ID,
          "cena: so Game -> Game");
    CHECK(shellui_scene_pick(0x4) == SHELLUI_SCENE_MEDIA_ID,
          "cena: so Media -> Media");
    CHECK(shellui_scene_pick(0x0) == SHELLUI_SCENE_NONE,
          "cena: nenhuma resolvida -> NONE");
    CHECK(shellui_scene_covers_video(SHELLUI_SCENE_HOME_ID),
          "cena: Home cobre video");
    CHECK(!shellui_scene_covers_video(SHELLUI_SCENE_GAME_ID),
          "cena: Game NAO cobre video (e o erro do fps-monitor)");
}

/* ---------- ShellUI: detour ---------- */

static void test_shellui_detour(void) {
    printf("[shellui detour]\n");
    /* Prólogo REAL do Application.Update (Mono JIT da PS5), 16 bytes:
     * 55 | 48 8b ec | 48 83 ec 60 | 4c 89 6d e8 | 4c 89 75 f0.
     * O patch é um jmp absoluto de 14 bytes, por isso é preciso relocar
     * >= 14 bytes; o prólogo decodifica para 16 (fronteira de instrução
     * imediatamente a seguir aos 14). */
    unsigned char pupd[] = { 0x55, 0x48, 0x8B, 0xEC, 0x48, 0x83, 0xEC, 0x60,
                             0x4C, 0x89, 0x6D, 0xE8, 0x4C, 0x89, 0x75, 0xF0 };
    CHECK(shellui_detour_prologue_len(pupd, sizeof(pupd)) == 16,
          "detour: prologo real do Update reconhecido (16)");
    /* push rbp + mov rbp,rsp + sub rsp,imm8 + 2x mov [rbp-x],r13/r14 */
    unsigned char p2[] = { 0xF3, 0x0F, 0x1E, 0xFA, 0x55, 0x48, 0x89, 0xE5,
                           0x48, 0x83, 0xEC, 0x60, 0x53, 0x55, 0x55, 0x55 };
    CHECK(shellui_detour_prologue_len(p2, sizeof(p2)) == 14,
          "detour: endbr64+push+mov+sub+push reconhecido (14)");
    unsigned char p5[] = { 0xC3, 0x90, 0x90, 0x90, 0x90 };
    CHECK(shellui_detour_prologue_len(p5, sizeof(p5)) == 0,
          "detour: prologo desconhecido recusado (fail closed)");
    unsigned char pshort[] = { 0x55, 0x48, 0x8B, 0xEC, 0x48, 0x83, 0xEC, 0x60 };
    CHECK(shellui_detour_prologue_len(pshort, sizeof(pshort)) == 0,
          "detour: prologo < 14 bytes recusado");
    CHECK(shellui_detour_prologue_len(pupd, 10) == 0,
          "detour: buffer curto recusado");
    /* jmp absoluto de 14 bytes: FF 25 00000000 <abs:8>. */
    unsigned char jmp[SHELLUI_DETOUR_JMP_SIZE];
    uint64_t hook = 0x123456789ABCULL;
    CHECK(shellui_detour_build_jmp(0x1000, hook, jmp) == 0 &&
              jmp[0] == 0xFF && jmp[1] == 0x25 &&
              memcmp(jmp + 6, &hook, 8) == 0,
          "detour: jmp absoluto FF 25 construido");
    /* Mesmo muito longe (>2 GiB), o salto absoluto é sempre construível. */
    CHECK(shellui_detour_build_jmp(0x1000, 0x7F0000000000ULL, jmp) == 0,
          "detour: jmp absoluto longe construido (sem limite rel32)");
    unsigned char tramp[SHELLUI_DETOUR_MAX_TRAMPOLINE];
    int tl = shellui_detour_build_trampoline(0x1000, 16, pupd, 0x8000000000ULL,
                                             tramp, sizeof(tramp));
    CHECK(tl == 30, "detour: trampolim tem 16+14 bytes");
    CHECK(tl == 30 && memcmp(tramp, pupd, 16) == 0 &&
              tramp[16] == 0xFF && tramp[17] == 0x25,
          "detour: trampolim = bytes originais + jmp absoluto de volta");
    CHECK(shellui_detour_build_trampoline(0x1000, 10, pupd, 0x8000,
                                          tramp, sizeof(tramp)) < 0,
          "detour: trampolim com < 14 bytes recusado");
}

/* ---------- ShellUI: simbolos ---------- */

static void test_shellui_symbols(void) {
    printf("[shellui simbolos]\n");
    CHECK(shellui_symbol_name(0) != NULL &&
              strcmp(shellui_symbol_name(0), "mono_domain_assembly_open") == 0,
          "simbolos: primeiro nome e mono_domain_assembly_open");
    CHECK(shellui_symbol_name(SHELLUI_SYMBOLS_COUNT) == NULL,
          "simbolos: indice fora devolve NULL");
    const ShelluiFwSymbols *p11 = shellui_fw_symbols_for("11.00");
    CHECK(p11 != NULL, "simbolos: perfil 11.00 existe");
    CHECK(p11 && shellui_fw_symbols_validated_count(p11) == 0,
          "simbolos: 11.00 com ZERO validados (honesto: nada testado)");
    CHECK(p11 && !shellui_fw_symbols_all_validated(p11),
          "simbolos: 11.00 nao esta todo validado");
    CHECK(shellui_fw_symbols_for("14.42") != NULL,
          "simbolos: perfil 14.42 existe");
    CHECK(shellui_fw_symbols_for("9.99") == NULL,
          "simbolos: firmware sem perfil devolve NULL");
    CHECK(shellui_fw_symbols_count() == 2,
          "simbolos: 2 perfis (11.00 e 14.42)");
}

/* ---------- ShellUI: injetor (host) ---------- */

static void test_shellui_inject_host(void) {
    printf("[shellui injetor host]\n");
    ShelluiInjectState st;
    shellui_inject_state_init(&st);
    CHECK(st.consecutive_failures == 0 && st.injected == 0,
          "injetor: estado inicial limpo");
    CHECK(shellui_module_embedded_size() == 0,
          "injetor: sem modulo embutido no host");
    CHECK(shellui_inject_once(&st) != 0,
          "injetor: no host recusa-se (sem consola)");
    CHECK(!shellui_inject_ready(), "injetor: sem ready no host");
    CHECK(SHELLUI_INJECT_MAX_FAILURES == 3,
          "injetor: guarda anti-crash e 3 falhas");
}

/* ---------- pastas de dados (bug do teste de 27 dez 2026) ---------- */

static void test_subs_formats(void) {
    printf("[formatos ass/sub]\n");
    SrtFile f;
    const char *ass =
        "[Script Info]\r\nTitle: x\r\n[Events]\r\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\r\n"
        "Dialogue: 0,0:00:05.00,0:00:06.50,D,,0,0,0,,Segunda, com virgula\r\n"
        "Dialogue: 0,0:00:01.20,0:00:03.00,D,,0,0,0,,{\\an8\\i1}Ol\xc3\xa1\\Nmundo\r\n";
    CHECK(subs_parse_buffer("a.ASS", (const unsigned char *)ass, strlen(ass), 0, 0, &f) == 0 &&
          f.count == 2, "ass: 2 falas");
    CHECK(f.count == 2 && f.cues[0].start_ms == 1200 && f.cues[0].end_ms == 3000 &&
          strcmp(f.cues[0].text, "Ol\xc3\xa1\nmundo") == 0, "ass: ordenado, sem codigos");
    CHECK(f.count == 2 && strcmp(f.cues[1].text, "Segunda, com virgula") == 0,
          "ass: virgulas no texto");
    srt_free(&f);
    const char *md = "{1}{1}25\n{25}{50}{y:i}Um|Dois\n";
    CHECK(subs_parse_buffer("a.sub", (const unsigned char *)md, strlen(md), 0, 0, &f) == 0 &&
          f.count == 1 && f.cues[0].start_ms == 1000 && f.cues[0].end_ms == 2000 &&
          strcmp(f.cues[0].text, "Um\nDois") == 0, "sub: fps do ficheiro");
    srt_free(&f);
    CHECK(subs_parse_buffer("a.sub", (const unsigned char *)md, strlen(md), 50, 0, &f) == 0 &&
          f.count == 1 && f.cues[0].start_ms == 500, "sub: fps do filme tem prioridade");
    srt_free(&f);
    const unsigned char vob[] = {0, 0, 1, 0xba, 0, 0};
    CHECK(subs_parse_buffer("a.sub", vob, sizeof(vob), 0, 0, &f) == SUBS_ERR_IMAGE,
          "sub: VobSub recusado");
    const char *srt = "1\n00:00:01,000 --> 00:00:02,000\n<i>Ola</i>\n";
    CHECK(subs_parse_buffer("a.srt", (const unsigned char *)srt, strlen(srt), 0, 0, &f) == 0 &&
          f.count == 1 && strcmp(f.cues[0].text, "Ola") == 0, "srt: sem etiquetas");
    srt_free(&f);
    char o[256];
    subs_fit_two_lines("A\nB\nC", 48, o, sizeof(o));
    CHECK(strchr(o, '\n') && strchr(o, '\n') == strrchr(o, '\n'), "3 linhas passam a 2");
    subs_fit_two_lines("Curta\nOutra", 48, o, sizeof(o));
    CHECK(strcmp(o, "Curta\nOutra") == 0, "2 linhas curtas ficam iguais");
}

static void test_screen_card(void) {
    printf("[cartao QR]\n");
    static char card[24000];
    int n = screen_card_build("http://192.168.100.200:8081", "pt-PT", card, sizeof(card));
    CHECK(n > 0 && n < (int)sizeof(card) - 1, "cartao gerado (%d bytes)", n);
    CHECK(strstr(card, "C 1517 29 374 357") == card, "posicao do cartao");
    CHECK(strstr(card, "Layer") && strstr(card, "http://192.168.100.200:8081"),
          "nome e endereco no cartao");
    CHECK(screen_card_build("http://x", "en", card, 100) == -1, "buffer pequeno recusado");
    ShelluiCue c = shellui_cue_default(), d;
    char js[1400];
    c.seq = 1; c.qr = 1;
    CHECK(shellui_cue_serialize(&c, js, sizeof(js)) > 0 &&
          shellui_cue_parse(js, &d) == 0 && d.qr == 1, "ipc: campo qr");
    FILE *f = fopen("/tmp/sublayer_card_test", "w");
    screen_card_build("http://192.168.1.42:8081", "pt-PT", card, sizeof(card));
    if (f) { fputs(card, f); fclose(f); }
}

static void test_profiles(void) {
    printf("[perfis]\n");
    const char *p = "/tmp/sublayer_test_profiles.txt";
    remove(p);
    SubConfig a, b;
    config_defaults(&a);
    config_defaults(&b);
    a.delay_ms = 1500; a.font_size = 60; a.brightness = 40; a.fps_src = 25;
    snprintf(a.text_color, sizeof(a.text_color), "#FFD83D");
    CHECK(profiles_apply(p, "A.srt", &b) == 0, "sem perfil");
    CHECK(profiles_save(p, "A.srt", &a) == 0 && profiles_save(p, "A.srt.srt", &b) == 0,
          "gravar");
    CHECK(profiles_apply(p, "A.srt", &b) == 1 && b.delay_ms == 1500 &&
          b.font_size == 60 && b.brightness == 40 && b.fps_src == 25 &&
          !strcmp(b.text_color, "#FFD83D"), "aplicar");
    a.delay_ms = -30000;
    CHECK(profiles_save(p, "A.srt", &a) == 0 && profiles_apply(p, "A.srt", &b) == 1 &&
          b.delay_ms == -30000, "substituir");
    CHECK(profiles_delete(p, "A.srt") == 0 && profiles_apply(p, "A.srt", &b) == 0 &&
          profiles_apply(p, "A.srt.srt", &b) == 1, "apagar so o pedido");
    CHECK(profiles_save(p, "x\ty.srt", &a) != 0, "nome com tab recusado");
    for (int i = 0; i < PROFILE_MAX + 5; i++) {
        char n[32];
        snprintf(n, sizeof(n), "f%d.srt", i);
        profiles_save(p, n, &a);
    }
    CHECK(profiles_apply(p, "f0.srt", &b) == 0 && profiles_apply(p, "f104.srt", &b) == 1,
          "teto: sai o mais antigo");
    ShelluiCue c = shellui_cue_default(), d;
    char js[1800];
    c.seq = 2;
    snprintf(c.toast, sizeof(c.toast), "Atraso \"+200\" ms");
    snprintf(c.text, sizeof(c.text), "fala");
    CHECK(shellui_cue_serialize(&c, js, sizeof(js)) > 0 && shellui_cue_parse(js, &d) == 0 &&
          !strcmp(d.toast, c.toast) && !strcmp(d.text, "fala"), "ipc: confirmacao");
    remove(p);
}

static void test_update(void) {
    printf("[atualizacao]\n");
    CHECK(update_version_key("v0.7b") > update_version_key("0.7") &&
          update_version_key("v0.7b") > update_version_key("v0.6d") &&
          update_version_key("v0.10") > update_version_key("v0.9"), "ordem das versoes");
    CHECK(update_version_key("v0.7/../x") < 0 && update_version_key("abc") < 0,
          "versao mal formada");
    char hex[65];
    update_sha256_hex((const unsigned char *)"abc", 3, hex);
    CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
          "sha256 abc");
    const unsigned char *m = (const unsigned char *)
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    update_sha256_hex(m, 56, hex);
    CHECK(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"),
          "sha256 dois blocos");
    system("rm -rf /tmp/sl_up; mkdir -p /tmp/sl_up/pm/payloads/local/s /tmp/sl_up/data; "
           "echo velho > /tmp/sl_up/pm/payloads/local/s/SubLayer-0.7b.elf; "
           "echo outro > /tmp/sl_up/pm/payloads/local/s/kstuff.elf; "
           "printf '\\177ELFnovo' > /tmp/sl_up/new.elf");
    setenv("SUBLAYER_UPDATE_FILE", "/tmp/sl_up/new.elf", 1);
    setenv("SUBLAYER_PLDMGR", "/tmp/sl_up/pm", 1);
    char saved[512];
    int n = 0;
    update_sha256_hex((const unsigned char *)"\177ELFnovo", 8, hex);
    CHECK(!strcmp(update_install("v0.1", hex, "/tmp/sl_up/data/", saved, sizeof(saved), &n),
                  "version"), "nao recua de versao");
    CHECK(!strcmp(update_install("v9.0", "00", "/tmp/sl_up/data/", saved, sizeof(saved), &n),
                  "verify"), "sem sha recusa");
    char bad[65];
    memset(bad, '0', 64); bad[64] = 0;
    CHECK(!strcmp(update_install("v9.0", bad, "/tmp/sl_up/data/", saved, sizeof(saved), &n),
                  "verify") && n == 0, "sha errado nao instala");
    CHECK(update_install("v9.0", hex, "/tmp/sl_up/data/", saved, sizeof(saved), &n) == NULL &&
          n == 1, "instala e substitui so o SubLayer");
    CHECK(!system("grep -q novo /tmp/sl_up/pm/payloads/local/s/SubLayer-0.7b.elf && "
                  "grep -q outro /tmp/sl_up/pm/payloads/local/s/kstuff.elf && "
                  "grep -q novo /tmp/sl_up/data/update/SubLayer-9.0.elf"), "ficheiros certos");
    unsetenv("SUBLAYER_UPDATE_FILE");
    unsetenv("SUBLAYER_PLDMGR");
}

static void test_datadirs(void) {
    printf("[datadirs]\n");
    system("rm -rf /tmp/sublayer_test_datadirs");
    CHECK(datadir_ensure("/tmp/sublayer_test_datadirs/a") != 0,
          "mkdir sem pai falha (sem criar pais)");
    CHECK(datadir_ensure("/tmp/sublayer_test_datadirs") == 0,
          "mkdir cria a pasta");
    CHECK(datadir_ensure("/tmp/sublayer_test_datadirs") == 0,
          "mkdir segunda vez: EEXIST nao e erro");
    CHECK(datadir_ensure("/tmp/sublayer_test_datadirs/a") == 0,
          "mkdir da subpasta depois do pai existir");
    CHECK(datadir_ensure(NULL) != 0,
          "mkdir de NULL rejeitado");
    CHECK(datadir_ensure_parent("/tmp/sublayer_test_datadirs/a/b/c.txt") == 0,
          "pasta-pai de ficheiro criada");
    struct stat st;
    CHECK(stat("/tmp/sublayer_test_datadirs/a/b", &st) == 0 &&
          S_ISDIR(st.st_mode),
          "pasta-pai existe mesmo no disco");
    CHECK(datadir_ensure_parent("config.json") == 0,
          "caminho sem pasta-pai nao faz nada");

    /* ensure_all no host: cria pais de config/log + pasta de legendas. */
    CHECK(datadir_ensure_all("/tmp/sublayer_test_datadirs/config.json",
                             "/tmp/sublayer_test_datadirs/sublayer.log",
                             "/tmp/sublayer_test_datadirs/subs") == 0,
          "ensure_all no host cria tudo");
    SubConfig cfg;
    config_defaults(&cfg);
    CHECK(config_save("/tmp/sublayer_test_datadirs/config.json", &cfg) == 0,
          "depois de ensure_all, guardar a config ja funciona");
    CHECK(config_save("/tmp/sublayer_test_datadirs/sem-pasta/config.json",
                      &cfg) != 0,
          "guardar config sem a pasta falha (e fica registado no stderr)");
    system("rm -rf /tmp/sublayer_test_datadirs");
}

/* ---------- servidor web (instrumentado 27 dez 2026) ---------- */

static void upload_req(const char *name, const char *body, char *out, size_t cap) {
    out[0] = '\0';
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(18081);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    char req[1024];
    int len = snprintf(req, sizeof(req),
        "POST /api/upload?name=%s HTTP/1.1\r\nContent-Length: %zu\r\n\r\n%s",
        name, strlen(body), body);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0 &&
        send(fd, req, (size_t)len, 0) == len) {
        webserver_poll();
        size_t total = 0;
        ssize_t n;
        while (total < cap - 1 && (n = recv(fd, out + total, cap - 1 - total, 0)) > 0)
            total += (size_t)n;
        out[total] = '\0';
    }
    close(fd);
}

static void test_webserver_start(void) {
    printf("[webserver arranque]\\n");
    /* O webserver_start() instrumentado regista cada passo no log e
     * devolve 0; no host, os passos SceNet não existem e o servidor
     * é POSIX puro. Porta alta, para não chocar com nada.
     * SEM THREADS (27 dez 2026): o servidor só responde quando o
     * loop principal chama webserver_poll() — o teste tem de o
     * chamar depois de enviar o pedido, senão ninguém atende. */
    system("rm -rf /tmp/sublayer_test_web");
    system("mkdir -p /tmp/sublayer_test_web/subs");
    SubConfig cfg;
    config_defaults(&cfg);
    cfg.port = 18081;
    snprintf(cfg.subs_dir, sizeof(cfg.subs_dir), "/tmp/sublayer_test_web/subs");
    SrtFile subs;
    memset(&subs, 0, sizeof(subs));
    log_init("/tmp/sublayer_test_web/sublayer.log");
    int rc = webserver_start(&cfg, &subs, "/tmp/sublayer_test_web/config.json");
    CHECK(rc == 0, "webserver_start devolve 0");
    /* Sem ligação pendente, o poll devolve 0 e não bloqueia. */
    CHECK(webserver_poll() == 0, "webserver_poll sem ligacao devolve 0");
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fd >= 0, "socket de teste criado");
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(18081);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int crc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    CHECK(crc == 0, "ligacao a 127.0.0.1:18081 aceite");
    const char *req = "GET /api/status HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n";
    ssize_t sent = send(fd, req, strlen(req), 0);
    CHECK(sent == (ssize_t)strlen(req), "pedido /api/status enviado");
    /* Atender o pedido na thread principal (sem threads): */
    int handled = webserver_poll();
    CHECK(handled == 1, "webserver_poll atendeu 1 pedido");
    CHECK(webserver_poll() == 0, "webserver_poll volta a 0 depois de atender");
    /* Ler até o servidor fechar a ligação (Connection: close): um
     * único recv() pode trazer só os cabeçalhos HTTP e falhar os
     * testes do corpo por corrida de TCP. */
    char buf[8192];
    size_t total = 0;
    ssize_t n;
    while (total < sizeof(buf) - 1 &&
           (n = recv(fd, buf + total, sizeof(buf) - 1 - total, 0)) > 0)
        total += (size_t)n;
    CHECK(total > 0, "resposta recebida");
    if (total > 0) {
        buf[total] = '\0';
        CHECK(strstr(buf, "18081") != NULL, "resposta traz a porta 18081");
        CHECK(strstr(buf, "active_subtitle") != NULL, "resposta traz active_subtitle");
    }
    close(fd);
    /* Upload de legenda pelo browser. */
    const char *srt = "1\n00:00:01,000 --> 00:00:02,000\nOla\n";
    char resp[2048];
    upload_req("Filme%20Teste.pt.srt", srt, resp, sizeof(resp));
    CHECK(strstr(resp, "\"ok\":1") != NULL, "upload aceite e legenda carregada");
    CHECK(strcmp(cfg.active_subtitle, "Filme Teste.pt.srt") == 0, "upload fica activa");
    CHECK(access("/tmp/sublayer_test_web/subs/Filme Teste.pt.srt", F_OK) == 0, "upload gravado em subs_dir");
    upload_req("..%2Ffora.srt", srt, resp, sizeof(resp));
    CHECK(strstr(resp, "\"ok\":0") != NULL, "upload com caminho recusado");
    CHECK(access("/tmp/sublayer_test_web/fora.srt", F_OK) != 0, "nada escrito fora de subs_dir");
    upload_req("virus.elf", srt, resp, sizeof(resp));
    CHECK(strstr(resp, "\"ok\":0") != NULL, "upload sem extensao de legenda recusado");
    webserver_stop();
    CHECK(webserver_poll() == -1, "webserver_poll depois de parar devolve -1");
    log_close();
    system("rm -rf /tmp/sublayer_test_web");
}

static int g_reg_calls, g_reg_rc;
static int fake_register(const char *id, const char *parent) {
    g_reg_calls++;
    CHECK(!strcmp(id, HOME_ICON_TITLE_ID), "registo com o title id certo");
    CHECK(parent[0] == '/', "registo com a pasta-pai");
    return g_reg_rc;
}

static void test_home_icon(void) {
    const char *parent = "/tmp/sublayer_test_icon/", *state = "/tmp/sublayer_test_icon/state";
    const char *param = "/tmp/sublayer_test_icon/SBLY00001/sce_sys/param.json";
    const char *icon = "/tmp/sublayer_test_icon/SBLY00001/sce_sys/icon0.png";
    char json[512];
    system("rm -rf /tmp/sublayer_test_icon && mkdir -p /tmp/sublayer_test_icon");
    CHECK(home_icon_param_json(8081, json, sizeof(json)) > 0, "param.json gerado");
    CHECK(strstr(json, "\"deeplinkUri\": \"http://127.0.0.1:8081/\"") != NULL, "atalho aponta para o menu local");
    CHECK(home_icon_param_json(8081, json, 20) == -1, "param.json sem espaco falha");
    g_reg_calls = 0; g_reg_rc = 0;
    CHECK(home_icon_install(parent, NULL, state, 8081, NULL, 0, fake_register) == HOME_ICON_INSTALLED, "instala");
    CHECK(access(param, F_OK) == 0 && access(icon, F_OK) == 0, "ficheiros do atalho escritos");
    CHECK(home_icon_install(parent, NULL, state, 8081, NULL, 0, fake_register) == HOME_ICON_UNCHANGED, "nao repete");
    CHECK(g_reg_calls == 1, "um so registo");
    remove(icon);
    CHECK(home_icon_install(parent, NULL, state, 8081, NULL, 0, fake_register) == HOME_ICON_INSTALLED, "repoe atalho apagado");
    CHECK(home_icon_install(parent, NULL, state, 9000, NULL, 0, fake_register) == HOME_ICON_INSTALLED, "porta nova atualiza");
    g_reg_rc = -5;
    CHECK(home_icon_install(parent, NULL, state, 8081, NULL, 0, fake_register) == HOME_ICON_FAILED, "erro do registo");
    CHECK(access(state, F_OK) != 0, "erro permite nova tentativa");
    g_reg_rc = 0;
    CHECK(home_icon_install(parent, NULL, state, 8081, NULL, 0, fake_register) == HOME_ICON_INSTALLED, "tenta de novo");
    /* simular um registo que nunca voltou: "ok <hash>" -> "pending <hash>" */
    char st[64] = "", pend[64];
    FILE *f = fopen(state, "r");
    if (f) { if (!fgets(st, sizeof(st), f)) st[0] = 0; fclose(f); }
    snprintf(pend, sizeof(pend), "pending %s", strlen(st) > 3 ? st + 3 : "");
    f = fopen(state, "w");
    if (f) { fputs(pend, f); fclose(f); }
    g_reg_calls = 0;
    CHECK(home_icon_install(parent, NULL, state, 8081, NULL, 0, fake_register) == HOME_ICON_SKIPPED, "tentativa pendente nao se repete");
    CHECK(g_reg_calls == 0, "sem registo quando pendente");
    CHECK(home_icon_install("/proc/nao/existe/", NULL, "/proc/nao/state", 8081, NULL, 0, fake_register) == HOME_ICON_FAILED, "sem escrita nao regista");
    /* fundo 4K: PNG valido, muda com o endereco e e copiado para appmeta */
    unsigned char *a = NULL, *b = NULL;
    size_t an = 0, bn = 0;
    CHECK(home_bg_dds("http://192.168.1.50:8081", &a, &an) == 0, "fundo gerado");
    CHECK(home_bg_dds("http://192.168.1.51:8081", &b, &bn) == 0, "segundo fundo gerado");
    CHECK(a && an == 8294548 && !memcmp(a, "DDS ", 4) && !memcmp(a + 84, "DX10", 4) &&
          a[128] == 98, "DDS BC7");
    CHECK(a && a[12] == 0x70 && a[13] == 0x08 && a[16] == 0x00 && a[17] == 0x0F, "3840x2160");
    CHECK(a && b && (an != bn || memcmp(a, b, an)), "o QR muda com o endereco");
    system("mkdir -p /tmp/sublayer_test_icon/meta/SBLY00001");
    CHECK(home_icon_install(parent, "/tmp/sublayer_test_icon/meta/", state, 8081, a, an,
                            fake_register) == HOME_ICON_INSTALLED, "instala com fundo");
    CHECK(access("/tmp/sublayer_test_icon/SBLY00001/sce_sys/pic0.dds", F_OK) == 0, "pic0 escrito");
    CHECK(access("/tmp/sublayer_test_icon/meta/SBLY00001/pic0.dds", F_OK) == 0, "pic0 copiado para appmeta");
    CHECK(home_icon_install(parent, NULL, state, 8081, a, an, fake_register) == HOME_ICON_UNCHANGED,
          "fundo igual nao repete");
    CHECK(home_icon_install(parent, NULL, state, 8081, b, bn, fake_register) == HOME_ICON_INSTALLED,
          "endereco novo atualiza o fundo");
    FILE *g = fopen("/tmp/sublayer_bg_test.dds", "wb");
    if (g && a) fwrite(a, 1, an, g);
    if (g) fclose(g);
    free(a);
    free(b);
    system("rm -rf /tmp/sublayer_test_icon");
}

int main(void) {
    printf("SubLayer — testes unitários\n");
    test_srt_basico();
    test_srt_bom_e_win1252();
    test_srt_malformado();
    test_sync();
    test_config();
    test_firmware();
    test_firmware_decode_raw();
    test_overlay();
    test_position_formats();
    test_position_scan();
    test_position_double_validated();
    test_position_progress_ok();
    test_position_discovery_rise();
    test_ps5_proc_host();
    test_subs_import();
    test_shellui_ipc();
    test_shellui_scene();
    test_shellui_detour();
    test_shellui_symbols();
    test_shellui_inject_host();
    test_subs_formats();
    test_screen_card();
    test_profiles();
    test_update();
    test_datadirs();
    test_home_icon();
    test_webserver_start();
    printf("\nResultado: %d PASS, %d FAIL\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
