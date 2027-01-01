/* Leitor de posição — motor de varrimento por assinatura + descoberta
 * VALIDADA na 11.00 (27 dez 2026) + STUB HONESTO da leitura em
 * produção na 14.42 (TODO_DISCOVERY só para o disco).
 *
 * Implementado e testável no host: formatos de valor, motor de
 * varrimento sobre buffer, validação pausa/retoma/salto, e agora a
 * descodificação validada de Double em segundos (SceMediaCoreServer,
 * 11.00, media USB) com rejeição de denormais e varrimento de
 * descoberta por valor plausível.
 *
 * NÃO implementado (pendente do teste na 14.42 com disco): a
 * validação do processo/formato no leitor de Blu-ray/4K, e a leitura
 * de memória do processo-alvo na PS5. pr_poll() devolve sempre ok=0
 * até lá. Nenhum endereço é inventado: o endereço da sessão de teste
 * (0x7EE5F48FC) é ASLR e NUNCA é usado como endereço fixo.
 */
#include "position_reader.h"

#include "log.h"
#include "ps5_proc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *pr_state_name(PrState s) {
    switch (s) {
        case PR_STATE_PLAYING: return "playing";
        case PR_STATE_PAUSED: return "paused";
        case PR_STATE_STOPPED: return "stopped";
        case PR_STATE_SEEKING: return "seeking";
        default: return "unknown";
    }
}

const char *pr_format_name(PrFormat f) {
    switch (f) {
        case PR_FMT_MS_U32: return "ms-u32";
        case PR_FMT_MS_U64: return "ms-u64";
        case PR_FMT_MS_I64: return "ms-i64";
        case PR_FMT_SEC_FLOAT: return "sec-float";
        case PR_FMT_SEC_DOUBLE: return "sec-double";
        case PR_FMT_90KHZ_U64: return "90khz-u64";
        default: return "unknown";
    }
}

size_t pr_format_size(PrFormat f) {
    switch (f) {
        case PR_FMT_MS_U32: return 4;
        case PR_FMT_SEC_FLOAT: return 4;
        case PR_FMT_MS_U64: return 8;
        case PR_FMT_MS_I64: return 8;
        case PR_FMT_SEC_DOUBLE: return 8;
        case PR_FMT_90KHZ_U64: return 8;
        default: return 0;
    }
}

/* ---------- codificação / descodificação (little-endian) ---------- */

