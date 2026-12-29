#include "firmware.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef SUBLAYER_PS5
#include <ps5/kernel.h>
#endif

int fw_decode_raw(uint32_t raw, char *out, size_t out_len) {
    if (!out || out_len < 5) return -1;
    if (raw == 0) return -1;
    int b3 = (int)((raw >> 24) & 0xFF);
    int b2 = (int)((raw >> 16) & 0xFF);
    /* Cada byte são dois dígitos decimais em BCD: 0x11 = 11, 0x42 = 42.
     * Um nibble > 9 não é um dígito decimal válido. */
    int d3hi = (b3 >> 4) & 0xF, d3lo = b3 & 0xF;
    int d2hi = (b2 >> 4) & 0xF, d2lo = b2 & 0xF;
    if (d3hi > 9 || d3lo > 9 || d2hi > 9 || d2lo > 9) return -1;
    int major = d3hi * 10 + d3lo;
    int minor = d2hi * 10 + d2lo;
    if (major < 1 || major > 99 || minor > 99) return -1;
    snprintf(out, out_len, "%d.%02d", major, minor);
    return 0;
}

const char *fw_detect(void) {
#ifdef SUBLAYER_PS5
    static char buf[16];
    uint32_t raw = kernel_get_fw_version();
    if (fw_decode_raw(raw, buf, sizeof(buf)) != 0) {
        snprintf(buf, sizeof(buf), "unknown");
        return buf;
    }
    return buf;
#else
    return "unknown";
#endif
}

/* Gamas ordenadas. "offsets_known" é 1 SÓ no perfil 11.00, onde o
 * processo (SceMediaCoreServer) e o formato (Double, segundos) foram
 * validados a 27 dez 2026 na consola 11.00 com vídeo MP4. Em todas
 * as outras gamas é 0. O endereço da sessão (0x7EE5F48FC) NÃO está
 * aqui: é ASLR e muda de sessão para sessão — ver position_reader.h.
 * A 14.42, consola-alvo com disco Blu-ray/4K, continua por validar. */
static const FwProfile g_profiles[] = {
    { "1.00-4.51", "UMTX / WebKit / BD-JB", "kstuff-ng",
      0, 0, "", "",
      "Gama mais antiga; jailbreak estável, mas sem perfis SubLayer." },
    { "5.00-5.50", "UMTX2 / BD-JB", "kstuff-ng",
      0, 0, "", "",
      "Sem perfis SubLayer." },
    { "6.00-10.01", "Lapse / Y2JB / WebKit", "kstuff-ng",
      0, 0, "", "",
      "Sem perfis SubLayer." },
    { "10.20-10.99", "Relapse / BD-JB", "kstuff-ng / kstuff-lite",
      0, 0, "", "",
      "Sem perfil SubLayer validado." },
    { "11.00", "Relapse / BD-JB", "kstuff-ng / kstuff-lite",
      0, 1, "SceMediaCoreServer", "sec-double",
      "VALIDADO 27 dez 2026: leitor de media USB, posição Double em "
      "segundos (SceMediaCoreServer). Endereço da sessão 0x7EE5F48FC "
      "(ASLR, não fixo). 14.42 com disco ainda por validar." },
    { "11.01-13.60", "Relapse / BD-JB", "kstuff-ng / kstuff-lite",
      0, 0, "", "",
      "Gama com mais ferramentas testadas (fps-monitor, etc.), mas sem perfil SubLayer." },
    { "14.00-14.42", "ElNino", "Kstuff 1.06",
      0, 0, "", "",
      "Base de desenvolvimento (14.42). Stack novo, experimental; "
      "a posição com disco Blu-ray/4K ainda NÃO foi validada aqui." },
};

int fw_profile_count(void) {
    return (int)(sizeof(g_profiles) / sizeof(g_profiles[0]));
}

const FwProfile *fw_profile_at(int i) {
    if (i < 0 || i >= fw_profile_count()) return NULL;
    return &g_profiles[i];
}

static int parse_version(const char *v, int *major, int *minor) {
    if (!v) return -1;
    int ma = 0, mi = 0;
    if (sscanf(v, "%d.%d", &ma, &mi) != 2) return -1;
    *major = ma;
    *minor = mi;
    return 0;
}

const FwProfile *fw_profile_for(const char *version) {
    int major, minor;
    if (parse_version(version, &major, &minor) != 0) return NULL;
    int v100 = major * 100 + minor; /* 14.42 -> 1442 */
    if (v100 >= 100 && v100 <= 451) return &g_profiles[0];
    if (v100 >= 500 && v100 <= 550) return &g_profiles[1];
    if (v100 >= 600 && v100 <= 1001) return &g_profiles[2];
    if (v100 >= 1020 && v100 <= 1099) return &g_profiles[3];
    if (v100 == 1100) return &g_profiles[4];
    if (v100 >= 1101 && v100 <= 1360) return &g_profiles[5];
    if (v100 >= 1400 && v100 <= 1442) return &g_profiles[6];
    return NULL;
}
