/* Injeção do módulo no SceShellUI (ver shellui_inject.h).
 * Código novo, escrito de raiz para o SubLayer, com primitivas do
 * ps5-payload-sdk. GPL-3.0. POR TESTAR NA CONSOLA. */
#include "shellui_inject.h"

#include "log.h"
#include "ps5_proc.h"
#include "shellui_ipc.h"
#include <stdio.h>
#include <string.h>

#ifdef SUBLAYER_PS5
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include <ps5/nid.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__has_include)
#if __has_include("shellui_module_embedded.h")
#include "shellui_module_embedded.h"
#define SHELLUI_HAS_EMBEDDED 1
#endif
#endif
#ifndef SHELLUI_HAS_EMBEDDED
/* Sem o header gerado pelo Makefile, não há módulo embutido. */
static const unsigned char shellui_module_embedded[] = { 0 };
static const unsigned int shellui_module_embedded_len = 0;
#endif

unsigned long shellui_module_embedded_size(void) {
    return (unsigned long)shellui_module_embedded_len;
}

int shellui_inject_ready(void) {
    FILE *f = fopen(SHELLUI_IPC_READY_PATH, "r");
    if (!f) return 0;
    fclose(f);
    return 1;
}

#else /* host: sem consola, sem módulo embutido */

unsigned long shellui_module_embedded_size(void) {
    return 0;
}

int shellui_inject_ready(void) {
    FILE *f = fopen(SHELLUI_IPC_READY_PATH, "r");
    if (!f) return 0;
    fclose(f);
    return 1;
}

#endif /* SUBLAYER_PS5 */

void shellui_inject_state_init(ShelluiInjectState *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->shellui_pid = -1;
    snprintf(st->last_error, sizeof(st->last_error), "nao iniciado");
}

#ifndef SUBLAYER_PS5
/* Host: a injeção não existe. */
int shellui_inject_once(ShelluiInjectState *st) {
    if (st) snprintf(st->last_error, sizeof(st->last_error),
                     "injecao indisponivel no host (sem consola)");
    return -1;
}
#else

/* Lê e regista o marcador de falha que o módulo escreve (<ready>_failed)
 * quando shellui_module_main aborta internamente (mono/cena/widgets/
 * hook). Sem isto, o host só vê "nao sinalizou ready" e fica cego à
 * razão real, que acontece DENTRO do SceShellUI. */
static void shellui_inject_log_one_marker(const char *suffix,
                                          const char *label) {
    char path[256];
    snprintf(path, sizeof(path), "%s%s", SHELLUI_IPC_READY_PATH, suffix);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char buf[512];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    log_msg("[shellui-inject] modulo %s: \"%s\"", label, buf);
}

static void shellui_inject_log_failed_marker(void) {
    /* A ÚLTIMA etapa alcançada (shellui_module escreve _stage a cada
     * passo) diz onde a thread parou/rebentou mesmo que nunca chegue a
     * _failed. */
    char spath[256];
    snprintf(spath, sizeof(spath), "%s_stage", SHELLUI_IPC_READY_PATH);
    FILE *sf = fopen(spath, "r");
    if (sf) {
        fclose(sf);
        shellui_inject_log_one_marker("_stage", "ultima etapa (_stage)");
    } else {
        log_msg("[shellui-inject] sem marcador _stage: a thread nem chegou ao "
                "inicio de shellui_module_main, ou o ShellUI nao escreve em %s",
                spath);
    }
    /* E, se existir, a razão explícita de falha. */
    shellui_inject_log_one_marker("_failed", "escreveu _failed");
    /* Diagnóstico do hook (ex.: bytes do prólogo do Application.Update). */
    shellui_inject_log_one_marker("_hookdiag", "hook diag (_hookdiag)");
    /* Que cenas resolveram / em quais construímos (experiência de cena). */
    shellui_inject_log_one_marker("_scenes", "cenas (_scenes)");
}

/* Apaga marcadores antigos (ready e _failed) antes de nova injecao, para
 * nao lermos o resultado de uma tentativa anterior. */
static void shellui_inject_clear_markers(void) {
    char path[256];
    remove(SHELLUI_IPC_READY_PATH);
    snprintf(path, sizeof(path), "%s_failed", SHELLUI_IPC_READY_PATH);
    remove(path);
    snprintf(path, sizeof(path), "%s_stage", SHELLUI_IPC_READY_PATH);
    remove(path);
    snprintf(path, sizeof(path), "%s_bwdiag", SHELLUI_IPC_READY_PATH);
    remove(path);
    snprintf(path, sizeof(path), "%s_hookdiag", SHELLUI_IPC_READY_PATH);
    remove(path);
    snprintf(path, sizeof(path), "%s_scenes", SHELLUI_IPC_READY_PATH);
    remove(path);
}

/* --- primitivas ptrace (SDK: SYS_ptrace via __syscall) ------------- */

/* NOTA (28 dez 2026): os stubs de syscall em bruto do ps5-payload-sdk
 * tem um bug conhecido (issue #97, ps5-payload-dev/sdk): em caso de
 * falha devolvem o numero do erro como valor de retorno POSITIVO, e
 * nunca tocam na variavel global errno. Por isso sys_ptrace() devolve
 * o erro real no seu proprio valor de retorno quando != 0 — nunca ler
 * a variavel errno global a seguir a esta chamada, está sempre
 * desatualizada (ver uso em baixo: aerr = sys_ptrace(...), nao
 * aerr = errno). Se o SDK alguma vez for atualizado para a versao
 * corrigida (que devolve -1 e define errno como a libc normal), esta
 * funcao continua a funcionar: nesse caso ret será -1 e lemos o
 * errno real da variavel global, que nesse cenario passa a estar
 * correta. */
static int sys_ptrace(int request, pid_t pid, void *addr, int data) {
    long ret = __syscall(SYS_ptrace, request, pid, addr, data);
    if (ret > 0) {
        /* stub antigo (com bug): o proprio ret JA E o errno. */
        errno = (int)ret;
        return -1;
    }
    return (int)ret; /* 0 = sucesso; -1 com stub corrigido (errno ja definido) */
}

/* 28 dez 2026: o teste na consola devolveu, de forma consistente e
 * agora fiavel (ver correcao de sys_ptrace() acima), errno 1 (EPERM)
 * em TODAS as tentativas de attach. EPERM em ptrace() significa falta
 * de privilegio — e o codigo anterior tentava corrigir isso elevando
 * o authid do ALVO (SceShellUI) para o nosso proprio authid, o que
 * esta ao contrario: quem precisa de ser elevado para poder chamar
 * ptrace() e o NOSSO PROPRIO processo, nunca o alvo. Confirmado em
 * varias fontes independentes do ecossistema de payloads PS5 (o
 * proprio elfldr de referencia faz isto no arranque, sobre getpid()):
 * authid 0x4800000000010003 + capacidades completas, SO no nosso
 * processo, temporariamente, só durante a chamada a ptrace(). O authid
 * do alvo nunca deveria ser tocado. */
