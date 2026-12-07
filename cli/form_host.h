#ifndef CAI_CLI_FORM_HOST_H
#define CAI_CLI_FORM_HOST_H

#include "form_wire.h"

typedef struct cai_cli_form_host cai_cli_form_host;
typedef int (*cai_cli_form_validate)(void *, const char *, size_t,
                                     unsigned int *, cai_error *);
/* `publish` runs on the workspace owner. Return CAI_ERR_LIMIT when the
 * attachment needs to drain before another frame can be queued. */
int cai_cli_form_host_open(cai_cli_form_receiver publish, void *,
                           cai_cli_form_host **, cai_error *);
int cai_cli_form_host_fd(const cai_cli_form_host *);
void cai_cli_form_host_pump(cai_cli_form_host *, uint64_t generation,
                            uint64_t conversation, const uint64_t *audience,
                            size_t count);
void cai_cli_form_host_answer(cai_cli_form_host *, uint64_t attachment,
                              const cai_cli_form_document *);
/* Submit from a worker. The document and callback context are borrowed until
 * settlement. The callback validates and captures exactly one decision. */
int cai_cli_form_host_wait(cai_cli_form_host *, const char *, size_t,
                           long timeout_ms, int (*cancelled)(void),
                           cai_cli_form_validate, void *, cai_error *);
/** Owner-side confirmation wait. Progress services attachments without
 * dispatching another command or advancing the agent. */
int cai_cli_form_host_confirm(cai_cli_form_host *, const char *, size_t, long,
                              int (*progress)(void *, cai_error *), void *,
                              cai_cli_form_validate, void *, cai_error *);
void cai_cli_form_host_stop(cai_cli_form_host *);
void cai_cli_form_host_cancel(cai_cli_form_host *);
void cai_cli_form_host_close(cai_cli_form_host *);

#endif
