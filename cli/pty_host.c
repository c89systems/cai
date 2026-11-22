/** @file Softline's server PTY, driven by the workspace owner. */
#include "pty_host.h"
#include "error.h"
#include <softline/terminal.h>
#include <stdlib.h>
#include <string.h>

typedef struct host_terminal {
  sl_terminal_session_t *session;
  sl_terminal_event_t wait;
  char input[CAI_CLI_PTY_CHUNK], output[CAI_CLI_PTY_CHUNK];
  size_t input_at, input_length;
  int ready, output_pending, eof;
} host_terminal;

static int geometry(host_terminal *terminal, sl_terminal_operation_t operation,
                    const cai_cli_pty_frame *frame) {
  sl_terminal_event_t event;
  memset(&event, 0, sizeof(event));
  event.operation = operation;
  event.rows = frame->a;
  event.columns = frame->b;
  return sl_terminal_session_dispatch(terminal->session, &event);
}

static int open_terminal(void **out, const char *directory,
                         cai_environment *environment,
                         const cai_cli_pty_frame *frame, cai_error *error) {
  host_terminal *terminal;
  sl_terminal_session_config_t config;
  char term[128];
  const char *program;
  size_t i;
  if (frame->a == 0U || frame->b == 0U || frame->length >= sizeof(term))
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Invalid terminal geometry or TERM");
  for (i = 0U; i < frame->length; ++i)
    if ((unsigned char)frame->data[i] < 33U ||
        (unsigned char)frame->data[i] > 126U)
      return cai_cli_error(error, CAI_ERR_INVALID, "Invalid terminal type");
  if (frame->length != 0U)
    memcpy(term, frame->data, frame->length);
  term[frame->length] = '\0';
  terminal = calloc(1U, sizeof(*terminal));
  if (terminal == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "Allocate workspace shell");
  program = cai_environment_get(environment, "SHELL");
  sl_terminal_session_config_init(&config);
  config.program = program != NULL && *program ? program : "/bin/sh";
  config.directory = directory;
  config.environment = cai_environment_entries(environment);
  config.terminal_type = term[0] != '\0' ? term : "xterm-256color";
  terminal->session = sl_terminal_session_create(&config);
  if (terminal->session == NULL) {
    free(terminal);
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "Create workspace shell with owner environment");
  }
  terminal->wait.fd = -1;
  terminal->wait.timeout_ms = 0;
  *out = terminal;
  return geometry(terminal, SL_TERMINAL_OPEN, frame) == SL_OK
             ? CAI_OK
             : cai_cli_error(error, CAI_ERR_TRANSPORT, "Open workspace shell");
}

static int receive(void *context, const cai_cli_pty_frame *frame,
                   cai_error *error) {
  host_terminal *terminal = context;
  if (frame->operation == CAI_CLI_PTY_INPUT && terminal->ready &&
      !terminal->eof && terminal->input_length == 0U && frame->length != 0U) {
    memcpy(terminal->input, frame->data, frame->length);
    terminal->input_at = 0U;
    terminal->input_length = frame->length;
  } else if (frame->operation == CAI_CLI_PTY_CREDIT && frame->length == 0U &&
             terminal->output_pending) {
    terminal->output_pending = 0;
  } else if (frame->operation == CAI_CLI_PTY_RESIZE && frame->length == 0U) {
    if (!terminal->eof &&
        geometry(terminal, SL_TERMINAL_RESIZE, frame) != SL_OK)
      return cai_cli_error(error, CAI_ERR_TRANSPORT, "Resize workspace shell");
  } else
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "Invalid workspace shell input");
  return CAI_OK;
}

static void prepare(void *context, struct pollfd *fd, long *timeout,
                    int can_send) {
  host_terminal *terminal = context;
  long wait = terminal->wait.timeout_ms;
  fd->fd = terminal->wait.fd;
  fd->events = 0;
  if (!can_send) {
    fd->fd = -1;
    return;
  }
  fd->events = ((terminal->wait.interests & SL_WATCH_READ) != 0U && can_send &&
                        !terminal->output_pending && !terminal->eof
                    ? POLLIN
                    : 0) |
               ((terminal->wait.interests & SL_WATCH_WRITE) != 0U &&
                        terminal->input_length != 0U
                    ? POLLOUT
                    : 0);
  if (fd->events == 0)
    fd->fd = -1;
  if (terminal->eof)
    wait = 10L;
  if (wait >= 0L && (*timeout < 0L || *timeout > wait))
    *timeout = wait;
}

static int pump(void *context, int can_send, cai_cli_pty_frame *frame,
                int *produced, cai_error *error) {
  host_terminal *terminal = context;
  sl_terminal_event_t event;
  int rc, status;
  *produced = 0;
  if (!can_send)
    return CAI_OK;
  memset(&event, 0, sizeof(event));
  if (!terminal->eof) {
    event.operation = SL_TERMINAL_STEP;
    rc = sl_terminal_session_dispatch(terminal->session, &event);
    terminal->wait = event;
    if (rc != SL_OK)
      return cai_cli_error(error, CAI_ERR_TRANSPORT,
                           "Workspace shell launch or I/O failed");
    if (!event.ready)
      return CAI_OK;
    if (!terminal->ready) {
      terminal->ready = 1;
      frame->operation = CAI_CLI_PTY_READY;
      *produced = 1;
      return CAI_OK;
    }
    memset(&event, 0, sizeof(event));
    if (terminal->input_length != 0U) {
      event.operation = SL_TERMINAL_WRITE;
      event.data = terminal->input + terminal->input_at;
      event.length = terminal->input_length;
      rc = sl_terminal_session_dispatch(terminal->session, &event);
      if (rc != SL_OK && rc != SL_ERROR_NOT_READY)
        return cai_cli_error(error, CAI_ERR_TRANSPORT, "Write workspace shell");
      terminal->input_at += event.transferred;
      terminal->input_length -= event.transferred;
      if (terminal->input_length != 0U)
        terminal->wait.interests |= SL_WATCH_WRITE;
      if (terminal->input_length == 0U) {
        frame->operation = CAI_CLI_PTY_INPUT_DONE;
        *produced = 1;
        return CAI_OK;
      }
    }
    if (terminal->output_pending)
      return CAI_OK;
    memset(&event, 0, sizeof(event));
    event.operation = SL_TERMINAL_READ;
    event.data = terminal->output;
    event.length = sizeof(terminal->output);
    rc = sl_terminal_session_dispatch(terminal->session, &event);
    if (rc == SL_ERROR_NOT_READY)
      return CAI_OK;
    if (rc != SL_OK)
      return cai_cli_error(error, CAI_ERR_TRANSPORT, "Read workspace shell");
    if (event.transferred != 0U) {
      frame->operation = CAI_CLI_PTY_OUTPUT;
      frame->data = terminal->output;
      frame->length = event.transferred;
      terminal->output_pending = 1;
      *produced = 1;
      return CAI_OK;
    }
    terminal->eof = 1;
  }
  if (sl_terminal_session_status(terminal->session, &status) == SL_OK) {
    frame->operation = CAI_CLI_PTY_EXIT;
    frame->a = status < 0 ? 256U : (unsigned int)status;
    *produced = 1;
  }
  return CAI_OK;
}

static void close_terminal(void **slot) {
  host_terminal *terminal = *slot;
  if (terminal != NULL &&
      sl_terminal_session_destroy(terminal->session) == SL_OK) {
    free(terminal);
    *slot = NULL;
  }
}

const cai_cli_pty_host_ops cai_cli_softline_pty = {
    open_terminal, receive, prepare, pump, close_terminal};
