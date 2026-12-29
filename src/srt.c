#define _POSIX_C_SOURCE 200809L
#include "srt.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int srt_parse_timestamp(const char *s, long *out_ms) {
    int h, m, sec, ms;
    char sep = 0;
    if (!s || !out_ms) return -1;
    while (*s == ' ' || *s == '\t') s++;
    if (sscanf(s, "%d:%d:%d%c%d", &h, &m, &sec, &sep, &ms) != 5) return -1;
    if (sep != ',' && sep != '.') return -1;
    if (h < 0 || m < 0 || m > 59 || sec < 0 || sec > 59 || ms < 0 || ms > 999) return -1;
    *out_ms = ((long)h * 3600 + (long)m * 60 + sec) * 1000 + ms;
    return 0;
}

void srt_format_ms(long ms, char *buf, size_t n) {
    if (ms < 0) ms = 0;
    long h = ms / 3600000; ms %= 3600000;
    long m = ms / 60000; ms %= 60000;
    long s = ms / 1000; long r = ms % 1000;
    snprintf(buf, n, "%02ld:%02ld:%02ld,%03ld", h, m, s, r);
}

/* --- Windows-1252 (0x80..0x9F) para Unicode. 0xA0..0xFF = Latin-1. --- */
static const unsigned short cp1252_hi[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
};

static size_t utf8_encode(unsigned int cp, char *out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

/* Verifica se o buffer é UTF-8 válido (sem BOM). */
static int is_valid_utf8(const unsigned char *data, size_t len) {
    size_t i = 0;
    while (i < len) {
        unsigned char c = data[i];
        if (c < 0x80) { i++; continue; }
        int extra;
        unsigned int cp;
        if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; if (cp < 2) return 0; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; if (cp > 4) return 0; }
        else return 0;
        if (i + (size_t)extra >= len) return 0;
        for (int k = 1; k <= extra; k++)
            if ((data[i + (size_t)k] & 0xC0) != 0x80) return 0;
        i += (size_t)extra + 1;
    }
    return 1;
}

/* Converte o buffer para UTF-8 (sem BOM). Devolve string malloc'd ou NULL.
 * Se o buffer já for UTF-8 válido, é copiado tal como está; caso
 * contrário, assume-se Windows-1252 / ISO-8859-1 e converte-se
 * byte a byte (é a heurística normal: um ficheiro .srt ou é UTF-8
 * válido ou é legacy de 1 byte por caráter). */
char *srt_to_utf8(const unsigned char *data, size_t len, size_t *out_len) {
    size_t start = 0;
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) start = 3; /* BOM */
    if (is_valid_utf8(data + start, len - start)) {
        char *out = malloc(len - start + 1);
        if (!out) return NULL;
        memcpy(out, data + start, len - start);
        out[len - start] = '\0';
        if (out_len) *out_len = len - start;
        return out;
    }
    size_t cap = len * 3 + 1, n = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    for (size_t i = start; i < len; i++) {
        unsigned char c = data[i];
        if (c < 0x80) {
            out[n++] = (char)c;
        } else if (c < 0xA0) {
            n += utf8_encode(cp1252_hi[c - 0x80], out + n);
        } else {
            n += utf8_encode(c, out + n); /* Latin-1: U+00A0..U+00FF */
        }
    }
    out[n] = '\0';
    if (out_len) *out_len = n;
    return out;
}

static int push_cue(SrtFile *f, const SrtCue *cue) {
    if (f->count == f->cap) {
        size_t ncap = f->cap ? f->cap * 2 : 64;
        SrtCue *nc = realloc(f->cues, ncap * sizeof(SrtCue));
        if (!nc) return -1;
        f->cues = nc;
        f->cap = ncap;
    }
    f->cues[f->count++] = *cue;
    return 0;
}

/* Lê uma linha (sem \r\n) de *p; avança *p. Devolve 0 se há linha, -1 se fim. */
static int next_line(const char **p, const char *end, char *line, size_t n) {
    if (*p >= end) return -1;
    size_t i = 0;
    while (*p < end && **p != '\n' && i + 1 < n) line[i++] = *(*p)++;
    line[i] = '\0';
    if (*p < end && **p == '\n') (*p)++;
    if (i > 0 && line[i - 1] == '\r') line[--i] = '\0';
    return 0;
}

