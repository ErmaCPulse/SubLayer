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
  repositório foi consultado apenas para leitura.

### 3. ps5-payload-sdk
- Origem: https://github.com/ps5-payload-dev/sdk
- Licença: **GPL-3.0-or-later** (ver o repositório)
- O que foi usado: o SDK oficial (binário) para compilar os payloads
  e as suas primitivas (`kernel_dynlib_*`, `kernel_proc_copyin/out`,
  `kernel_mprotect`, `mdbg_copyout`, `nid_encode`, ptrace).
  Nenhum ficheiro do SDK foi copiado para o projeto.

### 4. QR Code generator library — CÓDIGO INCLUÍDO
- Origem: https://www.nayuki.io/page/qr-code-generator-library
- Licença: **MIT**, Copyright (c) Project Nayuki
- Incluído sem alterações em `third_party/qrcodegen/`; o aviso de
  copyright e a licença estão no cabeçalho dos ficheiros.

### 5. SubDL — serviço externo
- https://subdl.com — usado pela interface do browser para pesquisar e
  descarregar legendas, com a chave de cada utilizador. Sem código incluído.

### 6. Atalho no ecrã inicial — referência
- A técnica usada em `src/home_icon.c` segue a do ps5-payload-dev/websrv e do
  itsPLK/ps5-payload-manager (GPL-3.0). Código reescrito para o SubLayer.

### 7. Projetos de referência (sem código usado)
- OnionHEN (GPL-3.0-or-later) e etaHEN (GPL-3.0-or-later): linhagem
  do AniketosHEN; o mecanismo de injeção tem origem neles.
- PrefBar: overlay de desempenho; usado só como teste na consola
  (não aparece por cima de vídeo — ver ESPECIFICACAO-v1.md).

## Licença do projeto

Por usar mecanismos de projetos GPL-3.0 / GPL-3.0-or-later, o
SubLayer é distribuído sob a **GNU General Public License v3**
(ver `LICENSE`). O código-fonte completo deste projeto está
disponível com o projeto; qualquer redistribuição tem de manter
esta licença, os avisos de copyright e este ficheiro de créditos.

## mbedTLS e lista de autoridades da Mozilla (desde a 0.7d)

- mbedTLS 3.6.8 (https://github.com/Mbed-TLS/mbedtls), Apache-2.0 ou
  GPL-2.0-or-later (`third_party/mbedtls/LICENSE`). Ligado estaticamente;
  o código é descarregado por `tools/build_mbedtls.sh`.
- `third_party/cacert/cacert.pem`, de https://curl.se/ca/cacert.pem (MPL-2.0).
