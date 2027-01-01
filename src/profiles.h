/* GPL-3.0. Perfis por filme: atraso, fps e aspeto guardados por nome de
 * ficheiro de legenda (a app ainda nao conhece o titulo do video).
 * Um perfil por linha: nome TAB valor TAB valor ... */
#ifndef SUBLAYER_PROFILES_H
#define SUBLAYER_PROFILES_H

#include "config.h"

#define PROFILE_FIELDS 12
#define PROFILE_MAX 100
#define PROFILE_LINE 640

extern const char *const profile_keys[PROFILE_FIELDS];

/* Guarda (ou substitui) o perfil de "name"; o mais recente fica no fim
 * e, acima de PROFILE_MAX, sai o mais antigo. 0 se ok. */
int profiles_save(const char *path, const char *name, const SubConfig *cfg);
/* Aplica o perfil a cfg. 1 se existia, 0 se nao. */
int profiles_apply(const char *path, const char *name, SubConfig *cfg);
/* 0 se apagou, -1 se nao existia ou nao conseguiu gravar. */
int profiles_delete(const char *path, const char *name);
/* Chama cb para cada perfil, com os valores pela ordem de profile_keys. */
void profiles_each(const char *path,
                   void (*cb)(void *ctx, const char *name, char *const *values),
                   void *ctx);

#endif
