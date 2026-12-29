#define _POSIX_C_SOURCE 200809L
#include "datadirs.h"

#include "common.h"
#include "log.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

int datadir_ensure(const char *path) {
    if (!path || !path[0]) {
        errno = EINVAL;
        return -1;
    }
    if (mkdir(path, 0777) == 0) return 0;
    if (errno == EEXIST) {
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) return 0;
        errno = EEXIST;
        return -1;
    }
    return -1;
}

int datadir_ensure_parent(const char *path) {
    if (!path || !path[0]) return 0;
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path) return 0; /* sem pasta-pai, ou raiz */
    char parent[SUBLAYER_MAX_PATH];
    size_t n = (size_t)(slash - path);
    if (n >= sizeof(parent)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(parent, path, n);
    parent[n] = '\0';
    return datadir_ensure(parent);
}

int datadir_ensure_all(const char *config_path, const char *log_path,
                       const char *subs_dir) {
    int fails = 0;
#ifdef SUBLAYER_PS5
    /* Na PS5 os caminhos são fixos (/data/...); os argumentos só
     * servem no host. */
    (void)config_path;
    (void)log_path;
    (void)subs_dir;
    if (datadir_ensure(SUBLAYER_PS5_DATA_DIR) != 0) {
        log_msg("[datadirs] AVISO: nao consegui criar %s: %s (errno %d)",
                SUBLAYER_PS5_DATA_DIR, strerror(errno), errno);
        fails++;
    }
    if (datadir_ensure(SUBLAYER_PS5_SUBS_DIR) != 0) {
        log_msg("[datadirs] AVISO: nao consegui criar %s: %s (errno %d)",
                SUBLAYER_PS5_SUBS_DIR, strerror(errno), errno);
        fails++;
    }
#else
    if (datadir_ensure_parent(config_path) != 0) {
        log_msg("[datadirs] AVISO: nao consegui criar a pasta de %s: %s (errno %d)",
                config_path, strerror(errno), errno);
        fails++;
    }
    if (datadir_ensure_parent(log_path) != 0) {
        log_msg("[datadirs] AVISO: nao consegui criar a pasta de %s: %s (errno %d)",
                log_path, strerror(errno), errno);
        fails++;
    }
    if (datadir_ensure(subs_dir) != 0) {
        log_msg("[datadirs] AVISO: nao consegui criar %s: %s (errno %d)",
                subs_dir, strerror(errno), errno);
        fails++;
    }
#endif
    return fails == 0 ? 0 : -1;
}
