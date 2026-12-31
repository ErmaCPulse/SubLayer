/* GPL-3.0. A tecnica (param.json com deeplinkUri + registo pela
 * libSceAppInstUtil) e a usada pelo ps5-payload-dev/websrv e pelo
 * itsPLK/ps5-payload-manager (GPL-3.0). */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "home_icon.h"
#include "home_bg.h"
#include "home_icon_png.h"
#include "log.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

int home_icon_param_json(int port, char *out, size_t n) {
    int w = snprintf(out, n,
        "{\n"
        "  \"titleId\": \"" HOME_ICON_TITLE_ID "\",\n"
        "  \"applicationCategoryType\": 65536,\n"
        "  \"deeplinkUri\": \"http://127.0.0.1:%d/\",\n"
        "  \"localizedParameters\": {\n"
        "    \"defaultLanguage\": \"en-US\",\n"
        "    \"en-US\": { \"titleName\": \"SubLayer\" }\n"
        "  }\n"
        "}\n", port);
    return (w < 0 || (size_t)w >= n) ? -1 : w;
}

static uint32_t fnv(uint32_t h, const void *data, size_t n) {
    const unsigned char *p = data;
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

static int file_equals(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const unsigned char *p = data;
    unsigned char buf[4096];
    size_t off = 0, r;
    int same = 1;
    while (same && (r = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (r > n - off || memcmp(buf, p + off, r)) same = 0;
        else off += r;
    }
    fclose(f);
    return same && off == n;
}

static int write_file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int ok = fwrite(data, 1, n, f) == n;
    if (fclose(f) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int make_dir(const char *path) {
    return (mkdir(path, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

/* Imagens na pasta que o ecra inicial le; so se o registo a criou. */
/* O instalador pode criar a pasta depois de o registo ja ter devolvido. */
static void wait_for_dir(const char *path) {
#ifdef SUBLAYER_PS5
    struct stat st;
    struct timespec ts = {0, 100000000L};
    for (int i = 0; i < 30 && stat(path, &st) != 0; i++) nanosleep(&ts, 0);
#else
    (void)path;
#endif
}

static void copy_to_meta(const char *meta_parent, const unsigned char *bg,
                         size_t bg_len) {
    char path[320];
    struct stat st;
    if (!meta_parent) return;
    snprintf(path, sizeof(path), "%s" HOME_ICON_TITLE_ID, meta_parent);
    wait_for_dir(path);
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        log_msg("[icone] sem %s; nada a copiar", path);
        return;
    }
    static const char *names[] = {"icon0.png", "pic0.dds", "pic1.dds"};
    for (int i = 0; i < 3; i++) {
        const unsigned char *data = i ? bg : home_icon_png;
        size_t n = i ? bg_len : home_icon_png_len;
        if (!data) continue;
        snprintf(path, sizeof(path), "%s" HOME_ICON_TITLE_ID "/%s", meta_parent, names[i]);
        if (write_file(path, data, n) != 0)
            log_msg("[icone] AVISO: nao consegui escrever %s (errno %d)", path, errno);
    }
}

int home_icon_install(const char *app_parent, const char *meta_parent,
                      const char *state_path, int port,
                      const unsigned char *bg, size_t bg_len,
                      HomeIconRegister reg) {
    char param[512], dir[256], sys[288], param_path[320], icon_path[320];
    char pic0_path[320], pic1_path[320];
    int len = home_icon_param_json(port, param, sizeof(param));
    if (len < 0) return HOME_ICON_FAILED;
    snprintf(dir, sizeof(dir), "%s" HOME_ICON_TITLE_ID, app_parent);
    snprintf(sys, sizeof(sys), "%s/sce_sys", dir);
    snprintf(param_path, sizeof(param_path), "%s/param.json", sys);
    snprintf(icon_path, sizeof(icon_path), "%s/icon0.png", sys);

    snprintf(pic0_path, sizeof(pic0_path), "%s/pic0.dds", sys);
    snprintf(pic1_path, sizeof(pic1_path), "%s/pic1.dds", sys);

    uint32_t h = fnv(fnv(2166136261u, param, (size_t)len), home_icon_png,
                     home_icon_png_len);
    if (bg) h = fnv(h, bg, bg_len);
    char ok[32], pending[32];
    snprintf(ok, sizeof(ok), "ok %08x", (unsigned)h);
    snprintf(pending, sizeof(pending), "pending %08x", (unsigned)h);

    if (file_equals(state_path, ok, strlen(ok)) &&
        file_equals(param_path, param, (size_t)len) &&
        file_equals(icon_path, home_icon_png, home_icon_png_len) &&
        (!bg || (file_equals(pic0_path, bg, bg_len) &&
                 file_equals(pic1_path, bg, bg_len))))
        return HOME_ICON_UNCHANGED;
    if (file_equals(state_path, pending, strlen(pending)))
        return HOME_ICON_SKIPPED;

    /* a 0.6b de ensaio deixou PNG que o ecra inicial ignora */
    for (int i = 0; i < 2; i++) {
        char old[320];
        snprintf(old, sizeof(old), "%s/pic%d.png", sys, i);
        remove(old);
    }
    if (write_file(state_path, pending, strlen(pending)) != 0)
        return HOME_ICON_FAILED; /* sem registo do estado, nao arriscar */
    if (make_dir(dir) != 0 || make_dir(sys) != 0 ||
        write_file(param_path, param, (size_t)len) != 0 ||
        write_file(icon_path, home_icon_png, home_icon_png_len) != 0 ||
        (bg && (write_file(pic0_path, bg, bg_len) != 0 ||
                write_file(pic1_path, bg, bg_len) != 0))) {
        log_msg("[icone] nao consegui escrever em %s (errno %d)", dir, errno);
        remove(state_path);
        return HOME_ICON_FAILED;
    }
    int rc = reg(HOME_ICON_TITLE_ID, app_parent);
    if (rc != 0) {
        log_msg("[icone] registo devolveu 0x%08x", (unsigned)rc);
        remove(state_path);
        return HOME_ICON_FAILED;
    }
    copy_to_meta(meta_parent, bg, bg_len);
    write_file(state_path, ok, strlen(ok));
    return HOME_ICON_INSTALLED;
}

#ifdef SUBLAYER_PS5
#include <ps5/kernel.h>

int sceAppInstUtilInitialize(void);
int sceAppInstUtilAppInstallAll(void *);

/* Authid com acesso ao instalador de apps (o mesmo do websrv). So
 * durante o registo; o original e reposto a seguir. */
#define APPINST_AUTHID 0x4801000000000013ULL
#define STATE_PATH "/data/SubLayer/home_icon.state"

static int register_title(const char *title_id, const char *app_parent) {
    int (*title_dir)(const char *, const char *, void *) = 0;
    uint32_t handle;
    pid_t self = getpid();
    uint64_t saved = kernel_get_ucred_authid(self);
    if (!saved || kernel_set_ucred_authid(self, APPINST_AUTHID) != 0)
        return -1;
    int rc = sceAppInstUtilInitialize();
    if (rc == 0) {
        if (!kernel_dynlib_handle(-1, "libSceAppInstUtil.sprx", &handle))
            title_dir = (void *)kernel_dynlib_resolve(-1, handle, "Wudg3Xe3heE");
        rc = title_dir ? title_dir(title_id, app_parent, 0)
                       : sceAppInstUtilAppInstallAll(0);
    } else {
        log_msg("[icone] sceAppInstUtilInitialize: 0x%08x", (unsigned)rc);
    }
    if (kernel_set_ucred_authid(self, saved) != 0)
        log_msg("[icone] AVISO: nao consegui repor o authid");
    return rc;
}

void home_icon_install_ps5(int port, const char *menu_url) {
    unsigned char *bg = 0;
    size_t bg_len = 0;
    if (home_bg_dds(menu_url, &bg, &bg_len) != 0) {
        log_msg("[icone] nao consegui gerar o fundo; segue so o icone");
        bg = 0;
        bg_len = 0;
    } else {
        log_msg("[icone] fundo 4K DDS gerado (%u bytes, %s)", (unsigned)bg_len,
                menu_url && menu_url[0] ? "com QR" : "sem rede, sem QR");
    }
    log_msg("[icone] a verificar o atalho no ecra inicial");
    switch (home_icon_install("/user/app/", "/user/appmeta/", STATE_PATH, port,
                              bg, bg_len, register_title)) {
    case HOME_ICON_INSTALLED: log_msg("[icone] atalho SubLayer instalado"); break;
    case HOME_ICON_UNCHANGED: log_msg("[icone] atalho ja instalado"); break;
    case HOME_ICON_SKIPPED:
        log_msg("[icone] a tentativa anterior nao terminou; nao repito. "
                "Para tentar de novo, apaga " STATE_PATH);
        break;
    default:
        log_msg("[icone] atalho nao instalado; o menu continua no browser");
    }
    free(bg);
}
#endif
