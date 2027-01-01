#define _POSIX_C_SOURCE 200809L
#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void config_defaults(SubConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->active_subtitle[0] = '\0';
    cfg->delay_ms = 0;
    cfg->fps_src = 0;
    cfg->fps_film = 0;
    cfg->font_size = 48;
    cfg->font_weight = 900;
    cfg->text_effect = 1;     /* contorno */
    snprintf(cfg->ui_lang, sizeof(cfg->ui_lang), "auto");
    snprintf(cfg->position, sizeof(cfg->position), "bottom");
    cfg->margin_bottom = 70;
    snprintf(cfg->text_color, sizeof(cfg->text_color), "#FFFFFF");
    cfg->box_enabled = 0;     /* sem fundo por omissão — só texto */
    cfg->box_opacity = 60;
    cfg->brightness = 100;
    cfg->overlay_enabled = 1;
    cfg->qr_enabled = 1;
    cfg->port = SUBLAYER_DEFAULT_PORT;
    snprintf(cfg->subs_dir, sizeof(cfg->subs_dir), "%s", SUBLAYER_PS5_SUBS_DIR);
}

double config_fps_factor(const SubConfig *cfg) {
    if (!cfg || cfg->fps_src <= 0 || cfg->fps_film <= 0) return 1.0;
    if (cfg->fps_src < 10 || cfg->fps_src > 120) return 1.0;
    if (cfg->fps_film < 10 || cfg->fps_film > 120) return 1.0;
    return cfg->fps_src / cfg->fps_film;
}

/* --- leitura mínima de JSON: procura "chave" e lê o valor a seguir --- */

static const char *find_key(const char *json, const char *key) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p && (isspace((unsigned char)*p) || *p == ':')) p++;
    return p;
}

static int json_get_int(const char *json, const char *key, int *out) {
    const char *p = find_key(json, key);
    if (!p) return -1;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p) return -1;
    *out = (int)v;
    return 0;
}

static int json_get_double(const char *json, const char *key, double *out) {
    const char *p = find_key(json, key);
    if (!p) return -1;
    char *end = NULL;
    double v = strtod(p, &end);
    if (end == p) return -1;
    *out = v;
    return 0;
}

static int json_get_bool(const char *json, const char *key, int *out) {
    const char *p = find_key(json, key);
    if (!p) return -1;
    if (strncmp(p, "true", 4) == 0) { *out = 1; return 0; }
    if (strncmp(p, "false", 5) == 0) { *out = 0; return 0; }
    return json_get_int(json, key, out);
}

static int json_get_string(const char *json, const char *key, char *out, size_t n) {
    const char *p = find_key(json, key);
    if (!p || *p != '"') return -1;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
                case 'n': out[i++] = '\n'; break;
                case 't': out[i++] = '\t'; break;
                case 'r': out[i++] = '\r'; break;
                case '"': out[i++] = '"'; break;
                case '\\': out[i++] = '\\'; break;
                case '/': out[i++] = '/'; break;
                default: out[i++] = *p; break;
            }
            p++;
        } else {
            out[i++] = *p++;
        }
    }
    out[i] = '\0';
    return 0;
}

static void json_escape(FILE *f, const char *s) {
    for (; *s; s++) {
        switch (*s) {
            case '"': fputs("\\\"", f); break;
            case '\\': fputs("\\\\", f); break;
            case '\n': fputs("\\n", f); break;
            case '\r': fputs("\\r", f); break;
            case '\t': fputs("\\t", f); break;
            default:
                if ((unsigned char)*s < 0x20) fprintf(f, "\\u%04x", (unsigned char)*s);
                else fputc(*s, f);
        }
    }
}

