/* Servidor web de configuração — host (POSIX) e PS5 (SceNet).
 * Sem dependências externas: sockets BSD + HTML gerado à mão.
 * SEM THREADS (27 dez 2026): o servidor corre na thread principal,
 * por webserver_poll(), chamado a cada volta do loop principal.
 * Motivo: no 3.º teste na consola (27 dez 2026, 22h59) o arranque
 * parou em pthread_create() — sceNetInit, pool, socket, bind e
 * listen devolveram todos sucesso, e o "pthread_create() devolveu"
 * nunca apareceu. Nenhum exemplo do ps5-payload-sdk usa
 * pthread_create (o http2_get é single-threaded); um payload
 * lançado por Payload Manager não tem a libthr inicializada para
 * criar threads novas, por isso o pthread_create encrava/crasha.
 * A correção remove a causa: nada de pthread no servidor web.
 * Na PS5 os sockets BSD são os do SceNet: antes do primeiro socket()
 * é obrigatório sceNetInit() + sceNetPoolCreate() (ver o exemplo
 * http2_get do ps5-payload-sdk); o resto do código de sockets é o
 * mesmo. A interface em webserver.h não muda entre host e PS5.
 */
#ifdef SUBLAYER_PS5
/* Declaradas aqui (não há header público no SDK para estas duas). */
int sceNetInit(void);
int sceNetPoolCreate(const char *name, int size, int flags);
int sceNetPoolDestroy(int pool);
/* Erro da libSceNet quando já está inicializada: 0x80410100 + errno,
 * e EBUSY = 16, ou seja 0x80410110. Uma segunda chamada a sceNetInit()
 * devolve isto — é o comportamento esperado, não um erro fatal (ver
 * prospero-win, pw_ws2_32_libc.c: "every later call returns
 * SCE_NET_EBUSY, which is the expected answer here"). Isto importa
 * quando o payload é lançado por um gestor que já inicializou a rede
 * no mesmo processo (ex.: Payload Manager): o código antigo tratava
 * qualquer valor != 0 como fatal, o servidor web nunca arrancava e o
 * browser dava connection timeout na 8081 — foi o que aconteceu no
 * primeiro teste na consola (27 dez 2026). */
#define SCE_NET_ERROR_EBUSY ((int)0x80410110)
#endif

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "webserver.h"

#include "log.h"
#include "overlay.h"
#include "profiles.h"
#include "subs_formats.h"
#include "subs_import.h"
#include "update.h"
#include "sync.h"
#include "web_assets.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
    SubConfig *cfg;
    SrtFile *subs;
    char config_path[SUBLAYER_MAX_PATH];
    PositionSample last_sample;
    char current_line[SUBLAYER_MAX_TEXT];
    int listen_fd;
    int running;
    char profiles_path[SUBLAYER_MAX_PATH + 32];
    char toast[128]; /* confirmacao por mostrar no ecra ("" = nenhuma) */
} WebCtx;

static WebCtx g_ctx;
static char g_toast_lang[8]; /* lingua da consola */
static char g_console_lang[8] = "";

void webserver_set_console_lang(const char *lang) {
    snprintf(g_toast_lang, sizeof(g_toast_lang), "%s", lang ? lang : "");
    snprintf(g_console_lang, sizeof(g_console_lang), "%s", lang ? lang : "");
}
#ifdef SUBLAYER_PS5
static int g_net_pool = -1;
#endif

/* ---------- utilitários ---------- */

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(char *dst, const char *src, size_t n) {
    size_t i = 0;
    while (*src && i + 1 < n) {
        if (*src == '+') { dst[i++] = ' '; src++; }
        else if (*src == '%' && hexval((unsigned char)src[1]) >= 0 &&
                 hexval((unsigned char)src[2]) >= 0) {
            dst[i++] = (char)(hexval((unsigned char)src[1]) * 16 +
                              hexval((unsigned char)src[2]));
            src += 3;
        } else {
            dst[i++] = *src++;
        }
    }
    dst[i] = '\0';
}

