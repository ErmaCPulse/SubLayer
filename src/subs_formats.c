#define _POSIX_C_SOURCE 200809L
#include "subs_formats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *ext_of(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot ? dot : "";
}

int subs_has_ext(const char *name) {
    const char *e = ext_of(name);
    return !strcasecmp(e, ".srt") || !strcasecmp(e, ".ass") ||
           !strcasecmp(e, ".ssa") || !strcasecmp(e, ".sub");
}

int subs_is_frame_based(const char *name) {
    return !strcasecmp(ext_of(name), ".sub");
}

/* Remove <tags> e {codigos}; \N e \n viram quebra de linha; apara
 * espacos e linhas vazias. Funciona no proprio buffer. */
static void clean_text(char *s) {
    char *r = s, *w = s;
    while (*r) {
        if (*r == '{') {
            char *c = strchr(r, '}');
            if (c) { r = c + 1; continue; }
        }
        if (*r == '<' && (r[1] == '/' || (r[1] >= 'a' && r[1] <= 'z') ||
                          (r[1] >= 'A' && r[1] <= 'Z'))) {
            char *c = strchr(r, '>');
            if (c) { r = c + 1; continue; }
        }
        if (*r == '\\' && (r[1] == 'N' || r[1] == 'n')) { *w++ = '\n'; r += 2; continue; }
        if (*r == '\\' && r[1] == 'h') { *w++ = ' '; r += 2; continue; }
        if (*r == '\r') { r++; continue; }
        *w++ = *r++;
    }
    *w = '\0';
    r = w = s;
    while (*r) {
        while (*r == ' ' || *r == '\t' || *r == '\n') r++;
        if (!*r) break;
        if (w != s) *w++ = '\n';
        while (*r && *r != '\n') *w++ = *r++;
        while (w > s && (w[-1] == ' ' || w[-1] == '\t')) w--;
    }
    *w = '\0';
}

static int push(SrtFile *f, long start, long end, const char *text) {
    SrtCue c;
    memset(&c, 0, sizeof(c));
    c.start_ms = start;
    c.end_ms = end;
    c.index = (int)f->count + 1;
    snprintf(c.text, sizeof(c.text), "%s", text);
    clean_text(c.text);
    if (!c.text[0]) return 0;
    if (f->count == f->cap) {
        size_t nc = f->cap ? f->cap * 2 : 128;
        SrtCue *p = realloc(f->cues, nc * sizeof(SrtCue));
        if (!p) return -1;
        f->cues = p;
        f->cap = nc;
    }
    f->cues[f->count++] = c;
    return 0;
}

static int cmp_cue(const void *a, const void *b) {
    const SrtCue *x = a, *y = b;
    if (x->start_ms != y->start_ms) return x->start_ms < y->start_ms ? -1 : 1;
    return x->index - y->index;
}

/* h:mm:ss.cc */
static int ass_time(const char *s, long *ms) {
    int h, m, sec, cs;
    if (sscanf(s, " %d:%d:%d.%d", &h, &m, &sec, &cs) != 4) return -1;
    *ms = ((long)h * 3600 + m * 60 + sec) * 1000 + cs * 10L;
    return 0;
}

static void parse_ass(char *text, SrtFile *out) {
    int i_start = 1, i_end = 2, i_text = 9, in_events = 0;
    char *save = NULL;
    for (char *l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (l[0] == '[') { in_events = !strncasecmp(l, "[Events]", 8); continue; }
        if (!in_events) continue;
        if (!strncasecmp(l, "Format:", 7)) {
            int i = 0;
            for (char *p = l + 7; p; i++) {
                while (*p == ' ') p++;
                if (!strncasecmp(p, "Start", 5)) i_start = i;
                else if (!strncasecmp(p, "End", 3)) i_end = i;
                else if (!strncasecmp(p, "Text", 4)) i_text = i;
                p = strchr(p, ',');
                if (p) p++;
            }
            continue;
        }
        if (strncasecmp(l, "Dialogue:", 9)) continue;
        char *p = l + 9;
        long s = -1, e = -1;
        for (int i = 0; i < i_text && p; i++) {
            if (i == i_start) ass_time(p, &s);
            if (i == i_end) ass_time(p, &e);
            p = strchr(p, ',');
            if (p) p++;
        }
        /* \p1 = desenho vetorial, nao e texto. */
        if (!p || s < 0 || e < s || strstr(p, "\\p1")) { out->skipped_blocks++; continue; }
        push(out, s, e, p);
    }
}