int config_load(const char *path, SubConfig *cfg) {
    config_defaults(cfg);
    FILE *f = fopen(path, "rb");
    if (!f) return 1; /* não existe: defaults, não é erro */
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > 65536) { fclose(f); return -1; }
    char *json = malloc((size_t)len + 1);
    if (!json) { fclose(f); return -1; }
    if (fread(json, 1, (size_t)len, f) != (size_t)len) { free(json); fclose(f); return -1; }
    json[len] = '\0';
    fclose(f);

    int iv; double dv; char sv[SUBLAYER_MAX_PATH];
    if (json_get_string(json, "active_subtitle", sv, sizeof(sv)) == 0)
        snprintf(cfg->active_subtitle, sizeof(cfg->active_subtitle), "%s", sv);
    if (json_get_int(json, "delay_ms", &iv) == 0 && iv >= -60000 && iv <= 60000)
        cfg->delay_ms = iv;
    if (json_get_double(json, "fps_src", &dv) == 0 && dv >= 0 && dv <= 120)
        cfg->fps_src = dv;
    if (json_get_double(json, "fps_film", &dv) == 0 && dv >= 0 && dv <= 120)
        cfg->fps_film = dv;
    if (json_get_int(json, "font_size", &iv) == 0 && iv >= 14 && iv <= 96)
        cfg->font_size = iv;
    if (json_get_int(json, "font_weight", &iv) == 0 && (iv == 400 || iv == 900))
        cfg->font_weight = iv;
    /* font_italic: já não existe (removido, nunca teve efeito
     * confirmado). Um config.json antigo com esse campo é apenas
     * ignorado aqui — sem erro. */
    if (json_get_int(json, "text_effect", &iv) == 0 && iv >= 0 && iv <= 3)
        cfg->text_effect = iv;
    if (json_get_string(json, "ui_lang", sv, sizeof(sv)) == 0)
        config_set_field(cfg, "ui_lang", sv);
    if (json_get_string(json, "position", sv, sizeof(sv)) == 0 &&
        (strcmp(sv, "bottom") == 0 || strcmp(sv, "top") == 0))
        snprintf(cfg->position, sizeof(cfg->position), "%s", sv);
    if (json_get_int(json, "margin_bottom", &iv) == 0 && iv >= 0 && iv <= 400)
        cfg->margin_bottom = iv;
    if (json_get_string(json, "text_color", sv, sizeof(sv)) == 0 && sv[0] == '#' && strlen(sv) == 7)
        snprintf(cfg->text_color, sizeof(cfg->text_color), "%s", sv);
    if (json_get_bool(json, "box_enabled", &iv) == 0) cfg->box_enabled = iv ? 1 : 0;
    if (json_get_int(json, "brightness", &iv) == 0 && iv >= 10 && iv <= 100)
        cfg->brightness = iv;
    if (json_get_int(json, "box_opacity", &iv) == 0 && iv >= 0 && iv <= 100)
        cfg->box_opacity = iv;
    if (json_get_bool(json, "qr_enabled", &iv) == 0) cfg->qr_enabled = iv ? 1 : 0;
    if (json_get_bool(json, "overlay_enabled", &iv) == 0) cfg->overlay_enabled = iv ? 1 : 0;
    if (json_get_int(json, "port", &iv) == 0 && iv >= 1 && iv <= 65535)
        cfg->port = iv;
    if (json_get_string(json, "subs_dir", sv, sizeof(sv)) == 0 && sv[0])
        snprintf(cfg->subs_dir, sizeof(cfg->subs_dir), "%s", sv);
    free(json);
    return 0;
}

int config_save(const char *path, const SubConfig *cfg) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        /* Antes, esta falha era silenciosa: sem /data/SubLayer, a
         * config perdia-se e ninguém sabia porquê. */
        fprintf(stderr, "[config] nao consegui guardar %s: %s (errno %d)\n",
                path, strerror(errno), errno);
        return -1;
    }
    fprintf(f, "{\n");
    fprintf(f, "  \"active_subtitle\": \"");
    json_escape(f, cfg->active_subtitle);
    fprintf(f, "\",\n");
    fprintf(f, "  \"delay_ms\": %d,\n", cfg->delay_ms);
    fprintf(f, "  \"fps_src\": %g,\n", cfg->fps_src);
    fprintf(f, "  \"fps_film\": %g,\n", cfg->fps_film);
    fprintf(f, "  \"font_size\": %d,\n", cfg->font_size);
    fprintf(f, "  \"font_weight\": %d,\n", cfg->font_weight);
    fprintf(f, "  \"text_effect\": %d,\n", cfg->text_effect);
    fprintf(f, "  \"ui_lang\": \"%s\",\n", cfg->ui_lang);
    fprintf(f, "  \"position\": \"%s\",\n", cfg->position);
    fprintf(f, "  \"margin_bottom\": %d,\n", cfg->margin_bottom);
    fprintf(f, "  \"text_color\": \"%s\",\n", cfg->text_color);
    fprintf(f, "  \"box_enabled\": %s,\n", cfg->box_enabled ? "true" : "false");
    fprintf(f, "  \"box_opacity\": %d,\n", cfg->box_opacity);
    fprintf(f, "  \"brightness\": %d,\n", cfg->brightness);
    fprintf(f, "  \"overlay_enabled\": %s,\n", cfg->overlay_enabled ? "true" : "false");
    fprintf(f, "  \"qr_enabled\": %s,\n", cfg->qr_enabled ? "true" : "false");
    fprintf(f, "  \"port\": %d,\n", cfg->port);
    fprintf(f, "  \"subs_dir\": \"");
    json_escape(f, cfg->subs_dir);
    fprintf(f, "\"\n}\n");
    if (fclose(f) != 0) {
        fprintf(stderr, "[config] nao consegui fechar %s: %s (errno %d)\n",
                path, strerror(errno), errno);
        return -1;
    }
    return 0;
}