static int cmp_str(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

/* ---------- subs ---------- */

int webserver_reload_subs(void) {
    SubConfig *cfg = g_ctx.cfg;
    SrtFile *subs = g_ctx.subs;
    if (!cfg || !subs) return -1;
    srt_free(subs);
    subs->skipped_blocks = 0;
    if (!cfg->active_subtitle[0]) return 1;
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", cfg->subs_dir, cfg->active_subtitle);
    int rc = subs_parse_file(path, cfg->fps_film, cfg->fps_src, subs);
    if (rc != 0) {
        log_msg("[web] nao consegui ler legenda %s (codigo %d)", path, rc);
        return rc;
    }
    /* No MicroDVD os fps ja entraram na conversao dos fotogramas. */
    double factor = subs_is_frame_based(cfg->active_subtitle)
                        ? 1.0 : config_fps_factor(cfg);
    if (factor != 1.0) sync_rescale(subs, factor);
    log_msg("[web] legenda %s: %zu cues, fator fps %.4f",
            cfg->active_subtitle, subs->count, factor);
    return 0;
}

/* ---------- HTTP ---------- */

/* send() pode enviar so parte (pagina e logotipo sao grandes). */
static void send_all(int fd, const char *p, size_t len) {
#ifdef MSG_NOSIGNAL
    int flags = MSG_NOSIGNAL;
#else
    int flags = 0;
#endif
    while (len) {
        ssize_t w = send(fd, p, len, flags);
        if (w <= 0) return;
        p += w;
        len -= (size_t)w;
    }
}

static void send_response(int fd, int status, const char *ctype,
                          const void *body, size_t len) {
    const char *msg = status == 200 ? "OK" : status == 404 ? "Not Found" : "Bad Request";
    char head[512];
    int hlen = snprintf(head, sizeof(head),
                        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\n"
                        "Content-Length: %zu\r\nCache-Control: no-store\r\n"
                        "Connection: close\r\n\r\n",
                        status, msg, ctype, len);
    send_all(fd, head, (size_t)hlen);
    send_all(fd, body, len);
}

static void send_text(int fd, int status, const char *ctype, const char *body) {
    send_response(fd, status, ctype, body, strlen(body));
}

#define JSON_T "application/json; charset=utf-8"

/* Buffer dinamico simples. */
typedef struct { char *buf; size_t len, cap; } StrBuf;

static void sb_put(StrBuf *sb, const char *s) {
    size_t l = strlen(s);
    if (sb->len + l + 1 > sb->cap) {
        size_t nc = (sb->len + l + 1) * 2 + 1024;
        char *nb = realloc(sb->buf, nc);
        if (!nb) return;
        sb->buf = nb;
        sb->cap = nc;
    }
    memcpy(sb->buf + sb->len, s, l);
    sb->len += l;
    sb->buf[sb->len] = '\0';
}

static void sb_printf(StrBuf *sb, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_put(sb, tmp);
}

/* "texto" com escapes JSON. */
static void sb_json(StrBuf *sb, const char *s) {
    sb_put(sb, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char t[8] = {(char)c, 0};
        if (c == '"' || c == '\\') { t[0] = '\\'; t[1] = (char)c; t[2] = 0; }
        else if (c < 0x20) snprintf(t, sizeof(t), "\\u%04x", c);
        sb_put(sb, t);
    }
    sb_put(sb, "\"");
}

static void sb_send(int fd, StrBuf *sb) {
    send_text(fd, 200, JSON_T, sb->buf ? sb->buf : "{}");
    free(sb->buf);
}

/* ---------- confirmacao no ecra ---------- */

/* Nome do campo na lingua do menu; ordem: pt-PT pt-BR en es fr de it. */
static const char *field_label(const char *key, int l) {
    static const struct { const char *key, *t[7]; } T[] = {
        {"delay_ms", {"Atraso", "Atraso", "Delay", "Retraso", "D\xc3\xa9" "calage", "Verz\xc3\xb6gerung", "Ritardo"}},
        {"fps_src", {"FPS das legendas", "FPS das legendas", "Subtitle FPS", "FPS del subt\xc3\xadtulo", "FPS des sous-titres", "Untertitel-FPS", "FPS dei sottotitoli"}},
        {"fps_film", {"FPS do filme", "FPS do filme", "Movie FPS", "FPS de la pel\xc3\xad" "cula", "FPS du film", "Film-FPS", "FPS del film"}},
        {"font_size", {"Tamanho", "Tamanho", "Size", "Tama\xc3\xb1o", "Taille", "Gr\xc3\xb6\xc3\x9f" "e", "Dimensione"}},
        {"font_weight", {"Peso", "Peso", "Weight", "Grosor", "Graisse", "St\xc3\xa4rke", "Peso"}},
        {"text_effect", {"Contorno/sombra", "Contorno/sombra", "Outline/shadow", "Contorno/sombra", "Contour/ombre", "Kontur/Schatten", "Contorno/ombra"}},
        {"text_color", {"Cor", "Cor", "Colour", "Color", "Couleur", "Farbe", "Colore"}},
        {"position", {"Posi\xc3\xa7\xc3\xa3o", "Posi\xc3\xa7\xc3\xa3o", "Position", "Posici\xc3\xb3n", "Position", "Position", "Posizione"}},
        {"margin_bottom", {"Margem", "Margem", "Margin", "Margen", "Marge", "Rand", "Margine"}},
        {"box_enabled", {"Caixa de fundo", "Caixa de fundo", "Background box", "Caja de fondo", "Fond", "Hintergrundbox", "Riquadro"}},
        {"box_opacity", {"Opacidade", "Opacidade", "Opacity", "Opacidad", "Opacit\xc3\xa9", "Deckkraft", "Opacit\xc3\xa0"}},
        {"brightness", {"Brilho", "Brilho", "Brightness", "Brillo", "Luminosit\xc3\xa9", "Helligkeit", "Luminosit\xc3\xa0"}},
        {"qr_enabled", {"QR code", "QR code", "QR code", "C\xc3\xb3" "digo QR", "QR code", "QR-Code", "QR code"}},
        {"reset", {"Defini\xc3\xa7\xc3\xb5" "es repostas", "Configura\xc3\xa7\xc3\xb5" "es restauradas", "Settings reset", "Ajustes restablecidos", "R\xc3\xa9glages r\xc3\xa9initialis\xc3\xa9s", "Zur\xc3\xbc" "ckgesetzt", "Impostazioni ripristinate"}},
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
        if (!strcmp(T[i].key, key)) return T[i].t[l];
    return NULL;
}

static int toast_lang(void) {
    static const char *codes[] = {"pt-PT", "pt-BR", "en", "es", "fr", "de", "it"};
    const char *l = strcmp(g_ctx.cfg->ui_lang, "auto") ? g_ctx.cfg->ui_lang
                                                      : g_toast_lang;
    for (int i = 0; i < 7; i++)
        if (!strcmp(l, codes[i])) return i;
    return 2;
}

/* "Atraso +200 ms", "Tamanho 52", ... para o ultimo campo alterado. */
static void set_toast(const char *key) {
    const SubConfig *c = g_ctx.cfg;
    int l = toast_lang();
    const char *name = field_label(key, l);
    char *o = g_ctx.toast;
    size_t n = sizeof(g_ctx.toast);
    static const char *yes[] = {"Sim", "Sim", "Yes", "S\xc3\xad", "Oui", "Ja", "S\xc3\xac"};
    static const char *no[] = {"N\xc3\xa3o", "N\xc3\xa3o", "No", "No", "Non", "Nein", "No"};
    if (!name) return;
    if (!strcmp(key, "delay_ms")) snprintf(o, n, "%s %+d ms", name, c->delay_ms);
    else if (!strcmp(key, "fps_src")) snprintf(o, n, "%s %g", name, c->fps_src);
    else if (!strcmp(key, "fps_film")) snprintf(o, n, "%s %g", name, c->fps_film);
    else if (!strcmp(key, "font_size")) snprintf(o, n, "%s %d px", name, c->font_size);
    else if (!strcmp(key, "font_weight")) snprintf(o, n, "%s %d", name, c->font_weight);
    else if (!strcmp(key, "text_effect")) snprintf(o, n, "%s %d", name, c->text_effect);
    else if (!strcmp(key, "text_color")) snprintf(o, n, "%s %s", name, c->text_color);
    else if (!strcmp(key, "position"))
        snprintf(o, n, "%s: %s", name, !strcmp(c->position, "top") ? "\xe2\x86\x91" : "\xe2\x86\x93");
    else if (!strcmp(key, "margin_bottom")) snprintf(o, n, "%s %d px", name, c->margin_bottom);
    else if (!strcmp(key, "box_enabled")) snprintf(o, n, "%s: %s", name, c->box_enabled ? yes[l] : no[l]);
    else if (!strcmp(key, "box_opacity")) snprintf(o, n, "%s %d%%", name, c->box_opacity);
    else if (!strcmp(key, "brightness")) snprintf(o, n, "%s %d%%", name, c->brightness);
    else if (!strcmp(key, "qr_enabled")) snprintf(o, n, "%s: %s", name, c->qr_enabled ? yes[l] : no[l]);
    else snprintf(o, n, "%s", name);
}

int webserver_take_toast(char *out, size_t n) {
    if (!g_ctx.toast[0]) return 0;
    snprintf(out, n, "%s", g_ctx.toast);
    g_ctx.toast[0] = '\0';
    return 1;
}

/* Guarda o aspeto e a sincronizacao no perfil da legenda ativa. */
static void remember(void) {
    if (g_ctx.cfg->active_subtitle[0] &&
        profiles_save(g_ctx.profiles_path, g_ctx.cfg->active_subtitle,
                      g_ctx.cfg) != 0)
        log_msg("[web] AVISO: nao consegui guardar o perfil em %s",
                g_ctx.profiles_path);
}

static void handle_status(int fd) {
    SubConfig *cfg = g_ctx.cfg;
    PositionSample s = g_ctx.last_sample;
    SrtFile *subs = g_ctx.subs;
    long duration = 0;
    for (size_t i = 0; i < subs->count; i++)
        if (subs->cues[i].end_ms > duration) duration = subs->cues[i].end_ms;
    StrBuf sb = {0};
    sb_printf(&sb, "{\"version\":\"%s\",\"port\":%d,\"player_found\":%d,"
                   "\"state\":\"%s\",\"position_ms\":%ld,\"duration_ms\":%ld,"
                   "\"cues\":%zu,\"skipped\":%d,\"overlay_available\":%d,"
                   "\"active_subtitle\":",
              SUBLAYER_VERSION, cfg->port, s.player_found, pr_state_name(s.state),
              s.ok ? s.position_ms : -1, duration, subs->count,
              subs->skipped_blocks, ov_is_available());
    sb_json(&sb, cfg->active_subtitle);
    /* noplayer | searching | paused | playing */
    sb_printf(&sb, ",\"pos_status\":\"%s\"",
              !s.player_found ? "noplayer"
              : s.state == PR_STATE_PAUSED ? "paused"
              : s.ok ? "playing" : "searching");
    sb_put(&sb, ",\"current_line\":");
    sb_json(&sb, g_ctx.current_line);
    sb_put(&sb, "}");
    sb_send(fd, &sb);
}

static void handle_config_get(int fd) {
    SubConfig *c = g_ctx.cfg;
    StrBuf sb = {0};
    sb_printf(&sb, "{\"delay_ms\":%d,\"fps_src\":%g,\"fps_film\":%g,"
                   "\"font_size\":%d,\"font_weight\":%d,"
                   "\"text_effect\":%d,\"position\":\"%s\",\"margin_bottom\":%d,"
                   "\"text_color\":",
              c->delay_ms, c->fps_src, c->fps_film, c->font_size,
              c->font_weight, c->text_effect, c->position,
              c->margin_bottom);
    sb_json(&sb, c->text_color);
    sb_printf(&sb, ",\"box_enabled\":%d,\"box_opacity\":%d,\"brightness\":%d,\"overlay_enabled\":%d,\"qr_enabled\":%d,"
                   "\"ui_lang\":\"%s\",\"console_lang\":\"%s\",\"active_subtitle\":",
              c->box_enabled, c->box_opacity, c->brightness, c->overlay_enabled, c->qr_enabled, c->ui_lang,
              g_console_lang);
    sb_json(&sb, c->active_subtitle);
    sb_put(&sb, "}");
    sb_send(fd, &sb);
}

static void handle_subs_list(int fd) {
    static char names[256][256];
    int n = 0;
    DIR *d = opendir(g_ctx.cfg->subs_dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && n < 256)
            if (e->d_name[0] != '.' && subs_has_ext(e->d_name))
                snprintf(names[n++], 256, "%s", e->d_name);
        closedir(d);
    }
    qsort(names, (size_t)n, sizeof(names[0]), cmp_str);
    StrBuf sb = {0};
    sb_put(&sb, "{\"files\":[");
    for (int i = 0; i < n; i++) {
        if (i) sb_put(&sb, ",");
        sb_json(&sb, names[i]);
    }
    sb_put(&sb, "]}");
    sb_send(fd, &sb);
}

static void handle_usb_subs(int fd) {
    SubsImportFile *files = malloc(SUBS_IMPORT_MAX_FILES * sizeof(*files));
    int n = files ? subs_import_scan(files, SUBS_IMPORT_MAX_FILES,
                                     g_ctx.cfg->subs_dir) : 0;
    StrBuf sb = {0};
    sb_put(&sb, "{\"files\":[");
    for (int i = 0; i < n; i++) {
        sb_put(&sb, i ? ",{\"name\":" : "{\"name\":");
        sb_json(&sb, files[i].name);
        sb_put(&sb, ",\"path\":");
        sb_json(&sb, files[i].usb_path);
        sb_put(&sb, "}");
    }
    sb_put(&sb, "]}");
    free(files);
    sb_send(fd, &sb);
}

typedef struct { StrBuf dirs, files; } Browse;

static void browse_cb(void *ctx, const char *name, const char *path, int is_dir) {
    Browse *b = ctx;
    StrBuf *sb = is_dir ? &b->dirs : &b->files;
    sb_put(sb, sb->len ? ",{\"name\":" : "{\"name\":");
    sb_json(sb, name);
    sb_put(sb, ",\"path\":");
    sb_json(sb, path);
    sb_put(sb, "}");
}

static void handle_browse(int fd, const char *query) {
    char dir[1024] = "";
    if (!strncmp(query, "dir=", 4)) url_decode(dir, query + 4, sizeof(dir));
    Browse b;
    memset(&b, 0, sizeof(b));
    int rc = subs_import_browse(dir, browse_cb, &b);
    StrBuf sb = {0};
    sb_printf(&sb, "{\"ok\":%d,\"dirs\":[", rc == 0);
    sb_put(&sb, b.dirs.buf ? b.dirs.buf : "");
    sb_put(&sb, "],\"files\":[");
    sb_put(&sb, b.files.buf ? b.files.buf : "");
    sb_put(&sb, "]}");
    free(b.dirs.buf);
    free(b.files.buf);
    sb_send(fd, &sb);
}

static void save_config(void) {
    if (config_save(g_ctx.config_path, g_ctx.cfg) != 0)
        log_msg("[web] AVISO: nao consegui guardar a config em %s",
                g_ctx.config_path);
}

static void activate_and_reply(int fd, const char *name, const char *err) {
    int remembered = 0;
    if (name) {
        int changed = strcmp(g_ctx.cfg->active_subtitle, name) != 0;
        snprintf(g_ctx.cfg->active_subtitle, sizeof(g_ctx.cfg->active_subtitle),
                 "%s", name);
        /* Outro filme: o perfil dele, ou sincronizacao a zero (o aspeto
         * mantem-se). */
        remembered = profiles_apply(g_ctx.profiles_path, name, g_ctx.cfg);
        if (!remembered && changed) {
            g_ctx.cfg->delay_ms = 0;
            g_ctx.cfg->fps_src = g_ctx.cfg->fps_film = 0;
        }
        int rc = webserver_reload_subs();
        if (rc == SUBS_ERR_IMAGE) err = "image";
        else if (rc < 0) err = "read";
        else if (rc == 0 && g_ctx.subs->count == 0) err = "empty";
        save_config();
        if (name[0] && !err) remember();
    }
    StrBuf sb = {0};
    sb_printf(&sb, "{\"ok\":%d,\"error\":\"%s\",\"cues\":%zu,\"profile\":%d}",
              err ? 0 : 1, err ? err : "", g_ctx.subs->count, remembered);
    sb_send(fd, &sb);
}

/* Escolher legenda: "path" (pen/disco: copia e ativa) ou "name" (ja na
 * consola). Um so pedido trata de tudo. */
static void handle_select(int fd, char *body) {
    char key[16] = "", val[1024] = "";
    char *eq = strchr(body, '=');
    if (eq) {
        *eq = '\0';
        url_decode(key, body, sizeof(key));
        url_decode(val, eq + 1, sizeof(val));
    }
    const char *name = NULL, *err = NULL;
    if (!strcmp(key, "path")) {
        const char *slash = strrchr(val, '/');
        if (!slash || !subs_import_path_allowed(val) ||
            subs_import_copy_file(val, g_ctx.cfg->subs_dir) < 0)
            err = "copy";
        else
            name = slash + 1;
    } else if (!strcmp(key, "name") && !strchr(val, '/') &&
               (!val[0] || subs_has_ext(val))) {
        name = val;
    } else {
        err = "request";
    }
    activate_and_reply(fd, name, err);
}

/* Nome de ficheiro seguro: sem pastas nem caracteres de controlo, com
 * extensao de legenda. */
static int upload_name_ok(const char *n) {
    size_t l = strlen(n);
    if (!l || l > 200 || n[0] == '.') return 0;
    for (const char *p = n; *p; p++)
        if ((unsigned char)*p < 0x20 || strchr("/\\:*?\"<>|", *p)) return 0;
    return subs_has_ext(n);
}

/* Legenda enviada pelo browser (pesquisa na Internet ou ficheiro do
 * telemovel): grava em subs_dir e activa-a. Corpo = bytes do ficheiro. */
static void handle_upload(int fd, const char *query, const char *data,
                          size_t len) {
    char name[256] = "", path[SUBLAYER_MAX_PATH + 256];
    if (!strncmp(query, "name=", 5)) url_decode(name, query + 5, sizeof(name));
    if (!data || !len || !upload_name_ok(name)) {
        activate_and_reply(fd, NULL, "request");
        return;
    }
    snprintf(path, sizeof(path), "%s/%s", g_ctx.cfg->subs_dir, name);
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(data, 1, len, f) == len;
    if (f && fclose(f) != 0) ok = 0;
    if (!ok) {
        if (f) remove(path);
        activate_and_reply(fd, NULL, "copy");
        return;
    }
    log_msg("[subs] recebida do browser: %s (%zu bytes)", name, len);
    activate_and_reply(fd, name, NULL);
}

static void handle_log(int fd, const char *log_path) {
    FILE *f = fopen(log_path, "r");
    if (!f) { send_text(fd, 200, "text/plain", "(sem log)\n"); return; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    long start = len > 8192 ? len - 8192 : 0;
    fseek(f, start, SEEK_SET);
    char *buf = malloc(8193);
    size_t n = fread(buf, 1, 8192, f);
    buf[n] = '\0';
    fclose(f);
    send_text(fd, 200, "text/plain", buf);
    free(buf);
}


/* Formulario urlencoded. Aplica logo; grava salvo se vier save=0. */
static void handle_config_post(int fd, char *body) {
    int errors = 0, reload = 0, save = 1, fields = 0, look = 0;
    char last[64] = "";
    char *saveptr = NULL;
    for (char *tok = strtok_r(body, "&", &saveptr); tok;
         tok = strtok_r(NULL, "&", &saveptr)) {
        char *eq = strchr(tok, '=');
        if (!eq) { errors++; continue; }
        *eq = '\0';
        char key[64], val[1024];
        url_decode(key, tok, sizeof(key));
        url_decode(val, eq + 1, sizeof(val));
        if (!strcmp(key, "save")) { save = strcmp(val, "0") != 0; continue; }
        /* A legenda escolhe-se em /api/select; pastas e porta nao mudam
         * pelo browser. */
        if (!strcmp(key, "active_subtitle") || !strcmp(key, "subs_dir") ||
            !strcmp(key, "port") || config_set_field(g_ctx.cfg, key, val) != 0) {
            errors++;
            continue;
        }
        if (!strcmp(key, "fps_src") || !strcmp(key, "fps_film")) reload = 1;
        for (int i = 0; i < PROFILE_FIELDS; i++)
            if (!strcmp(key, profile_keys[i])) look = 1;
        snprintf(last, sizeof(last), "%s", key);
        fields++;
    }
    if (reload) webserver_reload_subs();
    if (save) save_config();
    if (look) remember();
    /* "Guardar" (save!=0) reenvia tudo: nao ha um valor novo a confirmar. */
    /* A cor ve-se na propria legenda: sem confirmacao. */
    if (!save && fields && strcmp(last, "text_color") && field_label(last, 0))
        set_toast(last);
    StrBuf sb = {0};
    sb_printf(&sb, "{\"ok\":1,\"rejected\":%d}", errors);
    sb_send(fd, &sb);
}

/* "Repor": predefinicoes, sem gravar (grava-se no botao Guardar). */
static void handle_reset(int fd) {
    SubConfig d, *c = g_ctx.cfg;
    config_defaults(&d);
    memcpy(d.active_subtitle, c->active_subtitle, sizeof(d.active_subtitle));
    memcpy(d.subs_dir, c->subs_dir, sizeof(d.subs_dir));
    memcpy(d.ui_lang, c->ui_lang, sizeof(d.ui_lang));
    d.port = c->port;
    *c = d;
    webserver_reload_subs();
    remember();
    set_toast("reset");
    handle_config_get(fd);
}

/* ---------- sincronizar com um toque ---------- */

#define SYNC_REACTION_MS 250 /* entre ouvir a fala e tocar */

static void handle_cues(int fd, const char *query) {
    SrtFile *subs = g_ctx.subs;
    long pos = g_ctx.last_sample.ok ? g_ctx.last_sample.position_ms : 0;
    long page = !strncmp(query, "page=", 5) ? strtol(query + 5, NULL, 10) : 0;
    long t = pos + g_ctx.cfg->delay_ms, i = 0, count = (long)subs->count;
    while (i < count && subs->cues[i].end_ms < t) i++;
    if (page > 10000) page = 10000;
    if (page < -10000) page = -10000;
    long from = i - 8 + page * 20;
    if (from > count - 24) from = count - 24;
    if (from < 0) from = 0;
    StrBuf sb = {0};
    sb_put(&sb, "{\"cues\":[");
    for (long k = from; k < count && k < from + 24; k++) {
        sb_printf(&sb, "%s{\"i\":%ld,\"t\":%ld,\"s\":", k > from ? "," : "", k,
                  (long)subs->cues[k].start_ms);
        sb_json(&sb, subs->cues[k].text);
        sb_put(&sb, "}");
    }
    sb_put(&sb, "]}");
    sb_send(fd, &sb);
}

static void handle_sync(int fd, const char *body) {
    char *end = NULL;
    long i = !strncmp(body, "i=", 2) ? strtol(body + 2, &end, 10) : -1;
    const char *err = NULL;
    long delay = 0;
    if (i < 0 || end == body + 2 || (size_t)i >= g_ctx.subs->count) err = "request";
    else if (!g_ctx.last_sample.ok ||
             g_ctx.last_sample.state == PR_STATE_PAUSED) err = "nopos";
    else {
        delay = (long)g_ctx.subs->cues[i].start_ms -
                (g_ctx.last_sample.position_ms - SYNC_REACTION_MS);
        if (delay < -60000 || delay > 60000) err = "range";
    }
    if (!err) {
        g_ctx.cfg->delay_ms = (int)delay;
        save_config();
        remember();
        set_toast("delay_ms");
    }
    StrBuf sb = {0};
    sb_printf(&sb, "{\"ok\":%d,\"error\":\"%s\",\"delay_ms\":%d}", !err,
              err ? err : "", g_ctx.cfg->delay_ms);
    sb_send(fd, &sb);
}

/* ---------- perfis ---------- */

typedef struct { StrBuf sb; int n; } ProfileList;

static void profile_cb(void *ctx, const char *name, char *const *v) {
    ProfileList *p = ctx;
    sb_put(&p->sb, p->n++ ? ",{\"name\":" : "{\"name\":");
    sb_json(&p->sb, name);
    for (int i = 0; i < PROFILE_FIELDS; i++) {
        sb_printf(&p->sb, ",\"%s\":", profile_keys[i]);
        sb_json(&p->sb, v[i]);
    }
    sb_put(&p->sb, "}");
}

static void handle_profiles(int fd) {
    ProfileList p;
    memset(&p, 0, sizeof(p));
    sb_put(&p.sb, "{\"profiles\":[");
    profiles_each(g_ctx.profiles_path, profile_cb, &p);
    sb_put(&p.sb, "]}");
    sb_send(fd, &p.sb);
}

/* Editar (name=...&campo=valor) ou apagar um perfil. */
static void handle_profile(int fd, char *body, int del) {
    char name[256] = "", keys[PROFILE_FIELDS][32], vals[PROFILE_FIELDS][32];
    int n = 0, ok = 0;
    char *saveptr = NULL;
    for (char *tok = strtok_r(body, "&", &saveptr); tok;
         tok = strtok_r(NULL, "&", &saveptr)) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = '\0';
        if (!strcmp(tok, "name")) {
            url_decode(name, eq + 1, sizeof(name));
            continue;
        }
        for (int i = 0; i < PROFILE_FIELDS; i++)
            if (n < PROFILE_FIELDS && !strcmp(tok, profile_keys[i])) {
                snprintf(keys[n], sizeof(keys[n]), "%s", tok);
                url_decode(vals[n++], eq + 1, sizeof(vals[0]));
            }
    }
    SubConfig p = *g_ctx.cfg;
    int active = name[0] && !strcmp(name, g_ctx.cfg->active_subtitle);
    if (name[0] && del) {
        ok = profiles_delete(g_ctx.profiles_path, name) == 0;
    } else if (name[0] && profiles_apply(g_ctx.profiles_path, name, &p)) {
        for (int i = 0; i < n; i++) config_set_field(&p, keys[i], vals[i]);
        ok = profiles_save(g_ctx.profiles_path, name, &p) == 0;
        if (ok && active) {
            int delayed = p.delay_ms != g_ctx.cfg->delay_ms;
            *g_ctx.cfg = p;
            webserver_reload_subs();
            save_config();
            if (delayed) set_toast("delay_ms");
        }
    }
    StrBuf sb = {0};
    sb_printf(&sb, "{\"ok\":%d}", ok);
    sb_send(fd, &sb);
}

/* Atualizar (tag=v0.7c&sha=...). Para o payload enquanto descarrega,
 * por isso nao corre com um video a reproduzir. */
static void handle_update(int fd, char *body) {
    char tag[24] = "", sha[80] = "", dir[SUBLAYER_MAX_PATH], saved[1024] = "";
    char *saveptr = NULL;
    for (char *tok = strtok_r(body, "&", &saveptr); tok;
         tok = strtok_r(NULL, "&", &saveptr)) {
        if (!strncmp(tok, "tag=", 4)) url_decode(tag, tok + 4, sizeof(tag));
        else if (!strncmp(tok, "sha=", 4)) url_decode(sha, tok + 4, sizeof(sha));
    }
    int replaced = 0;
    const char *err;
    if (g_ctx.last_sample.ok && g_ctx.last_sample.state != PR_STATE_PAUSED) {
        err = "playing";
    } else {
        const char *slash = strrchr(g_ctx.config_path, '/');
        snprintf(dir, sizeof(dir), "%.*s",
                 slash ? (int)(slash - g_ctx.config_path + 1) : 0, g_ctx.config_path);
        err = update_install(tag, sha, dir, saved, sizeof(saved), &replaced);
    }
    StrBuf sb = {0};
    sb_printf(&sb, "{\"ok\":%d,\"error\":\"%s\",\"replaced\":%d,\"saved\":", !err,
              err ? err : "", replaced);
    sb_json(&sb, saved);
    sb_put(&sb, "}");
    sb_send(fd, &sb);
}

#define SUBLAYER_MAX_UPLOAD (2 * 1024 * 1024)

static void handle_client(int fd) {
    char req[16384];
    ssize_t n = recv(fd, req, sizeof(req) - 1, 0);
    if (n <= 0) return;
    req[n] = '\0';
    char method[16] = "", path[1024] = "";
    sscanf(req, "%15s %1023s", method, path);

    char *hdr_end = strstr(req, "\r\n\r\n");
    long content_len = 0;
    const char *cl = strstr(req, "Content-Length:");
    if (!cl) cl = strstr(req, "content-length:");
    if (cl) content_len = strtol(cl + 15, NULL, 10);
    char body[4096];
    size_t body_len = 0;

    /* Upload de legenda: corpo grande e binario, tratado a parte. */
    if (hdr_end && !strcmp(method, "POST") &&
        !strncmp(path, "/api/upload?", 12)) {
        char *data = NULL;
        size_t got = 0;
        if (content_len > 0 && content_len <= SUBLAYER_MAX_UPLOAD)
            data = malloc((size_t)content_len);
        if (data) {
            got = (size_t)n - (size_t)(hdr_end + 4 - req);
            if (got > (size_t)content_len) got = (size_t)content_len;
            memcpy(data, hdr_end + 4, got);
            while (got < (size_t)content_len) {
                ssize_t r = recv(fd, data + got, (size_t)content_len - got, 0);
                if (r <= 0) break;
                got += (size_t)r;
            }
        }
        handle_upload(fd, path + 12,
                      got == (size_t)content_len ? data : NULL, got);
        free(data);
        return;
    }
    if (hdr_end && content_len > 0 && content_len < (long)sizeof(body)) {
        size_t have = (size_t)n - (size_t)(hdr_end + 4 - req);
        if (have > (size_t)content_len) have = (size_t)content_len;
        memcpy(body, hdr_end + 4, have);
        body_len = have;
        while (body_len < (size_t)content_len) {
            ssize_t r = recv(fd, body + body_len, (size_t)content_len - body_len, 0);
            if (r <= 0) break;
            body_len += (size_t)r;
        }
    }
    body[body_len] = '\0';

    char query[1024] = "";
    char *qm = strchr(path, '?');
    if (qm) { snprintf(query, sizeof(query), "%s", qm + 1); *qm = '\0'; }

    int get = !strcmp(method, "GET"), post = !strcmp(method, "POST");
    if (get && !strcmp(path, "/"))
        send_response(fd, 200, "text/html; charset=utf-8", web_index_html, web_index_html_len);
    else if (get && !strcmp(path, "/logo.png"))
        send_response(fd, 200, "image/png", web_logo_png, web_logo_png_len);
    else if (get && !strcmp(path, "/api/status")) handle_status(fd);
    else if (get && !strcmp(path, "/api/config")) handle_config_get(fd);
    else if (get && !strcmp(path, "/api/subs")) handle_subs_list(fd);
    else if (get && !strcmp(path, "/api/usb_subs")) handle_usb_subs(fd);
    else if (get && !strcmp(path, "/api/browse")) handle_browse(fd, query);
    else if (post && !strcmp(path, "/api/config")) handle_config_post(fd, body);
    else if (post && !strcmp(path, "/api/select")) handle_select(fd, body);
    else if (post && !strcmp(path, "/api/reset")) handle_reset(fd);
    else if (get && !strcmp(path, "/api/cues")) handle_cues(fd, query);
    else if (post && !strcmp(path, "/api/sync")) handle_sync(fd, body);
    else if (post && !strcmp(path, "/api/update")) handle_update(fd, body);
    else if (get && !strcmp(path, "/api/profiles")) handle_profiles(fd);
    else if (post && !strcmp(path, "/api/profile")) handle_profile(fd, body, 0);
    else if (post && !strcmp(path, "/api/profile_delete")) handle_profile(fd, body, 1);
    else if (get && !strcmp(path, "/log")) {
#ifdef SUBLAYER_PS5
        handle_log(fd, SUBLAYER_PS5_LOG);
#else
        const char *lp = getenv("SUBLAYER_LOG");
        handle_log(fd, lp ? lp : "sublayer.log");
#endif
    } else {
        send_text(fd, 404, "text/plain", "404 - rota desconhecida\n");
    }
}

/* Servidor sem threads: o loop principal chama webserver_poll()
 * a cada volta (10x/segundo). select() com timeout 0: se não houver
 * ligação pendente, devolve logo 0 e o loop segue para a posição e
 * o overlay. Se houver, atende as ligações pendentes (no máximo 8
 * por chamada, para uma rajada não atrasar a legenda) e devolve
 * quantas atendeu. Cada cliente aceite leva um timeout de receção
 * de 2 s: um cliente que ligue e nunca envie não pode encravar o
 * loop principal. */
int webserver_poll(void) {
    if (!g_ctx.running || g_ctx.listen_fd < 0) return -1;
    int handled = 0;
    for (int i = 0; i < 8; i++) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(g_ctx.listen_fd, &rfds);
        struct timeval tv = {0, 0};
        int r = select(g_ctx.listen_fd + 1, &rfds, NULL, NULL, &tv);
        if (r <= 0) break;
        if (!FD_ISSET(g_ctx.listen_fd, &rfds)) break;
        struct sockaddr_in cli;
        socklen_t clen = sizeof(cli);
        int cfd = accept(g_ctx.listen_fd, (struct sockaddr *)&cli, &clen);
        if (cfd < 0) break;
        struct timeval rtv = {0, 300 * 1000};
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
        struct timeval stv = {2, 0};
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));
#ifdef SO_NOSIGPIPE
        int nosig = 1;
        setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#endif
        handle_client(cfd);
        close(cfd);
        handled++;
    }
    return handled;
}

