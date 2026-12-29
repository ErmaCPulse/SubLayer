#ifndef SUBLAYER_POSITION_READER_H
#define SUBLAYER_POSITION_READER_H

#include <stddef.h>
#include <stdint.h>

/* Leitor de posição — interface.
 *
 * Fonte de sincronização: SEMPRE a posição lida na memória do leitor
 * nativo. Não é um fallback, é a fonte principal. Sem posição, o
 * overlay mostra "sem posição" e nunca se inventa um relógio próprio.
 *
 * DESCOBERTA VALIDADA (27 dez 2026, tarde, por ErmaC na PS5 11.00,
 * vídeo MP4 Big Buck Bunny, via PS5Debug Studio, porta 744):
 *   processo: SceMediaCoreServer (PID 65 na sessão de teste; o PID muda)
 *   formato: Double (64 bits, little-endian), em segundos
 *   endereço da sessão: 0x7EE5F48FC — É DA SESSÃO (ASLR). NUNCA usar
 *   como endereço fixo no código. O payload encontra o valor por
 *   varrimento (pr_scan_double_seconds + validação de progresso),
 *   não por endereço fixo.
 *   valores medidos: 120.583 s aos 2:00, 152.671 s aos 2:32,
 *   180.375 s aos 3:00, 233.625 s pausado aos 3:53, 300.350 s
 *   pausado aos 5:00 (salto confirmado).
 *   método que funcionou: Unknown initial value (4 Bytes) com o vídeo
 *   pausado aos 2:00, Unchanged ainda pausado (81 484 resultados),
 *   depois Increased 2-3 vezes com o vídeo a andar — ficaram 2
 *   resultados, que são as duas metades u32 do MESMO Double.
 *
 * As duas metades u32 (0x7EE5F48FC e 0x7EE5F4904, 8 bytes de
 * distância) são o low/high do MESMO Double — nunca tratá-las como
 * dois Doubles separados. Na Address List do PS5Debug Studio, só o
 * endereço base em Double dá o valor certo; a segunda metade sozinha
 * como Double dá valores sem sentido (5.34e-315, um denormal).
 * pr_decode_double_seconds() rejeita esses denormais.
 *
 * Resultados negativos registados nesse teste (não repetir):
 *   - SceMediaCoreServer, u32 120000 ms aos 2:00: 0 resultados.
 *   - SceShellUI (PID 59): Float 120.0 e Double 180.0 deram resultados
 *     iniciais, mas nenhum acompanhou o tempo (valores saltavam:
 *     2000 -> 1, 367 -> 0, 1.04167 -> 9600).
 *   - SceVideoCore2K (PID 77): Unknown + Increased + Unchanged: 0.
 *
 * O que AINDA falta (TODO_DISCOVERY só para isto): validar o mesmo
 * processo/formato na 14.42, consola-alvo, com disco Blu-ray/4K no
 * leitor nativo — processo e formato podem ser outros aí. Por isso
 * pr_poll() continua a devolver ok=0 sem posição confirmada: a
 * descoberta da 11.00 valida o MÉTODO e o formato no leitor de
 * media USB, não o leitor de disco da 14.42.
 *
 * O que ESTÁ implementado aqui (host e PS5, sem consola):
 *  - formatos de valor suportados (ms inteiro, segundos float/double,
 *    relógio 90 kHz) com codificação/descodificação pura e testável;
 *  - descodificação validada de Double em segundos, com rejeição de
 *    denormais e de valores fora da duração do vídeo;
 *  - motor de varrimento por assinatura sobre um buffer de memória
 *    (pr_scan_buffer) e varrimento específico de Doubles em segundos
 *    (pr_scan_double_seconds): é o algoritmo que o teste usou;
 *  - validação de candidatos (pausa / retoma / salto), pura e testável,
 *    incluindo a verificação combinada pr_discovery_check() e o
 *    filtro de progresso pr_candidate_progress_ok();
 *  - deteção do processo do leitor (interface; na PS5, via listagem
 *    de processos — ver pr_find_player). O nome conhecido na 11.00
 *    é SceMediaCoreServer; noutros firmwares pode ser outro.
 *
 * Leitura em produção (PS5, implementada 27 dez 2026 — POR TESTAR
 * NA CONSOLA): pr_poll() encontra o SceMediaCoreServer (ps5_proc:
 * sysctl KERN_PROC + mdbg_copyout, só leitura) e descobre a posição
 * por método DIFERENCIAL, como o PS5Debug Studio (Unknown ->
 * Increased), em 3 passos: (1) varre TODOS os mapas legíveis+
 * escritíveis e guarda os Doubles em segundos >= 1 s; (2) espera
 * ~2 s; (3) relê cada candidato e fica só com os que subiram ao
 * ritmo do vídeo; (4) valida os sobreviventes em 20 amostras e fixa
 * o melhor. Se o endereço falhar, redescobre. Sem endereço fixo,
 * nunca inventa um relógio: sem posição, ok=0.
 * O que continua por validar é a 14.42 com disco (TODO_DISCOVERY):
 * aí o processo/formato podem ser outros.
 *
 * PORQUE O VARIMENTO ANTIGO NÃO PODIA FUNCIONAR (provado pelo log
 * do teste de 27 dez 2026, 23h07-23h18): o filtro "Double plausível
 * em [0, 24 h]" aceita ~25% de qualquer lixo de memória aleatório
 * (sinal 0 e expoente <= 1039), por isso os primeiros 64 candidatos
 * enchiam-se nos primeiros ~256 bytes do primeiro mapa e o varrimento
 * parava aí — o log repetia sempre "81 mapa(s), 16384 bytes lidos,
 * 64 candidato(s)" e "nenhum candidato validou", durante ~11 minutos,
 * com o vídeo a correr. A validação rejeitava os 64 (lixo estático)
 * e o ciclo recomeçava sempre igual, sem nunca chegar ao mapa da
 * posição real. A correção é o filtro diferencial (a posição é o
 * ÚNICO valor que sobe ~1 s por segundo) e o piso de 1 s, que corta
 * ~98% do lixo (quase todos os Doubles aleatórios "plausíveis" são
 * < 1 s, porque o expoente é quase uniforme em escala logarítmica).
 */