int config_set_field(SubConfig *cfg, const char *key, const char *value) {
    if (!key || !value) return -1;
    long iv; double dv; char *end = NULL;
    if (strcmp(key, "active_subtitle") == 0) {
        snprintf(cfg->active_subtitle, sizeof(cfg->active_subtitle), "%s", value);
        return 0;
    }
    if (strcmp(key, "delay_ms") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < -60000 || iv > 60000) return -1;
        cfg->delay_ms = (int)iv; return 0;
    }
    if (strcmp(key, "fps_src") == 0) {
        dv = strtod(value, &end);
        if (end == value || dv < 0 || dv > 120) return -1;
        cfg->fps_src = dv; return 0;
    }
    if (strcmp(key, "fps_film") == 0) {
        dv = strtod(value, &end);
        if (end == value || dv < 0 || dv > 120) return -1;
        cfg->fps_film = dv; return 0;
    }
    if (strcmp(key, "font_size") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < 14 || iv > 96) return -1;
        cfg->font_size = (int)iv; return 0;
    }
    if (strcmp(key, "font_weight") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || (iv != 400 && iv != 900)) return -1;
        cfg->font_weight = (int)iv; return 0;
    }
    if (strcmp(key, "text_effect") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < 0 || iv > 3) return -1;
        cfg->text_effect = (int)iv; return 0;
    }
    if (strcmp(key, "ui_lang") == 0) {
        static const char *ok[] = {"auto","pt-PT","pt-BR","en","es","fr","de","it"};
        for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
            if (strcmp(value, ok[i]) == 0) {
                snprintf(cfg->ui_lang, sizeof(cfg->ui_lang), "%s", ok[i]); return 0;
            }
        return -1;
    }
    if (strcmp(key, "position") == 0) {
        if (strcmp(value, "bottom") != 0 && strcmp(value, "top") != 0) return -1;
        snprintf(cfg->position, sizeof(cfg->position), "%s", value); return 0;
    }
    if (strcmp(key, "margin_bottom") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < 0 || iv > 400) return -1;
        cfg->margin_bottom = (int)iv; return 0;
    }
    if (strcmp(key, "text_color") == 0) {
        if (value[0] != '#' || strlen(value) != 7) return -1;
        snprintf(cfg->text_color, sizeof(cfg->text_color), "%s", value); return 0;
    }
    if (strcmp(key, "box_enabled") == 0) {
        cfg->box_enabled = (strcmp(value, "1") == 0 || strcmp(value, "true") == 0) ? 1 : 0; return 0;
    }
    if (strcmp(key, "brightness") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < 10 || iv > 100) return -1;
        cfg->brightness = (int)iv; return 0;
    }
    if (strcmp(key, "box_opacity") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < 0 || iv > 100) return -1;
        cfg->box_opacity = (int)iv; return 0;
    }
    if (strcmp(key, "overlay_enabled") == 0) {
        cfg->overlay_enabled = (strcmp(value, "1") == 0 || strcmp(value, "true") == 0) ? 1 : 0; return 0;
    }
    if (strcmp(key, "qr_enabled") == 0) {
        cfg->qr_enabled = (strcmp(value, "1") == 0 || strcmp(value, "true") == 0) ? 1 : 0; return 0;
    }
    if (strcmp(key, "port") == 0) {
        iv = strtol(value, &end, 10);
        if (end == value || iv < 1 || iv > 65535) return -1;
        cfg->port = (int)iv; return 0;
    }
    if (strcmp(key, "subs_dir") == 0) {
        if (!value[0]) return -1;
        snprintf(cfg->subs_dir, sizeof(cfg->subs_dir), "%s", value); return 0;
    }
    return -1;
}
