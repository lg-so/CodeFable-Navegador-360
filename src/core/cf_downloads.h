#ifndef CF_DOWNLOADS_H
#define CF_DOWNLOADS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MAX_DOWNLOADS 24
#define CF_DL_NAME_MAX 44
#define CF_DL_PATH_MAX 256

typedef enum {
    CF_DL_DONE = 1,
    CF_DL_FAILED = 2
} CfDownloadStatus;

typedef struct {
    char filename[CF_DL_NAME_MAX];
    char dest_path[CF_DL_PATH_MAX];
    size_t bytes_written;
    CfDownloadStatus status;
} CfDownloadEntry;

typedef struct {
    CfDownloadEntry items[CF_MAX_DOWNLOADS];
    size_t count;
} CfDownloadManager;

void cf_downloads_init(CfDownloadManager *mgr);

/* Sanitiza um nome de arquivo arbitrario para FATX (<= 42 chars ASCII seguros, preservando extensao). */
void cf_downloads_sanitize_fatx_name(const char *raw_name, char out_name[CF_DL_NAME_MAX]);

/* Detecta se cabecalhos HTTP ou Content-Type indicam download de arquivo. */
bool cf_downloads_should_save_as_file(const char *content_type, const char *raw_headers,
                                      const char *url, char out_filename[CF_DL_NAME_MAX]);

/* Salva bytes em dir_path/filename (sanitizado FATX) e registra no historico de downloads. */
bool cf_downloads_save_buffer(CfDownloadManager *mgr, const char *dir_path,
                              const char *raw_filename, const uint8_t *data, size_t len,
                              char *out_saved_path, size_t out_path_cap);

bool cf_downloads_remove(CfDownloadManager *mgr, size_t index);
void cf_downloads_clear(CfDownloadManager *mgr);
bool cf_downloads_save_log(const CfDownloadManager *mgr, const char *file_path);
bool cf_downloads_load_log(CfDownloadManager *mgr, const char *file_path);

#ifdef __cplusplus
}
#endif

#endif /* CF_DOWNLOADS_H */
