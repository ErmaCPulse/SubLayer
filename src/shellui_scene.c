/* Escolha da cena do SceShellUI (ver shellui_scene.h).
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0. */
#include "shellui_scene.h"

#include <string.h>

static const char *g_names[SHELLUI_SCENE_COUNT] = {
    SHELLUI_SCENE_HOME,
    SHELLUI_SCENE_GAME,
    SHELLUI_SCENE_MEDIA,
};

const char *shellui_scene_names(void) {
    return g_names[0];
}

const char *shellui_scene_name(int idx) {
    if (idx < 0 || idx >= SHELLUI_SCENE_COUNT) return NULL;
    return g_names[idx];
}

ShelluiSceneId shellui_scene_id_for(const char *name) {
    if (!name) return SHELLUI_SCENE_NONE;
    if (strcmp(name, SHELLUI_SCENE_HOME) == 0) return SHELLUI_SCENE_HOME_ID;
    if (strcmp(name, SHELLUI_SCENE_GAME) == 0) return SHELLUI_SCENE_GAME_ID;
    if (strcmp(name, SHELLUI_SCENE_MEDIA) == 0) return SHELLUI_SCENE_MEDIA_ID;
    return SHELLUI_SCENE_NONE;
}

ShelluiSceneId shellui_scene_pick(unsigned int resolved_mask) {
    /* Preferir "Game": é a cena que o AniketosHEN usa e que, comprovado,
     * compõe POR CIMA de jogo, vídeo (incluindo o media player a ler um
     * ficheiro de pen/disco externo) e até do menu principal. Só se "Game"
     * não resolver é que caímos para Home e depois Media. (Antes
     * escolhíamos Home primeiro — ficava por baixo do plano de vídeo.) */
    if (resolved_mask & (1u << 1)) return SHELLUI_SCENE_GAME_ID;
    if (resolved_mask & (1u << 0)) return SHELLUI_SCENE_HOME_ID;
    if (resolved_mask & (1u << 2)) return SHELLUI_SCENE_MEDIA_ID;
    return SHELLUI_SCENE_NONE;
}

int shellui_scene_covers_video(ShelluiSceneId id) {
    return id == SHELLUI_SCENE_HOME_ID || id == SHELLUI_SCENE_MEDIA_ID;
}
