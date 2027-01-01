/* GPL-3.0. Ver profiles.h. */
#include "profiles.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const profile_keys[PROFILE_FIELDS] = {
    "delay_ms", "fps_src", "fps_film", "font_size", "font_weight",
    "text_effect", "text_color", "position", "margin_bottom",
    "box_enabled", "box_opacity", "brightness"};

typedef struct { char line[PROFILE_MAX + 1][PROFILE_LINE]; int n; } Store;

static Store *load(const char *path) {
    Store *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    FILE *f = fopen(path, "r");
    if (!f) return s;
    char buf[PROFILE_LINE];
    while (s->n < PROFILE_MAX && fgets(buf, sizeof(buf), f)) {
        buf[strcspn(buf, "\r\n")] = '\0';
        if (strchr(buf, '\t')) snprintf(s->line[s->n++], PROFILE_LINE, "%s", buf);
    }
    fclose(f);
    return s;
}

static int store(const char *path, const Store *s, int first) {
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    int ok = 1;
    for (int i = first; i < s->n; i++)
        if (s->line[i][0] && fprintf(f, "%s\n", s->line[i]) < 0) ok = 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

static int find(const Store *s, const char *name) {
    size_t l = strlen(name);
    for (int i = 0; i < s->n; i++)
        if (!strncmp(s->line[i], name, l) && s->line[i][l] == '\t') return i;
    return -1;
}

/* Parte a linha no sitio; 1 se tem todos os campos. */
static int split(char *line, char **name, char **values) {
    *name = line;
    for (int i = 0; i < PROFILE_FIELDS; i++) {
        char *t = strchr(line, '\t');
        if (!t) return 0;
        *t = '\0';
        line = values[i] = t + 1;
    }
    return 1;
}

int profiles_save(const char *path, const char *name, const SubConfig *c) {
    if (!name[0] || strpbrk(name, "\t\r\n")) return -1;
    Store *s = load(path);
    if (!s) return -1;
    int i = find(s, name);
    if (i >= 0) {
        memmove(s->line[i], s->line[i + 1], (size_t)(s->n - i - 1) * PROFILE_LINE);
        s->n--;
    }
    snprintf(s->line[s->n++], PROFILE_LINE,
             "%s\t%d\t%g\t%g\t%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%d",
             name, c->delay_ms, c->fps_src, c->fps_film, c->font_size,
             c->font_weight, c->text_effect, c->text_color, c->position,
             c->margin_bottom, c->box_enabled, c->box_opacity, c->brightness);
    int rc = store(path, s, s->n > PROFILE_MAX ? s->n - PROFILE_MAX : 0);
    free(s);
    return rc;
}

int profiles_apply(const char *path, const char *name, SubConfig *cfg) {
    Store *s = load(path);
    if (!s) return 0;
    char *n, *v[PROFILE_FIELDS];
    int i = find(s, name), found = 0;
    if (i >= 0 && split(s->line[i], &n, v)) {
        for (int k = 0; k < PROFILE_FIELDS; k++)
            config_set_field(cfg, profile_keys[k], v[k]);
        found = 1;
    }
    free(s);
    return found;
}

int profiles_delete(const char *path, const char *name) {
    Store *s = load(path);
    if (!s) return -1;
    int i = find(s, name), rc = -1;
    if (i >= 0) {
        s->line[i][0] = '\0';
        rc = store(path, s, 0);
    }
    free(s);
    return rc;
}

void profiles_each(const char *path,
                   void (*cb)(void *ctx, const char *name, char *const *values),
                   void *ctx) {
    Store *s = load(path);
    if (!s) return;
    char *n, *v[PROFILE_FIELDS];
    for (int i = s->n - 1; i >= 0; i--) /* o mais recente primeiro */
        if (split(s->line[i], &n, v)) cb(ctx, n, v);
    free(s);
}
