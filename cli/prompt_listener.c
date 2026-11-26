/** @file Route complete TCP receipts to native Softline simulation or queue. */
#include "prompt_listener.h"
#include "error.h"
#include "prompt_receipt.h"
#include <stdlib.h>
#include <string.h>

struct cai_cli_prompt_listener {
  cai_net *listener;
  cai_cli_prompt_receipt receipt;
  cai_cli_prompt_scope_fn scope;
  cai_cli_prompt_notice_fn notice;
  cai_cli_prompt_changed_fn changed;
  void *context;
  cai_cli_prompt_scope original, simulation_scope;
  sl_t *watch_editor;
  sl_watch_id_t listen_watch, peer_watch;
  int listening, peer_watched;
  const cai_cli_typing *typing;
};

static int same_scope(const cai_cli_prompt_scope *a,
                      const cai_cli_prompt_scope *b) {
  return b->ready && a->attachment == b->attachment &&
         a->generation == b->generation && a->epoch == b->epoch &&
         a->editor == b->editor && !memcmp(a->instance, b->instance, 16U);
}

static void unwatch_peer(cai_cli_prompt_listener *p) {
  if (p->peer_watched) {
    (void)sl_watch_remove(p->watch_editor, p->peer_watch);
    p->peer_watched = 0;
  }
}

static void finish(cai_cli_prompt_listener *p, const char *message) {
  unwatch_peer(p);
  cai_cli_prompt_receipt_close(&p->receipt, message != NULL);
  if (p->changed != NULL)
    p->changed(p->context);
  if (message != NULL && p->notice != NULL)
    p->notice(p->context, message);
}

static void cancel_simulation(cai_cli_prompt_listener *p) {
  if (p->simulation_scope.editor != NULL) {
    (void)sl_cancel_prompt_simulation(p->simulation_scope.editor);
    p->simulation_scope.editor = NULL;
  }
}

static void scope_update(cai_cli_prompt_listener *p,
                         const cai_cli_prompt_scope *current) {
  if (p->simulation_scope.editor != NULL &&
      (current->parked || !same_scope(&p->simulation_scope, current)))
    cancel_simulation(p);
  if (p->receipt.peer != NULL && !same_scope(&p->original, current))
    finish(p, "TCP prompt discarded: attachment authority or active session "
              "changed.");
}

static void admit(cai_cli_prompt_listener *p,
                  const cai_cli_prompt_scope *scope) {
  sl_prompt_queue_entry_info_t draft;
  sl_queue_request_t request;
  sl_queue_request_id_t id;
  sl_prompt_simulation_options_t simulation;
  char *text = sl_prepare_prompt(scope->editor, p->receipt.text);
  int rc;

  if (text == NULL) {
    finish(p, "TCP prompt rejected: cannot prepare prompt.");
    return;
  }
  if (*text == '\0') {
    sl_free_string(scope->editor, text);
    finish(p, NULL);
    return;
  }
  rc = sl_prompt_queue_draft_info(scope->editor, &draft);
  if (rc == SL_OK &&
      (scope->parked || draft.id != 0U || *sl_buffer(scope->editor) != '\0')) {
    memset(&request, 0, sizeof(request));
    request.operation = SL_QUEUE_OFFER;
    request.mode = SL_PROMPT_QUEUE_MODE_QUEUED;
    request.text = text;
    rc = sl_queue_backend_request(scope->editor, &request, &id);
  } else if (rc == SL_OK) {
    memset(&simulation, 0, sizeof(simulation));
    simulation.start_delay_ms = p->typing->start_ms;
    simulation.character_delay_ms = p->typing->pace_ms;
    simulation.submit_delay_ms = p->typing->enter_ms;
    simulation.mode = p->typing->steer ? SL_PROMPT_QUEUE_MODE_STEER
                                       : SL_PROMPT_QUEUE_MODE_QUEUED;
    rc = sl_simulate_prompt(scope->editor, text, &simulation);
    if (rc == SL_OK)
      p->simulation_scope = *scope;
  }
  sl_free_string(scope->editor, text);
  finish(p, rc == SL_OK
                ? NULL
                : "TCP prompt handoff failed; no queue entry was submitted.");
}

