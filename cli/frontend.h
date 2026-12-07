#ifndef CAI_CLI_FRONTEND_H
#define CAI_CLI_FRONTEND_H
#include "options.h"
#include <cai/app.h>
#include <cai/app_client.h>

/** Executable/native host startup adapter. prepare/pump belong to the frontend
 * owner and never block. A completed target is borrowed until the next pump.
 * pump sets ready to EXISTING or STARTED only after verifying the target.
 * CONFIRM_PROVIDER pauses startup until the editor delivers an answer.
 * STARTED means the new owner applied initial settings and selected its
 * session; the frontend queues goals and instructions. EXISTING queues
 * explicit controls too. Until ready, the
 * initial target is only the editor's provisional directory. NULL boot attaches
 * immediately to target; libraries never implicitly fork. */
enum {
  CAI_CLI_FRONTEND_EXISTING = 1,
  CAI_CLI_FRONTEND_STARTED = 2,
  CAI_CLI_FRONTEND_STOPPED = 3,
  /** Local host cancellation: detach without waiting for a remote owner to
   * close. STOPPED retains the owned-server shutdown/drain semantics. */
  CAI_CLI_FRONTEND_DETACH = 4,
  /** Startup selected a session that requires consent before conversion. */
  CAI_CLI_FRONTEND_CONFIRM_PROVIDER = 5
};
typedef struct cai_cli_frontend_boot {
  void *context;
  int (*prepare)(void *, struct pollfd *, uint64_t *, cai_error *);
  int (*pump)(void *, uint64_t, cai_app_client_config *, int *, cai_error *);
  int (*provider_answer)(void *, int accepted, cai_error *);
} cai_cli_frontend_boot;
/** Terminal attachment. Opens no runtime/store/SDK client and owns no model
 * worker. The backend queue and public client supply all accepted work.
 * Caller retains resolved configuration/options through return. */
int cai_cli_frontend_run(const cai_app_config *, const cai_cli_options *,
                         const cai_app_client_config *,
                         const cai_cli_frontend_boot *, int *, cai_error *);
#endif
