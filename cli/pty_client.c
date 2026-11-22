/** @file Softline foreground handoff on the existing CAI client connection. */
#define _GNU_SOURCE
#include "pty_client.h"
#include "error.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <time.h>
#include <unistd.h>

typedef struct frontend_terminal {
  cai_app_client *client;
  uint64_t id, generation, deadline;
  const char *term;
  int share;
  int epoll, ready, opened, eof, input_pending, status;
  uint64_t capture_first, capture_last;
  size_t output_at, output_length;
  char output[CAI_CLI_PTY_CHUNK];
  cai_cli_terminal_service_fn service;
  void *context;
  cai_error *error;
} frontend_terminal;

static uint64_t now_ms(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
    return 0U;
  return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

static int receive(void *context, uint64_t id, const cai_cli_pty_frame *frame,
                   cai_error *error) {
  frontend_terminal *terminal = context;
  (void)error;
  if (id != terminal->id || terminal->eof)
    return CAI_OK;
  if (frame->operation == CAI_CLI_PTY_READY && !terminal->ready)
    terminal->ready = 1;
  else if (frame->operation == CAI_CLI_PTY_INPUT_DONE &&
           terminal->input_pending)
    terminal->input_pending = 0;
  else if (frame->operation == CAI_CLI_PTY_OUTPUT && terminal->ready &&
           terminal->output_length == 0U && frame->length != 0U) {
    memcpy(terminal->output, frame->data, frame->length);
    terminal->output_at = 0U;
    terminal->output_length = frame->length;
  } else if (frame->operation == CAI_CLI_PTY_EXIT && frame->a <= 256U) {
    terminal->eof = terminal->ready = 1;
    terminal->status = frame->a == 256U ? -1 : (int)frame->a;
    terminal->capture_first = frame->capture_first;
    terminal->capture_last = frame->capture_last;
    if (frame->b != 0U)
      (void)cai_cli_error(terminal->error, CAI_ERR_TRANSPORT,
                          frame->length ? frame->data
                                        : "Workspace shell failed");
  } else {
    terminal->eof = 1;
    (void)cai_cli_error(terminal->error, CAI_ERR_PROTOCOL,
                        "Invalid workspace terminal response");
  }
  return CAI_OK;
}

static int send_frame(frontend_terminal *terminal, cai_cli_pty_operation op,
                      unsigned int a, unsigned int b, const char *data,
                      size_t length) {
  cai_cli_pty_frame frame;
  memset(&frame, 0, sizeof(frame));
  frame.operation = op;
  frame.a = a;
  frame.b = b;
  frame.share = op == CAI_CLI_PTY_OPEN ? terminal->share : 0;
  frame.data = data;
  frame.length = length;
  return cai_cli_app_client_pty(terminal->client, terminal->id,
                                terminal->generation, &frame,
                                terminal->error) == CAI_OK
             ? SL_OK
             : SL_ERROR_IO;
}

static int step(frontend_terminal *terminal, sl_terminal_event_t *event) {
  int timeout = -1;
  struct epoll_event events[8];
  uint64_t now;
  if (epoll_wait(terminal->epoll, events, 8, 0) < 0 && errno != EINTR)
    return SL_ERROR_IO;
  if (terminal->service(terminal->context, terminal->epoll, &timeout,
                        terminal->error) != CAI_OK ||
      terminal->error->code != CAI_OK)
    return SL_ERROR_IO;
  if (!terminal->ready) {
    now = now_ms();
    if (now >= terminal->deadline) {
      (void)cai_cli_error(terminal->error, CAI_ERR_TRANSPORT,
                          "Workspace shell startup timed out");
      return SL_ERROR_IO;
    }
    if (timeout < 0 || (uint64_t)timeout > terminal->deadline - now)
      timeout = (int)(terminal->deadline - now);
  }
  event->ready = terminal->ready;
  event->fd = terminal->epoll;
  event->interests = SL_WATCH_READ;
  event->timeout_ms = timeout;
  return SL_OK;
}

static int relay(void *context, sl_terminal_event_t *event) {
  frontend_terminal *terminal = context;
  size_t count;
  int rc;
  switch (event->operation) {
  case SL_TERMINAL_OPEN:
    terminal->deadline = now_ms() + 5000U;
    rc = send_frame(terminal, CAI_CLI_PTY_OPEN, event->rows, event->columns,
                    terminal->term, strlen(terminal->term));
    terminal->opened = rc == SL_OK;
    return rc;
  case SL_TERMINAL_STEP:
    return step(terminal, event);
  case SL_TERMINAL_READ:
    if (terminal->output_length == 0U)
      return terminal->eof ? SL_OK : SL_ERROR_NOT_READY;
    count = event->length < terminal->output_length ? event->length
                                                    : terminal->output_length;
    memcpy(event->data, terminal->output + terminal->output_at, count);
    terminal->output_at += count;
    terminal->output_length -= count;
    event->transferred = count;
    if (!terminal->eof && terminal->output_length == 0U)
      return send_frame(terminal, CAI_CLI_PTY_CREDIT, 0U, 0U, NULL, 0U);
    return SL_OK;
  case SL_TERMINAL_WRITE:
    if (terminal->eof)
      return SL_ERROR_NOT_READY;
    if (terminal->input_pending)
      return SL_ERROR_NOT_READY;
    count =
        event->length < CAI_CLI_PTY_CHUNK ? event->length : CAI_CLI_PTY_CHUNK;
    rc = send_frame(terminal, CAI_CLI_PTY_INPUT, 0U, 0U, event->data, count);
    if (rc == SL_OK) {
      terminal->input_pending = 1;
      event->transferred = count;
    }
    return rc;
  case SL_TERMINAL_RESIZE:
    return terminal->eof ? SL_OK
                         : send_frame(terminal, CAI_CLI_PTY_RESIZE, event->rows,
                                      event->columns, NULL, 0U);
  case SL_TERMINAL_CLOSE:
    if (terminal->opened && !terminal->eof) {
      cai_error ignored;
      cai_error_init(&ignored);
      {
        cai_error *error = terminal->error;
        terminal->error = &ignored;
        (void)send_frame(terminal, CAI_CLI_PTY_CLOSE, 0U, 0U, NULL, 0U);
        terminal->error = error;
      }
      cai_error_cleanup(&ignored);
    }
    return SL_OK;
  }
  return SL_ERROR_INVALID;
}

int cai_cli_pty_handoff(sl_t *editor, cai_app_client *client, uint64_t id,
                        uint64_t generation, const char *term, int share,
                        cai_cli_terminal_service_fn service, void *context,
                        cai_cli_pty_result *result, cai_error *error) {
  frontend_terminal *terminal = calloc(1U, sizeof(*terminal));
  int rc;
  if (terminal == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "Allocate terminal relay");
  terminal->epoll = epoll_create1(EPOLL_CLOEXEC);
  if (terminal->epoll < 0) {
    free(terminal);
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "Watch workspace connection during terminal handoff");
  }
  terminal->client = client;
  terminal->id = id;
  terminal->generation = generation;
  terminal->term = term != NULL ? term : "";
  terminal->share = share;
  terminal->service = service;
  terminal->context = context;
  terminal->error = error;
  terminal->status = -1;
  cai_cli_app_client_pty_receiver(client, receive, terminal);
  rc = sl_terminal_handoff(editor, relay, terminal);
  if (rc == SL_TERMINAL_ESCAPED && share) {
    uint64_t until = now_ms() + 5000U;
    /* Confirm the owner-recorded range before opening journal catch-up. */
    while (!terminal->eof && now_ms() < until) {
      sl_terminal_event_t event;
      struct pollfd fd;
      memset(&event, 0, sizeof(event));
      if (step(terminal, &event) != SL_OK || terminal->eof)
        break;
      fd.fd = event.fd;
      fd.events = POLLIN;
      (void)poll(&fd, 1U, 50);
    }
  }
  cai_cli_app_client_pty_receiver(client, NULL, NULL);
  result->escaped = rc == SL_TERMINAL_ESCAPED;
  result->status = terminal->status < 0 ? 127 : terminal->status;
  result->capture_first = terminal->capture_first;
  result->capture_last = terminal->capture_last;
  close(terminal->epoll);
  free(terminal);
  if (error->code != CAI_OK)
    return error->code;
  return rc == SL_OK || result->escaped
             ? CAI_OK
             : cai_cli_error(error, CAI_ERR_TRANSPORT, "Relay workspace shell");
}
