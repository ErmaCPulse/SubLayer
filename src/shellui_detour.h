/* SubLayer / SubLayer — detour mínimo x86-64 para o hook do
 * SceShellUI.
 *
 * O módulo injetado precisa de um "tick" na thread de UI do
 * SceShellUI para reconciliar os widgets Mono/PUI em segurança
 * (os objetos Mono não são thread-safe). O tick obtém-se ao
 * intercetar o método Sce.PlayStation.PUI.Application.Update, que o
 * ShellUI chama a cada frame. O mecanismo é o padrão dos projetos
 * de overlay da PS5 (fps-monitor-panel, AniketosHEN/OnionHEN):
 * reescrever os primeiros bytes da função-alvo com um salto relativo
 * de 5 bytes (E9 rel32) para o nosso hook, e um trampolim que executa
 * os bytes originais e salta de volta para alvo+len.
 *
 * ESTA implementação é escrita de raiz para o SubLayer. NÃO é cópia
 * da libonion_detour nem do HDE64: não há um descodificador completo
 * de instruções x86-64 aqui. Em vez disso, o patch SÓ é aplicado se
 * os primeiros bytes da função-alvo corresponderem a um dos prólogos
 * conhecidos e seguros (lista em shellui_detour_prologue_len()), com
 * uma fronteira de instrução exatamente aos 5 bytes ou mais. Em
 * qualquer outro caso, shellui_detour_plan() recusa-se a fazer o
 * patch (fail closed) e o módulo regista o facto sem tocar na função.
 * Isto é deliberado: um patch a meio de uma instrução rebentava o
 * SceShellUI. Recusar é sempre mais seguro do que adivinhar.
 *
 * Prólogos aceites (x86-64, SysV, código do Mono/ShellUI):
 *   F3 0F 1E FA                endbr64 (4) — seguido de 55 (push rbp, 1)
 *   55 48 89 E5                push rbp; mov rbp,rsp (1+3) — seguido de
 *                             48 83 EC xx (sub rsp,imm8, 4) ou
 *                             48 81 EC xx xx xx xx (sub rsp,imm32, 7) ou
 *                             48 89 5C 24 xx (mov [rsp+..],rbx, 5) etc.
 *   48 89 5C 24 xx            mov [rsp+imm8],rbx (5) — sozinho já chega
 *   41 54 / 41 55 / 41 56 / 41 57  push r12..r15 (2) — seguido de 55 48 89 E5
 *   48 83 EC xx                sub rsp,imm8 (4) — seguido de 55 ou 48 89..
 *   48 81 EC xx xx xx xx       sub rsp,imm32 (7)
 *   53                         push rbx (1) — seguido de 55 48 89 E5
 *   55                         push rbp (1) — seguido de 48 89 E5
 *   48 89 E5                   mov rbp,rsp (3) — seguido de 48 83 EC xx
 *
 * O comprimento mínimo do patch é 5 bytes (o jmp rel32). O trampolim
 * é: [bytes originais][jmp rel32 de volta para alvo+len].
 *
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0.
 */
#ifndef SUBLAYER_SHELLUI_DETOUR_H
#define SUBLAYER_SHELLUI_DETOUR_H

#include <stddef.h>
#include <stdint.h>

/* Salto ABSOLUTO de 64 bits: FF 25 00 00 00 00 <endereço:8> = 14 bytes.
 * (jmp qword ptr [rip+0], seguido do endereço). Usa-se absoluto, e não um
 * rel32 de 5 bytes, porque o módulo injetado (onde vive o trampolim e o
 * hook) fica muito longe (>2 GiB) do código JIT do Mono — um rel32 não lá
 * chega (build_trampoline falhava). O FF 25 não suja registos. */
#define SHELLUI_DETOUR_JMP_SIZE 14
#define SHELLUI_DETOUR_MAX_TRAMPOLINE 48

/* Comprimento do prólogo seguro a partir dos primeiros bytes da
 * função-alvo. Devolve o nº de bytes a copiar (>= 5) se o prólogo
 * for reconhecido e tiver uma fronteira de instrução >= 5 bytes,
 * ou 0 se não for reconhecido (recusar o patch). bytes é o buffer
 * com os primeiros bytes da função; len é o nº de bytes disponíveis
 * (tem de ser >= 5). */
int shellui_detour_prologue_len(const unsigned char *bytes, size_t len);

/* Constrói o patch de 5 bytes (E9 rel32) para saltar de target para
 * hook. Devolve 0 se ok, -1 se o salto não couber em rel32
 * (distância fora de ±2 GiB). */
int shellui_detour_build_jmp(uint64_t target, uint64_t hook,
                             unsigned char out[SHELLUI_DETOUR_JMP_SIZE]);

/* Constrói o trampolim: bytes originais + jmp de volta para
 * target+orig_len. trampoline é o endereço onde o trampolim vai
 * viver. Devolve o nº de bytes do trampolim, ou -1 em erro. */
int shellui_detour_build_trampoline(uint64_t target, int orig_len,
                                    const unsigned char *orig_bytes,
                                    uint64_t trampoline,
                                    unsigned char *out, size_t out_len);

/* 1 se a distância entre dois endereços cabe num rel32, 0 se não. */
int shellui_detour_rel32_fits(uint64_t from, uint64_t to);

#endif /* SUBLAYER_SHELLUI_DETOUR_H */
