#ifndef YTM_SESSION_H
#define YTM_SESSION_H

#include "ytm_oauth.h"

void ytm_session_load(void);
bool ytm_probe_cookie(const ytm_auth_t *cookie);
bool ytm_cookie_copy(ytm_auth_t *out, unsigned *generation);
bool ytm_session_current(unsigned generation);
void ytm_session_refuse(bool oauth, unsigned generation);
// The generation ties a refusal/retry to the same login. On retry, `access`
// still holds the rejected bearer, so a concurrent refresh can be reused.
// Initialise *refreshed once per user action, not once per HTTP request.
bool ytm_session_bearer(char access[YTM_ACCESS_MAX], unsigned generation, bool force,
						const char **error, bool *refreshed);
void ytm_set_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