static void put_u32(unsigned char *o, uint32_t v) {
    o[0] = (unsigned char)(v & 0xFF);
    o[1] = (unsigned char)((v >> 8) & 0xFF);
    o[2] = (unsigned char)((v >> 16) & 0xFF);
    o[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void put_u64(unsigned char *o, uint64_t v) {
    for (int i = 0; i < 8; i++) o[i] = (unsigned char)((v >> (8 * i)) & 0xFF);
}

static uint32_t get_u32(const unsigned char *in) {
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

static uint64_t get_u64(const unsigned char *in) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)in[i] << (8 * i);
    return v;
}

int pr_encode_value(PrFormat fmt, long ms, unsigned char *out, size_t out_len) {
    size_t need = pr_format_size(fmt);
    if (!need || !out || out_len < need) return -1;
    if (ms < 0) ms = 0;
    switch (fmt) {
        case PR_FMT_MS_U32:
            put_u32(out, (uint32_t)ms);
            break;
        case PR_FMT_MS_U64:
        case PR_FMT_MS_I64:
            put_u64(out, (uint64_t)ms);
            break;
        case PR_FMT_SEC_FLOAT: {
            float s = (float)ms / 1000.0f;
            uint32_t bits;
            memcpy(&bits, &s, sizeof(bits));
            put_u32(out, bits);
            break;
        }
        case PR_FMT_SEC_DOUBLE: {
            double s = (double)ms / 1000.0;
            uint64_t bits;
            memcpy(&bits, &s, sizeof(bits));
            put_u64(out, bits);
            break;
        }
        case PR_FMT_90KHZ_U64:
            put_u64(out, (uint64_t)ms * 90ULL);
            break;
        default:
            return -1;
    }
    return (int)need;
}

int pr_decode_value(PrFormat fmt, const unsigned char *in, size_t in_len,
                    long *ms_out) {
    size_t need = pr_format_size(fmt);
    if (!need || !in || in_len < need || !ms_out) return -1;
    switch (fmt) {
        case PR_FMT_MS_U32:
            *ms_out = (long)get_u32(in);
            break;
        case PR_FMT_MS_U64:
            *ms_out = (long)get_u64(in);
            break;
        case PR_FMT_MS_I64:
            *ms_out = (long)(int64_t)get_u64(in);
            break;
        case PR_FMT_SEC_FLOAT: {
            uint32_t bits = get_u32(in);
            float s;
            memcpy(&s, &bits, sizeof(s));
            /* Sem isfinite(): o macro do SDK gera ruído de warnings
             * (generic assoc). NaN falha em s==s; valores absurdos
             * (>31 anos) são lixo de memória, não um tempo. */
            if (!(s == s) || s < 0 || s > 1e9f) return -1;
            *ms_out = (long)llround((double)s * 1000.0);
            break;
        }
        case PR_FMT_SEC_DOUBLE: {
            uint64_t bits = get_u64(in);
            double s;
            memcpy(&s, &bits, sizeof(s));
            if (!(s == s) || s < 0 || s > 1e9) return -1;
            *ms_out = (long)llround(s * 1000.0);
            break;
        }
        case PR_FMT_90KHZ_U64:
            *ms_out = (long)(get_u64(in) / 90ULL);
            break;
        default:
            return -1;
    }
    return 0;
}

int pr_value_matches(PrFormat fmt, const unsigned char *in, size_t in_len,
                     long expected_ms, long tolerance_ms) {
    long got = 0;
    if (pr_decode_value(fmt, in, in_len, &got) != 0) return 0;
    long diff = got - expected_ms;
    if (diff < 0) diff = -diff;
    return diff <= tolerance_ms;
}

/* ---------- Double em segundos: descodificação validada ---------- */

int pr_double_seconds_plausible(double s, long duration_ms) {
    uint64_t bits;
    memcpy(&bits, &s, sizeof(bits));
    uint64_t exponent = (bits >> 52) & 0x7FFULL;
    uint64_t mantissa = bits & ((1ULL << 52) - 1);
    /* NaN / infinito: expoente todo a 1. */
    if (exponent == 0x7FFULL) return 0;
    /* Denormal: expoente 0 com mantissa != 0. É o que aparece ao ler
     * a segunda metade u32 de um Double como se fosse um Double
     * sozinha (ex.: 5.34e-315 na 11.00). Um tempo real é 0.0 exato
     * ou >= 1 ms, nunca um denormal. */
    if (exponent == 0 && mantissa != 0) return 0;
    if (!(s == s) || s < 0 || s > 1e9) return 0;
    if (duration_ms > 0 && s * 1000.0 > (double)duration_ms + 2000.0)
        return 0;
    return 1;
}

int pr_decode_double_seconds(const unsigned char *in, size_t in_len,
                             long duration_ms, long *ms_out) {
    if (!in || in_len < 8 || !ms_out) return -1;
    uint64_t bits = get_u64(in);
    double s;
    memcpy(&s, &bits, sizeof(s));
    if (!pr_double_seconds_plausible(s, duration_ms)) return -1;
    *ms_out = (long)llround(s * 1000.0);
    return 0;
}

/* ---------- assinatura (11.00 validada; resto desconhecido) ---------- */

PrSignature pr_signature_unknown(void) {
    PrSignature sig;
    memset(&sig, 0, sizeof(sig));
    sig.format = PR_FMT_UNKNOWN;
    sig.pattern_len = 0;
    sig.discovered = 0;
    snprintf(sig.firmware_range, sizeof(sig.firmware_range), "14.00-14.42");
    snprintf(sig.notes, sizeof(sig.notes),
             "TODO_DISCOVERY: assinatura por descobrir no teste da consola");
    return sig;
}

/* Assinatura validada na 11.00. Descoberta por varrimento de valor
 * (Double em segundos plausível dentro da duração), não por padrão
 * de bytes — por isso pattern_len = 0. O endereço da sessão
 * (0x7EE5F48FC) NÃO faz parte da assinatura: é ASLR. */
PrSignature pr_signature_1100(void) {
    PrSignature sig;
    memset(&sig, 0, sizeof(sig));
    sig.format = PR_FMT_SEC_DOUBLE;
    sig.pattern_len = 0;
    sig.discovered = 1;
    snprintf(sig.firmware_range, sizeof(sig.firmware_range), "11.00");
    snprintf(sig.notes, sizeof(sig.notes),
             "Validado 27 dez 2026: SceMediaCoreServer, Double segundos; "
             "descoberta por varrimento, endereco da sessao 0x7EE5F48FC (ASLR)");
    return sig;
}

/* ---------- motor de varrimento ---------- */

int pr_scan_buffer(const unsigned char *buf, size_t len, uint64_t base_addr,
                   PrFormat fmt, long target_ms, long tolerance_ms,
                   PrCandidate *out, int max_out) {
    size_t need = pr_format_size(fmt);
    if (!buf || !need || !out || max_out <= 0) return -1;
    if (len < need) return 0;
    int found = 0;
    /* Varrer byte a byte: o valor pode estar em qualquer alinhamento. */
    for (size_t off = 0; off + need <= len; off++) {
        if (!pr_value_matches(fmt, buf + off, need, target_ms, tolerance_ms))
            continue;
        if (found >= max_out) break;
        PrCandidate *c = &out[found];
        memset(c, 0, sizeof(*c));
        c->address = base_addr + off;
        c->format = fmt;
        pr_decode_value(fmt, buf + off, need, &c->value_t1_ms);
        c->value_t2_ms = -1;
        c->passes_pause = 0;
        c->passes_seek = 0;
        c->confidence = 10; /* só por existir no primeiro tempo */
        found++;
    }
    return found;
}

int pr_scan_filter(const unsigned char *buf, size_t len, uint64_t base_addr,
                   PrCandidate *cands, int n_cands, long target2_ms,
                   long tolerance_ms) {
    if (!buf || !cands || n_cands <= 0) return -1;
    int kept = 0;
    for (int i = 0; i < n_cands; i++) {
        PrCandidate *c = &cands[i];
        size_t need = pr_format_size(c->format);
        if (!need) continue;
        uint64_t off = c->address - base_addr;
        if (off + need > len) continue; /* endereço fora deste buffer */
        long got = 0;
        if (pr_decode_value(c->format, buf + off, need, &got) != 0) continue;
        long diff = got - target2_ms;
        if (diff < 0) diff = -diff;
        if (diff > tolerance_ms) continue;
        c->value_t2_ms = got;
        c->confidence = 40; /* sobreviveu a dois tempos conhecidos */
        cands[kept++] = *c;
    }
    return kept;
}

/* Varrimento de descoberta validado (27 dez 2026): procura Doubles
 * em segundos plausíveis dentro da duração do vídeo. Não procura um
 * valor-alvo: é o equivalente ao "Unknown initial value" do
 * PS5Debug Studio que encontrou os 2 resultados na 11.00. */
int pr_scan_double_seconds(const unsigned char *buf, size_t len,
                           uint64_t base_addr, long duration_ms,
                           PrCandidate *out, int max_out) {
    if (!buf || !out || max_out <= 0) return -1;
    if (len < 8) return 0;
    int found = 0;
    for (size_t off = 0; off + 8 <= len; off++) {
        long ms = 0;
        if (pr_decode_double_seconds(buf + off, 8, duration_ms, &ms) != 0)
            continue;
        if (found >= max_out) break;
        PrCandidate *c = &out[found];
        memset(c, 0, sizeof(*c));
        c->address = base_addr + off;
        c->format = PR_FMT_SEC_DOUBLE;
        c->value_t1_ms = ms;
        c->value_t2_ms = -1;
        c->passes_pause = 0;
        c->passes_seek = 0;
        c->confidence = 10;
        found++;
    }
    return found;
}

/* Varrimento diferencial, passo 1: Doubles em segundos dentro de
 * [min_ms, max_ms], a passo de 4 bytes. Devolve o TOTAL encontrado
 * (pode exceder max_out); guarda no máximo max_out. */
int pr_scan_double_seconds_min(const unsigned char *buf, size_t len,
                               uint64_t base_addr, long min_ms, long max_ms,
                               PrCandidate *out, int max_out) {
    if (!buf || !out || max_out <= 0) return -1;
    if (len < 8) return 0;
    if (min_ms < 0) min_ms = 0;
    if (max_ms < min_ms) return 0;
    int found = 0;
    int stored = 0;
    for (size_t off = 0; off + 8 <= len; off += 4) {
        long ms = 0;
        if (pr_decode_double_seconds(buf + off, 8, max_ms, &ms) != 0)
            continue;
        if (ms < min_ms) continue;
        found++;
        if (stored >= max_out) continue;
        PrCandidate *c = &out[stored];
        memset(c, 0, sizeof(*c));
        c->address = base_addr + off;
        c->format = PR_FMT_SEC_DOUBLE;
        c->value_t1_ms = ms;
        c->value_t2_ms = -1;
        c->passes_pause = 0;
        c->passes_seek = 0;
        c->confidence = 10;
        stored++;
    }
    return found;
}

/* 1 se v2 - v1 subiu pelo menos 40% de dt_ms. Sem teto superior:
 * o t1 foi lido durante o passo 1 (na consola, ~12 s para 46 MB),
 * por isso o intervalo real t1->t2 é muito maior que dt_ms; o
 * ritmo exato valida-se no passo 4, amostra a amostra. */
int pr_rise_ok(long v1_ms, long v2_ms, long dt_ms) {
    if (dt_ms <= 0) return 0;
    long rise = v2_ms - v1_ms;
    /* Matemática inteira: 40% = dt*4/10. */
    return rise >= dt_ms * 4 / 10;
}

/* ---------- validação pausa / retoma / salto ---------- */

int pr_validate_progress(long prev_ms, long cur_ms, long dt_ms, int paused,
                         long tolerance_ms) {
    long delta = cur_ms - prev_ms;
    if (paused) {
        /* Parado: o valor não pode mexer mais do que a tolerância. */
        long d = delta < 0 ? -delta : delta;
        return d <= tolerance_ms;
    }
    /* A reproduzir: tem de avançar aproximadamente dt_ms.
     * Aceita-se 50%..200% de dt_ms para tolerar jitter de leitura
     * (a leitura não é feita exatamente dt_ms depois). */
    if (delta < 0) return 0;
    return delta >= dt_ms / 2 && delta <= dt_ms * 2;
}

int pr_validate_seek(long prev_ms, long cur_ms, long jump_min_ms) {
    long delta = cur_ms - prev_ms;
    if (delta < 0) delta = -delta;
    return delta >= jump_min_ms;
}

int pr_discovery_check(const long *ms, const int *paused, int n,
                       long tolerance_ms, long jump_min_ms) {
    if (!ms || !paused || n < 2) return 0;
    int saw_playing_increase = 0;
    for (int i = 0; i < n; i++) {
        if (ms[i] < 0) return 0;
    }
    for (int i = 1; i < n; i++) {
        long delta = ms[i] - ms[i - 1];
        long adelta = delta < 0 ? -delta : delta;
        int is_seek = jump_min_ms > 0 && adelta >= jump_min_ms;
        if (paused[i] && paused[i - 1]) {
            /* Em pausa o valor fica parado, exceto um salto de seek. */
            if (!is_seek && adelta > tolerance_ms) return 0;
        } else if (!paused[i] && !paused[i - 1]) {
            /* A reproduzir o valor nunca pode andar para trás. */
            if (delta < 0) return 0;
            if (delta > tolerance_ms) saw_playing_increase = 1;
        }
        /* Transições pausa->andar e andar->pausa: o valor pode ter
         * avançado entre as duas leituras; não se rejeita aqui. */
    }
    if (!saw_playing_increase) return 0;
    if (jump_min_ms > 0) {
        int saw_seek = 0;
        for (int i = 1; i < n; i++) {
            long delta = ms[i] - ms[i - 1];
            long adelta = delta < 0 ? -delta : delta;
            if (adelta >= jump_min_ms) saw_seek = 1;
        }
        if (!saw_seek) return 0;
    }
    return 1;
}

int pr_candidate_progress_ok(const long *vals, int n, long dt_ms,
                             long tolerance_ms) {
    if (!vals || n < 3 || dt_ms <= 0) return 0;
    int good = 0, total = 0;
    for (int i = 1; i < n; i++) {
        long delta = vals[i] - vals[i - 1];
        if (delta < -tolerance_ms) return 0; /* andar para trás: não é posição */
        /* Um salto grande no meio (seek) não é progresso contínuo:
         * durante a validação o vídeo anda normalmente, por isso um
         * incremento muito acima de dt_ms invalida o candidato. */
        if (delta > dt_ms * 2 + tolerance_ms) return 0;
        total++;
        if (delta >= dt_ms / 2 && delta <= dt_ms * 2) good++;
    }
    if (total == 0) return 0;
    /* Pelo menos 70% dos incrementos ao ritmo do vídeo, e um aumento
     * total de pelo menos dt_ms (senão é um valor estático). */
    return good * 10 >= total * 7 && (vals[n - 1] - vals[0]) >= dt_ms;
}

/* ---------- deteção do processo do leitor ---------- */

PrPlayerInfo pr_player_unknown(void) {
    PrPlayerInfo info;
    memset(&info, 0, sizeof(info));
    info.found = 0;
    info.pid = -1;
    return info;
}

/* 1 se "firmware" tem o formato "MM.mm" (ex.: "14.42", "7.61"), 0 se
 * não for uma string de versão reconhecível (vazia, lixo, etc.). Só
 * serve para recusar algo que nem sequer parece um firmware — nunca
 * para decidir SE se tenta o processo: ver pr_player_process_for(). */
static int pr_fw_looks_like_version(const char *firmware) {
    int major = 0, minor = 0;
    return sscanf(firmware, "%d.%d", &major, &minor) == 2;
}

const char *pr_player_process_for(const char *firmware) {
    if (!firmware) return NULL;
    /* 29 dez 2026: deixou de haver uma lista de gamas de firmware
     * aceites. SceMediaCoreServer é o serviço de media partilhado do
     * sistema (ver position_reader.h) — não é algo que um jailbreak
     * ou firmware concreto ativa ou renomeia, por isso não há razão
     * para limitar a tentativa a 11.00 ou a uma gama escolhida a
     * dedo: tenta-se em QUALQUER firmware com jailbreak (qualquer
     * versão cujo formato seja reconhecível). Só a 11.00 está
     * VALIDADA na consola; em todas as outras isto é melhor esforço,
     * não validado — pr_find_player() regista um aviso sempre que
     * usa este caminho, para nunca passar por confirmado o que ainda
     * não foi testado. Isto cobre automaticamente qualquer firmware
     * com jailbreak futuro, sem precisar de uma lista mantida à mão. */
    if (!pr_fw_looks_like_version(firmware)) return NULL; /* não inventar um nome */
    return PR_PLAYER_PROCESS_1100;
}

/* ---------- leitura em produção (PS5) ---------- */

/* Limite de sanidade para uma posição: 24 h. Sem a duração do filme
 * (um filme genérico qualquer), não se pode usar a duração do Big
 * Buck Bunny como teto; 24 h é o teto para qualquer vídeo. */
#define PR_MAX_POSITION_MS 86400000L
/* Amostras de validação (20 x 100 ms = 2 s de vídeo a andar). */
#define PR_VALIDATE_SAMPLES 20
#define PR_MAX_CANDIDATES 256
#define PR_SCAN_MAX_BYTES (256L * 1024L * 1024L)
/* Descoberta diferencial (27 dez 2026, após o log do 4.º teste):
 * o passo 1 só guarda Doubles >= 1 s (o piso corta ~98% do lixo
 * aleatório) e o passo 2 só fica com os que sobem ao ritmo do
 * vídeo. Sem isto, o filtro "plausível" aceita ~25% do lixo e os
 * primeiros 64 candidatos enchiam-se no primeiro mapa. */
#define PR_DISCOVER_MIN_MS 1000L
/* Candidatos do passo 1 (endereço + valor do primeiro tempo):
 * 65536 chegam para ~65 MB de memória legível+escritível a ~0,1%
 * de densidade; o log avisa se o total encontrado passar o teto. */
#define PR_SCAN_MAX_CANDS 65536
/* Um bloco inteiro de 64 KB cabe (um Double por 8 bytes): com 256
 * havia candidatos perdidos em blocos densos (log da 0.6c). */
#define PR_SCAN_CHUNK_CANDS (PR_SCAN_CHUNK_BYTES / 8)
/* Orçamento por poll do passo 1: 1 MB — o varrimento espalha-se
 * pelos polls para o servidor web (8081) continuar a responder. */
#define PR_SCAN_BUDGET_BYTES (1024L * 1024L)
#define PR_SCAN_CHUNK_BYTES (64 * 1024)
/* Espera entre o passo 1 e o passo 2: 20 polls x 100 ms = ~2 s. */
#define PR_WAIT_POLLS 20
#define PR_RISE_DT_MS 2000L
/* Candidatos filtrados por poll no passo 2. */
#define PR_FILTER_SLICE 8192

static char g_fw[16] = "";
static int g_player_pid = -1;
static uint64_t g_locked_addr = 0;
static long g_last_ms = -1;
/* Quantos polls seguidos a posição ficou PARADA (não avança). Serve para
 * esconder a legenda quando o leitor deixa de reproduzir (saiu para o
 * menu, ou parou): a memória do clock pode continuar legível com o último
 * valor CONGELADO, pelo que "ok" não basta — exige-se que esteja a avançar.
 * A 10 polls/seg, PR_STALL_LIMIT=15 ≈ 1,5 s parado antes de esconder. */
#define PR_STALL_LIMIT 15
static int g_stall_polls = 0;
static unsigned g_lock_count = 0;

unsigned pr_lock_count(void) { return g_lock_count; }
/* Descoberta diferencial: 0 = à procura do leitor, 1 = passo 1
 * (varrer mapas), 2 = espera ~2 s, 3 = passo 2 (filtrar por
 * subida), 4 = validar sobreviventes em 20 amostras. */
static int g_discovery_step = 0;
static PrCandidate g_cands[PR_MAX_CANDIDATES];
static int g_n_cands = 0;
static long g_cand_vals[PR_MAX_CANDIDATES][PR_VALIDATE_SAMPLES];
static int g_n_samples = 0;
/* Passo 1: endereços e valores do primeiro tempo, por mapa. */
static uint64_t g_scan_addrs[PR_SCAN_MAX_CANDS];
static long g_scan_vals[PR_SCAN_MAX_CANDS];
static int g_scan_stored = 0;
static long g_scan_found_total = 0;
static long g_scan_lost = 0;
static Ps5VmEntry g_scan_maps[256];
static int g_scan_nmaps = 0;
static int g_scan_rw_maps = 0;
static int g_scan_map = 0;
static uint64_t g_scan_off = 0;
static long g_scan_bytes = 0;
static int g_wait_polls = 0;
static int g_filter_idx = 0;
static int g_filter_risen = 0;
static int g_filter_truncated = 0;
/* Diagnóstico do passo 2 (log de 27 dez 2026): quantos candidatos
 * mudaram de todo, quantos subiram pouco, quantos caíram e quantos
 * nem se leram — distingue vídeo parado, leituras desatualizadas
 * e critério apertado. */
static int g_filter_changed = 0;
static int g_filter_small = 0;
static int g_filter_fell = 0;
static int g_filter_unreadable = 0;
/* Passo 1: mapas só-de-leitura (não executáveis) e mapas de código
 * saltados — a posição pode viver num mapa legível mas não
 * escritível (memória partilhada escrita por outro processo). */
static int g_scan_ro_maps = 0;
static int g_scan_exec_maps = 0;
static PrCandidate g_chunk_cands[PR_SCAN_CHUNK_CANDS];

/* Repõe toda a descoberta no passo 0 (sem tocar no firmware, no
 * PID nem no endereço fixo, que o chamador gere à parte). */
static void pr_reset_discovery(void) {
    g_discovery_step = 0;
    g_n_cands = 0;
    g_n_samples = 0;
    g_scan_stored = 0;
    g_scan_found_total = 0;
    g_scan_lost = 0;
    g_scan_nmaps = 0;
    g_scan_rw_maps = 0;
    g_scan_ro_maps = 0;
    g_scan_exec_maps = 0;
    g_scan_map = 0;
    g_scan_off = 0;
    g_scan_bytes = 0;
    g_wait_polls = 0;
    g_filter_idx = 0;
    g_filter_risen = 0;
    g_filter_truncated = 0;
    g_filter_changed = 0;
    g_filter_small = 0;
    g_filter_fell = 0;
    g_filter_unreadable = 0;
}

void pr_set_firmware(const char *firmware) {
    if (firmware) snprintf(g_fw, sizeof(g_fw), "%s", firmware);
    else g_fw[0] = '\0';
    g_player_pid = -1;
    g_locked_addr = 0;
    g_last_ms = -1;
    g_stall_polls = 0;
    pr_reset_discovery();
}

int pr_find_player(PrPlayerInfo *out) {
    if (!out) return -1;
    *out = pr_player_unknown();
    const char *name = pr_player_process_for(g_fw[0] ? g_fw : NULL);
    if (!name) return -1; /* firmware sem processo validado: não inventar */
#ifdef SUBLAYER_PS5
    int pid = ps5_find_pid(name);
    if (pid < 0) return -1;
    /* Avisar (uma vez por firmware carregado, não a cada deteção — o
     * leitor é encontrado de novo sempre que o varrimento reinicia)
     * quando este é o caminho de MELHOR ESFORÇO (14.00-14.42), para
     * nunca deixar passar por confirmado o que so foi validado na
     * 11.00 com ficheiro de pen/disco externo. */
    static char g_warned_fw[16] = "";
    if (strcmp(g_fw, "11.00") != 0 && strcmp(g_warned_fw, g_fw) != 0) {
        snprintf(g_warned_fw, sizeof(g_warned_fw), "%s", g_fw);
        log_msg("[position] AVISO: processo do leitor \"%s\" usado por "
                "melhor esforco no firmware %s (so a 11.00 esta "
                "validado); a sincronizacao da legenda pode nao "
                "funcionar aqui ate ser confirmada na consola", name, g_fw);
    }
    out->found = 1;
    out->pid = pid;
    snprintf(out->process_name, sizeof(out->process_name), "%s", name);
    return 0;
#else
    (void)name;
    return -1; /* host: não há consola, não há leitor */
#endif
}

#ifdef SUBLAYER_PS5
/* Lê um Double em segundos num endereço do processo do leitor.
 * Devolve 0 se leu um valor plausível, -1 se não. */
static int pr_read_double_at(int pid, uint64_t addr, long *ms_out) {
    unsigned char buf[8];
    if (ps5_read_mem(pid, addr, buf, sizeof(buf)) != 0) return -1;
    return pr_decode_double_seconds(buf, sizeof(buf), PR_MAX_POSITION_MS,
                                    ms_out);
}

/* Diagnostico para uma versao futura: procura, uma vez por fixacao e
 * aos poucos (256 KB por volta), nomes de ficheiros de video na memoria
 * do leitor, para saber se da para obter o titulo. So leitura; nada no
 * resto da app depende disto. */
#define PR_HUNT_STEP (256 * 1024)
#define PR_HUNT_MAX (48L * 1024L * 1024L)
#define PR_HUNT_NAMES 12
static Ps5VmEntry g_hunt_maps[256];
static int g_hunt_n = 0, g_hunt_map = 0, g_hunt_found = 0;
static uint64_t g_hunt_off = 0;
static long g_hunt_bytes = -1; /* -1 = parado */
static char g_hunt_seen[PR_HUNT_NAMES][200];

static void pr_hunt_start(int pid) {
    g_hunt_n = ps5_vmmap(pid, g_hunt_maps, 256);
    g_hunt_map = g_hunt_found = 0;
    g_hunt_off = 0;
    g_hunt_bytes = g_hunt_n > 0 ? 0 : -1;
}

static void pr_hunt_string(const char *s, size_t len) {
    static const char *ext[] = {".mkv", ".mp4", ".m2ts", ".m4v", ".mpls", ".webm"};
    if (len < 8 || len >= sizeof(g_hunt_seen[0]) || g_hunt_found >= PR_HUNT_NAMES) return;
    char t[200];
    memcpy(t, s, len);
    t[len] = '\0';
    int video = 0;
    for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
        size_t e = strlen(ext[i]);
        if (len > e && !strcasecmp(t + len - e, ext[i])) video = 1;
    }
    if (!video) return;
    for (int i = 0; i < g_hunt_found; i++)
        if (!strcmp(g_hunt_seen[i], t)) return;
    snprintf(g_hunt_seen[g_hunt_found++], sizeof(g_hunt_seen[0]), "%s", t);
    log_msg("[titulo] candidato: %s", t);
}

