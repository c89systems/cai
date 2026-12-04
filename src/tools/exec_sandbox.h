#ifndef CAI_EXEC_SANDBOX_H
#define CAI_EXEC_SANDBOX_H

#if defined(__linux__)
#include <cai/cai.h>
#include <limits.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* Built in the parent and borrowed by the child until exec. */
typedef struct cai_exec_launch {
  const char *argv[96];
  char dirs[32][PATH_MAX];
  char root_fd[24];
  char workdir_fd[24];
} cai_exec_launch;

int cai_exec_terminal_bwrap_path(const char *configured, const char *workspace,
                                 char *path, size_t capacity, cai_error *error);
int cai_exec_terminal_bwrap_prepare(const char *path, const char *workspace,
                                    const char *workdir, const char *shell,
                                    const char *command, const char *search,
                                    int root_fd, int workdir_fd,
                                    int allow_network, cai_exec_launch *launch,
                                    cai_error *error);
#endif

#endif