int webserver_start(SubConfig *cfg, SrtFile *subs, const char *config_path) {
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.cfg = cfg;
    g_ctx.subs = subs;
    snprintf(g_ctx.config_path, sizeof(g_ctx.config_path), "%s", config_path);
    g_ctx.last_sample.ok = 0;
    /* profiles.txt na pasta da configuracao */
    const char *slash = strrchr(config_path, '/');
    snprintf(g_ctx.profiles_path, sizeof(g_ctx.profiles_path), "%.*sprofiles.txt",
             slash ? (int)(slash - config_path + 1) : 0, config_path);
    if (cfg->active_subtitle[0])
        profiles_apply(g_ctx.profiles_path, cfg->active_subtitle, cfg);

    /* Instrumentação (27 dez 2026): o log do 2.º teste na consola
     * parou depois de ov_init() e nunca chegou aqui nem ao "[main]
     * pronto" — ou seja, webserver_start() nunca devolveu e nenhum
     * dos registos de falha/sucesso apareceu. Por isso cada passo
     * abaixo regista ANTES e DEPOIS, com o código devolvido: o
     * próximo log da consola diz exatamente onde encrava (ou
     * crasha — um crash dentro de um passo deixa só o "a chamar"). */
    log_msg("[web] a arrancar servidor web na porta %d", cfg->port);

#ifdef SUBLAYER_PS5
    /* SceNet: sem isto, socket() falha na PS5. Se a rede já estiver
     * inicializada neste processo (EBUSY, ver acima), seguir em
     * frente: a rede está pronta na mesma. Qualquer outro erro é
     * fatal e fica registado com o código, para o log dizer porquê. */
    log_msg("[web] sceNetInit() a chamar...");
    int nrc = sceNetInit();
    log_msg("[web] sceNetInit() devolveu 0x%08x", (unsigned int)nrc);
    if (nrc != 0 && nrc != SCE_NET_ERROR_EBUSY) {
        log_msg("[web] sceNetInit falhou (codigo 0x%08x); servidor web nao arrancou",
                (unsigned int)nrc);
        return -1;
    }
    if (nrc == SCE_NET_ERROR_EBUSY)
        log_msg("[web] SceNet ja estava inicializada (EBUSY); a continuar");
    log_msg("[web] sceNetPoolCreate() a chamar...");
    g_net_pool = sceNetPoolCreate("sublayer", 32 * 1024, 0);
    log_msg("[web] sceNetPoolCreate() devolveu %d", g_net_pool);
    if (g_net_pool < 0) {
        log_msg("[web] sceNetPoolCreate falhou (codigo %d); servidor web nao arrancou",
                g_net_pool);
        return -1;
    }
#endif
    log_msg("[web] socket() a chamar...");
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int serr = errno;
    log_msg("[web] socket() devolveu fd %d (errno %d)", fd, serr);
    if (fd < 0) {
        log_msg("[web] socket falhou: %s (errno %d)", strerror(serr), serr);
        return -1;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((unsigned short)cfg->port);
    log_msg("[web] bind() na porta %d a chamar...", cfg->port);
    int brc = bind(fd, (struct sockaddr *)&addr, sizeof(addr));
    serr = errno;
    log_msg("[web] bind() devolveu %d (errno %d)", brc, serr);
    if (brc != 0) {
        log_msg("[web] porta %d ocupada ou indisponivel (%s, errno %d); servidor web nao arrancou",
                cfg->port, strerror(serr), serr);
        close(fd);
        return -1;
    }
    log_msg("[web] listen() a chamar...");
    int lrc = listen(fd, 8);
    serr = errno;
    log_msg("[web] listen() devolveu %d (errno %d)", lrc, serr);
    if (lrc != 0) {
        log_msg("[web] listen falhou na porta %d (%s, errno %d)",
                cfg->port, strerror(serr), serr);
        close(fd);
        return -1;
    }
    g_ctx.listen_fd = fd;
    g_ctx.running = 1;
    /* Sem pthread_create (ver o cabeçalho): o servidor é atendido
     * por webserver_poll() na thread principal. */
    log_msg("[web] servidor a correr em http://0.0.0.0:%d/ (rede local, sem threads)", cfg->port);
    return 0;
}

void webserver_update_status(const PositionSample *sample, const char *line) {
    if (sample) g_ctx.last_sample = *sample;
    snprintf(g_ctx.current_line, sizeof(g_ctx.current_line), "%s",
             line ? line : "");
}

void webserver_stop(void) {
    if (!g_ctx.running) return;
    g_ctx.running = 0;
    close(g_ctx.listen_fd);
    g_ctx.listen_fd = -1;
#ifdef SUBLAYER_PS5
    if (g_net_pool >= 0) {
        sceNetPoolDestroy(g_net_pool);
        g_net_pool = -1;
    }
#endif
}
