#ifndef CAI_CLI_PTY_HOST_H
#define CAI_CLI_PTY_HOST_H

#include "pty_wire.h"
#include <cai/environment.h>
#include <poll.h>

/** Optional provider for owner-side PTYs. The workspace owns authorization
 * and wire admission. The provider owns descriptors, bounded I/O and reaping.
 */
typedef struct cai_cli_pty_host_ops {
  int (*open)(void **, const char *, cai_environment *,
              const cai_cli_pty_frame *, cai_error *);
  int (*receive)(void *, const cai_cli_pty_frame *, cai_error *);
  void (*prepare)(void *, struct pollfd *, long *, int);
  int (*pump)(void *, int, cai_cli_pty_frame *, int *, cai_error *);
  /** Nonblocking. Clears the pointer when reaping has finished. */
  void (*close)(void **);
} cai_cli_pty_host_ops;

extern const cai_cli_pty_host_ops cai_cli_softline_pty;

#endif
