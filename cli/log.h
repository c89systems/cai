#ifndef CAI_CLI_LOG_H
#define CAI_CLI_LOG_H

#include "pouch_stream.h"
#include <pslog.h>
#include <pthread.h>

typedef struct cai_cli_log {
  struct cai_cli_log *next_owned;
  size_t references;
  pslog_logger *root;
  pslog_logger *logger;
  cai_environment *environment;
  pthread_mutex_t lock;
  int initialized;
  int interactive;
  int fd;
  int wakeup_fd;
  int failed;
  int bootstrap;
  int borrowed;
  char directory[4096];
  char path[4096];
  char prefix[4096];
  size_t prefix_length;
  char notices[32][1200];
  size_t head;
  size_t count;
  unsigned long dropped;
} cai_cli_log;

/* Heap-owned sink state can outlive its opening app when a shared SDK client
 * still borrows it. Explicit host loggers and their outputs remain borrowed. */
int cai_cli_log_new(cai_cli_log **out, pslog_level level, int interactive,
                    pslog_logger *logger, cai_error *error);
/** Captured environment/directory variant for concurrent native owners and
 * socket frontends. No process state is installed. */
int cai_cli_log_new_at(cai_cli_log **, pslog_level, int, pslog_logger *,
                       cai_environment *, const char *, cai_error *);
int cai_cli_log_new_mode_at(cai_cli_log **, pslog_level, pslog_mode, int,
                            pslog_logger *, cai_environment *, const char *,
                            cai_error *);
cai_cli_log *cai_cli_log_retain(pslog_logger *logger);
int cai_cli_log_release(cai_cli_log *log);

/* Create and verify cai's private XDG cache root. */
int cai_cli_cache_directory(char *directory, size_t capacity, cai_error *error);
int cai_cli_log_open(cai_cli_log *log, pslog_level default_level,
                     int interactive, cai_error *error);
int cai_cli_log_open_with_logger(cai_cli_log *log, pslog_level default_level,
                                 int interactive, pslog_logger *logger,
                                 cai_error *error);
int cai_cli_log_interactive_at(cai_cli_log *log, const char *directory,
                               cai_error *error);
/* Open the ordinary session-file sink, optionally projecting warning/error
 * notices for a local frontend. A backend needs no notice queue/wakeup FD. */
int cai_cli_log_file_at(cai_cli_log *log, const char *directory,
                        int capture_notices, cai_error *error);
int cai_cli_log_interactive(cai_cli_log *log, cai_error *error);
int cai_cli_log_session(cai_cli_log *log, const char *id, cai_error *error);
int cai_cli_log_notices(cai_cli_log *log, int (*visit)(void *, const char *),
                        void *context);
int cai_cli_log_close(cai_cli_log *log);
void cai_cli_log_message(pslog_logger *logger, pslog_level level,
                         const char *event, const char *role, const char *bytes,
                         size_t count, const pslog_field *fields,
                         size_t field_count);
void cai_cli_log_error(pslog_logger *logger, const char *operation,
                       const cai_error *error);

#endif