static void pr_hunt_step(int pid) {
    if (g_hunt_bytes < 0) return;
    static unsigned char buf[PR_HUNT_STEP];
    while (g_hunt_map < g_hunt_n) {
        Ps5VmEntry *m = &g_hunt_maps[g_hunt_map];
        uint64_t size = m->end - m->start;
        if (!(m->protection & PS5_VM_PROT_READ) ||
            (m->protection & PS5_VM_PROT_EXEC) || g_hunt_off >= size) {
            g_hunt_map++;
            g_hunt_off = 0;
            continue;
        }
        size_t n = size - g_hunt_off < PR_HUNT_STEP ? (size_t)(size - g_hunt_off)
                                                    : PR_HUNT_STEP;
        if (ps5_read_mem(pid, m->start + g_hunt_off, buf, n) != 0) {
            g_hunt_off = size;
            return;
        }
        for (size_t i = 0, from = 0; i <= n; i++) {
            /* texto: ASCII visivel, espaco ou bytes UTF-8 */
            if (i < n && buf[i] >= 0x20 && buf[i] != 0x7f) continue;
            pr_hunt_string((const char *)buf + from, i - from);
            from = i + 1;
        }
        g_hunt_off += n;
        g_hunt_bytes += (long)n;
        if (g_hunt_bytes < PR_HUNT_MAX) return;
        break;
    }
    log_msg("[titulo] fim da procura: %d nome(s) em %ld KB", g_hunt_found,
            g_hunt_bytes / 1024);
    g_hunt_bytes = -1;
}