#define PTRACE_DEBUGGER_AUTHID 0x4800000000010003ULL

static uint64_t g_saved_self_authid = 0;
static uint8_t  g_saved_self_caps[16];
static int      g_self_elevated = 0;

/* Eleva o NOSSO processo para poder usar ptrace sobre qualquer alvo.
 * Devolve 0 se ok. Guarda o authid/capacidades originais para
 * restaurar depois (elevacao TEMPORARIA, so durante a injecao). */
static int self_elevate_for_ptrace(void) {
    pid_t self = getpid();
    g_saved_self_authid = kernel_get_ucred_authid(self);
    if (kernel_get_ucred_caps(self, g_saved_self_caps) != 0) {
        log_msg("[shellui-inject] aviso: kernel_get_ucred_caps falhou "
                "(a continuar sem conseguir restaurar capacidades)");
    }
    uint8_t full_caps[16];
    memset(full_caps, 0xFF, sizeof(full_caps));
    if (kernel_set_ucred_authid(self, PTRACE_DEBUGGER_AUTHID) != 0) {
        log_msg("[shellui-inject] self_elevate: kernel_set_ucred_authid "
                "falhou (errno %d)", errno);
        return -1;
    }
    if (kernel_set_ucred_caps(self, full_caps) != 0) {
        log_msg("[shellui-inject] self_elevate: kernel_set_ucred_caps "
                "falhou (errno %d); authid elevado mas capacidades nao",
                errno);
        /* Continuar mesmo assim: o authid sozinho pode já chegar. */
    }
    g_self_elevated = 1;
    log_msg("[shellui-inject] processo proprio elevado para ptrace "
            "(authid 0x%llx + capacidades completas)",
            (unsigned long long)PTRACE_DEBUGGER_AUTHID);
    return 0;
}

/* Repõe o authid/capacidades originais do NOSSO processo, a seguir à
 * injeção (sucesso ou falha) — a elevação é só para a duração da
 * injeção, nunca permanente. */
static void self_restore_after_ptrace(void) {
    if (!g_self_elevated) return;
    pid_t self = getpid();
    kernel_set_ucred_caps(self, g_saved_self_caps);
    kernel_set_ucred_authid(self, g_saved_self_authid);
    g_self_elevated = 0;
}

/* 28 dez 2026: mdbg_setchar/mdbg_setlong (SYS_mdbg_call) devolviam
 * sempre EPERM a escrever na stack do SceShellUI, mesmo em memória
 * normal de dados (ver log: "escrita do endereço de retorno ...
 * falhou (errno 1)"). A técnica de chamada remota abaixo (PT_STEP) já
 * não precisa de escrever nenhum endereço de retorno em lado nenhum,
 * por isso deixou de ser preciso qualquer escrita de memória aqui. */

/* waitpid com LIMITE DE TEMPO (ms), para o loop principal do payload
 * (que também serve o browser) nunca ficar preso num waitpid bloqueante
 * — foi o que apagou o acesso pelo browser num teste. Sonda com
 * WNOHANG. Devolve 1 = parou (status preenchido), 0 = esgotou o tempo
 * sem evento, -1 = alvo terminou ou erro. */
static int pt_wait(pid_t pid, int *status_out, int timeout_ms) {
    int elapsed = 0;
    for (;;) {
        int status = 0;
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            if (status_out) *status_out = status;
            if (WIFEXITED(status) || WIFSIGNALED(status)) return -1;
            if (WIFSTOPPED(status)) return 1;
            /* outro estado (p.ex. continued): continuar a sondar */
        } else if (w < 0) {
            return -1;
        }
        if (elapsed >= timeout_ms) return 0;
        usleep(10 * 1000);
        elapsed += 10;
    }
}

/* Corre o stager (pthread_create + int3) no processo-alvo: PT_CONTINUE
 * e espera pelo SIGTRAP do int3 final. Ao contrário das funções
 * chamadas por pt_syscall (que terminam em "ret" e usam single-step),
 * o stager termina num int3 — mas agora esse int3 está na NOSSA página
 * executável (o stager que escrevemos e marcámos PROT_EXEC), por isso
 * PT_CONTINUE pára mesmo nele, sem precisar de escrever nada em código
 * read-only do sistema. Técnica = pt_call2 da referência
 * (libonion_elfldr). Corre na stack do thread interrompido, numa
 * janela privada (limpa a red zone, alinha a ABI).
 *
 * Devolve: >=0 = int3 atingido (rax do pthread_create); -1 = falha dura
 * (alvo morreu, erro de ptrace, ou sinal fatal — stager/modulo
 * rebentou); -2 = esgotou o tempo sem int3 (a thread do modulo pode
 * ter sido criada na mesma — o chamador faz detach e tenta o ready). */
