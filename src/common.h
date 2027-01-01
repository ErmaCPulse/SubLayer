#ifndef SUBLAYER_COMMON_H
#define SUBLAYER_COMMON_H

/* SubLayer PS5 — definições comuns (host e PS5).
 * Nada aqui depende da consola. */

#define SUBLAYER_VERSION "0.7c"
#define SUBLAYER_DEFAULT_PORT 8081
#define SUBLAYER_ELFLOADER_PORT 9021

/* Caminhos na consola (PS5). No host, são substituídos por variáveis
 * de ambiente: SUBLAYER_CONFIG, SUBLAYER_LOG, SUBLAYER_SUBS_DIR. */
#define SUBLAYER_PS5_CONFIG "/data/SubLayer/config.json"
#define SUBLAYER_PS5_LOG "/data/SubLayer/sublayer.log"
#define SUBLAYER_PS5_SUBS_DIR "/data/SubLayer/subs"
#define SUBLAYER_PS5_DATA_DIR "/data/SubLayer"

/* Pastas de legendas procuradas na consola, por ordem. */
#define SUBLAYER_PS5_USB0 "/mnt/usb0"
#define SUBLAYER_PS5_USB1 "/mnt/usb1"

#define SUBLAYER_MAX_TEXT 1024
#define SUBLAYER_MAX_PATH 512

#endif /* SUBLAYER_COMMON_H */