/* Varrimento de descoberta DIFERENCIAL, passo 1 (método do
 * PS5Debug Studio: Unknown -> Increased, agora dentro do payload):
 * varre TODOS os mapas legíveis NÃO-EXECUTÁVEIS do processo do
 * leitor e guarda os Doubles em segundos >= 1 s. Inclui os mapas
 * só-de-leitura: a posição pode viver em memória partilhada
 * escrita por outro processo (decodificador), legível aqui mas
 * sem WRITE — a descoberta da tarde de 27 dez 2026 com o ps5debug
 * não restringia a memória escritível. Os mapas de código (EXEC)
 * saltam-se: instruções nunca são uma posição a mudar, e
 * varrê-los só gastava o teto de bytes. Uma fatia por poll
 * (até 1 MB), para o servidor web continuar a responder.
 * Devolve 1 quando todos os mapas foram varridos, 0 se falta
 * varrer mais, -1 em erro (não conseguiu listar os mapas).
 * Na primeira chamada do passo 1 os contadores estão a zero
 * (pr_reset_discovery) e os mapas são carregados aí. */
static int pr_discover_scan_pass1(int pid) {
    if (g_scan_map == 0 && g_scan_off == 0 && g_scan_bytes == 0 &&
        g_scan_stored == 0 && g_scan_found_total == 0) {
        int nmaps = ps5_vmmap(pid, g_scan_maps, 256);
        if (nmaps < 0) return -1;
        g_scan_nmaps = nmaps;
        g_scan_rw_maps = 0;
        g_scan_ro_maps = 0;
        g_scan_exec_maps = 0;
    }
    unsigned char *chunk = malloc(PR_SCAN_CHUNK_BYTES);
    if (!chunk) return -1;
    long budget = 0;
    while (g_scan_map < g_scan_nmaps && budget < PR_SCAN_BUDGET_BYTES) {
        Ps5VmEntry *m = &g_scan_maps[g_scan_map];
        uint64_t size = m->end - m->start;
        if (!(m->protection & PS5_VM_PROT_READ) || size == 0) {
            g_scan_map++;
            g_scan_off = 0;
            continue;
        }
        if (m->protection & PS5_VM_PROT_EXEC) {
            /* Código: nunca contém a posição; saltar sem ler. */
            g_scan_exec_maps++;
            g_scan_map++;
            g_scan_off = 0;
            continue;
        }
        if (g_scan_off == 0) {
            if (m->protection & PS5_VM_PROT_WRITE) g_scan_rw_maps++;
            else g_scan_ro_maps++;
        }
        while (g_scan_off < size && budget < PR_SCAN_BUDGET_BYTES) {
            size_t n = size - g_scan_off < PR_SCAN_CHUNK_BYTES
                       ? (size_t)(size - g_scan_off) : PR_SCAN_CHUNK_BYTES;
            if (g_scan_bytes + (long)n > PR_SCAN_MAX_BYTES) {
                /* Teto de sanidade atingido: dar o passo 1 por
                 * terminado com o que já se recolheu. */
                g_scan_map = g_scan_nmaps;
                break;
            }
            if (ps5_read_mem(pid, m->start + g_scan_off, chunk, n) != 0) {
                /* Mapa não legível na prática: saltar o resto dele. */
                g_scan_off = size;
                break;
            }
            g_scan_bytes += (long)n;
            budget += (long)n;
            int room = PR_SCAN_MAX_CANDS - g_scan_stored;
            int cap = room < PR_SCAN_CHUNK_CANDS ? room : PR_SCAN_CHUNK_CANDS;
            /* Sem espaço de armazenamento, conta-se na mesma (cap
             * cheio só para contar), para o log dizer quantos se
             * perderam por teto. */
            int total = pr_scan_double_seconds_min(
                chunk, n, m->start + g_scan_off, PR_DISCOVER_MIN_MS,
                PR_MAX_POSITION_MS, g_chunk_cands,
                cap > 0 ? cap : PR_SCAN_CHUNK_CANDS);
            if (total < 0) total = 0;
            g_scan_found_total += total;
            int stored_here = total < cap ? total : cap;
            if (cap <= 0) stored_here = 0;
            if (total > stored_here) g_scan_lost += (total - stored_here);
            for (int i = 0; i < stored_here; i++) {
                g_scan_addrs[g_scan_stored] = g_chunk_cands[i].address;
                g_scan_vals[g_scan_stored] = g_chunk_cands[i].value_t1_ms;
                g_scan_stored++;
            }
            g_scan_off += n;
        }
        if (g_scan_off >= size) {
            g_scan_map++;
            g_scan_off = 0;
        }
    }
    free(chunk);
    if (g_scan_map >= g_scan_nmaps) {
        log_msg("[position] varrimento passo 1: %d mapa(s) (%d escritiveis, %d so-leitura, %d codigo saltados), %ld bytes lidos, %d candidato(s) guardados de %ld encontrados%s",
                g_scan_nmaps, g_scan_rw_maps, g_scan_ro_maps,
                g_scan_exec_maps, g_scan_bytes, g_scan_stored,
                g_scan_found_total,
                g_scan_lost > 0 ? " — AVISO: candidatos perdidos por teto" : "");
        if (g_scan_lost > 0)
            log_msg("[position] AVISO: %ld candidato(s) plausivel(eis) perdido(s) por teto de armazenamento; a posicao pode estar entre eles",
                    g_scan_lost);
        /* Diagnóstico: os primeiros candidatos (endereço + valor)
         * dizem se a posição está entre eles e onde vive. */
        int show = g_scan_stored < 5 ? g_scan_stored : 5;
        for (int i = 0; i < show; i++)
            log_msg("[position] passo 1 candidato %d: 0x%llx = %ld ms",
                    i, (unsigned long long)g_scan_addrs[i],
                    g_scan_vals[i]);
        return 1;
    }
    return 0;
}