#define PT_STAGER_TIMEOUT (-2)
static long pt_run_stager(pid_t pid, intptr_t stager_addr) {
    struct reg regs, saved;
    if (sys_ptrace(PT_GETREGS, pid, (void *)&regs, 0) != 0) {
        log_msg("[shellui-inject] pt_run_stager: GETREGS falhou (errno %d)", errno);
        return -1;
    }
    saved = regs;
    intptr_t entry_rsp = ((intptr_t)regs.r_rsp & ~(intptr_t)0xF) - 0x108;
    regs.r_rip = (uint64_t)stager_addr;
    regs.r_rsp = (uint64_t)entry_rsp;
    if (sys_ptrace(PT_SETREGS, pid, (void *)&regs, 0) != 0) {
        log_msg("[shellui-inject] pt_run_stager: SETREGS falhou (errno %d)", errno);
        return -1;
    }
    if (sys_ptrace(PT_CONTINUE, pid, (void *)1, 0) != 0) {
        log_msg("[shellui-inject] pt_run_stager: PT_CONTINUE inicial falhou (errno %d)", errno);
        sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
        return -1;
    }

    /* Esperar que o alvo pare mesmo no int3 do stager antes de repor os
     * registos. Lógica idêntica à do AniketosHEN (pt_call2), comprovada
     * neste firmware 11.00/kstuff 1.05: num ShellUI ocupado chegam
     * outras paragens primeiro (sinais de outras threads, nascimento da
     * thread do pthread_create). REENCAMINHAR cada paragem — entregar o
     * sinal de volta à sua thread (exceto SIGSTOP e um SIGTRAP que não
     * seja o do stager, que se descartam) e continuar — até ao int3 do
     * stager (único SIGTRAP cujo rip cai dentro da página do stager),
     * onde a thread sequestrada é a que está parada e dá para repor os
     * registos. Entregar o sinal de volta (em vez de o descartar) é o
     * que mantém as outras threads do ShellUI a progredir, para o
     * pthread_create terminar e o int3 chegar. Limite de 256 paragens.
     * Cada espera tem um tecto de tempo generoso para o loop principal
     * (que também serve o browser) nunca ficar preso para sempre. */
    const int per_wait_ms = 8000; /* só é atingido num deadlock real */
    for (int stops = 0; ; ++stops) {
        int status = 0;
        int wr = pt_wait(pid, &status, per_wait_ms);
        if (wr < 0) {
            log_msg("[shellui-inject] pt_run_stager: alvo terminou/erro durante o stager (status 0x%x)",
                    status);
            return -1;
        }
        if (wr == 0) {
            /* Nenhuma paragem no tecto de tempo: deadlock real. Repor os
             * registos do thread sequestrado (senão o int3 do stager
             * dispararia sem tracer e mataria o ShellUI) e seguir — o
             * chamador faz detach e tenta o ready na mesma. */
            log_msg("[shellui-inject] pt_run_stager: sem paragem em %d ms "
                    "(stop %d) — deadlock; a restaurar e seguir", per_wait_ms, stops);
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return PT_STAGER_TIMEOUT;
        }

        int sig = WSTOPSIG(status);
        if (sig == SIGTRAP) {
            /* O int3 do stager deixa o rip logo a seguir a si, DENTRO da
             * página do stager. Um SIGTRAP com rip noutro sítio é de
             * outra thread — descartar e continuar. */
            struct reg now;
            if (sys_ptrace(PT_GETREGS, pid, (void *)&now, 0) == 0 &&
                (uintptr_t)now.r_rip > (uintptr_t)stager_addr &&
                (uintptr_t)now.r_rip <= (uintptr_t)stager_addr + 0x4000) {
                regs = now;
                break; /* int3 do stager — fim */
            }
            sig = 0; /* SIGTRAP alheio: descartar */
        } else if (sig == SIGSTOP) {
            sig = 0; /* SIGSTOP (p.ex. nascimento de thread): descartar */
        }
        /* Qualquer outro sinal é entregue de volta à thread (sig != 0). */

        if (stops >= 256) {
            log_msg("[shellui-inject] pt_run_stager: 256 paragens sem chegar "
                    "ao int3 (ultimo sinal %d); a restaurar e seguir",
                    WSTOPSIG(status));
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return PT_STAGER_TIMEOUT;
        }
        if (stops < 8 || (stops % 32) == 0) {
            log_msg("[shellui-inject] pt_run_stager: paragem sinal %d (stop %d); "
                    "%s e a continuar", WSTOPSIG(status), stops,
                    sig ? "entregue" : "descartado");
        }
        if (sys_ptrace(PT_CONTINUE, pid, (void *)1, sig) != 0) {
            log_msg("[shellui-inject] pt_run_stager: PT_CONTINUE falhou (errno %d)", errno);
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return -1;
        }
    }

    long ret = (long)regs.r_rax;
    if (sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0) != 0) {
        log_msg("[shellui-inject] pt_run_stager: SETREGS final falhou (errno %d)", errno);
        return -1;
    }
    return ret;
}

/* Resolve um símbolo por NID dentro do processo-alvo. */
static intptr_t pt_resolve_nid(pid_t pid, const char *basename,
                                const char *sym) {
    uint32_t handle = 0;
    if (kernel_dynlib_handle(pid, basename, &handle) != 0) {
        log_msg("[shellui-inject] kernel_dynlib_handle(\"%s\") falhou "
                "(biblioteca nao encontrada no alvo)", basename);
        return 0;
    }
    char nid[12];
    nid_encode(sym, nid);
    intptr_t addr = kernel_dynlib_resolve(pid, handle, nid);
    if (!addr) {
        log_msg("[shellui-inject] kernel_dynlib_resolve(\"%s\" em \"%s\", "
                "handle %u) nao encontrou o simbolo (nid \"%s\")",
                sym, basename, handle, nid);
    }
    return addr;
}

/* --- escrita/leitura de memória remota via PT_IO -------------------
 * 28 dez 2026: kernel_proc_copyin falhou ("copyin do segmento 0
 * falhou") — tenta mdbg (EPERM no SceShellUI) e depois escrever no
 * DMAP físico, mas a memória recém-reservada ainda não tem páginas
 * físicas (demand paging), por isso nenhuma das vias funciona. O
 * ptrace PT_IO passa pelo proc_rwmem do kernel, que faz page-fault
 * das páginas em falta antes de escrever — é a via que a referência
 * (NineS/onionHEN, comprovada a injetar neste mesmo processo) usa. */
static int pt_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len) {
    struct ptrace_io_desc iod;
    iod.piod_op = PIOD_WRITE_D;
    iod.piod_offs = (void *)addr;
    iod.piod_addr = (void *)buf;
    iod.piod_len = len;
    return sys_ptrace(PT_IO, pid, (void *)&iod, 0);
}

/* --- syscall remota (para mmap/mprotect/munmap no alvo) ------------
 * 28 dez 2026: malloc remoto devolve memória de heap que ainda não
 * tem páginas físicas; kernel_proc_copyin não a consegue preencher.
 * A referência reserva memória com mmap ANÓNIMO remoto (não malloc) e
 * preenche-a com PT_IO (que faz page-fault). Para chamar uma syscall
 * arbitrária no alvo salta-se para a instrução "syscall" DENTRO do
 * stub do getpid (getpid+0xa): com rax = número da syscall e os args
 * nos registos da ABI de syscall (4º arg em r10, não rcx), executa
 * qualquer syscall. Técnica e offset (0xa) iguais aos da referência
 * (libonion_elfldr/pt.c, pt_syscall). */
static intptr_t g_remote_getpid = 0;

