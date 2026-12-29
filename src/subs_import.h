#ifndef SUBLAYER_SUBS_IMPORT_H
#define SUBLAYER_SUBS_IMPORT_H

/* Importação de legendas da pen / disco externo — genérica, sem
 * filme fixo: qualquer .srt em português, de qualquer filme.
 *
 * Regra do produto (mantida): a app lê as legendas ativas de
 * /data/SubLayer/subs/ e a ativa é escolhida pelo nome exato no
 * menu web :8081. A importação só COPIA ficheiros da pen para essa
 * pasta — não escolhe nenhuma legenda por defeito, não emparelha
 * pelo nome do filme, não apaga nada.
 *
 * Pastas procuradas na pen (por ordem, em cada disco USB):
 *   raiz, Videos/, Subs/, subtitles/
 * Na PS5, os discos são /mnt/usb0 e /mnt/usb1 (constantes em
 * common.h). No host, as raízes vêm das variáveis de ambiente
 * SUBLAYER_USB0 / SUBLAYER_USB1 (usadas pelos testes); se
 * não existirem, não há pen.
 *
 * Cada ficheiro físico encontrado conta por si (sem agrupar por
 * nome): se houver mais do que uma legenda com o mesmo nome em
 * pastas diferentes, o utilizador vê e escolhe cada uma pelo seu
 * caminho completo (ver index.html).
 */

#define SUBS_IMPORT_MAX_FILES 200
#define SUBS_IMPORT_MAX_PATH 512

typedef struct {
    char name[256];     /* nome do ficheiro, ex.: "O Filme (2024).pt.srt" */
    char usb_path[SUBS_IMPORT_MAX_PATH]; /* caminho completo na pen */
    long size;          /* bytes, -1 se desconhecido */
} SubsImportFile;

/* Lista os .srt encontrados nas pens (sem copiar nada).
 * Devolve nº de ficheiros (0..max_out), ou -1 em erro. */
int subs_import_scan(SubsImportFile *out, int max_out,
                     const char *subs_dir);

/* Copia um .srt da pen para subs_dir.
 * Devolve 0 se copiou, 1 se já lá estava igual, -1 em erro. */
int subs_import_copy_file(const char *usb_path, const char *subs_dir);

/* Navegacao manual: subpastas e legendas de uma pasta dentro das raizes.
 * dir "" lista as raizes existentes. Chama cb(nome, caminho, e_pasta). */
int subs_import_browse(const char *dir,
                       void (*cb)(void *ctx, const char *name,
                                  const char *path, int is_dir),
                       void *ctx);
/* 1 se o caminho e uma legenda dentro de uma raiz USB/externa. */
int subs_import_path_allowed(const char *path);

#endif /* SUBLAYER_SUBS_IMPORT_H */