static int parse_time_range(const char *line, long *start_ms, long *end_ms) {
    const char *arrow = strstr(line, "-->");
    if (!arrow) return -1;
    char left[32], right[32];
    size_t llen = (size_t)(arrow - line);
    if (llen >= sizeof(left)) return -1;
    memcpy(left, line, llen);
    left[llen] = '\0';
    snprintf(right, sizeof(right), "%s", arrow + 3);
    /* cortar espaços no fim de left e no início de right */
    while (llen > 0 && isspace((unsigned char)left[llen - 1])) left[--llen] = '\0';
    const char *r = right;
    while (*r == ' ' || *r == '\t') r++;
    if (srt_parse_timestamp(left, start_ms) != 0) return -1;
    if (srt_parse_timestamp(r, end_ms) != 0) return -1;
    if (*end_ms < *start_ms) return -1;
    return 0;
}

int srt_parse_buffer(const unsigned char *data, size_t len, SrtFile *out) {
    memset(out, 0, sizeof(*out));
    size_t ulen = 0;
    char *text = srt_to_utf8(data, len, &ulen);
    if (!text) return -1;

    const char *p = text, *end = text + ulen;
    char line[2048];
    while (1) {
        /* saltar linhas em branco entre blocos */
        int have = 0;
        while (next_line(&p, end, line, sizeof(line)) == 0) {
            if (line[0] != '\0') { have = 1; break; }
        }
        if (!have) break;

        SrtCue cue;
        memset(&cue, 0, sizeof(cue));
        cue.index = -1;

        /* linha 1: índice (opcional) ou logo o tempo */
        long s_ms = 0, e_ms = 0;
        if (parse_time_range(line, &s_ms, &e_ms) == 0) {
            cue.start_ms = s_ms;
            cue.end_ms = e_ms;
        } else {
            /* deve ser o índice; a próxima linha tem de ser o tempo */
            char *endp = NULL;
            long idx = strtol(line, &endp, 10);
            if (endp == line) {
                /* bloco inválido: consumir até à linha em branco */
                while (next_line(&p, end, line, sizeof(line)) == 0 && line[0] != '\0')
                    ;
                out->skipped_blocks++;
                continue;
            }
            cue.index = (int)idx;
            if (next_line(&p, end, line, sizeof(line)) != 0 ||
                parse_time_range(line, &s_ms, &e_ms) != 0) {
                while (next_line(&p, end, line, sizeof(line)) == 0 && line[0] != '\0')
                    ;
                out->skipped_blocks++;
                continue;
            }
            cue.start_ms = s_ms;
            cue.end_ms = e_ms;
        }

        /* restantes linhas do bloco = texto, até linha em branco ou fim */
        size_t tlen = 0;
        cue.text[0] = '\0';
        while (next_line(&p, end, line, sizeof(line)) == 0 && line[0] != '\0') {
            size_t ll = strlen(line);
            if (tlen > 0 && tlen + 1 < sizeof(cue.text)) cue.text[tlen++] = '\n';
            size_t room = sizeof(cue.text) - tlen - 1;
            size_t cp = ll < room ? ll : room;
            memcpy(cue.text + tlen, line, cp);
            tlen += cp;
            cue.text[tlen] = '\0';
        }
        if (tlen == 0) { out->skipped_blocks++; continue; }
        if (push_cue(out, &cue) != 0) { free(text); return -1; }
    }
    free(text);
    return 0;
}

int srt_parse_file(const char *path, SrtFile *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len > 8 * 1024 * 1024) { fclose(f); return -1; }
    unsigned char *buf = malloc((size_t)len + 1);
    if (!buf) { fclose(f); return -1; }
    if (len > 0 && fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf); fclose(f); return -1;
    }
    fclose(f);
    snprintf(out->source, sizeof(out->source), "%s", path);
    int rc = srt_parse_buffer(buf, (size_t)len, out);
    snprintf(out->source, sizeof(out->source), "%s", path);
    free(buf);
    return rc;
}

void srt_free(SrtFile *f) {
    if (!f) return;
    free(f->cues);
    f->cues = NULL;
    f->count = f->cap = 0;
}