static long pt_syscall(pid_t pid, int sysno, intptr_t a1, intptr_t a2,
                       intptr_t a3, intptr_t a4, intptr_t a5, intptr_t a6) {
    if (!g_remote_getpid) {
        g_remote_getpid = pt_resolve_nid(pid, "libkernel_sys.sprx", "getpid");
        if (!g_remote_getpid)
            g_remote_getpid = pt_resolve_nid(pid, "libkernel.sprx", "getpid");
        if (!g_remote_getpid) {
            log_msg("[shellui-inject] pt_syscall: getpid nao resolvido no alvo");
            return -1;
        }
    }
    intptr_t stub = g_remote_getpid + 0xa; /* a instrucao "syscall" no stub */

    struct reg regs, saved;
    if (sys_ptrace(PT_GETREGS, pid, (void *)&regs, 0) != 0) {
        log_msg("[shellui-inject] pt_syscall(%d): GETREGS falhou (errno %d)",
                sysno, errno);
        return -1;
    }
    saved = regs;

    /* Janela de stack privada: limpa a red zone SysV (128 bytes) e
     * alinha a ABI (0x108 > 128 e é 8 mod 16). */
    intptr_t entry_rsp = ((intptr_t)regs.r_rsp & ~(intptr_t)0xF) - 0x108;
    regs.r_rip = (uint64_t)stub;
    regs.r_rax = (uint64_t)(unsigned int)sysno;
    regs.r_rsp = (uint64_t)entry_rsp;
    regs.r_rdi = (uint64_t)a1;
    regs.r_rsi = (uint64_t)a2;
    regs.r_rdx = (uint64_t)a3;
    regs.r_r10 = (uint64_t)a4; /* ABI de syscall: 4º arg em r10 */
    regs.r_r8  = (uint64_t)a5;
    regs.r_r9  = (uint64_t)a6;
    if (sys_ptrace(PT_SETREGS, pid, (void *)&regs, 0) != 0) {
        log_msg("[shellui-inject] pt_syscall(%d): SETREGS falhou (errno %d)",
                sysno, errno);
        return -1;
    }

    int steps = 0;
    const int max_steps = 200000;
    for (;;) {
        if (sys_ptrace(PT_STEP, pid, (void *)1, 0) != 0) {
            log_msg("[shellui-inject] pt_syscall(%d): PT_STEP falhou (errno %d) ao fim de %d passos",
                    sysno, errno, steps);
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return -1;
        }
        int status = 0;
        if (waitpid(pid, &status, 0) < 0) {
            log_msg("[shellui-inject] pt_syscall(%d): waitpid falhou (errno %d)",
                    sysno, errno);
            return -1;
        }
        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            log_msg("[shellui-inject] pt_syscall(%d): alvo terminou durante a syscall",
                    sysno);
            return -1;
        }
        if (!WIFSTOPPED(status)) {
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return -1;
        }
        if (sys_ptrace(PT_GETREGS, pid, (void *)&regs, 0) != 0) {
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return -1;
        }
        if ((intptr_t)regs.r_rsp > entry_rsp) break;
        if (++steps >= max_steps) {
            log_msg("[shellui-inject] pt_syscall(%d): excedeu %d passos",
                    sysno, max_steps);
            sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
            return -1;
        }
    }
    long ret = (long)regs.r_rax;
    sys_ptrace(PT_SETREGS, pid, (void *)&saved, 0);
    return ret;
}

static intptr_t pt_mmap(pid_t pid, size_t len, int prot, int flags) {
    return (intptr_t)pt_syscall(pid, SYS_mmap, 0, (intptr_t)len, prot,
                                flags, -1, 0);
}

static int pt_munmap(pid_t pid, intptr_t addr, size_t len) {
    return (int)pt_syscall(pid, SYS_munmap, addr, (intptr_t)len, 0, 0, 0, 0);
}

/* Stager remoto: chama pthread_create(thread, NULL, entry, NULL) e
 * termina com int3. Os 8 bytes de cada endereço são preenchidos
 * pelo injetor (placeholders 0x11..0x44). Tamanho: 40 bytes.
 *   sub rsp,0x28
 *   mov rdi, thread_ptr   (0x48 BF <8>)
 *   xor rsi, rsi          (0x48 31 F6)
 *   mov rdx, entry        (0x48 BA <8>)
 *   xor rcx, rcx          (0x48 31 C9)
 *   mov rax, pthread_create (0x48 B8 <8>)
 *   call rax              (0xFF D0)
 *   int3                  (0xCC) */
static const unsigned char g_stager_template[] = {
    0x48, 0x83, 0xEC, 0x28,
    0x48, 0xBF, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
    0x48, 0x31, 0xF6,
    0x48, 0xBA, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22,
    0x48, 0x31, 0xC9,
    0x48, 0xB8, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33,
    0xFF, 0xD0,
    0xCC,
};

