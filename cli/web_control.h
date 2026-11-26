#ifndef CAI_CLI_WEB_CONTROL_H
#define CAI_CLI_WEB_CONTROL_H

#include <cai/app.h>
#include <poll.h>

typedef enum cai_cli_web_action {
  CAI_CLI_WEB_STATUS,
  CAI_CLI_WEB_ON,
  CAI_CLI_WEB_OFF
} cai_cli_web_action;

typedef enum cai_cli_web_phase {
  CAI_CLI_WEB_STOPPED,
  CAI_CLI_WEB_STARTING,
  CAI_CLI_WEB_RUNNING,
  CAI_CLI_WEB_STOPPING
} cai_cli_web_phase;

typedef struct cai_cli_web_target {
  const char *runtime, *workspace;
  const unsigned char *instance;
  unsigned short port;
  long replay_turns;
  const char *prompt_listener, *prompt_advertise;
  size_t image_limit;
  int prompt_ipv6, browser_shell;
} cai_cli_web_target;

typedef struct cai_cli_web_status {
  cai_cli_web_phase phase;
  unsigned short port;
  char prompt_address[192];
  char failure[192];
} cai_cli_web_status;

/** Optional standalone host service, driven only by the owner thread. The
 * application owns command admission and presentation. The executable owns
 * listeners, worker processes and cleanup after the owner joins. */
typedef struct cai_cli_web_control {
  void *context;
  int (*update)(void *, cai_cli_web_action, const cai_cli_web_target *,
                cai_cli_web_status *, cai_error *);
  int (*browser_shell)(void *, int enabled, cai_error *);
  void (*prepare)(void *, struct pollfd *, long *);
} cai_cli_web_control;

#endif
