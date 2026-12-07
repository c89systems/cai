#define _POSIX_C_SOURCE 200809L
#include "form_host.h"
#include "error.h"
#include <cai/attachment.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#define PENDING_FORMS_MAX 16U

typedef struct form_viewer {
  uint64_t attachment;
  size_t offset;
  int opened, shown;
} form_viewer;

typedef struct pending_form {
  struct pending_form *next;
  cai_protocol_header header;
  const char *document;
  size_t length;
  long long deadline;
  form_viewer viewers[CAI_ATTACHMENT_LIMIT];
  cai_cli_form_validate validate;
  void *context;
  int done, code;
  const char *reason;
} pending_form;

struct cai_cli_form_host {
  pthread_mutex_t lock;
  pthread_cond_t changed;
  int fd, stopped;
  size_t count;
  uint64_t next_id;
  pending_form *next;
  cai_cli_form_receiver publish;
  void *context;
};

static long long now_ms(void) {
  struct timespec time = {0, 0};
  (void)clock_gettime(CLOCK_MONOTONIC, &time);
  return (long long)time.tv_sec * 1000LL + time.tv_nsec / 1000000L;
}

static void wake(cai_cli_form_host *host) {
  eventfd_t one = 1U;
  while (eventfd_write(host->fd, one) < 0 && errno == EINTR) {
  }
}

int cai_cli_form_host_open(cai_cli_form_receiver publish, void *context,
                           cai_cli_form_host **out, cai_error *error) {
  cai_cli_form_host *host = calloc(1U, sizeof(*host));
  *out = NULL;
  if (host == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate workspace form host");
  if (pthread_mutex_init(&host->lock, NULL) == 0) {
    if (pthread_cond_init(&host->changed, NULL) == 0) {
      host->fd = eventfd(0U, EFD_CLOEXEC | EFD_NONBLOCK);
      if (host->fd >= 0) {
        host->publish = publish;
        host->context = context;
        *out = host;
        return CAI_OK;
      }
      pthread_cond_destroy(&host->changed);
    }
    pthread_mutex_destroy(&host->lock);
  }
  free(host);
  return cai_cli_error(error, CAI_ERR_TRANSPORT,
                       "initialize workspace form host");
}

int cai_cli_form_host_fd(const cai_cli_form_host *host) {
  return host == NULL ? -1 : host->fd;
}

static int send(cai_cli_form_host *host, const pending_form *form,
                uint64_t attachment, cai_cli_form_operation operation,
                uint64_t sequence, const void *data, size_t length) {
  cai_cli_form_frame frame;
  frame.header = form->header;
  frame.header.attachment = attachment;
  frame.header.sequence = sequence;
  frame.operation = operation;
  frame.data = data;
  frame.length = length;
  return host->publish(host->context, &frame, NULL);
}

static void settle(cai_cli_form_host *host, pending_form **link, int code,
                   const char *reason) {
  pending_form *form = *link;
  size_t i;
  for (i = 0U; !host->stopped && i < CAI_ATTACHMENT_LIMIT; i++)
    if (form->viewers[i].opened)
      (void)send(host, form, form->viewers[i].attachment, CAI_CLI_FORM_DISMISS,
                 0U, NULL, 0U);
  *link = form->next;
  --host->count;
  form->done = 1;
  form->code = code;
  form->reason = reason;
  pthread_cond_broadcast(&host->changed);
}

static int publish(cai_cli_form_host *host, const pending_form *form,
                   form_viewer *viewer) {
  int rc;
  if (viewer->shown)
    return CAI_OK;
  if (!viewer->opened) {
    rc = send(host, form, viewer->attachment, CAI_CLI_FORM_SHOW_BEGIN, 0U, NULL,
              0U);
    if (rc != CAI_OK)
      return rc;
    viewer->opened = 1;
  }
  while (viewer->offset < form->length) {
    size_t length = form->length - viewer->offset;
    if (length > CAI_CLI_FORM_CHUNK)
      length = CAI_CLI_FORM_CHUNK;
    rc = send(host, form, viewer->attachment, CAI_CLI_FORM_SHOW_DATA,
              viewer->offset, form->document + viewer->offset, length);
    if (rc != CAI_OK)
      return rc;
    viewer->offset += length;
  }
  rc = send(host, form, viewer->attachment, CAI_CLI_FORM_SHOW_END, form->length,
            NULL, 0U);
  viewer->shown = rc == CAI_OK;
  return rc;
}

static int contains(const uint64_t *audience, size_t count, uint64_t id) {
  size_t i;
  for (i = 0U; i < count; i++)
    if (audience[i] == id)
      return 1;
  return 0;
}

static void publish_audience(cai_cli_form_host *host, pending_form *form,
                             const uint64_t *audience, size_t count) {
  size_t i, j;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; i++) {
    form_viewer *viewer = &form->viewers[i];
    if (viewer->attachment && !contains(audience, count, viewer->attachment)) {
      if (viewer->opened)
        (void)send(host, form, viewer->attachment, CAI_CLI_FORM_DISMISS, 0U,
                   NULL, 0U);
      memset(viewer, 0, sizeof(*viewer));
    }
  }
  for (i = 0U; i < count; i++) {
    form_viewer *viewer = NULL;
    for (j = 0U; j < CAI_ATTACHMENT_LIMIT; j++) {
      if (form->viewers[j].attachment == audience[i]) {
        viewer = &form->viewers[j];
        break;
      }
      if (form->viewers[j].attachment == 0U && viewer == NULL)
        viewer = &form->viewers[j];
    }
    if (viewer != NULL) {
      viewer->attachment = audience[i];
      (void)publish(host, form, viewer);
    }
  }
}

