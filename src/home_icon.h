/* Atalho no ecra inicial da PS5 que abre o menu do SubLayer na propria
 * consola. E uma alternativa ao browser do telemovel/PC, nao o substitui.
 * GPL-3.0. */
#ifndef SUBLAYER_HOME_ICON_H
#define SUBLAYER_HOME_ICON_H

#include <stddef.h>

#define HOME_ICON_TITLE_ID "SBLY00001"

typedef int (*HomeIconRegister)(const char *title_id, const char *app_parent);

enum {
    HOME_ICON_FAILED = -1,   /* erro; volta a tentar no proximo arranque */
    HOME_ICON_INSTALLED = 0,
    HOME_ICON_UNCHANGED = 1, /* ja estava instalado e igual */
    HOME_ICON_SKIPPED = 2    /* uma tentativa anterior nao terminou */
};

int home_icon_param_json(int port, char *out, size_t n);

/* app_parent: "/user/app/" e meta_parent: "/user/appmeta/" na PS5 (as
 * imagens sao tambem copiadas para la; NULL = nao copiar). bg: PNG do
 * fundo (pode ser NULL). state_path: ficheiro que guarda o
 * resultado; "pending" significa que o registo comecou e nao voltou
 * (bloqueio ou crash), e nesse caso nao se repete. */
int home_icon_install(const char *app_parent, const char *meta_parent,
                      const char *state_path, int port,
                      const unsigned char *bg, size_t bg_len,
                      HomeIconRegister reg);

#ifdef SUBLAYER_PS5
void home_icon_install_ps5(int port, const char *menu_url);
#endif

#endif
