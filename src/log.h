#ifndef SUBLAYER_LOG_H
#define SUBLAYER_LOG_H

/* Log simples: stderr + ficheiro (append). Sem dependências externas.
 * No host, o ficheiro é "sublayer.log" ou $SUBLAYER_LOG.
 * Na PS5, é /data/SubLayer/sublayer.log. */

void log_init(const char *path);
void log_msg(const char *fmt, ...);
void log_close(void);

#endif /* SUBLAYER_LOG_H */
