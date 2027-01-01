/* IPC payload principal <-> módulo SceShellUI (ver shellui_ipc.h).
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0. */
#include "shellui_ipc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ShelluiCue shellui_cue_default(void) {
    ShelluiCue c;
    memset(&c, 0, sizeof(c));
    c.seq = 0;
    c.visible = 0;
    c.font_size = 48;
    c.margin_bottom = 70;
    c.font_weight = 900;
    c.text_effect = 1;
    c.box_opacity = 0;
    c.box_enabled = 0;
    c.position_bottom = 1;
    snprintf(c.text_color, sizeof(c.text_color), "#FFFFFF");
    c.text[0] = '\0';
    return c;
}

/* Escapa texto para JSON: " \ e controlo; \n vira \\n. */
static int json_escape(const char *in, char *out, size_t out_len) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 2 < out_len; i++) {
        unsigned char ch = (unsigned char)in[i];
        if (ch == '"' || ch == '\\') {
            out[o++] = '\\';
            out[o++] = (char)ch;
        } else if (ch == '\n') {
            out[o++] = '\\';
            out[o++] = 'n';
        } else if (ch == '\r') {
            out[o++] = '\\';
            out[o++] = 'r';
        } else if (ch == '\t') {
            out[o++] = '\\';
            out[o++] = 't';
        } else if (ch < 0x20) {
            if (o + 7 >= out_len) return -1;
            o += (size_t)snprintf(out + o, out_len - o, "\\u%04x", ch);
        } else {
            out[o++] = (char)ch;
        }
    }
    out[o] = '\0';
    return (int)o;
}

int shellui_cue_serialize(const ShelluiCue *cue, char *out, size_t out_len) {
    if (!cue || !out || out_len == 0) return -1;
    char esc[SHELLUI_IPC_MAX_TEXT * 2 + 16];
    if (json_escape(cue->text, esc, sizeof(esc)) < 0) return -1;
    char cesc[16];
    if (json_escape(cue->text_color, cesc, sizeof(cesc)) < 0) return -1;
    char tesc[2 * 128 + 16];
    if (json_escape(cue->toast, tesc, sizeof(tesc)) < 0) return -1;
    int n = snprintf(out, out_len,
                     "{\"seq\":%llu,\"visible\":%d,\"font_size\":%d,"
                     "\"margin_bottom\":%d,\"box_opacity\":%d,"
                     "\"box_enabled\":%d,\"position_bottom\":%d,"
                     "\"font_weight\":%d,\"text_effect\":%d,"
                     "\"qr\":%d,\"text_color\":\"%s\",\"toast\":\"%s\",\"text\":\"%s\"}",
                     (unsigned long long)cue->seq,
                     cue->visible ? 1 : 0,
                     cue->font_size, cue->margin_bottom, cue->box_opacity,
                     cue->box_enabled ? 1 : 0, cue->position_bottom ? 1 : 0,
                     cue->font_weight,
                     cue->text_effect, cue->qr ? 1 : 0, cesc, tesc, esc);
    if (n < 0 || (size_t)n >= out_len) return -1;
    return n;
}

/* Procura um campo inteiro "nome":valor no JSON. Devolve 0 se achou. */
static int json_int_field(const char *json, const char *name, long *out) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", name);
    const char *p = strstr(json, pat);
    if (!p) return -1;
    p += strlen(pat);
    while (*p == ' ') p++;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p) return -1;
    *out = v;
    return 0;
}

/* Des-escapa uma string JSON (entre aspas) para out. Devolve 0 se ok. */
static int json_unescape(const char *in, size_t in_len, char *out,
                         size_t out_len) {
    size_t o = 0;
    for (size_t i = 0; i < in_len && o + 1 < out_len; i++) {
        char ch = in[i];
        if (ch == '\\' && i + 1 < in_len) {
            char e = in[++i];
            switch (e) {
            case 'n': out[o++] = '\n'; break;
            case 'r': out[o++] = '\r'; break;
            case 't': out[o++] = '\t'; break;
            case '"': out[o++] = '"'; break;
            case '\\': out[o++] = '\\'; break;
            case '/': out[o++] = '/'; break;
            case 'u': {
                /* \uXXXX: só ASCII é descodificado; o resto vira '?'
                 * (as legendas em português usam UTF-8 direto, não \u). */
                if (i + 4 < in_len) {
                    unsigned v = 0;
                    int ok = 1;
                    for (int k = 1; k <= 4; k++) {
                        char h = in[i + k];
                        v <<= 4;
                        if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
                        else ok = 0;
                    }
                    if (ok && v < 0x80) out[o++] = (char)v;
                    else if (ok) out[o++] = '?';
                    i += 4;
                }
                break;
            }
            default: out[o++] = e; break;
            }
        } else {
            out[o++] = ch;
        }
    }
    out[o] = '\0';
    return 0;
}