static void parse_microdvd(char *text, double fps_video, double fps_subs,
                           SrtFile *out) {
    double header = 0, fps = 0;
    char *save = NULL;
    int first = 1;
    for (char *l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        long a = 0, b = 0;
        int used = 0;
        if (sscanf(l, "{%ld}{%ld}%n", &a, &b, &used) != 2 || !used) {
            out->skipped_blocks++;
            continue;
        }
        char *t = l + used;
        if (first) {
            first = 0;
            if (a <= 1 && b <= 1) {
                double v = atof(t);
                if (v >= 10 && v <= 120) { header = v; continue; }
            }
        }
        if (!fps) {
            fps = (fps_video >= 10 && fps_video <= 120) ? fps_video
                : header ? header
                : (fps_subs >= 10 && fps_subs <= 120) ? fps_subs : 23.976;
        }
        for (char *q = t; *q; q++)
            if (*q == '|') *q = '\n';
        if (b < a) b = a;
        push(out, (long)(a * 1000.0 / fps + 0.5), (long)(b * 1000.0 / fps + 0.5), t);
    }
}

int subs_parse_buffer(const char *name, const unsigned char *data, size_t len,
                      double fps_video, double fps_subs, SrtFile *out) {
    memset(out, 0, sizeof(*out));
    const char *e = ext_of(name);
    if (!strcasecmp(e, ".sub") && len >= 4 && !memcmp(data, "\0\0\1\xba", 4))
        return SUBS_ERR_IMAGE;
    if (!strcasecmp(e, ".srt")) {
        if (srt_parse_buffer(data, len, out) != 0) return SUBS_ERR_READ;
        size_t w = 0;
        for (size_t i = 0; i < out->count; i++) {
            clean_text(out->cues[i].text);
            if (out->cues[i].text[0]) out->cues[w++] = out->cues[i];
        }
        out->count = w;
    } else {
        char *text = srt_to_utf8(data, len, NULL);
        if (!text) return SUBS_ERR_READ;
        if (!strcasecmp(e, ".sub")) parse_microdvd(text, fps_video, fps_subs, out);
        else parse_ass(text, out);
        free(text);
    }
    if (out->count > 1) qsort(out->cues, out->count, sizeof(SrtCue), cmp_cue);
    return 0;
}

int subs_parse_file(const char *path, double fps_video, double fps_subs,
                    SrtFile *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) return SUBS_ERR_READ;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len > 8 * 1024 * 1024) { fclose(f); return SUBS_ERR_READ; }
    unsigned char *buf = malloc((size_t)len + 1);
    if (!buf) { fclose(f); return SUBS_ERR_READ; }
    if (len > 0 && fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf); fclose(f); return SUBS_ERR_READ;
    }
    fclose(f);
    int rc = subs_parse_buffer(path, buf, (size_t)len, fps_video, fps_subs, out);
    snprintf(out->source, sizeof(out->source), "%s", path);
    free(buf);
    return rc;
}

/* Comprimento em caracteres (UTF-8). */
static size_t u8len(const char *s, size_t n) {
    size_t c = 0;
    for (size_t i = 0; i < n && s[i]; i++)
        if (((unsigned char)s[i] & 0xC0) != 0x80) c++;
    return c;
}

void subs_fit_two_lines(const char *in, int font_size, char *out, size_t n) {
    if (font_size < 14) font_size = 14;
    /* largura util ~1612 px; largura media de um caracter ~0.55 da letra */
    size_t max = (size_t)(1612.0 / (font_size * 0.55));
    snprintf(out, n, "%s", in);
    char *nl = strchr(out, '\n');
    int lines = nl ? 2 : 1;
    if (nl && strchr(nl + 1, '\n')) lines = 3;
    int too_long = nl
        ? (u8len(out, (size_t)(nl - out)) > max || u8len(nl + 1, strlen(nl + 1)) > max)
        : u8len(out, strlen(out)) > max;
    if (lines <= 2 && !too_long) return;
    for (char *p = out; *p; p++)
        if (*p == '\n') *p = ' ';
    size_t len = strlen(out), mid = len / 2, best = 0;
    for (size_t i = 1; i < len; i++) {
        if (out[i] != ' ') continue;
        size_t d = i > mid ? i - mid : mid - i;
        size_t bd = best > mid ? best - mid : mid - best;
        if (!best || d < bd) best = i;
    }
    if (best) out[best] = '\n';
}