static int ready(sl_t *editor, const sl_watch_event_t *event, void *context) {
  cai_cli_prompt_listener *p = context;
  cai_cli_prompt_scope scope;
  (void)editor;
  memset(&scope, 0, sizeof(scope));
  p->scope(p->context, &scope);
  scope_update(p, &scope);
  if (event->fd == cai_net_fd(p->listener)) {
    unsigned int accepted;
    int refused = 0;
    for (accepted = 0U; accepted < 8U; accepted++) {
      cai_net *peer = NULL;
      if (cai_net_accept(p->listener, &peer, NULL) != CAI_OK || peer == NULL)
        break;
      if (p->receipt.peer != NULL || !scope.ready) {
        cai_net_close(peer, 1);
        refused = 1;
      } else if (cai_cli_prompt_receipt_begin(&p->receipt, peer) != 0) {
        cai_net_close(peer, 1);
        p->notice(p->context, "TCP prompt rejected: cannot allocate prompt.");
      } else {
        p->original = scope;
        if (sl_watch_add(p->watch_editor, cai_net_fd(peer), SL_WATCH_READ,
                         ready, p, &p->peer_watch) != SL_OK)
          finish(p, "TCP prompt rejected: cannot watch incoming socket.");
        else {
          p->peer_watched = 1;
          if (p->changed != NULL)
            p->changed(p->context);
        }
      }
    }
    if (refused && p->notice != NULL)
      p->notice(p->context, "TCP prompt connection rejected: listener is busy "
                            "or attachment cannot admit input.");
  } else if (p->receipt.peer != NULL &&
             event->fd == cai_net_fd(p->receipt.peer)) {
    const char *error = NULL;
    int rc = cai_cli_prompt_receipt_read(&p->receipt, &error);
    if (rc < 0)
      finish(p, error);
    else if (rc > 0)
      admit(p, &scope);
  }
  return SL_OK;
}

int cai_cli_prompt_listener_open(const char *address, int ipv6,
                                 const cai_cli_typing *typing,
                                 cai_cli_prompt_scope_fn scope,
                                 cai_cli_prompt_notice_fn notice,
                                 cai_cli_prompt_changed_fn changed,
                                 void *context, cai_cli_prompt_listener **out,
                                 cai_error *error) {
  cai_net_config config;
  cai_cli_prompt_listener *p;
  int rc;
  *out = NULL;
  p = calloc(1U, sizeof(*p));
  if (p == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate TCP prompt listener");
  p->scope = scope;
  p->notice = notice;
  p->changed = changed;
  p->context = context;
  p->typing = typing;
  cai_net_config_init(&config);
  config.address = address;
  config.ipv6 = ipv6;
  rc = cai_net_open(&config, &p->listener, error);
  if (rc != CAI_OK)
    free(p);
  else
    *out = p;
  return rc;
}

int cai_cli_prompt_listener_watch(cai_cli_prompt_listener *p, sl_t *editor,
                                  cai_error *error) {
  cai_cli_prompt_scope scope;
  if (p == NULL)
    return CAI_OK;
  memset(&scope, 0, sizeof(scope));
  p->scope(p->context, &scope);
  scope_update(p, &scope);
  if (p->watch_editor == editor)
    return CAI_OK;
  unwatch_peer(p);
  if (p->listening) {
    (void)sl_watch_remove(p->watch_editor, p->listen_watch);
    p->listening = 0;
  }
  p->watch_editor = editor;
  if (editor == NULL)
    return CAI_OK;
  if (sl_watch_add(editor, cai_net_fd(p->listener), SL_WATCH_READ, ready, p,
                   &p->listen_watch) != SL_OK)
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "watch TCP prompt listener");
  p->listening = 1;
  if (p->receipt.peer != NULL) {
    if (sl_watch_add(editor, cai_net_fd(p->receipt.peer), SL_WATCH_READ, ready,
                     p, &p->peer_watch) != SL_OK)
      return cai_cli_error(error, CAI_ERR_TRANSPORT,
                           "watch incoming TCP prompt");
    p->peer_watched = 1;
  }
  return CAI_OK;
}

const char *cai_cli_prompt_listener_address(const cai_cli_prompt_listener *p) {
  return p != NULL ? cai_net_local(p->listener) : "";
}

int cai_cli_prompt_listener_active(const cai_cli_prompt_listener *p) {
  return p != NULL && p->receipt.peer != NULL;
}

void cai_cli_prompt_listener_cancel(cai_cli_prompt_listener *p) {
  if (p != NULL) {
    cancel_simulation(p);
    if (p->receipt.peer != NULL)
      finish(p, "TCP prompt receipt cancelled; partial input discarded.");
  }
}

void cai_cli_prompt_listener_close(cai_cli_prompt_listener *p) {
  if (p != NULL) {
    cancel_simulation(p);
    unwatch_peer(p);
    if (p->listening)
      (void)sl_watch_remove(p->watch_editor, p->listen_watch);
    cai_cli_prompt_receipt_close(&p->receipt, 1);
    cai_net_close(p->listener, 0);
    free(p);
  }
}
