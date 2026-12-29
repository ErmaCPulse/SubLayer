#define _POSIX_C_SOURCE 200809L
#include "log.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static char g_log_path[512] = "";
/* A falha ao abrir o ficheiro de log só é reportada uma vez, para não
 * encher o stderr a cada mensagem (o log é escrito muitas vezes). */
static int g_log_open_failed_reported = 0;

void log_init(const char *path) {
    if (path && path[0]) {
        snprintf(g_log_path, sizeof(g_log_path), "%s", path);
    }
}

static void timestamp(char *buf, size_t n) {
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(buf, n, "%Y-%m-%d %H:%M:%S", &tmv);
}

void log_msg(const char *fmt, ...) {
    /* 28 dez 2026: log_msg() e chamado entre quase todas as operacoes
     * do programa. Se a escrita para stderr (ou o fopen do ficheiro
     * de log) falhar — plausivel num payload sem terminal associado —
     * isso definia o errno global como efeito colateral da propria
     * chamada de log, contaminando qualquer leitura de errno feita
     * a seguir pelo chamador. Por isso o errno do chamador e
     * preservado aqui, à entrada e à saida. */
    int saved_errno = errno;
    char ts[32];
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    timestamp(ts, sizeof(ts));
    fprintf(stderr, "[%s] %s\n", ts, msg);
    if (g_log_path[0]) {
        FILE *f = fopen(g_log_path, "a");
        if (f) {
            fprintf(f, "[%s] %s\n", ts, msg);
            fclose(f);
            g_log_open_failed_reported = 0;
        } else if (!g_log_open_failed_reported) {
            /* Antes, esta falha era silenciosa: numa consola nova sem
             * /data/SubLayer, o log perdia-se sem ninguém saber porquê. */
            g_log_open_failed_reported = 1;
            fprintf(stderr,
                    "[log] AVISO: nao consegui abrir %s: %s (errno %d)\n",
                    g_log_path, strerror(errno), errno);
        }
    }
    errno = saved_errno;
}

void log_close(void) {
    g_log_path[0] = '\0';
}
