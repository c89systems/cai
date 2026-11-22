#ifndef CAI_CLI_PTY_CLIENT_H
#define CAI_CLI_PTY_CLIENT_H

#include "pty_wire.h"
#include "terminal_program.h"

typedef struct cai_cli_pty_result {
  int status, escaped;
  uint64_t capture_first, capture_last;
} cai_cli_pty_result;

/** Run Softline's foreground relay over the already attached owner socket. */
int cai_cli_pty_handoff(sl_t *, cai_app_client *, uint64_t id,
                        uint64_t generation, const char *term, int share,
                        cai_cli_terminal_service_fn, void *context,
                        cai_cli_pty_result *, cai_error *);

#endif
