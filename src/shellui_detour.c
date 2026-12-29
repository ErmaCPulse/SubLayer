/* Detour mínimo x86-64 (ver shellui_detour.h).
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0.
 * Não há descodificador genérico: só prólogos conhecidos, com
 * fronteiras exatas. Qualquer outra coisa é recusada. */
#include "shellui_detour.h"

#include <string.h>

/* Descobre o comprimento de UMA instrução do prólogo, ou 0 se não
 * for uma instrução conhecida. Só as instruções listadas no header. */
static int prologue_insn_len(const unsigned char *b, size_t len) {
    if (len == 0) return 0;
    switch (b[0]) {
    case 0xF3: /* endbr64: F3 0F 1E FA */
        if (len >= 4 && b[1] == 0x0F && b[2] == 0x1E && b[3] == 0xFA)
            return 4;
        return 0;
    case 0x55: /* push rbp */
        return 1;
    case 0x53: /* push rbx */
        return 1;
    case 0x41: /* push r12..r15: 41 54..57 */
        if (len >= 2 && b[1] >= 0x54 && b[1] <= 0x57) return 2;
        return 0;
    case 0x48:
        if (len < 2) return 0;
        if (b[1] == 0x89) {
            /* mov rbp,rsp (48 89 E5, 3) ou mov [rsp+imm8],reg (48 89 5C 24 xx, 5)
             * ou mov [rsp+imm8],rbp (48 89 6C 24 xx, 5) */
            if (len >= 3 && b[2] == 0xE5) return 3;
            if (len >= 5 && (b[2] == 0x5C || b[2] == 0x6C) && b[3] == 0x24)
                return 5;
            return 0;
        }
        if (b[1] == 0x8B) {
            /* mov rbp,rsp codificado como 48 8B EC (mov r64, r/m64) — é o
             * que o JIT do Mono da PS5 emite no prólogo do Update. 3 bytes.
             * Posição-independente, seguro de relocar para o trampolim. */
            if (len >= 3 && b[2] == 0xEC) return 3;
            return 0;
        }
        if (b[1] == 0x83 && len >= 4 && b[2] == 0xEC) return 4; /* sub rsp,imm8 */
        if (b[1] == 0x81 && len >= 7 && b[2] == 0xEC) return 7; /* sub rsp,imm32 */
        return 0;
    case 0x4C: /* REX.WR: mov [rbp+disp8], r8..r15 (4C 89 modrm disp8) */
        /* O JIT do Update guarda r13/r14: 4C 89 6D xx / 4C 89 75 xx.
         * modrm com mod=01 (disp8) e rm=101 (rbp): (modrm & 0xC7)==0x45.
         * Posição-independente, seguro de relocar. 4 bytes. */
        if (len >= 4 && b[1] == 0x89 && (b[2] & 0xC7) == 0x45) return 4;
        return 0;
    default:
        return 0;
    }
}

int shellui_detour_prologue_len(const unsigned char *bytes, size_t len) {
    if (!bytes || len < SHELLUI_DETOUR_JMP_SIZE) return 0;
    int total = 0;
    while (total < SHELLUI_DETOUR_JMP_SIZE) {
        int l = prologue_insn_len(bytes + total, len - (size_t)total);
        if (l <= 0) return 0;
        total += l;
        /* Um prólogo pode ser mais comprido que 5 bytes; aceitamos
         * até 16, para o trampolim não ficar demasiado grande. */
        if (total > 16) return 0;
    }
    if (total < SHELLUI_DETOUR_JMP_SIZE) return 0;
    return total;
}

int shellui_detour_rel32_fits(uint64_t from, uint64_t to) {
    /* O salto é relativo ao fim da instrução de 5 bytes. */
    int64_t rel = (int64_t)to - (int64_t)(from + SHELLUI_DETOUR_JMP_SIZE);
    return rel >= (int64_t)(-2147483647LL - 1) && rel <= 2147483647LL;
}

int shellui_detour_build_jmp(uint64_t target, uint64_t hook,
                             unsigned char out[SHELLUI_DETOUR_JMP_SIZE]) {
    (void)target; /* salto absoluto: não depende da origem */
    if (!out) return -1;
    /* FF 25 00 00 00 00 : jmp qword ptr [rip+0]
     * seguido do endereço absoluto de 8 bytes (lido de rip+0). Não usa
     * nem suja registos — essencial, porque o alvo/trampolim correm com
     * o estado de registos do chamador intacto. */
    out[0] = 0xFF;
    out[1] = 0x25;
    out[2] = 0x00; out[3] = 0x00; out[4] = 0x00; out[5] = 0x00;
    memcpy(out + 6, &hook, 8);
    return 0;
}

int shellui_detour_build_trampoline(uint64_t target, int orig_len,
                                    const unsigned char *orig_bytes,
                                    uint64_t trampoline,
                                    unsigned char *out, size_t out_len) {
    if (!orig_bytes || !out || orig_len < SHELLUI_DETOUR_JMP_SIZE ||
        orig_len > SHELLUI_DETOUR_MAX_TRAMPOLINE - SHELLUI_DETOUR_JMP_SIZE)
        return -1;
    size_t total = (size_t)orig_len + SHELLUI_DETOUR_JMP_SIZE;
    if (out_len < total) return -1;
    memcpy(out, orig_bytes, (size_t)orig_len);
    uint64_t jmp_from = trampoline + (uint64_t)orig_len;
    uint64_t back = target + (uint64_t)orig_len;
    if (shellui_detour_build_jmp(jmp_from, back,
                                 out + orig_len) != 0)
        return -1;
    return (int)total;
}
