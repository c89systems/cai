#ifndef CAI_CLI_FORM_UI_H
#define CAI_CLI_FORM_UI_H

#include "form_json.h"
#include <softline/www.h>

typedef struct cai_cli_ui_form cai_cli_ui_form;
typedef struct cai_cli_forms {
  cai_app_client *client;
  sl_t *editor;
  sl_www_write_t web;
  void *context;
  void (*wakeup)(void *);
  cai_cli_form_document incoming;
  cai_cli_ui_form *pending;
} cai_cli_forms;

int cai_cli_forms_bind(cai_cli_forms *, cai_app_client *, sl_t *,
                       sl_www_write_t, void *, void (*)(void *), cai_error *);
void cai_cli_forms_clear(cai_cli_forms *);
int cai_cli_forms_browser_answer(cai_cli_forms *, const sl_www_request_t *);

struct cai_cli_options;
struct cai_cli_provider_approval;
typedef struct cai_cli_startup_provider_form {
  sl_form_t *native;
  sl_form_request_t request;
  char message[640];
} cai_cli_startup_provider_form;
int cai_cli_open_startup_provider_form(const struct cai_cli_options *, sl_t *,
                                       sl_form_callback_t, void *,
                                       cai_cli_startup_provider_form *,
                                       cai_error *);
void cai_cli_record_provider_approval(const struct cai_cli_options *,
                                      struct cai_cli_provider_approval *);

#endif