int shellui_inject_once(ShelluiInjectState *st) {
    if (!st) return -1;
    /* NÃO saltar por "ready" existente: o marcador em /data sobrevive ao
     * reboot, logo num arranque novo (ShellUI sem módulo) ele mente. A
     * injeção corre uma vez, no arranque, antes de haver vídeo — por isso
     * seguimos sempre em frente: clear_markers (abaixo) limpa o marcador
     * velho e injetamos de fresco o módulo DESTA build. */
    if (st->consecutive_failures >= SHELLUI_INJECT_MAX_FAILURES) {
        snprintf(st->last_error, sizeof(st->last_error),
                 "guarda anti-crash: %d falhas seguidas, sem retry",
                 SHELLUI_INJECT_MAX_FAILURES);
        log_msg("[shellui-inject] %s", st->last_error);
        return -1;
    }
    if (shellui_module_embedded_len == 0) {
        snprintf(st->last_error, sizeof(st->last_error),
                 "sem modulo embutido (shellui_module_embedded.h em falta)");
        log_msg("[shellui-inject] %s", st->last_error);
        st->consecutive_failures++;
        return -1;
    }
    st->attempts++;

    /* Limpar marcadores (ready/_failed) de tentativas anteriores, para o
     * resultado desta injecao ser lido de fresco. */
    shellui_inject_clear_markers();

    int pid = ps5_find_pid("SceShellUI");
    st->shellui_pid = pid;
    if (pid <= 0) {
        snprintf(st->last_error, sizeof(st->last_error),
                 "SceShellUI nao encontrado");
        st->consecutive_failures++;
        return -1;
    }
    log_msg("[shellui-inject] tentativa %d: SceShellUI PID %d (passo 1: "
            "processo-alvo encontrado)", st->attempts, pid);

    /* Marcador de tentativa (para o diagnóstico na consola). */
    char claim_path[256];
    snprintf(claim_path, sizeof(claim_path),
             "%s/claim_%d", SHELLUI_IPC_CLAIM_DIR, pid);
    mkdir(SHELLUI_IPC_CLAIM_DIR, 0777);
    FILE *cf = fopen(claim_path, "w");
    if (cf) {
        fprintf(cf, "sublayer shellui inject attempt %d\n", st->attempts);
        fclose(cf);
    }

    /* Nunca tocar no authid do ALVO (SceShellUI) — eleva-se o NOSSO
     * processo, temporariamente, para ter permissao de ptrace. Se a
     * elevacao falhar, nem vale a pena tentar o attach: ia falhar com
     * EPERM na mesma. */
    if (self_elevate_for_ptrace() != 0) {
        snprintf(st->last_error, sizeof(st->last_error),
                 "elevacao de credenciais do proprio processo falhou");
        st->consecutive_failures++;
        log_msg("[shellui-inject] falhou: %s", st->last_error);
        return -1;
    }
    int attached = 0;
    intptr_t remote_pthread_create = 0;
    intptr_t mod_base = 0, stager_addr = 0, aux_base = 0, thread_addr = 0;
    size_t mod_span = 0;
    int rc = -1;

    /* Passo 2: ptrace attach — com GARANTIA DE RETOMA (correção do
     * kernel panic de 27 dez 2026, 23h40).
     *
     * O que o log do 6.º teste provou (23:37:18–23:38:39): a 1.ª
     * tentativa falhou (errno 2) e as duas seguintes falharam com
     * errno 17 (EEXIST — o alvo já está traced). Ou seja, o 1.º
     * attach parou o SceShellUI apesar de devolver erro — e o código
     * antigo, nesse caminho, fazia `goto out` com attached==0, sem
     * PT_DETACH: o ShellUI ficou parado (imagem congelada,
     * interface sem responder) até o payload sair, altura em que o
     * kernel fez detach automático e o vídeo retomou. O áudio (outro
     * processo) e o loop do payload continuaram — por isso a 8081
     * seguia a ler as legendas em background.
     *
     * Regras novas, todas neste bloco:
     *  - errno é capturado LOGO a seguir a cada chamada (o log
     *    antigo lia errno depois de várias chamadas, por isso o
     *    valor 2 não é atribuível com fiabilidade a nenhuma delas);
     *  - se o attach falhar com EEXIST, tenta-se um detach de
     *    recuperação e mais um attach: se fomos nós a deixar o alvo
     *    traced, o detach liberta-o; se o tracer for outro processo,
     *    o detach falha sem efeitos (só o tracer pode fazer detach);
     *  - em QUALQUER falha de attach, faz-se sempre um detach de
     *    recurso: se algum attach parou o alvo apesar do erro, o
     *    detach retoma-o; se não somos o tracer, falha sem efeitos.
     *    NUNCA se sai daqui com o alvo parado por nós. */
    int aerr = 0;
    if (sys_ptrace(PT_ATTACH, pid, NULL, 0) == 0) {
        attached = 1;
        log_msg("[shellui-inject] passo 2a: ptrace attach ok (PID %d)", pid);
    } else {
        aerr = errno;
        log_msg("[shellui-inject] passo 2a: attach #1 falhou (errno %d)",
                aerr);
        /* O proprio processo ja foi elevado acima (self_elevate_for_
         * ptrace), antes da 1a tentativa. Se mesmo assim falhou, uma
         * repeticao imediata raramente ajuda — mas o 1o attach, sob
         * ptrace, pode ter deixado algum estado transitorio; tenta-se
         * mais uma vez antes de desistir. NUNCA mexer no authid do
         * ALVO aqui (era o bug: estavamos a elevar o SceShellUI em vez
         * do nosso proprio processo). */
        if (sys_ptrace(PT_ATTACH, pid, NULL, 0) == 0) {
            attached = 1;
            log_msg("[shellui-inject] passo 2a: attach ok na 2a "
                    "tentativa (PID %d)", pid);
        } else {
            aerr = errno;
            log_msg("[shellui-inject] passo 2a: attach #2 falhou "
                    "(errno %d)", aerr);
        }
    }
    if (!attached && aerr == EEXIST) {
        log_msg("[shellui-inject] EEXIST: alvo ja traced — detach de "
                "recuperacao e nova tentativa de attach");
        sys_ptrace(PT_DETACH, pid, NULL, 0);
        if (sys_ptrace(PT_ATTACH, pid, NULL, 0) == 0) {
            attached = 1;
            log_msg("[shellui-inject] passo 2a: attach ok apos detach "
                    "de recuperacao (PID %d)", pid);
        } else {
            aerr = errno;
            log_msg("[shellui-inject] attach apos detach falhou "
                    "(errno %d)", aerr);
        }
    }
    if (!attached) {
        /* Detach de recurso, sempre: retoma o alvo se algum attach
         * o parou apesar do erro; sem efeitos se não somos o tracer. */
        sys_ptrace(PT_DETACH, pid, NULL, 0);
        snprintf(st->last_error, sizeof(st->last_error),
                 "ptrace attach ao SceShellUI falhou (errno %d)", aerr);
        goto out;
    }
    {
        /* Esperar pelo stop do alvo, COM TIMEOUT (2 s): um alvo que
         * nunca pára não pode encravar o loop principal. Em caso de
         * timeout, o `out:` faz detach e o alvo é retomado. */
        int status = 0, waited = 0, stopped = 0;
        while (waited < 20) {
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid && WIFSTOPPED(status)) { stopped = 1; break; }
            if (w < 0) break;
            usleep(100 * 1000);
            waited++;
        }
        if (!stopped) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "waitpid apos attach: alvo nao parou em 2 s");
            goto out;
        }
        log_msg("[shellui-inject] passo 2: ptrace attach ok, processo "
                "parado (PID %d)", pid);
    }

    /* 28 dez 2026: DESLIGAR o rastreio de syscalls e outros eventos
     * opcionais. Diagnóstico (PT_LWPINFO) mostrou que o stager parava
     * com flags=0x8 = PL_FLAG_SCX (saída de syscall): o SceShellUI (ou
     * o kstuff) tem o rastreio de syscalls ligado, por isso cada
     * PT_CONTINUE parava DENTRO do pthread_create (a cada syscall) em
     * vez de correr até ao int3 — o que impedia a thread do módulo de
     * arrancar. Pôr a máscara de eventos a 0 faz o PT_CONTINUE correr
     * livre entre breakpoints. */
    {
        int evmask = 0;
        if (sys_ptrace(PT_SET_EVENT_MASK, pid, (void *)&evmask,
                       (int)sizeof(evmask)) != 0) {
            log_msg("[shellui-inject] aviso: PT_SET_EVENT_MASK(0) falhou "
                    "(errno %d); a continuar mesmo assim", errno);
        } else {
            log_msg("[shellui-inject] passo 2c: rastreio de syscalls "
                    "desligado (event mask = 0)");
        }
    }

    /* 29 dez 2026 (endurecimento): o diagnóstico que listava aqui TODAS
     * as bibliotecas carregadas no SceShellUI (kernel_get_proc +
     * kernel_copyout em cadeia) já cumpriu o seu papel — os nomes
     * (libkernel_sys.sprx, libmonosgen-2.0.sprx, etc.) estão
     * confirmados — e foi removido: era só ruído no log a cada
     * injeção e, mais importante, prolongava sem necessidade o tempo
     * com o SceShellUI parado por ptrace (mais sysctl/copyout = mais
     * tempo parado = mais janela para uma falha ou instabilidade).
     *
     * 28 dez 2026: a reserva de memória deixou de usar malloc remoto
     * (passava a usar heap sem páginas físicas, que não dava para
     * preencher) — agora usa mmap ANÓNIMO remoto via pt_mmap, por isso
     * já não é preciso resolver malloc. Só pthread_create (para o
     * stager) é preciso resolver; vem de libkernel_sys.sprx (confirmado
     * a funcionar), com libkernel.sprx como último recurso. O getpid
     * (para pt_syscall/mmap) é resolvido dentro de pt_syscall. */
    remote_pthread_create =
        pt_resolve_nid(pid, "libkernel_sys.sprx", "pthread_create");
    if (!remote_pthread_create) {
        log_msg("[shellui-inject] libkernel_sys.sprx nao deu "
                "pthread_create; a tentar libkernel.sprx (fallback)");
        remote_pthread_create =
            pt_resolve_nid(pid, "libkernel.sprx", "pthread_create");
    }
    if (!remote_pthread_create) {
        snprintf(st->last_error, sizeof(st->last_error),
                 "pthread_create nao resolvido no alvo "
                 "(libkernel_sys.sprx, com fallback libkernel.sprx)");
        goto out;
    }
    log_msg("[shellui-inject] passo 3: pthread_create=0x%lx resolvido no alvo",
            (unsigned long)remote_pthread_create);

    /* Reservar e preencher memória no alvo com mmap ANÓNIMO remoto +
     * PT_IO, não com malloc + kernel_proc_copyin:
     *  - malloc devolvia heap sem páginas físicas (demand paging), que
     *    o kernel_proc_copyin não conseguia preencher ("copyin do
     *    segmento 0 falhou");
     *  - mmap dá páginas limpas e alinhadas, e PT_IO (proc_rwmem do
     *    kernel) faz page-fault de cada página antes de escrever.
     * É o mesmo que a referência (libonion_elfldr) faz para injetar
     * neste mesmo processo. */