void cai_cli_form_host_pump(cai_cli_form_host *host, uint64_t generation,
                            uint64_t conversation, const uint64_t *audience,
                            size_t count) {
  eventfd_t signals;
  pending_form **link;
  if (host == NULL)
    return;
  while (eventfd_read(host->fd, &signals) < 0 && errno == EINTR) {
  }
  pthread_mutex_lock(&host->lock);
  link = &host->next;
  while (*link != NULL) {
    pending_form *form = *link;
    if (form->code != CAI_OK)
      settle(host, link, form->code, form->reason);
    else if (count == 0U || conversation == 0U || generation == 0U)
      settle(host, link, CAI_ERR_CANCELLED,
             "operator interaction requires an attached CAI frontend");
    else if (form->header.generation != 0U &&
             (form->header.generation != generation ||
              form->header.conversation != conversation))
      settle(host, link, CAI_ERR_CANCELLED,
             "operator interaction scope changed");
    else {
      form->header.conversation = conversation;
      form->header.generation = generation;
      publish_audience(host, form, audience, count);
      link = &form->next;
    }
  }
  pthread_mutex_unlock(&host->lock);
}

void cai_cli_form_host_answer(cai_cli_form_host *host, uint64_t attachment,
                              const cai_cli_form_document *answer) {
  pending_form **link;
  if (host == NULL)
    return;
  pthread_mutex_lock(&host->lock);
  for (link = &host->next; *link != NULL; link = &(*link)->next) {
    pending_form *form = *link;
    size_t i;
    if (form->header.request != answer->header.request ||
        form->header.generation != answer->header.generation ||
        form->header.conversation != answer->header.conversation ||
        form->code != CAI_OK || now_ms() >= form->deadline)
      continue;
    for (i = 0U; i < CAI_ATTACHMENT_LIMIT; i++)
      if (form->viewers[i].attachment == attachment && form->viewers[i].shown)
        break;
    if (i != CAI_ATTACHMENT_LIMIT) {
      unsigned int field = 0U;
      cai_error error;
      int rc;
      cai_error_init(&error);
      rc = form->validate(form->context, answer->data, answer->used, &field,
                          &error);
      if (rc == CAI_OK)
        settle(host, link, CAI_OK, NULL);
      else {
        const char *message =
            error.message != NULL ? error.message : "Invalid form response";
        size_t length = strlen(message);
        if (length > 1024U) {
          message = "Invalid form response";
          length = strlen(message);
        }
        (void)send(host, form, attachment, CAI_CLI_FORM_ERROR, field, message,
                   length);
      }
      cai_error_cleanup(&error);
    }
    break;
  }
  pthread_mutex_unlock(&host->lock);
}