/* Processo do leitor validado na 11.00 (media USB). */
#define PR_PLAYER_PROCESS_1100 "SceMediaCoreServer"
/* Endereço da SESSÃO de teste (27 dez 2026). Só para documentação e
 * para os testes — NUNCA usar como endereço fixo no payload. */
#define PR_SESSION_ADDR_1100 0x7EE5F48FCULL

typedef enum {
    PR_STATE_UNKNOWN = 0,
    PR_STATE_PLAYING,
    PR_STATE_PAUSED,
    PR_STATE_STOPPED,
    PR_STATE_SEEKING
} PrState;

typedef struct {
    int ok;               /* 1 se há uma posição válida, 0 se não há */
    long position_ms;     /* tempo de reprodução, em ms */
    PrState state;        /* estado do leitor */
    int player_found;     /* 1 se o processo do leitor foi encontrado */
    int jumped;           /* 1 se houve um salto desde a última leitura */
    char error[256];      /* motivo, quando ok == 0 */
} PositionSample;

/* Formato em que o tempo pode estar guardado na memória do leitor. */
typedef enum {
    PR_FMT_UNKNOWN = 0,
    PR_FMT_MS_U32,      /* milissegundos, inteiro sem sinal de 32 bits */
    PR_FMT_MS_U64,      /* milissegundos, inteiro sem sinal de 64 bits */
    PR_FMT_MS_I64,      /* milissegundos, inteiro com sinal de 64 bits */
    PR_FMT_SEC_FLOAT,   /* segundos, float de 32 bits */
    PR_FMT_SEC_DOUBLE,  /* segundos, double de 64 bits */
    PR_FMT_90KHZ_U64    /* relógio de 90 kHz (tempo * 90000), u64 */
} PrFormat;

