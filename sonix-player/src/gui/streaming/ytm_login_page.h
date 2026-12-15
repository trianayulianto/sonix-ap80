#ifndef YTM_LOGIN_PAGE_H
#define YTM_LOGIN_PAGE_H

#include "src/gui/shell/gui.h"
#include "src/system/streaming/ytm.h"

typedef enum { YTM_IMPORT, YTM_CODE, YTM_POLL } ytm_signin_step_t;

void ytm_login_page_init(gui_config_t *cfg, void (*submit)(ytm_signin_step_t, int));
void ytm_login_page_open(lv_event_t *e);
void ytm_login_page_result(int serial, ytm_signin_step_t step, const ytm_login_t *code,
						   ytm_login_state_t state, const char *error);

#endif
