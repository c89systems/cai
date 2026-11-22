#ifndef CAI_CLI_WEB_H
#define CAI_CLI_WEB_H

#include "web_control.h"
#include <sys/types.h>

/* One fixed-size, local process observation. Port is nonzero at readiness. */
typedef struct cai_cli_web_observation {
  unsigned short port;
  char prompt_address[192];
  char failure[192];
} cai_cli_web_observation;

typedef struct cai_cli_web_child {
  cai_cli_web_control control;
  cai_cli_web_status status;
  pid_t pid;
  int fd;
  uint64_t deadline;
} cai_cli_web_child;

void cai_cli_web_child_init(cai_cli_web_child *);
void cai_cli_web_child_close(cai_cli_web_child *);
/** Private entry for the fresh process holding the inherited control socket. */
int cai_cli_web_entry(int argc, char **argv);

/** Serve until the owner closes its control channel. Takes the socket. */
int cai_cli_web_run(int control, const char *runtime, const char *workspace,
                    unsigned short port, long replay_turns,
                    const char *prompt_listener, const char *prompt_advertise,
                    long typing_ms, int prompt_ipv6, int browser_shell,
                    size_t image_limit);

#endif