#define SUBOV_TRUNC_PG(x) ((uintptr_t)(x) & ~(uintptr_t)0xFFF)
#define SUBOV_ROUND_PG(x) (((uintptr_t)(x) + 0xFFF) & ~(uintptr_t)0xFFF)
    {
        const unsigned char *elf = shellui_module_embedded;
        if (shellui_module_embedded_len < (unsigned int)sizeof(Elf64_Ehdr) ||
            memcmp(elf, ELFMAG, SELFMAG) != 0) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "ELF do modulo invalido");
            goto out;
        }
        const Elf64_Ehdr *eh = (const Elf64_Ehdr *)elf;
        const Elf64_Phdr *ph = (const Elf64_Phdr *)(elf + eh->e_phoff);

        /* Extensão de endereços virtuais dos PT_LOAD. */
        uintptr_t min_v = (uintptr_t)-1, max_v = 0;
        for (int i = 0; i < eh->e_phnum; i++) {
            if (ph[i].p_type != PT_LOAD) continue;
            if ((uintptr_t)ph[i].p_vaddr < min_v) min_v = ph[i].p_vaddr;
            if ((uintptr_t)(ph[i].p_vaddr + ph[i].p_memsz) > max_v)
                max_v = ph[i].p_vaddr + ph[i].p_memsz;
        }
        if (min_v == (uintptr_t)-1) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "ELF do modulo sem segmentos PT_LOAD");
            goto out;
        }
        min_v = SUBOV_TRUNC_PG(min_v);
        max_v = SUBOV_ROUND_PG(max_v);
        mod_span = (size_t)(max_v - min_v);

        /* 1) Região do módulo: mmap RW; marca-se executável por segmento
         *    só depois de preenchida. */
        mod_base = pt_mmap(pid, mod_span, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS);
        if (mod_base == -1 || mod_base == 0) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "mmap remoto do modulo falhou (span 0x%lx)",
                     (unsigned long)mod_span);
            mod_base = 0;
            goto out;
        }
        intptr_t load_bias = mod_base - (intptr_t)min_v;
        log_msg("[shellui-inject] passo 4: mmap do modulo ok, base 0x%lx "
                "(span 0x%lx)", (unsigned long)mod_base,
                (unsigned long)mod_span);

        /* 2) Espelho local: carregar PT_LOAD + aplicar relocações
         *    RELATIVE localmente, depois copiar tudo de uma vez. */
        unsigned char *mirror = calloc(1, mod_span);
        if (!mirror) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "sem memoria para espelho do modulo");
            goto out;
        }
        for (int i = 0; i < eh->e_phnum; i++) {
            if (ph[i].p_type != PT_LOAD) continue;
            memcpy(mirror + (ph[i].p_vaddr - min_v),
                   elf + ph[i].p_offset, ph[i].p_filesz);
            /* o resto (bss) já está a zero por causa do calloc. */
        }
        for (int i = 0; i < eh->e_phnum; i++) {
            if (ph[i].p_type != PT_DYNAMIC) continue;
            const Elf64_Dyn *dyn = (const Elf64_Dyn *)(elf + ph[i].p_offset);
            size_t ndyn = ph[i].p_filesz / sizeof(Elf64_Dyn);
            uintptr_t rela = 0, symtab = 0, strtab = 0;
            size_t rela_sz = 0;
            for (size_t j = 0; j < ndyn; j++) {
                switch (dyn[j].d_tag) {
                case DT_RELA:   rela    = (uintptr_t)dyn[j].d_un.d_ptr; break;
                case DT_RELASZ: rela_sz = (size_t)dyn[j].d_un.d_val;    break;
                case DT_SYMTAB: symtab  = (uintptr_t)dyn[j].d_un.d_ptr; break;
                case DT_STRTAB: strtab  = (uintptr_t)dyn[j].d_un.d_ptr; break;
                }
            }
            if (!rela || !rela_sz) continue;

            /* .dynsym/.dynstr no espelho (mesmo mapeamento vaddr-min_v). */
            const Elf64_Sym *syms = symtab
                ? (const Elf64_Sym *)(mirror + (symtab - min_v)) : NULL;
            const char *strs = strtab
                ? (const char *)(mirror + (strtab - min_v)) : NULL;

            /* Bibliotecas do alvo onde procurar os imports do módulo
             * (libc, kernel, net). O módulo tem 22 GLOB_DAT por resolver
             * (memset, memcpy, snprintf, fopen, sleep, ...) — o entry
             * próprio (-Wl,-e) salta o crt que normalmente os resolvia,
             * por isso TEMOS de os resolver aqui. Sem isto, a 1ª chamada
             * (memset no início de shellui_module_main) salta por uma
             * entrada GOT a zero e REBENTA o SceShellUI (crash da consola,
             * visto no teste 59cb2967). */
            static const char *cand[] = {
                "libSceLibcInternal.sprx", "libkernel_web.sprx",
                "libSceNet.sprx", "libkernel_sys.sprx", "libkernel.sprx",
                /* As funções do Mono que o módulo importa vivem aqui: o
                 * injetor resolve-as por GLOB_DAT (o módulo não consegue
                 * resolvê-las sozinho). */
                "libmonosgen-2.0.sprx"
            };
            const int ncand = (int)(sizeof(cand) / sizeof(cand[0]));
            uint32_t cand_h[8];
            int cand_ok[8];
            for (int c = 0; c < ncand; c++) {
                cand_h[c] = 0;
                cand_ok[c] = (kernel_dynlib_handle(pid, cand[c], &cand_h[c]) == 0);
            }

            /* Índice de libmonosgen no array cand[] (os símbolos mono_*
             * só vivem lá). */
            int monosgen_idx = -1;
            for (int c = 0; c < ncand; c++) {
                if (strstr(cand[c], "monosgen")) { monosgen_idx = c; break; }
            }

            size_t n = rela_sz / sizeof(Elf64_Rela);
            int imp_ok = 0, imp_fail = 0;
            for (size_t j = 0; j < n; j++) {
                const Elf64_Rela *r = (const Elf64_Rela *)
                    (mirror + (rela - min_v) + j * sizeof(Elf64_Rela));
                uint32_t type = (uint32_t)ELF64_R_TYPE(r->r_info);
                uint64_t val = 0;
                if (type == 8) { /* R_X86_64_RELATIVE */
                    val = (uint64_t)(load_bias + (intptr_t)r->r_addend);
                } else if (type == 6 || type == 7) {
                    /* R_X86_64_GLOB_DAT / JUMP_SLOT: símbolo. */
                    uint32_t si = (uint32_t)(r->r_info >> 32);
                    if (!syms || !strs) continue;
                    const Elf64_Sym *s = &syms[si];
                    if (s->st_shndx != 0) {
                        /* definido no próprio módulo */
                        val = (uint64_t)(load_bias + (intptr_t)s->st_value
                                         + (intptr_t)r->r_addend);
                    } else {
                        const char *name = strs + s->st_name;
                        /* Símbolo sem nome (índice 0/STN_UNDEF, ou símbolo
                         * fraco que o lld deixou por causa de
                         * --unresolved-symbols=ignore-all): não é um import
                         * real — deixar a 0 (é o que um UND fraco vale) e
                         * NÃO contar como falha, senão abortava a injeção à
                         * toa. */
                        if (!name || name[0] == '\0') {
                            continue;
                        }
                        char nid[12];
                        nid_encode(name, nid);
                        /* Um símbolo mono_* só pode vir de libmonosgen. Se o
                         * deixarmos resolver contra libc/kernel primeiro, um
                         * NID que por acaso devolva um endereço != 0 numa
                         * dessas libs dá-nos a função ERRADA — e chamá-la
                         * REBENTA (foi o que aconteceu a runtime_object_init:
                         * crash em "bw: runtime_object_init", apesar de
                         * object_new/property_set_value/runtime_invoke, que
                         * vêm da mesma lib, funcionarem). Daí: mono_* só em
                         * libmonosgen; e os restantes NUNCA em libmonosgen. */
                        int is_mono = (strncmp(name, "mono_", 5) == 0);
                        int matched_cand = -1;
                        for (int c = 0; c < ncand && !val; c++) {
                            if (!cand_ok[c]) continue;
                            int is_monosgen = (c == monosgen_idx);
                            if (is_mono && !is_monosgen) continue;
                            if (!is_mono && is_monosgen) continue;
                            intptr_t a = kernel_dynlib_resolve(pid, cand_h[c], nid);
                            if (a) { val = (uint64_t)a; matched_cand = c; }
                        }
                        if (!val) {
                            log_msg("[shellui-inject] import NAO resolvido: "
                                    "\"%s\"", name);
                            imp_fail++;
                        } else {
                            if (is_mono)
                                log_msg("[shellui-inject] resolv mono \"%s\" -> "
                                        "0x%lx (cand %d=%s)", name,
                                        (long)val, matched_cand,
                                        matched_cand >= 0 ? cand[matched_cand]
                                                          : "?");
                            imp_ok++;
                        }
                    }
                } else {
                    continue; /* outros tipos: ignorar */
                }
                if (val)
                    memcpy(mirror + (r->r_offset - min_v), &val, sizeof(val));
            }
            log_msg("[shellui-inject] passo 5a: imports do modulo: %d "
                    "resolvidos, %d por resolver", imp_ok, imp_fail);
            if (imp_fail > 0) {
                /* ABORTAR antes de correr o stager: um módulo com imports
                 * a zero rebentaria a consola. Melhor falhar limpo. */
                free(mirror);
                snprintf(st->last_error, sizeof(st->last_error),
                         "%d import(s) do modulo por resolver — abortado "
                         "antes de correr (evita crash da consola)", imp_fail);
                goto out;
            }
        }

        /* 3) Copiar o espelho inteiro para o alvo via PT_IO (faz
         *    page-fault das páginas anónimas por preencher). */
        if (pt_copyin(pid, mirror, mod_base, mod_span) != 0) {
            free(mirror);
            snprintf(st->last_error, sizeof(st->last_error),
                     "pt_copyin do modulo falhou (errno %d)", errno);
            goto out;
        }
        free(mirror);

        /* 4) Proteção por segmento. O exec TEM de passar pelo kernel
         *    (kernel_mprotect): em usermode o PROT_EXEC é recusado
         *    (restrição JIT do PS5). */
        for (int i = 0; i < eh->e_phnum; i++) {
            if (ph[i].p_type != PT_LOAD || ph[i].p_memsz == 0) continue;
            int prot = 0;
            if (ph[i].p_flags & PF_R) prot |= PROT_READ;
            if (ph[i].p_flags & PF_W) prot |= PROT_WRITE;
            if (ph[i].p_flags & PF_X) prot |= PROT_EXEC;
            intptr_t seg_pg = load_bias + (intptr_t)SUBOV_TRUNC_PG(ph[i].p_vaddr);
            size_t seg_len = (size_t)(SUBOV_ROUND_PG(ph[i].p_vaddr + ph[i].p_memsz)
                                      - SUBOV_TRUNC_PG(ph[i].p_vaddr));
            if (kernel_mprotect(pid, seg_pg, seg_len, prot) != 0) {
                snprintf(st->last_error, sizeof(st->last_error),
                         "kernel_mprotect do segmento %d falhou (errno %d)",
                         i, errno);
                goto out;
            }
        }

        uint64_t entry = (uint64_t)(load_bias + (intptr_t)eh->e_entry);
        log_msg("[shellui-inject] passo 5: ELF do modulo carregado via "
                "mmap+PT_IO, entry 0x%lx", (unsigned long)entry);

        /* 5) Página auxiliar (2 páginas RW): página 0 = stager (depois
         *    marcada executável), página 1 = slot do pthread_t (fica RW,
         *    pthread_create escreve lá o id da thread). */
        aux_base = pt_mmap(pid, 0x2000, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS);
        if (aux_base == -1 || aux_base == 0) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "mmap remoto do stager falhou");
            aux_base = 0;
            goto out;
        }
        stager_addr = aux_base;
        thread_addr = aux_base + 0x1000;

        /* Stager: pthread_create(thread_addr, NULL, entry, NULL); int3. */
        unsigned char stager[sizeof(g_stager_template)];
        memcpy(stager, g_stager_template, sizeof(stager));
        memcpy(stager + 6, &thread_addr, 8);
        memcpy(stager + 19, &entry, 8);
        memcpy(stager + 32, &remote_pthread_create, 8);
        if (pt_copyin(pid, stager, stager_addr, sizeof(stager)) != 0) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "pt_copyin do stager falhou (errno %d)", errno);
            goto out;
        }
        /* Página 0 (stager) RWX (como no AniketosHEN); página 1
         * (thread_addr) fica RW. */
        if (kernel_mprotect(pid, stager_addr, 0x1000,
                            PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "kernel_mprotect do stager falhou (errno %d)", errno);
            goto out;
        }

        log_msg("[shellui-inject] passo 6: stager em 0x%lx; a correr "
                "(pthread_create do modulo)", (unsigned long)stager_addr);
        /* Correr o stager com PT_CONTINUE e esperar pelo int3 final. O
         * int3 está na NOSSA página executável, por isso PT_CONTINUE
         * pára mesmo nele. */
        long sret = pt_run_stager(pid, stager_addr);
        if (sret == -1) {
            snprintf(st->last_error, sizeof(st->last_error),
                     "stager remoto falhou (ver pt_run_stager no log)");
            goto out;
        }
        if (sret == PT_STAGER_TIMEOUT) {
            /* Sem int3 confirmado, mas a thread do módulo pode ter
             * arrancado. Seguimos para detach + espera pelo ready: se o
             * módulo sinalizar ready, a injeção vale; senão, falha-se
             * limpo mais abaixo (o alvo foi retomado, host intacto). */
            log_msg("[shellui-inject] passo 6: stager sem int3 confirmado; a "
                    "verificar na mesma se o modulo arranca (ready)");
        } else {
            log_msg("[shellui-inject] passo 6: stager terminou no int3 "
                    "(pthread_create devolveu %ld)", sret);
        }

        /* DETACH ANTES DA ESPERA PELO READY (correção do kernel panic
         * de 27 dez 2026, 23h40): o módulo só arranca e escreve o ready
         * com o alvo A CORRER. O detach é imediato a seguir ao stager; a
         * espera pelo ready corre com o alvo retomado. O `out:` já não
         * volta a fazer detach (attached fica a 0). */
        if (attached) {
            sys_ptrace(PT_DETACH, pid, NULL, 0);
            attached = 0;
            log_msg("[shellui-inject] passo 6b: detach apos stager; "
                    "alvo retomado, a aguardar ready (max 5 s)");
        }
        int waited = 0;
        while (waited < 50 && !shellui_inject_ready()) {
            usleep(100 * 1000);
            waited++;
        }
        if (!shellui_inject_ready()) {
            /* A thread foi criada (pthread_create devolveu 0 no int3) mas
             * não escreveu o ready. Ler o marcador _failed que o módulo
             * escreve em qualquer erro interno (mono/cena/widgets/hook)
             * para saber ONDE falhou dentro do SceShellUI. */
            shellui_inject_log_failed_marker();
            snprintf(st->last_error, sizeof(st->last_error),
                     "modulo nao sinalizou ready em 5 s");
            goto out;
        }
        log_msg("[shellui-inject] passo 7: modulo sinalizou ready apos "
                "%d x 100 ms", waited);
        /* Diagnóstico por-propriedade do build_widgets (0=ok, -1=exceção
         * Mono, -2=objeto não criado). Diz-nos se alguma propriedade
         * (BackgroundColor/Font/TextColor/…) falhou em silêncio. */
        shellui_inject_log_one_marker("_bwdiag", "build_widgets diag (_bwdiag)");
        shellui_inject_log_one_marker("_scenes", "cenas (_scenes)");
        rc = 0;
    }
