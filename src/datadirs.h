#ifndef SUBLAYER_DATADIRS_H
#define SUBLAYER_DATADIRS_H

/* Pastas de dados do SubLayer — criadas no arranque, antes de ler
 * a config e de arrancar o servidor web.
 *
 * Bug do primeiro teste na consola (27 dez 2026): nenhum código fazia
 * mkdir de /data/SubLayer. Numa consola nova a pasta não existe, por
 * isso o config_save() (fopen "wb") e o log (fopen "a") falhavam em
 * silêncio — não havia pasta, nem config.json, nem sublayer.log.
 * Na PS5 as pastas são /data/SubLayer e /data/SubLayer/subs; no
 * host, são as pastas-pai dos caminhos configurados (config/log) e a
 * pasta de legendas. mkdir com 0777; EEXIST (já existe) não é erro. */

/* Cria uma pasta (0777). Devolve 0 se foi criada ou já existia como
 * pasta; -1 nos outros casos (errno preservado). */
int datadir_ensure(const char *path);

/* Cria a pasta-pai de um caminho de ficheiro, se ele tiver uma.
 * Devolve 0 se não há pasta-pai ou se foi criada/já existia; -1 se
 * a criação falhou. */
int datadir_ensure_parent(const char *path);

/* Cria todas as pastas de dados (PS5: /data/SubLayer e
 * /data/SubLayer/subs; host: pais de config/log + subs_dir).
 * Cada falhanço é registado no log com o caminho e o errno.
 * Devolve 0 se correu tudo bem, -1 se alguma falhou. */
int datadir_ensure_all(const char *config_path, const char *log_path,
                       const char *subs_dir);

#endif /* SUBLAYER_DATADIRS_H */