/* Varrimento diferencial, passo 2: relê os candidatos do passo 1
 * e fica só com os que subiram pelo menos 800 ms (40% de 2000 ms).
 * Sem teto superior: o t1 pode ter sido lido há ~14 s (passo 1
 * lento), por isso uma subida grande é uma posição real, não um
 * erro. Uma fatia por poll (8192 candidatos). Devolve 1 quando
 * todos foram filtrados, 0 se falta filtrar mais. Os
 * sobreviventes ficam compactados em g_cands[0..g_n_cands). */
static int pr_discover_filter_pass2(int pid) {
    int end = g_filter_idx + PR_FILTER_SLICE;
    if (end > g_scan_stored) end = g_scan_stored;
    for (; g_filter_idx < end; g_filter_idx++) {
        long ms = 0;
        if (pr_read_double_at(pid, g_scan_addrs[g_filter_idx], &ms) != 0) {
            g_filter_unreadable++;
            continue; /* não se lê: descartar */
        }
        long rise = ms - g_scan_vals[g_filter_idx];
        if (rise != 0) g_filter_changed++;
        if (rise < 0) {
            g_filter_fell++;
            continue; /* andou para trás: não é posição */
        }
        if (rise < PR_RISE_DT_MS * 4 / 10) {
            g_filter_small++;
            continue; /* subiu pouco: valor quase parado */
        }
        if (!pr_rise_ok(g_scan_vals[g_filter_idx], ms, PR_RISE_DT_MS))
            continue;
        g_filter_risen++;
        if (g_n_cands >= PR_MAX_CANDIDATES) {
            g_filter_truncated++;
            continue;
        }
        PrCandidate *c = &g_cands[g_n_cands];
        memset(c, 0, sizeof(*c));
        c->address = g_scan_addrs[g_filter_idx];
        c->format = PR_FMT_SEC_DOUBLE;
        c->value_t1_ms = g_scan_vals[g_filter_idx];
        c->value_t2_ms = ms;
        c->confidence = 40;
        g_n_cands++;
    }
    if (g_filter_idx >= g_scan_stored) {
        log_msg("[position] varrimento passo 2: %d de %d mudaram; %d subiram >=800 ms; %d subiram pouco (<800 ms); %d cairam; %d ilegiveis; %d sobrevivente(s)%s",
                g_filter_changed, g_scan_stored, g_filter_risen,
                g_filter_small, g_filter_fell, g_filter_unreadable,
                g_n_cands,
                g_filter_truncated > 0 ? " — AVISO: sobreviventes cortados pelo teto" : "");
        return 1;
    }
    return 0;
}
#endif /* SUBLAYER_PS5 */