static int form_wait(cai_cli_form_host *host, const char *document,
                     size_t length, long timeout_ms, int (*cancelled)(void),
                     int (*progress)(void *, cai_error *),
                     void *progress_context, cai_cli_form_validate validate,
                     void *context, cai_error *error) {
  pending_form *form;
  pending_form **link;
  int rc;
  if (host == NULL)
    return cai_cli_error(error, CAI_ERR_CANCELLED,
                         "operator interaction requires a CAI workspace");
  if (length == 0U || length > CAI_CLI_FORM_DOCUMENT_MAX || timeout_ms <= 0L)
    return cai_cli_error(error, CAI_ERR_LIMIT,
                         "invalid workspace form size or timeout");
  form = calloc(1U, sizeof(*form));
  if (form == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "allocate pending operator interaction");
  pthread_mutex_lock(&host->lock);
  if (host->stopped || host->count == PENDING_FORMS_MAX ||
      host->next_id == UINT64_MAX) {
    pthread_mutex_unlock(&host->lock);
    free(form);
    return cai_cli_error(error, CAI_ERR_LIMIT,
                         "workspace cannot accept another interaction");
  }
  form->header.kind = CAI_PROTOCOL_FORM;
  form->header.request = ++host->next_id;
  form->document = document;
  form->length = length;
  form->deadline = now_ms() + timeout_ms;
  form->validate = validate;
  form->context = context;
  for (link = &host->next; *link != NULL; link = &(*link)->next) {
  }
  *link = form;
  ++host->count;
  wake(host);
  while (!form->done) {
    struct timespec until = {0, 0};
    (void)clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 50000000L;
    if (until.tv_nsec >= 1000000000L) {
      ++until.tv_sec;
      until.tv_nsec -= 1000000000L;
    }
    if (progress != NULL) {
      pthread_mutex_unlock(&host->lock);
      rc = progress(progress_context, error);
      pthread_mutex_lock(&host->lock);
      if (rc != CAI_OK) {
        if (!form->done) {
          for (link = &host->next; *link != form; link = &(*link)->next) {
          }
          settle(host, link, rc, NULL);
        }
        pthread_mutex_unlock(&host->lock);
        free(form);
        return rc;
      }
    } else {
      (void)pthread_cond_timedwait(&host->changed, &host->lock, &until);
    }
    if (!form->done && form->code == CAI_OK &&
        (now_ms() >= form->deadline || (cancelled != NULL && cancelled()))) {
      form->code = CAI_ERR_CANCELLED;
      form->reason = "operator interaction cancelled or expired";
      wake(host);
    }
  }
  rc = form->code;
  if (rc != CAI_OK)
    cai_cli_error(error, rc, form->reason);
  pthread_mutex_unlock(&host->lock);
  free(form);
  return rc;
}

int cai_cli_form_host_wait(cai_cli_form_host *host, const char *document,
                           size_t length, long timeout_ms,
                           int (*cancelled)(void),
                           cai_cli_form_validate validate, void *context,
                           cai_error *error) {
  return form_wait(host, document, length, timeout_ms, cancelled, NULL, NULL,
                   validate, context, error);
}

int cai_cli_form_host_confirm(cai_cli_form_host *host, const char *document,
                              size_t length, long timeout_ms,
                              int (*progress)(void *, cai_error *),
                              void *progress_context,
                              cai_cli_form_validate validate, void *context,
                              cai_error *error) {
  return form_wait(host, document, length, timeout_ms, NULL, progress,
                   progress_context, validate, context, error);
}

void cai_cli_form_host_stop(cai_cli_form_host *host) {
  if (host == NULL)
    return;
  pthread_mutex_lock(&host->lock);
  host->stopped = 1;
  while (host->next != NULL)
    settle(host, &host->next, CAI_ERR_CANCELLED, "workspace stopped");
  pthread_mutex_unlock(&host->lock);
}

void cai_cli_form_host_cancel(cai_cli_form_host *host) {
  if (host == NULL)
    return;
  pthread_mutex_lock(&host->lock);
  while (host->next != NULL)
    settle(host, &host->next, CAI_ERR_CANCELLED,
           "operator interaction cancelled");
  pthread_mutex_unlock(&host->lock);
}

void cai_cli_form_host_close(cai_cli_form_host *host) {
  if (host == NULL)
    return;
  cai_cli_form_host_stop(host);
  close(host->fd);
  pthread_cond_destroy(&host->changed);
  pthread_mutex_destroy(&host->lock);
  free(host);
}
