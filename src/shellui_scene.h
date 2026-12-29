/* SubLayer / SubLayer — escolha da cena do SceShellUI onde a
 * legenda se desenha.
 *
 * CORREÇÃO DE 27 DEZ 2026 (ErmaC): o overlay TEM de aparecer por cima
 * de vídeo. Só o AniketosHEN o conseguiu. O fps-monitor-panel e o
 * PrefBar NÃO aparecem por cima de vídeo — só se ativam com jogos —
 * porque se ligam à cena "Game" (LayerManager.FindContainerSceneByPath
 * ("Game") e Scene.RootWidget dessa cena). Quando corre vídeo, a cena
 * Game não está ativa/escondida e o overlay desaparece.
 *
 * O Shell Menu do AniketosHEN abriu por cima do vídeo MP4 a correr
 * na 11.00 (27 dez 2026, L1+R3). Isso sugere que o vídeo da Media
 * Gallery não é uma "Big App" em primeiro plano no mesmo sentido:
 * corre dentro do SceShellUI / num plano de vídeo separado, com a
 * cena Home por baixo, e os widgets PUI da cena Home compõem-se por
 * cima dele. Por isso a legenda do SubLayer liga-se PRIMEIRO à cena
 * Home, e só depois à Game (para o caso de haver um jogo em primeiro
 * plano). A cena "Media" é apenas uma candidata a sondar — o nome
 * exato do caminho da cena Home ainda NÃO está verificado no código
 * do AniketosHEN; é uma hipótese a confirmar na consola, não um facto.
 *
 * Regra: o módulo sonda as cenas por ordem (Home, Game, Media) e
 * liga-se à primeira que resolve; a cada tick, se a cena ativa mudar,
 * reconstrói os widgets na cena nova. Nunca se assume uma cena sem
 * a resolver primeiro. Se nenhuma resolver, o módulo não desenha e
 * regista o facto — nunca inventa uma cena.
 *
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0.
 */
#ifndef SUBLAYER_SHELLUI_SCENE_H
#define SUBLAYER_SHELLUI_SCENE_H

/* Ordem de preferência das cenas (ver comentário no topo). */
#define SHELLUI_SCENE_HOME "Home"
#define SHELLUI_SCENE_GAME "Game"
#define SHELLUI_SCENE_MEDIA "Media"
#define SHELLUI_SCENE_COUNT 3

typedef enum {
    SHELLUI_SCENE_NONE = 0,
    SHELLUI_SCENE_HOME_ID = 1,
    SHELLUI_SCENE_GAME_ID = 2,
    SHELLUI_SCENE_MEDIA_ID = 3
} ShelluiSceneId;

/* Nomes das cenas, pela ordem de preferência. */
const char *shellui_scene_names(void); /* devolve ponteiro para array */
const char *shellui_scene_name(int idx); /* 0..2, ou NULL */
ShelluiSceneId shellui_scene_id_for(const char *name);

/* Escolhe a cena: resolved_mask tem o bit (1<<idx) a 1 para cada
 * cena que resolveu (idx pela ordem Home, Game, Media).
 * Devolve o id da primeira cena resolvida por ordem de preferência,
 * ou SHELLUI_SCENE_NONE se nenhuma resolveu. */
ShelluiSceneId shellui_scene_pick(unsigned int resolved_mask);

/* 1 se a cena é adequada para vídeo (Home e Media), 0 se é só jogo. */
int shellui_scene_covers_video(ShelluiSceneId id);

#endif /* SUBLAYER_SHELLUI_SCENE_H */