#undef SUBOV_TRUNC_PG
#undef SUBOV_ROUND_PG

out:
    /* Em caso de falha com o alvo ainda parado (attached), libertar a
     * memória que já reservámos no SceShellUI — senão cada tentativa do
     * watchdog (1x/seg) deixava lá regiões penduradas. Só é possível com
     * o alvo parado; se já morreu, pt_munmap falha sem efeito. */
    if (rc != 0 && attached) {
        if (aux_base) pt_munmap(pid, aux_base, 0x2000);
        if (mod_base && mod_span) pt_munmap(pid, mod_base, mod_span);
    }
    if (attached) {
        sys_ptrace(PT_DETACH, pid, NULL, 0);
    }
    /* A elevacao de credenciais e sempre do NOSSO processo, nunca do
     * alvo — repor sempre aqui, com sucesso ou falha. */
    self_restore_after_ptrace();
    if (rc == 0) {
        st->injected = 1;
        st->consecutive_failures = 0;
        snprintf(st->last_error, sizeof(st->last_error), "ok");
        log_msg("[shellui-inject] modulo injetado no SceShellUI (PID %d)",
                pid);
    } else {
        st->consecutive_failures++;
        log_msg("[shellui-inject] falhou: %s", st->last_error);
    }
    return rc;
}
#endif /* SUBLAYER_PS5 */
