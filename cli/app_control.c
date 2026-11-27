#define _POSIX_C_SOURCE 200809L
#include "app_internal.h"
#include "pouch_stream.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

static void free_string(const char *string) {
  void *owned;
  memcpy(&owned, &string, sizeof(owned));
  free(owned);
}
/* Called under the snapshot lock. Notifications coalesce; consumers copy the
 * newest snapshot rather than accumulating one object per model fragment. */
static void status_wake(cai_app_bridge *b) {
  uint64_t value = 1U;
  while (write(b->status_fd, &value, sizeof(value)) < 0 && errno == EINTR) {
  }
  if (b->frontend_fd >= 0 &&
      (b->frontend_running != b->status.running ||
       b->frontend_ready != b->status.runtime_ready ||
       b->frontend_phase !=
           (b->status.has_server ? (int)b->status.server.phase : -1))) {
    b->frontend_running = b->status.running;
    b->frontend_ready = b->status.runtime_ready;
    b->frontend_phase = b->status.has_server ? (int)b->status.server.phase : -1;
    while (write(b->frontend_fd, &value, sizeof(value)) < 0 && errno == EINTR) {
    }
  }
}

void cai_app_status_init(cai_app_status *s) {
  if (s != NULL)
    memset(s, 0, sizeof(*s));
}
void cai_app_status_cleanup(cai_app_status *s) {
  if (s == NULL)
    return;
  free_string(s->session_id);
  free_string(s->log_path);
  free_string(s->effective.model);
  free_string(s->effective.reasoning_effort);
  free_string(s->effective.reasoning_summary);
  free_string(s->effective.service_tier);
  free_string(s->pending.model);
  free_string(s->pending.reasoning_effort);
  free_string(s->pending.reasoning_summary);
  free_string(s->pending.service_tier);
  free_string(s->goal.objective);
  free_string(s->goal.status);
  cai_error_cleanup(&s->error);
  cai_error_cleanup(&s->control_error);
  cai_app_status_init(s);
}
static int error_copy(cai_error *to, const cai_error *from) {
  cai_error copy;
  cai_error_init(&copy);
  if (from != NULL) {
    copy.code = from->code;
    copy.http_status = from->http_status;
#define COPY_ERROR(field)                                                      \
  if (from->field != NULL && (copy.field = strdup(from->field)) == NULL)       \
  goto fail
    COPY_ERROR(message);
    COPY_ERROR(detail);
    COPY_ERROR(server_code);
    COPY_ERROR(request_id);
#undef COPY_ERROR
  }
  cai_error_cleanup(to);
  *to = copy;
  return CAI_OK;
fail:
  cai_error_cleanup(&copy);
  return CAI_ERR_NOMEM;
}
static int status_copy(cai_app_status *to, const cai_app_status *from,
                       cai_error *error) {
  cai_app_status copy = *from;
  copy.session_id = NULL;
  copy.log_path = NULL;
  memset(&copy.effective, 0, sizeof(copy.effective));
  memset(&copy.pending, 0, sizeof(copy.pending));
  copy.goal.objective = copy.goal.status = NULL;
  cai_error_init(&copy.error);
  cai_error_init(&copy.control_error);
#define COPY_STRING(field)                                                     \
  if (from->field != NULL && (copy.field = strdup(from->field)) == NULL)       \
  goto fail
  COPY_STRING(session_id);
  COPY_STRING(log_path);
  COPY_STRING(effective.model);
  COPY_STRING(effective.reasoning_effort);
  COPY_STRING(effective.reasoning_summary);
  COPY_STRING(effective.service_tier);
  COPY_STRING(pending.model);
  COPY_STRING(pending.reasoning_effort);
  COPY_STRING(pending.reasoning_summary);
  COPY_STRING(pending.service_tier);
  COPY_STRING(goal.objective);
  COPY_STRING(goal.status);
#undef COPY_STRING
  copy.effective.present = from->effective.present;
  copy.pending.present = from->pending.present;
  if (error_copy(&copy.error, &from->error) != CAI_OK ||
      error_copy(&copy.control_error, &from->control_error) != CAI_OK)
    goto fail;
  cai_app_status_cleanup(to);
  *to = copy;
  return CAI_OK;
fail:
  cai_app_status_cleanup(&copy);
  return cai_cli_error(error, CAI_ERR_NOMEM, "copy application status");
}
int cai_app_bridge_open(cai_app_bridge **out, const cai_app_config *config,
                        cai_error *error) {
  cai_app_bridge *b = calloc(1U, sizeof(*b));
  *out = NULL;
  if (b == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate host controls");
  b->frontend_fd = -1;
  if (pthread_mutex_init(&b->lock, NULL) != 0) {
    free(b);
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "initialize host controls");
  }
  b->fd = eventfd(0U, EFD_CLOEXEC | EFD_NONBLOCK | EFD_SEMAPHORE);
  if (b->fd < 0) {
    pthread_mutex_destroy(&b->lock);
    free(b);
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "open host control wakeup");
  }
  b->status_fd = eventfd(0U, EFD_CLOEXEC | EFD_NONBLOCK);
  if (b->status_fd < 0) {
    close(b->fd);
    pthread_mutex_destroy(&b->lock);
    free(b);
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "open application status wakeup");
  }
  b->config = config;
  *out = b;
  return CAI_OK;
}
void cai_app_bridge_begin(cai_app_bridge *b) {
  uint64_t value;
  pthread_mutex_lock(&b->lock);
  while (read(b->fd, &value, sizeof(value)) > 0) {
  }
  cai_app_status_cleanup(&b->status);
  b->status.running = 1;
  b->status.outcome = CAI_APP_RUNNING;
  b->accepting = 1;
  b->failed = 0;
  b->stop_requested = 0;
  b->frontend_done = 0;
  b->frontend_owner_ended = 0;
  b->frontend_owner_code = 0;
  memset(&b->stop, 0, sizeof(b->stop));
  b->next_id = 0U;
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
}
int cai_app_bridge_control(cai_app_bridge *b, cai_app_control_type type,
                           const char *text, unsigned long long *id,
                           cai_error *error) {
  cai_app_command *c;
  uint64_t value = 1U;
  int needs_text = type == CAI_APP_QUEUE_PROMPT || type == CAI_APP_STEER ||
                   type == CAI_APP_REPLACE_GOAL;
  if (id != NULL)
    *id = 0U;
  if (b == NULL || id == NULL || type < CAI_APP_QUEUE_PROMPT ||
      type > CAI_APP_CLEAR_GOAL ||
      (needs_text ? text == NULL || text[0] == '\0' : text != NULL))
    return cai_cli_error(error, CAI_ERR_INVALID, "invalid host control");
  c = NULL;
  if (type != CAI_APP_STOP) {
    c = calloc(1U, sizeof(*c));
    if (c == NULL || (needs_text && (c->text = strdup(text)) == NULL)) {
      free(c);
      return cai_cli_error(error, CAI_ERR_NOMEM, "copy host control");
    }
    c->type = type;
  }
  pthread_mutex_lock(&b->lock);
  if (!b->accepting || (b->frontend_done && type != CAI_APP_STOP) ||
      (!b->status.runtime_ready && type != CAI_APP_STOP) ||
      (type != CAI_APP_STOP && b->count >= 64U)) {
    pthread_mutex_unlock(&b->lock);
    if (c != NULL)
      free(c->text);
    free(c);
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "host control requires a ready run and queue space");
  }
  if (type == CAI_APP_STOP) {
    if (b->stop_requested) {
      *id = b->stop.id;
      pthread_mutex_unlock(&b->lock);
      return CAI_OK;
    }
    c = &b->stop;
    c->type = CAI_APP_STOP;
  }
  /* Signal while holding the queue lock: the owner cannot consume the wakeup
   * before the corresponding command becomes visible. */
  while (write(b->fd, &value, sizeof(value)) < 0) {
    if (errno == EINTR)
      continue;
    if (errno == EAGAIN)
      break;
    pthread_mutex_unlock(&b->lock);
    if (c != &b->stop) {
      free(c->text);
      free(c);
    }
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "wake host control queue");
  }
  *id = c->id = ++b->next_id;
  if (b->tail != NULL)
    b->tail->next = c;
  else
    b->head = c;
  b->tail = c;
  if (type != CAI_APP_STOP)
    b->count++;
  if (type == CAI_APP_STOP)
    b->stop_requested = 1;
  pthread_mutex_unlock(&b->lock);
  return CAI_OK;
}
int cai_app_bridge_stopping(cai_app_bridge *b) {
  int stopping;
  if (b == NULL)
    return 0;
  pthread_mutex_lock(&b->lock);
  /* A live first-attachment deadline means no lifetime-owning client has
   * claimed this owner. After a claim, the attachment controller drains it. */
  stopping =
      b->stop_requested ||
      (b->frontend_done && (!b->status.has_server || b->status.server.persist ||
                            b->status.server.phase != CAI_ATTACHMENT_READY ||
                            b->status.server.deadline_ms != 0U));
  pthread_mutex_unlock(&b->lock);
  return stopping;
}
int cai_app_bridge_shell_stop(cai_app_bridge *b) {
  cai_app_command *c;
  uint64_t value;
  int stop = 0;
  if (b == NULL)
    return 0;
  pthread_mutex_lock(&b->lock);
  for (c = b->head; c != NULL; c = c->next)
    if (c->type == CAI_APP_STOP)
      stop = 1;
  while (read(b->fd, &value, sizeof(value)) > 0 || errno == EINTR) {
  }
  pthread_mutex_unlock(&b->lock);
  return stop;
}