const char *pr_format_name(PrFormat f);
size_t pr_format_size(PrFormat f); /* bytes do valor, 0 se desconhecido */

/* Codifica ms no formato dado (little-endian, como na PS5 x86-64).
 * Devolve nº de bytes escritos, ou -1 se o formato for desconhecido
 * ou o buffer for pequeno. */
int pr_encode_value(PrFormat fmt, long ms, unsigned char *out, size_t out_len);
/* Descodifica um valor lido da memória para ms. Devolve 0 se ok,
 * -1 se o formato for desconhecido ou o buffer for pequeno. */
int pr_decode_value(PrFormat fmt, const unsigned char *in, size_t in_len,
                    long *ms_out);
/* 1 se os bytes correspondem a expected_ms (com tolerância), 0 se não. */
int pr_value_matches(PrFormat fmt, const unsigned char *in, size_t in_len,
                     long expected_ms, long tolerance_ms);

/* --- Descoberta validada: Double em segundos -------------------- */

/* 1 se s é uma posição plausível em segundos: finito, >= 0, e, quando
 * duration_ms > 0, não passa a duração + 2000 ms de tolerância.
 * Rejeita denormais (expoente 0 com mantissa != 0), como o 5.34e-315
 * que aparece ao ler a segunda metade u32 como Double sozinha. */
int pr_double_seconds_plausible(double s, long duration_ms);
/* Descodifica 8 bytes LE como Double em segundos e valida-o com
 * pr_double_seconds_plausible(). Devolve 0 se ok, -1 se inválido.
 * É a descodificação a usar para o valor descoberto na 11.00. */
int pr_decode_double_seconds(const unsigned char *in, size_t in_len,
                             long duration_ms, long *ms_out);

/* Assinatura de descoberta: padrão de bytes à volta do valor, para
 * sobreviver ao ASLR e a reinícios. Na 11.00 a descoberta é por
 * varrimento de valor (Double em segundos), não por padrão de bytes:
 * pattern_len continua 0, mas discovered = 1 e format =
 * PR_FMT_SEC_DOUBLE. Só o teste na 14.42 com disco a preenche para
 * o leitor de Blu-ray/4K. */
#define PR_SIG_MAX_PATTERN 32
typedef struct {
    PrFormat format;
    unsigned char pattern[PR_SIG_MAX_PATTERN];
    unsigned char mask[PR_SIG_MAX_PATTERN]; /* 1 = byte tem de ser igual */
    int pattern_len;
    int discovered;      /* 1 quando o teste na consola a confirmar */
    char firmware_range[16]; /* ex.: "14.00-14.42" */
    char notes[128];
} PrSignature;

PrSignature pr_signature_unknown(void);
/* Assinatura validada na 11.00 (media USB): Double em segundos,
 * processo SceMediaCoreServer. discovered = 1, pattern_len = 0
 * (descoberta por varrimento de valor, não por padrão de bytes). */
PrSignature pr_signature_1100(void);

/* Candidato encontrado no varrimento: um endereço que pode ser o tempo. */
typedef struct {
    uint64_t address;    /* endereço base + offset no buffer varrido */
    PrFormat format;
    long value_t1_ms;    /* valor no primeiro tempo conhecido */
    long value_t2_ms;    /* valor no segundo tempo conhecido */
    int passes_pause;    /* 1 se o valor parou com a pausa */
    int passes_seek;     /* 1 se o valor saltou com o salto */
    int confidence;      /* 0..100, só sobe com validações passadas */
} PrCandidate;

/* Varrimento de descoberta (método validado): procura num buffer
 * todos os offsets onde há um Double em segundos plausível dentro
 * da duração do vídeo (duration_ms; 0 = sem limite de duração).
 * Devolve nº de candidatos (0..max_out), ou -1 em erro. Os
 * candidatos depois filtram-se por progresso (a andar / em pausa /
 * salto) com pr_discovery_check(). */
int pr_scan_double_seconds(const unsigned char *buf, size_t len,
                           uint64_t base_addr, long duration_ms,
                           PrCandidate *out, int max_out);

