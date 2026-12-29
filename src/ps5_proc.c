/* Acesso a outros processos na PS5 — ver ps5_proc.h para as fontes
 * verificáveis (exemplos "ps" e "test_privileges" do SDK, headers
 * <sys/sysctl.h> / <sys/user.h> / <ps5/mdbg.h> do SDK).
 *
 * No host, tudo é stub: devolve "não disponível" sem tocar no sistema.
 */
#include "ps5_proc.h"

#include "log.h"
#include <string.h>

#ifdef SUBLAYER_PS5
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/mdbg.h>

int ps5_find_pid(const char *name) {
    if (!name || !name[0]) return -1;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t buf_size = 0;
    if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) != 0 || buf_size == 0)
        return -1;
    void *buf = malloc(buf_size);
    if (!buf) return -1;
    if (sysctl(mib, 4, buf, &buf_size, NULL, 0) != 0) {
        free(buf);
        return -1;
    }
    int pid = -1;
    for (unsigned char *ptr = (unsigned char *)buf;
         ptr < (unsigned char *)buf + buf_size;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)ptr;
        if (ki->ki_structsize <= 0) break;
        ptr += ki->ki_structsize;
        if (strcmp(name, ki->ki_comm) == 0) {
            pid = ki->ki_pid;
            break;
        }
    }
    free(buf);
    return pid;
}

int ps5_vmmap(pid_t pid, Ps5VmEntry *out, int max_out) {
    if (pid <= 0 || !out || max_out <= 0) return -1;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid };
    size_t buf_size = 0;
    if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) != 0 || buf_size == 0)
        return -1;
    void *buf = malloc(buf_size);
    if (!buf) return -1;
    if (sysctl(mib, 4, buf, &buf_size, NULL, 0) != 0) {
        free(buf);
        return -1;
    }
    int n = 0;
    for (unsigned char *ptr = (unsigned char *)buf;
         ptr < (unsigned char *)buf + buf_size && n < max_out;) {
        struct kinfo_vmentry *kve = (struct kinfo_vmentry *)ptr;
        if (kve->kve_structsize <= 0) break;
        ptr += kve->kve_structsize;
        if (!(kve->kve_protection & KVME_PROT_READ)) continue;
        if (kve->kve_end <= kve->kve_start) continue;
        Ps5VmEntry *e = &out[n];
        e->start = kve->kve_start;
        e->end = kve->kve_end;
        e->protection = 0;
        if (kve->kve_protection & KVME_PROT_READ) e->protection |= PS5_VM_PROT_READ;
        if (kve->kve_protection & KVME_PROT_WRITE) e->protection |= PS5_VM_PROT_WRITE;
        if (kve->kve_protection & KVME_PROT_EXEC) e->protection |= PS5_VM_PROT_EXEC;
        snprintf(e->path, sizeof(e->path), "%s", kve->kve_path);
        n++;
    }
    free(buf);
    return n;
}

int ps5_read_mem(pid_t pid, uint64_t addr, void *buf, size_t len) {
    if (pid <= 0 || !addr || !buf || len == 0) return -1;
    /* mdbg_copyout lê em bocados; 32 KiB por chamada é um tamanho
     * seguro para a interface de debug. */
    const size_t chunk = 32 * 1024;
    unsigned char *dst = (unsigned char *)buf;
    size_t done = 0;
    while (done < len) {
        size_t n = len - done < chunk ? len - done : chunk;
        if (mdbg_copyout(pid, (intptr_t)(addr + done), dst + done, n) != 0)
            return -1;
        done += n;
    }
    return 0;
}

#else /* host: sem consola */

int ps5_find_pid(const char *name) {
    (void)name;
    return -1;
}

int ps5_vmmap(pid_t pid, Ps5VmEntry *out, int max_out) {
    (void)pid; (void)out; (void)max_out;
    return -1;
}

int ps5_read_mem(pid_t pid, uint64_t addr, void *buf, size_t len) {
    (void)pid; (void)addr; (void)buf; (void)len;
    return -1;
}

#endif /* SUBLAYER_PS5 */
