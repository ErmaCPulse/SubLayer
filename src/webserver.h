#ifndef SUBLAYER_WEBSERVER_H
#define SUBLAYER_WEBSERVER_H

#include "config.h"
#include "position_reader.h"
#include "srt.h"

/* Servidor web de configuração — porta 8081 por defeito.
 * Só rede local, sem palavra-passe na v1 (ver especificação 3.5).
 *
 * Build de host: sockets POSIX. Na PS5, a mesma interface
 * usa SceNet (sceNetInit + sceNetPoolCreate antes do socket());
 * o resto do código de sockets é BSD e é o mesmo. A portabilidade
 * está isolada em webserver.c, atrás de #ifdef SUBLAYER_PS5.
 *
 * SEM THREADS (27 dez 2026): o servidor corre na thread principal.
 * O loop principal chama webserver_poll() a cada volta (10x/segundo);
 * sem ligação pendente, devolve logo 0. Motivo: no 3.º teste na
 * consola o arranque parou em pthread_create() — ver webserver.c.
 *
 * Rotas:
 *   GET  /, /logo.png      pagina (src/web/, embutida por tools/embed.py)
 *   GET  /api/status       estado
 *   GET/POST /api/config   definicoes (POST com save=0 so aplica)
 *   POST /api/reset        predefinicoes, sem gravar
 *   GET  /api/subs         legendas na consola
 *   GET  /api/usb_subs     legendas nas pens/discos
 *   POST /api/select       path=... (pen: copia e ativa) ou name=...
 *   GET  /api/browse       navegacao manual pela pen/disco
 *   GET  /log
 */

int webserver_start(SubConfig *cfg, SrtFile *subs, const char *config_path);
void webserver_stop(void);

/* Atende as ligações HTTP pendentes na thread principal. Devolve o
 * número de pedidos atendidos (0 sem ligação pendente), ou -1 se o
 * servidor não está a correr. Chamado a cada volta do loop
 * principal — sem isto, ninguém responde na porta 8081. */
int webserver_poll(void);

/* Chamado pelo loop principal com a última amostra de posição e a
 * linha de legenda atualmente mostrada (ou "" / NULL). */
void webserver_update_status(const PositionSample *sample, const char *line);

/* (Re)carrega o .srt ativo a partir de cfg->subs_dir. Devolve 0 se
 * carregou, 1 se não há legenda ativa, -1 se o ficheiro falhou. */
int webserver_reload_subs(void);

/* Confirmacao a mostrar no ecra apos uma alteracao no browser: 1 e copia
 * o texto (uma so vez), 0 se nao ha nenhuma. */
int webserver_take_toast(char *out, size_t n);

/* Idioma da consola ("pt-PT", "en", ...), "" se desconhecido. */
void webserver_set_console_lang(const char *lang);

#endif /* SUBLAYER_WEBSERVER_H */