/* Varrimento de descoberta DIFERENCIAL, passo 1 (puro, testável):
 * procura num buffer os offsets (passo de 4 bytes — o endereço
 * validado na 11.00, 0x7EE5F48FC, é alinhado a 4; um Double em
 * código real nunca está num endereço ímpar) onde há um Double em
 * segundos entre min_ms e max_ms (inclusive). O piso min_ms é
 * normalmente 1000 (1 s): corta ~98% do lixo aleatório, porque
 * quase todos os Doubles "plausíveis" de lixo são < 1 s; uma
 * posição < 1 s só existe no primeiro segundo de reprodução e a
 * descoberta repete-se, por isso o vídeo já passou 1 s no ciclo
 * seguinte. Devolve o TOTAL encontrado (pode ser maior que
 * max_out); guarda no máximo max_out candidatos em out. O
 * chamador regista a diferença (total - guardados) como perdidos
 * por teto, para o log dizer se o varrimento foi truncado. */
int pr_scan_double_seconds_min(const unsigned char *buf, size_t len,
                               uint64_t base_addr, long min_ms, long max_ms,
                               PrCandidate *out, int max_out);

/* Filtro de subida, passo 2 da descoberta diferencial (puro,
 * testável): 1 se o valor subiu de v1_ms para v2_ms pelo menos 40%
 * de dt_ms. NÃO há teto superior: o valor t1 foi lido durante o
 * passo 1, que na consola demora segundos (46 MB a 1 MB/poll
 * demoraram ~12 s no log de 27 dez 2026), por isso o tempo real
 * entre t1 e t2 é 2–14 s e não dt_ms — uma subida de 14 s é uma
 * posição real encontrada cedo no varrimento, não um ritmo
 * impossível. O ritmo exato valida-se no passo 4
 * (pr_candidate_progress_ok, 20 amostras a ~100 ms). 0 se ficou
 * parado, andou para trás ou subiu menos de 40% de dt_ms. */
int pr_rise_ok(long v1_ms, long v2_ms, long dt_ms);

/* Motor de varrimento (puro, testável no host):
 * procura num buffer de memória (base_addr = endereço do início do
 * buffer na memória do processo) todos os offsets onde o valor
 * codificado corresponde a target_ms (com tolerância).
 * Devolve nº de candidatos encontrados (0..max_out), ou -1 em erro.
 * Não lê memória nenhuma — o chamador é que fornece o buffer
 * (na PS5, lido do processo do leitor; no host, um buffer de teste). */
int pr_scan_buffer(const unsigned char *buf, size_t len, uint64_t base_addr,
                   PrFormat fmt, long target_ms, long tolerance_ms,
                   PrCandidate *out, int max_out);
/* Filtra candidatos: mantém só os que, no segundo buffer, têm o
 * valor esperado (target2_ms). Devolve nº de sobreviventes. */
int pr_scan_filter(const unsigned char *buf, size_t len, uint64_t base_addr,
                   PrCandidate *cands, int n_cands, long target2_ms,
                   long tolerance_ms);

/* Validação de um candidato ao longo do tempo (pura, testável):
 *  - paused=1: o valor tem de ficar parado (diferença <= tolerância);
 *  - paused=0: o valor tem de avançar ~dt_ms (diferença entre
 *    50% e 200% de dt_ms, para tolerar jitter de leitura);
 * Devolve 1 se passa, 0 se falha. */
int pr_validate_progress(long prev_ms, long cur_ms, long dt_ms, int paused,
                         long tolerance_ms);
/* Validação de salto: o valor tem de saltar pelo menos jump_min_ms
 * (num sentido ou noutro) entre as duas leituras. Devolve 1 se passa. */
int pr_validate_seek(long prev_ms, long cur_ms, long jump_min_ms);