int pr_init(void) {
    log_msg("[position] leitor de posicao: formato validado na 11.00 "
            "(SceMediaCoreServer, Double segundos, por varrimento); "
            "a aguardar validacao na 14.42 com disco (TODO_DISCOVERY)");
    return 0;
}

int pr_poll(PositionSample *out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    out->ok = 0;
    out->state = PR_STATE_UNKNOWN;
    out->player_found = 0;
    out->jumped = 0;
#ifndef SUBLAYER_PS5
    const char *name = pr_player_process_for(g_fw[0] ? g_fw : NULL);
    snprintf(out->error, sizeof(out->error),
             "sem consola (host): %s",
             name ? "formato validado na 11.00, a aguardar teste na consola"
                  : "sem perfil de posicao validado neste firmware");
    return 0;
#else
    /* Com endereço fixo, ler 8 bytes e devolver a posição. */
    if (g_locked_addr && g_player_pid > 0) {
        long ms = 0;
        if (pr_read_double_at(g_player_pid, g_locked_addr, &ms) != 0) {
            log_msg("[position] endereco fixo falhou a leitura; a redescobrir");
            g_locked_addr = 0;
            pr_reset_discovery();
            snprintf(out->error, sizeof(out->error),
                     "posicao perdeu-se; a redescobrir");
            return 0;
        }
        if (g_last_ms >= 0 && ms < g_last_ms - 500) {
            /* Andou para trás sem ser um salto: o endereço deixou de
             * ser a posição (o leitor pode ter mudado de vídeo). */
            log_msg("[position] valor andou para tras (%ld -> %ld); a redescobrir",
                    g_last_ms, ms);
            g_locked_addr = 0;
            pr_reset_discovery();
            snprintf(out->error, sizeof(out->error),
                     "posicao invalida; a redescobrir");
            return 0;
        }
        pr_hunt_step(g_player_pid);
        long delta = g_last_ms >= 0 ? ms - g_last_ms : 0;
        int frozen = (delta >= -50 && delta <= 50);
        if (frozen) g_stall_polls++;
        else g_stall_polls = 0;
        g_last_ms = ms;
        out->position_ms = ms;
        out->player_found = 1;
        out->jumped = (delta > 2000 || delta < -2000) ? 1 : 0;
        /* Se a posição está PARADA há mais de PR_STALL_LIMIT polls, o vídeo
         * não está a reproduzir (saiu do leitor / parou): ok=0 para a
         * legenda ser escondida. Mantemos o endereço fixo — se voltar a
         * avançar, ok=1 outra vez e a legenda reaparece, sem redescoberta. */
        if (frozen && g_stall_polls > PR_STALL_LIMIT) {
            out->ok = 0;
            out->state = PR_STATE_PAUSED;
            snprintf(out->error, sizeof(out->error),
                     "posicao parada ha %d polls (nao reproduz)", g_stall_polls);
            return 0;
        }
        out->ok = 1;
        out->state = out->jumped ? PR_STATE_SEEKING
                     : frozen ? PR_STATE_PAUSED : PR_STATE_PLAYING;
        return 0;
    }

    /* Sem endereço fixo: descoberta. Passo 0 — encontrar o leitor. */
    if (g_discovery_step == 0) {
        PrPlayerInfo info;
        if (pr_find_player(&info) != 0) {
            snprintf(out->error, sizeof(out->error),
                     "leitor nao encontrado (firmware %s)",
                     g_fw[0] ? g_fw : "desconhecido");
            return 0;
        }
        g_player_pid = info.pid;
        out->player_found = 1;
        log_msg("[position] leitor encontrado: %s (PID %d)",
                info.process_name, info.pid);
        g_discovery_step = 1;
    }

    /* Passo 1 — varrer TODOS os mapas do leitor (uma fatia por
     * poll) e guardar os Doubles >= 1 s. */
    if (g_discovery_step == 1) {
        out->player_found = 1;
        int done = pr_discover_scan_pass1(g_player_pid);
        if (done < 0) {
            log_msg("[position] nao consegui listar os mapas do leitor; a redescobrir");
            pr_reset_discovery();
            snprintf(out->error, sizeof(out->error),
                     "nao consegui ler os mapas do leitor; a redescobrir");
            return 0;
        }
        if (done == 0) {
            snprintf(out->error, sizeof(out->error),
                     "a varrer a memoria do leitor (passo 1: %ld KB lidos, %d candidato(s))",
                     g_scan_bytes / 1024, g_scan_stored);
            return 0;
        }
        if (g_scan_stored == 0) {
            log_msg("[position] varrimento passo 1 sem candidatos; o video pode "
                    "nao estar a reproduzir — a repetir");
            pr_reset_discovery();
            snprintf(out->error, sizeof(out->error),
                     "sem candidatos; a repetir o varrimento");
            return 0;
        }
        g_wait_polls = 0;
        g_discovery_step = 2;
        snprintf(out->error, sizeof(out->error),
                 "a aguardar ~2 s para medir a subida de %d candidato(s)",
                 g_scan_stored);
        return 0;
    }

    /* Passo 2 — esperar ~2 s (20 polls) para a posição avançar
     * ~2 s antes de medir a subida. */
    if (g_discovery_step == 2) {
        out->player_found = 1;
        g_wait_polls++;
        if (g_wait_polls < PR_WAIT_POLLS) {
            snprintf(out->error, sizeof(out->error),
                     "a aguardar ~2 s para medir a subida (%d/%d)",
                     g_wait_polls, PR_WAIT_POLLS);
            return 0;
        }
        g_filter_idx = 0;
        g_filter_risen = 0;
        g_filter_truncated = 0;
        g_filter_changed = 0;
        g_filter_small = 0;
        g_filter_fell = 0;
        g_filter_unreadable = 0;
        g_n_cands = 0;
        g_discovery_step = 3;
        snprintf(out->error, sizeof(out->error),
                 "a filtrar %d candidato(s) por subida", g_scan_stored);
        return 0;
    }

    /* Passo 3 — filtrar por subida: reler cada candidato e ficar
     * só com os que subiram pelo menos 800 ms (sem teto superior:
     * o t1 pode ter sido lido há ~14 s). Se nenhum subiu, o
     * vídeo está pausado (ou ainda não há posição) e a descoberta
     * recomeça — é o comportamento certo. */
    if (g_discovery_step == 3) {
        out->player_found = 1;
        int done = pr_discover_filter_pass2(g_player_pid);
        if (done == 0) {
            snprintf(out->error, sizeof(out->error),
                     "a filtrar %d candidato(s) por subida (%d/%d)",
                     g_scan_stored, g_filter_idx, g_scan_stored);
            return 0;
        }
        if (g_n_cands == 0) {
            log_msg("[position] nenhum candidato subiu (video pausado "
                    "ou sem posicao); a redescobrir");
            pr_reset_discovery();
            snprintf(out->error, sizeof(out->error),
                     "nenhum candidato subiu; a redescobrir");
            return 0;
        }
        g_n_samples = 0;
        g_discovery_step = 4;
        snprintf(out->error, sizeof(out->error),
                 "a validar %d candidato(s)", g_n_cands);
        return 0;
    }

    /* Passo 4 — validar: ler os sobreviventes em 20 polls seguidos
     * (2 s). Só fica o que aumenta ao ritmo do vídeo. Se o vídeo
     * estiver pausado durante a validação, nada aumenta e a
     * descoberta recomeça — é o comportamento certo. */
    if (g_discovery_step == 4) {
        out->player_found = 1;
        for (int i = 0; i < g_n_cands; i++) {
            long ms = 0;
            if (pr_read_double_at(g_player_pid, g_cands[i].address, &ms) != 0)
                ms = -1;
            g_cand_vals[i][g_n_samples] = ms;
        }
        g_n_samples++;
        if (g_n_samples < PR_VALIDATE_SAMPLES) {
            snprintf(out->error, sizeof(out->error),
                     "a validar %d candidato(s) (%d/%d)",
                     g_n_cands, g_n_samples, PR_VALIDATE_SAMPLES);
            return 0;
        }
        /* Escolher o melhor candidato: o que mais aumenta ao ritmo
         * certo e nunca anda para trás. */
        int best = -1;
        long best_gain = 0;
        for (int i = 0; i < g_n_cands; i++) {
            long vals[PR_VALIDATE_SAMPLES];
            int dead = 0;
            for (int s = 0; s < PR_VALIDATE_SAMPLES; s++) {
                vals[s] = g_cand_vals[i][s];
                if (vals[s] < 0) dead = 1;
            }
            if (dead) continue;
            if (!pr_candidate_progress_ok(vals, PR_VALIDATE_SAMPLES, 100, 50))
                continue;
            long gain = vals[PR_VALIDATE_SAMPLES - 1] - vals[0];
            if (gain > best_gain) {
                best_gain = gain;
                best = i;
            }
        }
        if (best < 0) {
            log_msg("[position] nenhum candidato validou (video pausado "
                    "ou sem posicao); a redescobrir");
            pr_reset_discovery();
            snprintf(out->error, sizeof(out->error),
                     "nenhum candidato validou; a redescobrir");
            return 0;
        }
        g_stall_polls = 0;
        g_locked_addr = g_cands[best].address;
        g_lock_count++;
        pr_hunt_start(g_player_pid);
        g_last_ms = g_cand_vals[best][PR_VALIDATE_SAMPLES - 1];
        log_msg("[position] posicao fixada em 0x%llx (%ld ms)",
                (unsigned long long)g_locked_addr, g_last_ms);
        out->ok = 1;
        out->position_ms = g_last_ms;
        out->player_found = 1;
        out->state = PR_STATE_PLAYING;
        return 0;
    }
    snprintf(out->error, sizeof(out->error), "estado de descoberta invalido");
    g_discovery_step = 0;
    return 0;
#endif /* SUBLAYER_PS5 */
}

void pr_shutdown(void) {
    g_locked_addr = 0;
    pr_reset_discovery();
}
