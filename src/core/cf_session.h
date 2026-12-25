#ifndef CF_SESSION_H
#define CF_SESSION_H

#include "cf_tabs.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Salva sessao de abas abertas (ignorando abas privativas e nunca salvando senhas). */
bool cf_session_save(const CfTabManager *tabs, const char *file_path);

/* Restaura sessao anterior em tabs. Retorna numero de abas restauradas (0 se nao houver). */
size_t cf_session_restore(CfTabManager *tabs, const char *file_path);

/* Verifica se existe arquivo de sessao restauravel com ao menos 1 aba valida. */
bool cf_session_has_saved(const char *file_path);

#ifdef __cplusplus
}
#endif

#endif /* CF_SESSION_H */
