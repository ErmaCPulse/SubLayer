/* Importação de .srt da pen USB — ver subs_import.h.
 * Só cópia de ficheiros, sem nenhuma decisão sobre qual é a
 * legenda "certa": a ativa continua a ser escolhida pelo nome
 * exato no menu web. */
#include "subs_import.h"

#include "common.h"
#include "log.h"
#include "subs_formats.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int cmp_file(const void *a, const void *b) {
    return strcmp(((const SubsImportFile *)a)->name,
                  ((const SubsImportFile *)b)->name);
}

/* Raízes: na PS5 as pens/discos USB (/mnt/usb0..7) e o armazenamento
 * externo (/mnt/ext0..1); no host, variaveis de ambiente (testes). */
#define MAX_ROOTS 10
static int usb_roots(char roots[MAX_ROOTS][32 + 224]) {
    int n = 0;
#ifdef SUBLAYER_PS5
    for (int i = 0; i < 8; i++) snprintf(roots[n++], 256, "/mnt/usb%d", i);
    for (int i = 0; i < 2; i++) snprintf(roots[n++], 256, "/mnt/ext%d", i);
#else
    const char *e0 = getenv("SUBLAYER_USB0");
    const char *e1 = getenv("SUBLAYER_USB1");
    if (e0 && e0[0]) snprintf(roots[n++], 256, "%s", e0);
    if (e1 && e1[0]) snprintf(roots[n++], 256, "%s", e1);
#endif
    return n;
}

int subs_import_path_allowed(const char *path) {
    if (!path || strstr(path, "/../") || !subs_has_ext(path)) return 0;
    char roots[MAX_ROOTS][256];
    int n = usb_roots(roots);
    for (int i = 0; i < n; i++) {
        size_t l = strlen(roots[i]);
        if (!strncmp(path, roots[i], l) && path[l] == '/') return 1;
    }
    return 0;
}

static int file_size(const char *path, long *size_out) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    *size_out = (long)st.st_size;
    return 0;
}

/* Recursivo com limites: o servidor web corre no mesmo ciclo que as
 * legendas, por isso a procura nao pode demorar.
 *
 * 29 dez 2026: já NÃO se agrupam ficheiros com o mesmo nome (mesmo
 * que de tamanho igual) — cada ficheiro físico na pen/disco conta
 * por si, com o seu caminho completo. Agrupar escondia legendas
 * diferentes com o mesmo nome em pastas diferentes (ex.: duas
 * legendas do mesmo filme em idiomas/fontes diferentes, cada uma na
 * sua pasta) — o utilizador tem de poder escolher qual quer, e o
 * browser já distingue cada entrada pelo caminho (ver index.html,
 * pesquisa por nome). */
static void scan_dir(const char *dir, int depth, int *budget,
                     SubsImportFile *out, int max_out, int *n) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && *n < max_out && *budget > 0) {
        if (e->d_name[0] == '.' || e->d_name[0] == '$' ||
            !strcmp(e->d_name, "System Volume Information"))
            continue;
        (*budget)--;
        char path[SUBS_IMPORT_MAX_PATH];
        if (snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path))
            continue;
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 4)
                scan_dir(path, depth + 1, budget, out, max_out, n);
            continue;
        }
        if (!subs_has_ext(e->d_name)) continue;
        SubsImportFile *f = &out[*n];
        memset(f, 0, sizeof(*f));
        snprintf(f->name, sizeof(f->name), "%s", e->d_name);
        snprintf(f->usb_path, sizeof(f->usb_path), "%s", path);
        f->size = (long)st.st_size;
        (*n)++;
    }
    closedir(d);
}

int subs_import_scan(SubsImportFile *out, int max_out,
                     const char *subs_dir) {
    (void)subs_dir; /* já não decide duplicados; mantido na assinatura
                      * por compatibilidade com quem já chama esta API. */
    if (!out || max_out <= 0) return -1;
    char roots[MAX_ROOTS][256];
    int nroots = usb_roots(roots);
    int n = 0, budget = 4000;
    for (int r = 0; r < nroots; r++)
        scan_dir(roots[r], 0, &budget, out, max_out, &n);
    if (n > 1) qsort(out, (size_t)n, sizeof(out[0]), cmp_file);
    return n;
}

int subs_import_copy_file(const char *usb_path, const char *subs_dir) {
    if (!usb_path || !subs_dir) return -1;
    const char *slash = strrchr(usb_path, '/');
    const char *name = slash ? slash + 1 : usb_path;
    if (!subs_has_ext(name)) return -1;
    long sz = 0;
    if (file_size(usb_path, &sz) != 0) return -1;
    char dst[SUBS_IMPORT_MAX_PATH];
    snprintf(dst, sizeof(dst), "%s/%s", subs_dir, name);
    FILE *in = fopen(usb_path, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    unsigned char buf[8192];
    size_t r;
    int ok = 1;
    while ((r = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, r, out) != r) { ok = 0; break; }
    }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    if (!ok) {
        remove(dst);
        return -1;
    }
    log_msg("[subs] importado da pen: %s (%ld bytes)", name, sz);
    return 0;
}

int subs_import_browse(const char *dir,
                       void (*cb)(void *ctx, const char *name,
                                  const char *path, int is_dir),
                       void *ctx) {
    char roots[MAX_ROOTS][256];
    int n = usb_roots(roots);
    struct stat st;
    if (!dir || !dir[0]) {
        for (int i = 0; i < n; i++) {
            DIR *d = opendir(roots[i]);
            if (!d) continue;
            struct dirent *e;
            int any = 0;
            while (!any && (e = readdir(d)))
                any = e->d_name[0] != '.';
            closedir(d);
            if (any) cb(ctx, roots[i], roots[i], 1);
        }
        return 0;
    }
    int ok = 0;
    for (int i = 0; i < n; i++) {
        size_t l = strlen(roots[i]);
        if (!strncmp(dir, roots[i], l) && (dir[l] == '/' || !dir[l])) ok = 1;
    }
    size_t dl = strlen(dir);
    if (!ok || strstr(dir, "/../") || (dl >= 3 && !strcmp(dir + dl - 3, "/..")))
        return -1;
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int count = 0;
    while ((e = readdir(d)) && count < 500) {
        if (e->d_name[0] == '.' || e->d_name[0] == '$' ||
            !strcmp(e->d_name, "System Volume Information"))
            continue;
        char path[SUBS_IMPORT_MAX_PATH];
        if (snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path))
            continue;
        if (stat(path, &st) != 0) continue;
        int is_dir = S_ISDIR(st.st_mode);
        if (!is_dir && !subs_has_ext(e->d_name)) continue;
        cb(ctx, e->d_name, path, is_dir);
        count++;
    }
    closedir(d);
    return 0;
}
