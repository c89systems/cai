#ifndef CAI_CLI_PTY_WIRE_H
#define CAI_CLI_PTY_WIRE_H

#include <cai/app_client.h>

#define CAI_CLI_PTY_CHUNK 4096U

typedef enum cai_cli_pty_operation {
  CAI_CLI_PTY_OPEN,
  CAI_CLI_PTY_INPUT,
  CAI_CLI_PTY_RESIZE,
  CAI_CLI_PTY_CREDIT,
  CAI_CLI_PTY_CLOSE,
  CAI_CLI_PTY_READY,
  CAI_CLI_PTY_INPUT_DONE,
  CAI_CLI_PTY_OUTPUT,
  CAI_CLI_PTY_EXIT
} cai_cli_pty_operation;

/** One bounded terminal packet. Fields a/b carry geometry or exit status.
 * INPUT/OUTPUT preserve binary bytes. Each direction permits one outstanding
 * data chunk, replenished by INPUT_DONE or CREDIT after actual consumption. */
typedef struct cai_cli_pty_frame {
  cai_cli_pty_operation operation;
  unsigned int a, b;
  int share, browser;
  uint64_t capture_first, capture_last;
  const char *data;
  size_t length;
} cai_cli_pty_frame;

typedef int (*cai_cli_pty_receive_fn)(void *, uint64_t,
                                      const cai_cli_pty_frame *, cai_error *);
int cai_cli_app_client_pty(cai_app_client *, uint64_t id, uint64_t generation,
                           const cai_cli_pty_frame *, cai_error *);
void cai_cli_app_client_pty_receiver(cai_app_client *, cai_cli_pty_receive_fn,
                                     void *);

#endif