/* Verificação combinada de descoberta (pura, testável): recebe uma
 * sequência de leituras (ms[i], paused[i]) de UM candidato e diz se
 * ele se comporta como a posição de reprodução:
 *   (a) todos os valores >= 0;
 *   (b) enquanto reproduz, o valor aumenta monotonicamente (pelo
 *       menos um par a reproduzir com aumento > tolerância);
 *   (c) em pausa, o valor fica parado (pares pausa->pausa com
 *       diferença <= tolerância), EXCETO um salto de seek;
 *   (d) há pelo menos um salto >= jump_min_ms (seek), quando
 *       jump_min_ms > 0.
 * Devolve 1 se passa em tudo, 0 se falha. É a verificação que a
 * sequência validada de 27 dez 2026 passa: 120583 (pausa), 152671,
 * 180375 (a andar), 233625 (pausa), 300350 (pausa após seek). */
int pr_discovery_check(const long *ms, const int *paused, int n,
                       long tolerance_ms, long jump_min_ms);

/* Validação de progresso de UM candidato ao longo de amostras
 * seguidas (pura, testável; usada pela descoberta em produção):
 * vals[] são leituras consecutivas com dt_ms entre elas (o loop
 * principal corre a 10x/segundo, por isso dt_ms é ~100). Devolve 1
 * se o valor aumenta monotonicamente e a maior parte dos incrementos
 * está entre dt_ms/2 e dt_ms*2 (o ritmo de um vídeo a andar), 0 se
 * for estático, andar para trás ou aumentar a um ritmo impossível
 * para uma posição de reprodução. */
int pr_candidate_progress_ok(const long *vals, int n, long dt_ms,
                             long tolerance_ms);

/* Firmware da consola (definido por main.c com fw_detect()).
 * Só com um firmware cujo processo do leitor está validado é que
 * pr_find_player() procura alguma coisa; nos outros, devolve -1. */
void pr_set_firmware(const char *firmware);

/* Processo do leitor (deteção). pid = -1 e found = 0 até à descoberta. */
typedef struct {
    int found;
    int pid;
    char process_name[64];
    char title_id[32];
} PrPlayerInfo;

PrPlayerInfo pr_player_unknown(void);
/* Nome do processo do leitor a tentar para um dado firmware, ou NULL
 * se "firmware" nem sequer parece uma versão (formato "MM.mm").
 *
 * 29 dez 2026: deixou de haver uma lista de firmwares aceites.
 * SceMediaCoreServer é o serviço de media PARTILHADO do sistema —
 * não é criado por um jailbreak ou ativado só nalgumas versões, faz
 * parte do SceShellUI/sistema operativo da PS5 em si. Por isso
 * tenta-se o mesmo nome em QUALQUER firmware com jailbreak, incluindo
 * versões futuras ainda não listadas aqui.
 *
 * O que varia é a CONFIANÇA, não a tentativa:
 *   - "11.00": VALIDADO na consola (27 dez 2026), com vídeo MP4 por
 *     pen/disco externo.
 *   - qualquer outro firmware: MELHOR ESFORÇO, NÃO VALIDADO. O mesmo
 *     serviço deve existir e servir tanto ficheiros (pen/disco
 *     externo) como discos físicos Blu-ray/4K — é o único leitor de
 *     media do sistema, não um por cada origem — mas sem uma consola
 *     com leitor de disco e noutros firmwares para testar, isto
 *     continua por confirmar. pr_find_player() regista um aviso
 *     sempre que usa este caminho não validado, para nunca passar
 *     por confirmado o que ainda não foi testado. */
const char *pr_player_process_for(const char *firmware);
/* Na PS5: lista os processos (primitivos do ps5debug / SceNet) e
 * identifica o do leitor enquanto um disco/vídeo está a reproduzir.
 * No host: devolve sempre "não encontrado" (não há consola).
 * Devolve 0 se encontrou, -1 se não. */
int pr_find_player(PrPlayerInfo *out);

const char *pr_state_name(PrState s);

int pr_init(void);
/* Quantas vezes a posicao foi fixada (um video novo comecou). */
unsigned pr_lock_count(void);
int pr_poll(PositionSample *out);
void pr_shutdown(void);

#endif /* SUBLAYER_POSITION_READER_H */
