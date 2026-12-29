#ifndef SUBLAYER_PS5_PROC_H
#define SUBLAYER_PS5_PROC_H

/* Acesso a outros processos na PS5 — primitivos verificáveis do
 * ps5-payload-sdk e do FreeBSD (não há nada inventado aqui):
 *
 *  - listar processos: sysctl {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0},
 *    como no exemplo "ps" do SDK (samples/ps/main.c): itera-se
 *    struct kinfo_proc e compara-se ki_comm. A constante
 *    KERN_PROC_PROC e a struct estão em <sys/sysctl.h> / <sys/user.h>
 *    do SDK.
 *  - mapas de memória: sysctl {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid},
 *    struct kinfo_vmentry (SDK, <sys/user.h>), com kve_start/kve_end/
 *    kve_protection/kve_path. KERN_PROC_VMMAP = 32 no SDK.
 *  - ler memória de outro processo: mdbg_copyout() de <ps5/mdbg.h> do
 *    SDK, usado no exemplo test_privileges (samples/test_privileges/
 *    main.c) para ler a memória do SceRedisServer. Só leitura — este
 *    projeto nunca escreve na memória de outro processo.
 *
 * No host (SUBLAYER_HOST) tudo devolve "não disponível": não há
 * consola, e os testes unitários verificam exatamente isso.
 */

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define PS5_VM_PROT_READ  0x01
#define PS5_VM_PROT_WRITE 0x02
#define PS5_VM_PROT_EXEC  0x04

typedef struct {
    uint64_t start;
    uint64_t end;
    int protection; /* bitmask PS5_VM_PROT_* */
    char path[256];
} Ps5VmEntry;

/* PID do processo com o nome exato em ki_comm (ex.: "SceMediaCoreServer",
 * "SceShellUI"), ou -1 se não existir / não for possível listar. */
int ps5_find_pid(const char *name);

/* Mapas de memória do processo pid (só entradas legíveis, se houver).
 * Devolve nº de entradas (0..max_out), ou -1 em erro. */
int ps5_vmmap(pid_t pid, Ps5VmEntry *out, int max_out);

/* Lê len bytes da memória do processo pid em addr para buf.
 * Devolve 0 se leu tudo, -1 em erro (parcial ou nenhum). Só leitura. */
int ps5_read_mem(pid_t pid, uint64_t addr, void *buf, size_t len);

#endif /* SUBLAYER_PS5_PROC_H */
