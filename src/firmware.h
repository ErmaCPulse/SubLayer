#ifndef SUBLAYER_FIRMWARE_H
#define SUBLAYER_FIRMWARE_H

#include <stddef.h>
#include <stdint.h>

/* Compatibilidade 1.00–14.42: deteção de firmware e perfis por versão.
 *
 * HONESTIDADE: só o perfil 11.00 tem a posição validada (ver abaixo).
 * Os offsets do SceShellUI continuam a 0 em todos os perfis, e a
 * 14.42 (consola-alvo, com disco) ainda NÃO tem a posição validada.
 *
 * 11.00 — VALIDADO a 27 dez 2026 por ErmaC, na PS5 11.00, com vídeo
 * MP4 (Big Buck Bunny) via PS5Debug Studio:
 *   processo do leitor: SceMediaCoreServer (PID 65 na sessão de teste)
 *   formato da posição: Double (64 bits, little-endian), em segundos
 *   endereço da sessão: 0x7EE5F48FC — É DA SESSÃO (ASLR). NUNCA usar
 *   como endereço fixo: o payload tem de encontrar o valor por
 *   varrimento/assinatura (ver position_reader.h).
 * "offsets_known = 1" no perfil 11.00 significa APENAS isto: processo
 * + formato validados. Não significa endereço fixo conhecido, nem
 * perfil de overlay do SceShellUI conhecido.
 */

typedef struct {
    const char *range;        /* ex.: "14.00-14.42" */
    const char *jailbreak;    /* ex.: "ElNino" */
    const char *kstuff;       /* ex.: "Kstuff 1.06" */
    int shellui_profile;      /* 1 se já existe perfil de overlay conhecido */
    int offsets_known;        /* 1 se processo+formato da posição já foram validados */
    const char *player_process; /* processo do leitor, ou "" se desconhecido */
    const char *position_format; /* ex.: "sec-double", ou "" se desconhecido */
    const char *notes;
} FwProfile;

/* Devolve o perfil da gama que contém a versão "MAJOR.MINOR"
 * (ex.: "14.42", "11.00", "4.51"), ou NULL se desconhecida. */
const FwProfile *fw_profile_for(const char *version);

/* Descudifica o valor bruto de kernel_get_fw_version() do
 * ps5-payload-sdk para "MAJOR.MINOR".
 *
 * Codificação verificada (SDK + ps5debug-NG + ps5-mvfg):
 *   kernel_get_fw_version() devolve um inteiro empacotado em que os
 *   dois bytes altos são os dígitos decimais da versão em BCD:
 *   0x07000000 = 7.00, 0x11000000 = 11.00, 0x11600000 = 11.60,
 *   0x12000043 = 12.00, 0x13600007 = 13.60, 0x14420000 = 14.42.
 *   Os bytes baixos são o build (0x43, 0x07, ...) e ignoram-se.
 *   Ou seja: major = dígitos BCD do byte 3, minor = dígitos BCD
 *   do byte 2. Um raw a 0 significa que o SDK não conseguiu ler a
 *   versão (falha conhecida: libSceLibcInternal sem o handle 0x2).
 * Devolve 0 se descodificou (out = "MAJOR.MINOR"), -1 se inválido. */
int fw_decode_raw(uint32_t raw, char *out, size_t out_len);

/* Na PS5: lê o firmware real com kernel_get_fw_version() e devolve
 * a versão como "MAJOR.MINOR" (buffer estático), ou "unknown" se
 * não for possível ler/descodificar. No host devolve "unknown"
 * (não há kernel da consola). */
const char *fw_detect(void);

/* Número de perfis na tabela (para o servidor web os listar). */
int fw_profile_count(void);
const FwProfile *fw_profile_at(int i);

#endif /* SUBLAYER_FIRMWARE_H */
