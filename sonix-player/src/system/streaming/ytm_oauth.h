#ifndef YTM_OAUTH_H
#define YTM_OAUTH_H

#include "ytm.h"

#define YTM_ACCESS_MAX 3072
#define YTM_REFRESH_MAX 1024

typedef struct {
	char access[YTM_ACCESS_MAX];
	char refresh[YTM_REFRESH_MAX];
	long expires_at;
} ytm_oauth_token_t;

typedef enum { YTM_REFRESH_OK, YTM_REFRESH_REVOKED, YTM_REFRESH_FAILED } ytm_refresh_t;

bool ytm_oauth_begin(ytm_login_t *code);
ytm_login_state_t ytm_oauth_poll(ytm_login_t *code, ytm_oauth_token_t *token, const char **error);
ytm_refresh_t ytm_oauth_refresh(const char *refresh, ytm_oauth_token_t *token, const char **error);

#endif
