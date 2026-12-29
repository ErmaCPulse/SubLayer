# SubLayer / SubOverlay — Licenças de terceiros e créditos

O projeto SubLayer (código SubOverlay) é **GPL-3.0** (ver `LICENSE`,
texto completo da GNU General Public License v3).

## O que foi usado — e como

### 1. AniketosHEN — FONTE PRINCIPAL do mecanismo de overlay
- Origem: https://github.com/earthonion/aniketoshen (fork do OnionHEN,
  com origem no etaHEN)
- Licença: **GPL-3.0-or-later**
- Copyright: AniketosHEN / OnionHEN / etaHEN (ver os avisos de
  copyright nos repositórios de origem)
- O que foi usado: o **mecanismo** de overlay por cima de vídeo —
  injeção no SceShellUI, módulo sempre ativo com widgets Mono/PUI,
  Shell Menu que abre por cima de vídeo a correr (validado na consola
  11.00 a 27 de dezembro de 2026, com L1+R3). A documentação do
  projeto (docs/shell-menu.md, docs/shellui-injection.md) foi lida
  por fetch web.
- O que NÃO foi feito: **nenhum ficheiro do AniketosHEN foi copiado
  para este projeto**. O código do módulo (`src/shellui_module.c`),
  do injetor (`src/shellui_inject.c`) e do detour
  (`src/shellui_detour.c`) foi escrito de raiz, em C, a partir do
  mecanismo descrito, com primitivas do ps5-payload-sdk. Os nomes de
  API usados (Mono, PUI) são identificadores públicos, não código.

### 2. fps-monitor-panel — FONTE SECUNDÁRIA
- Origem: https://github.com/rawalakshay/fps-monitor-panel
- Licença: **GPL-3.0**
- Copyright: rawalakshay (e contribuidores; ver o repositório)
- O que foi usado: o mecanismo de injeção e de desenho no ShellUI
  como referência secundária — ptrace attach, resolução de
  `pthread_create`/`malloc` por NID, carregamento de um segundo ELF
  com stager, widgets Mono/PUI reconciliados a cada tick de
  `Application.Update`, guarda anti-crash (3 falhas seguidas).
- O que NÃO foi feito: **nenhum ficheiro do fps-monitor-panel foi
  copiado, compilado, importado ou movido para este projeto**. O
  repositório foi clonado para
  `third_party/fps-monitor-panel/` apenas para leitura, e o conteúdo
  clonado falhou uma verificação de risco de execução do sistema —
  por isso não foi executado, compilado, importado nem copiado para
  `src/`. O código do SubLayer foi escrito de raiz, a partir da
  leitura em texto do mecanismo. Os nomes de API e de métodos PUI
  usados são identificadores públicos.
- Nota de correção (27 de dezembro de 2026): o modelo do
  fps-monitor **não serve sozinho** para este projeto, porque se liga
  à cena "Game" e só aparece por cima de jogos — não por cima de
  vídeo. A fonte principal passou a ser o AniketosHEN (ver §1), e a
  legenda liga-se primeiro à cena "Home" (ver `src/shellui_scene.c`).

### 3. ps5-payload-sdk
- Origem: https://github.com/ps5-payload-dev/sdk
- Licença: **GPL-3.0-or-later** (ver o repositório)
- O que foi usado: o SDK oficial (binário) para compilar os payloads
  e as suas primitivas (`kernel_dynlib_*`, `kernel_proc_copyin/out`,
  `kernel_mprotect`, `mdbg_copyout`, `nid_encode`, ptrace).
  Nenhum ficheiro do SDK foi copiado para o projeto.

### 4. Projetos de referência (sem código usado)
- OnionHEN (GPL-3.0-or-later) e etaHEN (GPL-3.0-or-later): linhagem
  do AniketosHEN; o mecanismo de injeção tem origem neles.
- PrefBar: overlay de desempenho; usado só como teste na consola
  (não aparece por cima de vídeo — ver ESPECIFICACAO-v1.md).

## O que mudou em relação às fontes

- Só a parte de **injeção + desenho no ShellUI** foi aproveitada
  (como mecanismo). Não há dependência de HEN, nem código de
  FPS/temperaturas, nem código de menus de HEN.
- O módulo desenha **só legendas**: Label + Panel semi-transparente
  em baixo ao centro, só a legenda depois do arranque, sempre ativo
  (não ativado por jogos).
- A cena é **Home primeiro, Game depois** (o fps-monitor usa só
  Game) — é a correção que faz o overlay aparecer por cima de vídeo.
- O detour de `Application.Update` é **mínimo e fail-closed**: só
  prólogos reconhecidos são patchados; qualquer outro prólogo é
  recusado. Não foi copiado nenhum descodificador de instruções.
- A comunicação payload <-> módulo é por **ficheiro JSON**
  (`src/shellui_ipc.c`), não pelo IPC dos projetos de origem.
- Os símbolos externos são resolvidos **por nome** em tempo de
  execução, por firmware (11.00 primeiro; 14.42 depois), sem
  endereços fixos — ver `src/shellui_symbols.c`. Nenhum símbolo
  está validado até ao primeiro teste na consola.

## Licença do projeto

Por usar mecanismos de projetos GPL-3.0 / GPL-3.0-or-later, o
SubLayer é distribuído sob a **GNU General Public License v3**
(ver `LICENSE`). O código-fonte completo deste projeto está
disponível com o projeto; qualquer redistribuição tem de manter
esta licença, os avisos de copyright e este ficheiro de créditos.