int shellui_cue_parse(const char *json, ShelluiCue *out) {
    if (!json || !out) return -1;
    ShelluiCue c = shellui_cue_default();
    long v;
    if (json_int_field(json, "seq", &v) != 0) return -1;
    if (v < 0) return -1;
    c.seq = (uint64_t)v;
    if (json_int_field(json, "visible", &v) == 0) c.visible = v ? 1 : 0;
    if (json_int_field(json, "font_size", &v) == 0) {
        c.font_size = (int)v;
        if (c.font_size < 14) c.font_size = 14;
        if (c.font_size > 96) c.font_size = 96;
    }
    if (json_int_field(json, "margin_bottom", &v) == 0) {
        c.margin_bottom = (int)v;
        if (c.margin_bottom < 0) c.margin_bottom = 0;
        if (c.margin_bottom > 400) c.margin_bottom = 400;
    }
    if (json_int_field(json, "box_opacity", &v) == 0) {
        c.box_opacity = (int)v;
        if (c.box_opacity < 0) c.box_opacity = 0;
        if (c.box_opacity > 100) c.box_opacity = 100;
    }
    if (json_int_field(json, "box_enabled", &v) == 0) c.box_enabled = v ? 1 : 0;
    if (json_int_field(json, "position_bottom", &v) == 0)
        c.position_bottom = v ? 1 : 0;
    if (json_int_field(json, "font_weight", &v) == 0 &&
        (v == 400 || v == 900)) c.font_weight = (int)v;
    if (json_int_field(json, "text_effect", &v) == 0 && v >= 0 && v <= 3)
        c.text_effect = (int)v;
    if (json_int_field(json, "qr", &v) == 0) c.qr = v ? 1 : 0;
    /* Campo "text_color":"#RRGGBB" — hex curto, sem escapes. */
    {
        const char *cp = strstr(json, "\"text_color\":\"");
        if (cp) {
            cp += strlen("\"text_color\":\"");
            char tmp[8]; size_t i = 0;
            while (*cp && *cp != '"' && i < sizeof(tmp) - 1) tmp[i++] = *cp++;
            tmp[i] = '\0';
            if (tmp[0] == '#' && i == 7)
                snprintf(c.text_color, sizeof(c.text_color), "%s", tmp);
        }
    }
    const char *tt = strstr(json, "\"toast\":\"");
    if (tt) {
        tt += strlen("\"toast\":\"");
        size_t n = 0;
        while (tt[n] && tt[n] != '"') n += (tt[n] == '\\' && tt[n + 1]) ? 2 : 1;
        if (tt[n] != '"' ||
            json_unescape(tt, n, c.toast, sizeof(c.toast)) != 0)
            c.toast[0] = '\0';
    }
    /* Campo "text":"..." — extrair entre aspas, com escapes. */
    const char *tp = strstr(json, "\"text\":\"");
    if (tp) {
        tp += strlen("\"text\":\"");
        const char *end = tp;
        size_t raw_len = 0;
        while (*end) {
            if (*end == '\\' && end[1]) { end += 2; raw_len += 2; continue; }
            if (*end == '"') break;
            end++;
            raw_len++;
        }
        if (*end != '"') return -1; /* aspa de fecho em falta */
        if (json_unescape(tp, raw_len, c.text, sizeof(c.text)) != 0)
            return -1;
    }
    *out = c;
    return 0;
}

int shellui_ipc_write(const ShelluiCue *cue) {
    if (!cue) return -1;
    char buf[SHELLUI_IPC_MAX_TEXT * 2 + 256];
    if (shellui_cue_serialize(cue, buf, sizeof(buf)) < 0) return -1;
    FILE *f = fopen(SHELLUI_IPC_TMP_PATH, "w");
    if (!f) return -1;
    size_t n = strlen(buf);
    if (fwrite(buf, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    if (fclose(f) != 0) return -1;
    if (rename(SHELLUI_IPC_TMP_PATH, SHELLUI_IPC_PATH) != 0) return -1;
    return 0;
}

int shellui_ipc_read(ShelluiCue *out) {
    if (!out) return -1;
    FILE *f = fopen(SHELLUI_IPC_PATH, "r");
    if (!f) return -1;
    char buf[SHELLUI_IPC_MAX_TEXT * 2 + 256];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return shellui_cue_parse(buf, out);
}

int shellui_cue_equal(const ShelluiCue *a, const ShelluiCue *b) {
    if (!a || !b) return 0;
    return a->seq == b->seq && strcmp(a->text, b->text) == 0 &&
           a->visible == b->visible;
}