cai_app_command *cai_app_bridge_take(cai_app_bridge *b) {
  cai_app_command *c;
  uint64_t value;
  if (b == NULL)
    return NULL;
  pthread_mutex_lock(&b->lock);
  c = b->head;
  if (c != NULL) {
    while (read(b->fd, &value, sizeof(value)) < 0 && errno == EINTR) {
    }
    b->head = c->next;
    if (b->head == NULL)
      b->tail = NULL;
    if (c != &b->stop)
      b->count--;
  }
  pthread_mutex_unlock(&b->lock);
  return c;
}
void cai_app_bridge_ack(cai_app_bridge *b, cai_app_command *c, int status,
                        const cai_error *error) {
  pthread_mutex_lock(&b->lock);
  b->status.control_id = c->id;
  b->status.control_status = status;
  if (error_copy(&b->status.control_error, error) != CAI_OK)
    b->status.control_error.code = CAI_ERR_NOMEM;
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
  if (b->config->control_callback != NULL)
    b->config->control_callback(b->config->control_context, c->id, status,
                                error);
  free(c->text);
  if (c != &b->stop)
    free(c);
}
int cai_app_bridge_status(cai_app_bridge *b, cai_app_status *out,
                          cai_error *error) {
  int rc;
  if (out == NULL || b == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID, "status output is required");
  pthread_mutex_lock(&b->lock);
  rc = status_copy(out, &b->status, error);
  pthread_mutex_unlock(&b->lock);
  return rc;
}
int cai_app_bridge_observe(cai_app_bridge *b, cai_app_status *out,
                           cai_error *error) {
  uint64_t value;
  int rc;
  if (out == NULL || b == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID, "status output is required");
  pthread_mutex_lock(&b->lock);
  rc = status_copy(out, &b->status, error);
  if (rc == CAI_OK)
    while (read(b->status_fd, &value, sizeof(value)) > 0 || errno == EINTR) {
    }
  pthread_mutex_unlock(&b->lock);
  return rc;
}
int cai_app_bridge_frontend_open(cai_app_bridge *b, cai_error *error) {
  int fd;
  if (b == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID, "application bridge required");
  pthread_mutex_lock(&b->lock);
  if (b->frontend_fd >= 0) {
    pthread_mutex_unlock(&b->lock);
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "terminal observer already open");
  }
  fd = eventfd(0U, EFD_CLOEXEC | EFD_NONBLOCK);
  b->frontend_fd = fd;
  b->frontend_running = b->frontend_ready = b->frontend_phase = -2;
  if (fd >= 0)
    status_wake(b);
  pthread_mutex_unlock(&b->lock);
  return fd >= 0 ? CAI_OK
                 : cai_cli_error(error, CAI_ERR_TRANSPORT,
                                 "open terminal status wakeup");
}
int cai_app_bridge_frontend_observe(cai_app_bridge *b,
                                    cai_app_frontend_status *out,
                                    cai_error *error) {
  uint64_t value;
  int rc;
  if (b == NULL || out == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "terminal status output required");
  pthread_mutex_lock(&b->lock);
  rc = b->frontend_fd >= 0 ? CAI_OK
                           : cai_cli_error(error, CAI_ERR_INVALID,
                                           "terminal observer is closed");
  if (rc == CAI_OK) {
    out->running = b->status.running && !b->frontend_owner_ended;
    out->ready = b->status.runtime_ready;
    out->has_server = b->status.has_server;
    out->exit_code =
        b->frontend_owner_ended ? b->frontend_owner_code : b->status.exit_code;
    out->code = b->status.error.code;
    out->phase = b->status.server.phase;
    memcpy(out->instance, b->status.server_instance, sizeof(out->instance));
    snprintf(out->reason, sizeof(out->reason), "%s",
             b->status.error.message != NULL ? b->status.error.message : "");
    while (read(b->frontend_fd, &value, sizeof(value)) > 0 || errno == EINTR) {
    }
  }
  pthread_mutex_unlock(&b->lock);
  return rc;
}
void cai_app_bridge_frontend_close(cai_app_bridge *b) {
  pthread_mutex_lock(&b->lock);
  if (b->frontend_fd >= 0)
    close(b->frontend_fd);
  b->frontend_fd = -1;
  pthread_mutex_unlock(&b->lock);
}
void cai_app_bridge_frontend_done(cai_app_bridge *b) {
  uint64_t value = 1U;
  pthread_mutex_lock(&b->lock);
  b->frontend_done = 1;
  while (write(b->fd, &value, sizeof(value)) < 0 && errno == EINTR) {
  }
  pthread_mutex_unlock(&b->lock);
}
void cai_app_bridge_frontend_owner_end(cai_app_bridge *b, int code) {
  uint64_t value = 1U;
  pthread_mutex_lock(&b->lock);
  b->frontend_owner_ended = 1;
  b->frontend_owner_code = code;
  if (b->frontend_fd >= 0)
    while (write(b->frontend_fd, &value, sizeof(value)) < 0 && errno == EINTR) {
    }
  pthread_mutex_unlock(&b->lock);
}
int cai_app_bridge_cleanup_stop(void *context) {
  cai_app_bridge *b = context;
  cai_app_command *command;
  int stopped = 0;
  while ((command = cai_app_bridge_take(b)) != NULL) {
    cai_error error;
    int rc = CAI_OK;
    cai_error_init(&error);
    if (command->type == CAI_APP_STOP) {
      stopped = 1;
      cai_app_bridge_outcome(b, CAI_APP_STOPPED);
    } else
      rc = cai_cli_error(&error, CAI_ERR_INVALID, "application is stopping");
    cai_app_bridge_ack(b, command, rc, &error);
    cai_error_cleanup(&error);
  }
  if (b != NULL) {
    pthread_mutex_lock(&b->lock);
    stopped = stopped || b->stop_requested;
    pthread_mutex_unlock(&b->lock);
  }
  return stopped;
}
int cai_app_bridge_frontend_ended(cai_app_bridge *b) {
  int ended = 0;
  if (b != NULL) {
    pthread_mutex_lock(&b->lock);
    ended = b->frontend_done;
    pthread_mutex_unlock(&b->lock);
  }
  return ended;
}
void cai_app_bridge_bind_input(cai_app_bridge *b, cai_input_controller *input) {
  if (b == NULL)
    return;
  pthread_mutex_lock(&b->lock);
  b->input = input;
  if (input == NULL) {
    b->status.runtime_ready = 0;
    status_wake(b);
  }
  pthread_mutex_unlock(&b->lock);
}
void cai_app_bridge_server(
    cai_app_bridge *b, const cai_attachment_state *server,
    const unsigned char instance[CAI_WORKSPACE_INSTANCE_BYTES]) {
  if (b == NULL || server == NULL || instance == NULL)
    return;
  pthread_mutex_lock(&b->lock);
  if (!b->status.has_server || b->status.server.phase != server->phase ||
      b->status.server.stop_reason != server->stop_reason ||
      b->status.server.count != server->count ||
      b->status.server.controller != server->controller ||
      b->status.server.generation != server->generation ||
      b->status.server.deadline_ms != server->deadline_ms ||
      memcmp(b->status.server_instance, instance,
             sizeof(b->status.server_instance))) {
    b->status.has_server = 1;
    b->status.server = *server;
    memcpy(b->status.server_instance, instance,
           sizeof(b->status.server_instance));
    status_wake(b);
  }
  pthread_mutex_unlock(&b->lock);
}
int cai_app_bridge_log(cai_app_bridge *b, const char *path, cai_error *error) {
  char *copy = NULL;
  if (b == NULL)
    return CAI_OK;
  if (path && !*path)
    path = NULL;
  pthread_mutex_lock(&b->lock);
  if ((!path && !b->status.log_path) ||
      (path && b->status.log_path && !strcmp(path, b->status.log_path))) {
    pthread_mutex_unlock(&b->lock);
    return CAI_OK;
  }
  if (path && (copy = strdup(path)) == NULL) {
    pthread_mutex_unlock(&b->lock);
    return cai_cli_error(error, CAI_ERR_NOMEM, "copy application log path");
  }
  free_string(b->status.log_path);
  b->status.log_path = copy;
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
  return CAI_OK;
}
int cai_app_bridge_input(cai_app_bridge *b, uint64_t attachment,
                         unsigned long long conversation,
                         unsigned long long producer,
                         cai_input_connection **out, cai_error *error) {
  int rc;
  if (out != NULL)
    *out = NULL;
  if (b == NULL || out == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "input connection output required");
  pthread_mutex_lock(&b->lock);
  if (!b->accepting || b->stop_requested || b->frontend_done ||
      !b->status.runtime_ready || b->input == NULL)
    rc = cai_cli_error(error, CAI_ERR_INVALID,
                       "application input backend is not ready");
  else
    rc = producer == 0U
             ? cai_input_controller_connect(b->input, attachment, out, error)
             : cai_input_controller_resume(b->input, attachment, conversation,
                                           producer, out, error);
  pthread_mutex_unlock(&b->lock);
  return rc;
}
int cai_app_bridge_publish(cai_app_bridge *b, cai_agent_runtime *runtime,
                           cai_error *error) {
  cai_app_status view, copy;
  int rc;
  if (b == NULL)
    return CAI_OK;
  cai_app_status_init(&view);
  cai_app_status_init(&copy);
  if (runtime != NULL) {
    view.session_id = cai_agent_runtime_session_id(runtime);
    rc = cai_agent_runtime_state(runtime, &view.state, error);
    if (rc == CAI_OK) {
      rc = cai_agent_runtime_get_settings(runtime, &view.effective,
                                          &view.pending, error);
      if (rc == CAI_ERR_INVALID) {
        /* state() already validated the runtime and owner thread; with valid
         * outputs, get_settings() returns INVALID only while a settings/model
         * change commits. Keep the complete last snapshot and refresh at the
         * next normal publication, without failing or spinning here. */
        cai_error_cleanup(error);
        return CAI_OK;
      }
    }
    if (rc == CAI_OK)
      rc = cai_agent_runtime_get_goal(runtime, &view.goal, error);
    if (rc == CAI_OK)
      rc = cai_agent_runtime_get_metrics(runtime, &view.metrics, error);
    if (rc == CAI_OK)
      rc = status_copy(&copy, &view, error);
    if (rc != CAI_OK)
      return rc;
  }
  pthread_mutex_lock(&b->lock);
  if (runtime != NULL) {
    copy.running = b->status.running;
    copy.runtime_ready = 1;
    copy.has_server = b->status.has_server;
    copy.server = b->status.server;
    memcpy(copy.server_instance, b->status.server_instance,
           sizeof(copy.server_instance));
    copy.log_path = b->status.log_path;
    b->status.log_path = NULL;
    copy.outcome = b->status.outcome;
    copy.control_id = b->status.control_id;
    copy.control_status = b->status.control_status;
    copy.error = b->status.error;
    copy.control_error = b->status.control_error;
    cai_error_init(&b->status.error);
    cai_error_init(&b->status.control_error);
    cai_app_status_cleanup(&b->status);
    b->status = copy;
  } else {
    b->status.runtime_ready = 0;
  }
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
  return CAI_OK;
}
void cai_app_bridge_error(cai_app_bridge *b, const cai_error *error) {
  if (b == NULL || error == NULL || error->code == CAI_OK)
    return;
  pthread_mutex_lock(&b->lock);
  if (!b->failed && error_copy(&b->status.error, error) != CAI_OK)
    b->status.error.code = CAI_ERR_NOMEM;
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
}
void cai_app_bridge_fail(cai_app_bridge *b, const cai_error *error) {
  if (b == NULL)
    return;
  pthread_mutex_lock(&b->lock);
  if (!b->failed) {
    if (error_copy(&b->status.error, error) != CAI_OK)
      b->status.error.code = CAI_ERR_NOMEM;
    b->failed = 1;
    b->status.outcome = CAI_APP_FAILED;
  }
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
}
void cai_app_bridge_outcome(cai_app_bridge *b, cai_app_outcome outcome) {
  if (b != NULL) {
    pthread_mutex_lock(&b->lock);
    if (!b->failed)
      b->status.outcome = outcome;
    if (outcome == CAI_APP_RUNNING && !b->failed)
      cai_error_cleanup(&b->status.error);
    status_wake(b);
    pthread_mutex_unlock(&b->lock);
  }
}
void cai_app_bridge_end(cai_app_bridge *b, int code, const cai_error *error) {
  cai_app_command *c;
  cai_error abandoned;
  cai_app_bridge_error(b, error);
  pthread_mutex_lock(&b->lock);
  b->accepting = 0;
  b->status.running = b->status.runtime_ready = 0;
  b->status.exit_code = code;
  if (b->failed || (error != NULL && error->code != CAI_OK))
    b->status.outcome = CAI_APP_FAILED;
  else if (code != 0 && b->status.outcome != CAI_APP_CANCELLED &&
           b->status.outcome != CAI_APP_STOPPED)
    b->status.outcome = CAI_APP_FAILED;
  else if (b->status.outcome == CAI_APP_RUNNING)
    b->status.outcome = CAI_APP_COMPLETED;
  if (b->status.outcome == CAI_APP_FAILED && b->status.error.code == CAI_OK)
    cai_cli_error(&b->status.error, CAI_ERR_INVALID, "application failed");
  status_wake(b);
  pthread_mutex_unlock(&b->lock);
  cai_error_init(&abandoned);
  cai_cli_error(&abandoned, CAI_ERR_INVALID,
                "application ended before host control could apply");
  while ((c = cai_app_bridge_take(b)) != NULL)
    cai_app_bridge_ack(b, c, CAI_ERR_INVALID, &abandoned);
  cai_error_cleanup(&abandoned);
}
void cai_app_bridge_close(cai_app_bridge *b) {
  if (b == NULL)
    return;
  cai_app_bridge_frontend_close(b);
  cai_app_status_cleanup(&b->status);
  close(b->fd);
  close(b->status_fd);
  pthread_mutex_destroy(&b->lock);
  free(b);
}
