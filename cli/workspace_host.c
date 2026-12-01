#define _POSIX_C_SOURCE 200809L
#include "workspace_host.h"
#include "catalog_wire.h"
#include "commands.h"
#include "identity.h"
#include "image_upload.h"
#include "input_wire.h"
#include "log.h"
#include "network_wire.h"
#include "pouch_stream.h"
#include "status_wire.h"
#include "transcript_feed.h"
#include "workspace_claims.h"
#include <cai/workspace_server.h>
#include <limits.h>
#include <openssl/sha.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define COMMANDS_CAPACITY (64U * 1024U)

typedef struct catalog_cursor {
  uint64_t revision, index;
  int complete;
} catalog_cursor;
typedef struct catalog_names {
  char **names;
  size_t count;
  int published;
} catalog_names;

typedef struct host_peer {
  cai_cli_workspace_host *host;
  uint64_t attachment;
  cai_cli_input_wire_decoder *decoder;
  cai_cli_network_decoder *network_decoder;
  cai_cli_form_decoder *form_decoder;
  cai_cli_form_document form_answer;
  int form_subscribed;
  cai_cli_transcript_decoder *transcript_decoder;
  cai_input_connection *input;
  unsigned long long producer, draft_ticket, draft_offer;
  int draft_subscribed;
  unsigned long long binding_request, snapshot_request;
  uint64_t stream, stream_high, status_revision;
  uint64_t prompt_stream, prompt_request, prompt_generation,
      prompt_conversation;
  unsigned char prompt_digest[SHA256_DIGEST_LENGTH];
  int prompt_code;
  unsigned long long prompt_position;
  char prompt_reason[192];
  int detached, binding, managed_delivery, queue_stopped;
  int shared;
  uint64_t cancel_request, cancel_generation, cancel_conversation;
  int cancel_code;
  char cancel_reason[192];
  int selecting;
  uint64_t selection_request, selection_generation;
  int selection_managed;
  char selection[129], selection_agent[129];
  cai_agent_runtime *shell_runtime;
  uint64_t shell_id, shell_sequence, shell_high, shell_generation,
      shell_conversation, shell_started;
  catalog_cursor catalogs[CAI_CLI_CATALOG_KINDS];
  void *pty;
  uint64_t pty_id, pty_generation;
  int pty_closing, pty_shared, pty_browser;
  uint64_t commands_cursor;
  int commands_reset;
  int typing_subscribed, typing_pending;
  cai_cli_image_upload *upload;
  uint64_t image_id, image_generation, image_session, image_deadline;
} host_peer;
typedef struct commands_session {
  struct commands_session *next;
  char id[CAI_AGENT_SESSION_ID_MAX];
} commands_session;
struct cai_cli_workspace_host {
  cai_workspace_server *server;
  cai_app_bridge *bridge;
  const char *directory;
  cai_environment *pty_environment;
  int pty_disabled, browser_pty_enabled;
  unsigned char *commands;
  uint64_t commands_end;
  int commands_cr;
  commands_session *commands_sessions;
  cai_cli_typing typing;
  const char *clipboard_directory;
  size_t image_limit;
  pslog_logger *logger;
  cai_input_controller_config admission;
  cai_input_controller *input;
  cai_cli_transcript_publisher *history;
  cai_cli_pouch *pouch;
  unsigned int prompt_limit;
  cai_agent_runtime *catalog_runtime;
  uint64_t catalog_revisions[CAI_CLI_CATALOG_KINDS];
  catalog_names choices[CAI_CLI_CATALOG_KINDS];
  char reasoning_model[CAI_CLI_MODEL_ID_MAX + 1U];
  char session[129];
  uint64_t generation, controller;
  cai_cli_network_host *network;
  cai_cli_form_host *forms;
  cai_cli_network_host_config network_config;
  char network_instance[33];
  cai_app_view status;
  int (*cancel)(void *, cai_error *);
  void *cancel_context;
  int (*select)(void *, const char *, const char *, cai_error *);
  void *select_context;
  host_peer peers[CAI_ATTACHMENT_LIMIT];
};
static int output_begin(void *context, const cai_protocol_header *header,
                        uint32_t size, cai_error *error) {
  host_peer *peer = context;
  return cai_workspace_server_begin(peer->host->server, peer->attachment,
                                    header, size, error);
}
static int output_write(void *context, const c89cbor_token *token,
                        cai_error *error) {
  host_peer *peer = context;
  return cai_workspace_server_write(peer->host->server, peer->attachment, token,
                                    error);
}
static int output_end(void *context, cai_error *error) {
  host_peer *peer = context;
  return cai_workspace_server_end(peer->host->server, peer->attachment, error);
}
static int publish_form(void *context, const cai_cli_form_frame *frame,
                        cai_error *error) {
  cai_cli_workspace_host *host = context;
  cai_cli_input_wire_output output;
  size_t i, pending;
  int rc;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; i++) {
    host_peer *peer = &host->peers[i];
    if (peer->attachment != frame->header.attachment || peer->detached)
      continue;
    rc = cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                      error);
    if (rc != CAI_OK)
      return rc;
    if (pending > 65536U && frame->operation != CAI_CLI_FORM_DISMISS &&
        frame->operation != CAI_CLI_FORM_ERROR)
      return CAI_ERR_LIMIT;
    output.context = peer;
    output.begin = output_begin;
    output.write = output_write;
    output.end = output_end;
    return cai_cli_form_wire_write(&output, frame, error);
  }
  return CAI_ERR_INVALID;
}
cai_cli_form_host *cai_cli_workspace_host_forms(cai_cli_workspace_host *host) {
  return host != NULL ? host->forms : NULL;
}
static int send_message(host_peer *peer, const cai_cli_input_wire_message *m,
                        cai_error *error) {
  cai_cli_input_wire_output output;
  output.context = peer;
  output.begin = output_begin;
  output.write = output_write;
  output.end = output_end;
  return cai_cli_input_wire_write(&output, m, error);
}

static int send_typing(host_peer *peer, const char *prompt, cai_error *error) {
  cai_cli_input_wire_message message;
  memset(&message, 0, sizeof(message));
  message.header.kind = CAI_PROTOCOL_TYPING;
  message.typing = peer->host->typing;
  message.type_text = prompt;
  return send_message(peer, &message, error);
}

void cai_cli_workspace_host_typing(cai_cli_workspace_host *host,
                                   const cai_cli_typing *typing) {
  size_t i;
  if (host == NULL)
    return;
  host->typing = *typing;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
    host->peers[i].typing_pending = host->peers[i].typing_subscribed;
}

int cai_cli_workspace_host_type(cai_cli_workspace_host *host, const char *text,
                                int *offered, cai_error *error) {
  cai_attachment_state state;
  size_t i;
  int rc;
  *offered = 0;
  if (host == NULL)
    return CAI_OK;
  rc = cai_workspace_server_get_state(host->server, &state, error);
  if (rc != CAI_OK || state.phase != CAI_ATTACHMENT_READY)
    return rc;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    size_t pending;
    if (peer->shared && peer->attachment != 0U && peer->typing_subscribed &&
        !peer->detached &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     NULL) == CAI_OK &&
        pending <= 65536U) {
      rc = send_typing(peer, text, error);
      *offered = rc == CAI_OK;
      return rc;
    }
  }
  return CAI_OK;
}

int cai_cli_workspace_host_draft(cai_cli_workspace_host *host,
                                 unsigned long long producer,
                                 unsigned long long request, const char *text,
                                 cai_error *error) {
  cai_attachment_state state;
  size_t i;
  int rc;
  if (host == NULL || host->input == NULL || producer == 0U)
    return cai_cli_error(error, CAI_ERR_INVALID, "draft editor is unavailable");
  rc = cai_workspace_server_get_state(host->server, &state, error);
  if (rc != CAI_OK)
    return rc;
  for (i = 0U; state.phase == CAI_ATTACHMENT_READY && i < CAI_ATTACHMENT_LIMIT;
       ++i) {
    host_peer *peer = &host->peers[i];
    cai_cli_input_wire_message message;
    unsigned long long epoch;
    size_t pending;
    if (!peer->draft_subscribed || peer->producer != producer ||
        peer->input == NULL || peer->binding || peer->detached ||
        (!peer->shared && state.controller != peer->attachment))
      continue;
    if (request == 0U) {
      rc = cai_workspace_server_pending(host->server, peer->attachment,
                                        &pending, error);
      if (rc == CAI_OK && pending > 65536U)
        rc = cai_cli_error(error, CAI_ERR_LIMIT, "draft editor is catching up");
      return rc;
    }
    memset(&message, 0, sizeof(message));
    message.header.kind = CAI_PROTOCOL_DRAFT;
    message.header.request = request;
    message.request.text = text;
    rc = cai_input_controller_conversation(host->input, &epoch, error);
    if (rc == CAI_OK) {
      message.header.conversation = epoch;
      rc = send_message(peer, &message, error);
    }
    if (rc == CAI_OK && text != NULL) {
      peer->draft_ticket = request;
      peer->draft_offer = 0U;
    }
    return rc;
  }
  return cai_cli_error(error, CAI_ERR_INVALID, "draft editor is unavailable");
}

void cai_cli_workspace_host_commands(cai_cli_workspace_host *host, int text,
                                     const void *data, size_t length) {
  const unsigned char *bytes = data;
  size_t i;
  if (host == NULL || length == 0U)
    return;
  if (host->commands == NULL) {
    host->commands = malloc(COMMANDS_CAPACITY);
    if (host->commands == NULL)
      return;
  }
  for (i = 0U; i < length; ++i) {
    unsigned char byte = bytes[i];
    if (text && ((byte < ' ' && byte != '\n' && byte != '\t') || byte == 0x7fU))
      byte = '?';
    if (byte == '\n' && !host->commands_cr)
      host->commands[host->commands_end++ % COMMANDS_CAPACITY] = '\r';
    host->commands[host->commands_end++ % COMMANDS_CAPACITY] = byte;
    host->commands_cr = byte == '\r';
  }
}

int cai_cli_workspace_host_commands_session(cai_cli_workspace_host *host,
                                            const char *id) {
  commands_session *session;
  size_t length;
  if (host == NULL)
    return 0;
  for (session = host->commands_sessions; session != NULL;
       session = session->next)
    if (strcmp(session->id, id) == 0)
      return 0;
  length = strlen(id) + 1U;
  if (length > sizeof(session->id))
    return 0;
  session = malloc(sizeof(*session));
  if (session == NULL)
    return 0;
  memcpy(session->id, id, length);
  session->next = host->commands_sessions;
  host->commands_sessions = session;
  return 1;
}

static int commands_pending(const host_peer *peer) {
  return peer->commands_cursor != 0U &&
         (peer->commands_reset ||
          peer->commands_cursor - 1U < peer->host->commands_end);
}

static int output_commands(host_peer *peer, cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  cai_cli_input_wire_message message;
  uint64_t first = host->commands_end > COMMANDS_CAPACITY
                       ? host->commands_end - COMMANDS_CAPACITY
                       : 0U;
  uint64_t cursor = peer->commands_cursor - 1U;
  int rc;
  memset(&message, 0, sizeof(message));
  message.header.kind = CAI_PROTOCOL_COMMANDS;
  if (cursor < first || peer->commands_reset) {
    message.commands_reset = 1;
    cursor = first;
  } else {
    size_t at = (size_t)(cursor % COMMANDS_CAPACITY);
    uint64_t available = host->commands_end - cursor;
    size_t length = COMMANDS_CAPACITY - at;
    if (length > CAI_CLI_COMMANDS_CHUNK)
      length = CAI_CLI_COMMANDS_CHUNK;
    if (length > available)
      length = (size_t)available;
    message.commands = host->commands + at;
    message.commands_length = length;
    cursor += length;
  }
  rc = send_message(peer, &message, error);
  if (rc == CAI_OK) {
    peer->commands_reset = 0;
    peer->commands_cursor = cursor + 1U;
  }
  return rc;
}
static int send_pty(host_peer *peer, uint64_t id,
                    const cai_cli_pty_frame *frame, cai_error *error) {
  cai_cli_input_wire_message message;
  memset(&message, 0, sizeof(message));
  message.header.kind = CAI_PROTOCOL_PTY;
  message.header.request = id;
  message.pty = *frame;
  return send_message(peer, &message, error);
}
static void close_pty(host_peer *peer) {
  if (peer->pty != NULL) {
    peer->pty_closing = 1;
    peer->host->bridge->pty->close(&peer->pty);
  }
}
static int reject_pty(host_peer *peer, uint64_t id, const char *reason,
                      cai_error *error) {
  cai_cli_pty_frame reply;
  memset(&reply, 0, sizeof(reply));
  reply.operation = CAI_CLI_PTY_EXIT;
  reply.a = 256U;
  reply.b = 1U;
  reply.data = reason;
  reply.length = strlen(reason);
  if (reply.length > 191U)
    reply.length = 191U;
  return send_pty(peer, id, &reply, error);
}
static int send_status(host_peer *peer, uint64_t now, cai_error *error) {
  cai_cli_input_wire_output output;
  cai_app_view view = peer->host->status;
  output.context = peer;
  output.begin = output_begin;
  output.write = output_write;
  output.end = output_end;
  cai_app_view_elapsed(&view, now, &view.metrics.turn_elapsed_ms,
                       &view.goal.elapsed_seconds);
  return cai_cli_status_write(&output, &view, error);
}

/** The runtime's immutable skills catalog has at most 256 entries. Visiting
 * one indexed row with an early stop keeps socket backpressure bounded without
 * copying that catalog or adding another public runtime/catalog API. */
typedef struct catalog_row {
  host_peer *peer;
  size_t skip;
  int found, rc;
} catalog_row;
static int send_catalog(host_peer *peer, cai_app_catalog_kind kind,
                        cai_app_catalog_phase phase, const char *text, int code,
                        cai_error *error) {
  cai_cli_input_wire_output output;
  cai_app_catalog_event e;
  unsigned long long epoch;
  int rc = cai_input_controller_conversation(peer->host->input, &epoch, error);
  if (rc != CAI_OK)
    return rc;
  memset(&e, 0, sizeof(e));
  e.kind = kind;
  e.phase = phase;
  e.conversation = epoch;
  e.revision = peer->catalogs[kind].revision;
  e.index = peer->catalogs[kind].index;
  e.text = text;
  e.code = code;
  output.context = peer;
  output.begin = output_begin;
  output.write = output_write;
  output.end = output_end;
  return cai_cli_catalog_write(&output, &e, error);
}
static int catalog_item(void *context, const cai_skill_info *skill,
                        cai_error *error) {
  catalog_row *row = context;
  if (row->skip != 0U) {
    --row->skip;
    return CAI_OK;
  }
  row->found = 1;
  row->rc = send_catalog(row->peer, CAI_APP_CATALOG_SKILLS,
                         CAI_APP_CATALOG_ITEM, skill->name, CAI_OK, error);
  return row->rc == CAI_OK ? CAI_ERR_CANCELLED : row->rc;
}
static int catalog_pending_kind(const host_peer *peer,
                                cai_app_catalog_kind kind) {
  uint64_t revision = peer->host->catalog_revisions[kind];
  return peer->host->catalog_runtime != NULL &&
         (kind == CAI_APP_CATALOG_SKILLS ||
          peer->host->choices[kind].published) &&
         (peer->catalogs[kind].revision != revision ||
          !peer->catalogs[kind].complete);
}
static int catalog_pending(const host_peer *peer) {
  unsigned int kind;
  for (kind = 0U; kind < CAI_CLI_CATALOG_KINDS; ++kind)
    if (catalog_pending_kind(peer, (cai_app_catalog_kind)kind))
      return 1;
  return 0;
}
static int output_catalog_row(host_peer *peer, cai_app_catalog_kind kind,
                              cai_error *error) {
  catalog_cursor *cursor = &peer->catalogs[kind];
  cai_cli_workspace_host *host = peer->host;
  catalog_row row;
  int rc;
  if (cursor->revision != host->catalog_revisions[kind]) {
    cursor->revision = host->catalog_revisions[kind];
    cursor->index = 0U;
    cursor->complete = 0;
    return send_catalog(peer, kind, CAI_APP_CATALOG_BEGIN, "", CAI_OK, error);
  }
  if (kind == CAI_APP_CATALOG_SKILLS) {
    memset(&row, 0, sizeof(row));
    row.peer = peer;
    row.skip = (size_t)cursor->index;
    rc = cai_agent_runtime_visit_skills(host->catalog_runtime, catalog_item,
                                        &row, error);
    if (row.found) {
      if (row.rc == CAI_OK && rc == CAI_ERR_CANCELLED) {
        ++cursor->index;
        return CAI_OK;
      }
      return row.rc != CAI_OK ? row.rc : rc;
    }
    if (rc != CAI_OK)
      return rc;
  } else if (cursor->index < host->choices[kind].count) {
    rc = send_catalog(peer, kind, CAI_APP_CATALOG_ITEM,
                      host->choices[kind].names[cursor->index], CAI_OK, error);
    if (rc == CAI_OK)
      ++cursor->index;
    return rc;
  }
  cursor->complete = 1;
  return send_catalog(peer, kind, CAI_APP_CATALOG_END, "", CAI_OK, error);
}
static int output_catalog(host_peer *peer, cai_error *error) {
  unsigned int kind;
  int rc = CAI_OK;
  for (kind = 0U; rc == CAI_OK && kind < CAI_CLI_CATALOG_KINDS; ++kind)
    if (catalog_pending_kind(peer, (cai_app_catalog_kind)kind))
      rc = output_catalog_row(peer, (cai_app_catalog_kind)kind, error);
  return rc;
}
int cai_cli_workspace_host_catalog(cai_cli_workspace_host *host,
                                   cai_agent_runtime *runtime,
                                   cai_error *error) {
  if (host == NULL)
    return CAI_OK;
  if (runtime == NULL || host->input == NULL ||
      host->catalog_revisions[CAI_APP_CATALOG_SKILLS] == UINT64_MAX)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "open catalog context required");
  host->catalog_runtime = runtime;
  ++host->catalog_revisions[CAI_APP_CATALOG_SKILLS];
  return CAI_OK;
}

static void free_catalog_names(catalog_names *list) {
  while (list->count != 0U)
    free(list->names[--list->count]);
  free(list->names);
  memset(list, 0, sizeof(*list));
}

static int replace_choices(cai_cli_workspace_host *host,
                           cai_app_catalog_kind kind,
                           const cai_model_catalog *models,
                           const char *const *efforts, size_t count,
                           cai_error *error) {
  catalog_names list = {NULL, 0U, 1};
  size_t i, limit = CAI_CLI_CATALOG_LIMIT(kind);
  if (host->catalog_revisions[kind] == UINT64_MAX)
    return cai_cli_error(error, CAI_ERR_LIMIT, "completion catalog revision");
  if (count > limit)
    count = limit;
  if (count != 0U) {
    list.names = calloc(count, sizeof(*list.names));
    if (list.names == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM, "allocate completion names");
  }
  for (i = 0U; i < count; ++i) {
    const char *name = models != NULL ? models->entries[i].slug : efforts[i];
    if (*name == '\0' || strlen(name) > CAI_CLI_MODEL_ID_MAX ||
        strpbrk(name, " \t\r\n") != NULL)
      continue;
    list.names[list.count] = strdup(name);
    if (list.names[list.count] == NULL) {
      free_catalog_names(&list);
      return cai_cli_error(error, CAI_ERR_NOMEM, "copy completion name");
    }
    ++list.count;
  }
  free_catalog_names(&host->choices[kind]);
  host->choices[kind] = list;
  ++host->catalog_revisions[kind];
  return CAI_OK;
}

int cai_cli_workspace_host_models(cai_cli_workspace_host *host,
                                  const cai_model_catalog *models, size_t count,
                                  cai_error *error) {
  return host != NULL ? replace_choices(host, CAI_APP_CATALOG_MODELS, models,
                                        NULL, count, error)
                      : CAI_OK;
}

int cai_cli_workspace_host_reasoning(cai_cli_workspace_host *host,
                                     const char *model,
                                     const char *const *choices, size_t count,
                                     cai_error *error) {
  int rc;
  if (host == NULL)
    return CAI_OK;
  rc = replace_choices(host, CAI_APP_CATALOG_REASONING, NULL, choices, count,
                       error);
  if (rc == CAI_OK)
    snprintf(host->reasoning_model, sizeof(host->reasoning_model), "%s", model);
  return rc;
}

void cai_cli_workspace_host_reasoning_model(cai_cli_workspace_host *host,
                                            const char *model) {
  if (host != NULL && host->reasoning_model[0] != '\0' &&
      strcmp(host->reasoning_model, model) != 0) {
    (void)replace_choices(host, CAI_APP_CATALOG_REASONING, NULL, NULL, 0U,
                          NULL);
    host->reasoning_model[0] = '\0';
  }
}
static int send_transcript(host_peer *peer, const cai_transcript_event *event,
                           cai_error *error) {
  static const cai_protocol_kind kinds[] = {
      CAI_PROTOCOL_REPLAY_BEGIN,   CAI_PROTOCOL_STREAM_BEGIN,
      CAI_PROTOCOL_STREAM_CHUNK,   CAI_PROTOCOL_STREAM_END,
      CAI_PROTOCOL_REPLAY_END,     CAI_PROTOCOL_SUBSCRIPTION_ERROR,
      CAI_PROTOCOL_SHELL_OUTPUT,   CAI_PROTOCOL_SHELL_OUTPUT_END,
      CAI_PROTOCOL_TERMINAL_OUTPUT};
  cai_cli_transcript_message m;
  cai_cli_input_wire_output output;
  memset(&m, 0, sizeof(m));
  m.event = *event;
  m.header.kind = kinds[event->kind];
  m.header.request = m.header.stream = event->stream;
  m.header.conversation = event->conversation;
  if ((event->kind >= CAI_TRANSCRIPT_EVENT_BEGIN &&
       event->kind <= CAI_TRANSCRIPT_EVENT_END) ||
      event->kind == CAI_TRANSCRIPT_SHELL_OUTPUT ||
      event->kind == CAI_TRANSCRIPT_SHELL_OUTPUT_END ||
      event->kind == CAI_TRANSCRIPT_TERMINAL_OUTPUT)
    m.header.sequence = event->sequence;
  output.context = peer;
  output.begin = output_begin;
  output.write = output_write;
  output.end = output_end;
  return cai_cli_transcript_write(&output, &m, error);
}
static int transcript_error(host_peer *peer, uint64_t stream,
                            cai_transcript_failure failure, int code,
                            const char *reason, cai_error *error) {
  cai_transcript_event e;
  memset(&e, 0, sizeof(e));
  e.kind = CAI_TRANSCRIPT_ERROR;
  e.stream = stream;
  e.failure = failure;
  e.code = code;
  e.reason = reason;
  return send_transcript(peer, &e, error);
}
static int transcript_request(host_peer *peer, const cai_protocol_event *event,
                              cai_error *error) {
  const cai_cli_transcript_message *m = NULL;
  unsigned long long epoch;
  cai_error local;
  int rc;
  if (peer->transcript_decoder == NULL) {
    rc = cai_cli_transcript_decoder_open(&peer->transcript_decoder, error);
    if (rc != CAI_OK)
      return rc;
  }
  rc = cai_cli_transcript_decode(peer->transcript_decoder, event, &m, error);
  if (rc != CAI_OK || m == NULL)
    return rc;
  if (m->header.kind == CAI_PROTOCOL_UNSUBSCRIBE) {
    if (m->header.stream == peer->stream)
      cai_cli_transcript_feed_cancel(peer->host->history, peer->attachment,
                                     peer->stream);
    else
      return transcript_error(peer, m->header.stream,
                              CAI_TRANSCRIPT_CONTEXT_CLOSED, CAI_ERR_CANCELLED,
                              "Transcript subscription is not active", error);
    return CAI_OK;
  }
  if (m->header.kind == CAI_PROTOCOL_HISTORY_GET) {
    cai_error_init(&local);
    rc = peer->host->history != NULL && m->event.session != NULL &&
                 strcmp(m->event.session, peer->host->session) == 0 &&
                 m->header.request > peer->stream_high &&
                 m->event.position <= UINT_MAX && m->event.sequence == 0U &&
                 (m->event.collection == NULL || m->event.collection[0] == '\0')
             ? cai_input_controller_conversation(peer->host->input, &epoch,
                                                 &local)
             : cai_cli_error(
                   &local, CAI_ERR_INVALID,
                   "active session and fresh history request required");
    if (rc == CAI_OK && m->header.conversation != 0U &&
        m->header.conversation != epoch)
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "prompt-history session changed");
    if (m->header.request > peer->stream_high)
      peer->stream_high = m->header.request;
    if (rc == CAI_OK)
      rc = cai_cli_transcript_feed_prompts(
          peer->host->history, peer->attachment, m->header.request,
          (unsigned int)m->event.position, &local);
    if (rc == CAI_OK)
      peer->prompt_stream = m->header.request;
    else
      rc = transcript_error(
          peer, m->header.request, CAI_TRANSCRIPT_FAILED, rc,
          local.message != NULL ? local.message : "prompt-history unavailable",
          error);
    cai_error_cleanup(&local);
    return rc;
  }
  if (m->header.request <= peer->stream_high)
    return transcript_error(peer, m->header.request, CAI_TRANSCRIPT_FAILED,
                            CAI_ERR_INVALID, "Fresh subscription ID required",
                            error);
  cai_error_init(&local);
  if (peer->stream != 0U)
    cai_cli_transcript_feed_cancel(peer->host->history, peer->attachment,
                                   peer->stream);
  peer->stream = 0U;
  rc =
      peer->host->history != NULL && m->event.session != NULL &&
              strcmp(m->event.session, peer->host->session) == 0
          ? cai_input_controller_conversation(peer->host->input, &epoch, &local)
          : cai_cli_error(&local, CAI_ERR_INVALID,
                          "Active session and fresh subscription ID required");
  if (m->header.request > peer->stream_high)
    peer->stream_high = m->header.request;
  if (rc == CAI_OK && m->header.conversation != 0U &&
      m->header.conversation != epoch)
    rc = cai_cli_error(&local, CAI_ERR_INVALID, "Transcript session changed");
  if (rc == CAI_OK)
    rc = cai_cli_transcript_feed_request(peer->host->history, peer->attachment,
                                         m->header.request, m->event.collection,
                                         m->event.position, m->event.sequence,
                                         m->replay_turns, &local);
  if (rc == CAI_OK)
    peer->stream = peer->stream_high = m->header.request;
  else
    rc = transcript_error(peer, m->header.request, CAI_TRANSCRIPT_FAILED, rc,
                          local.message != NULL ? local.message
                                                : "Transcript request failed",
                          error);
  cai_error_cleanup(&local);
  return rc;
}
static int clock_ms(uint64_t *out, cai_error *error) {
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
    (void)cai_cli_error(error, CAI_ERR_TRANSPORT, "read workspace clock");
    return CAI_ERR_TRANSPORT;
  }
  *out = (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
  return CAI_OK;
}

static void close_image(host_peer *peer) {
  cai_cli_image_upload_close(peer->upload);
  peer->upload = NULL;
  peer->image_deadline = 0U;
}

static int send_image(host_peer *peer, const cai_protocol_header *request,
                      cai_cli_image_operation operation, uint64_t offset,
                      const char *data, cai_error *error) {
  cai_cli_input_wire_message reply;
  memset(&reply, 0, sizeof(reply));
  reply.header.kind = CAI_PROTOCOL_IMAGE;
  reply.header.request = request->request;
  reply.header.conversation = request->conversation;
  reply.image.operation = operation;
  reply.image.offset = offset;
  reply.image.data = data;
  reply.image.length = data != NULL ? strlen(data) : 0U;
  return send_message(peer, &reply, error);
}

/** Browser peers may operate the session without joining TUI election. */
static int authorize_session_control(host_peer *peer, uint64_t generation,
                                     cai_error *error);

static int image_request(host_peer *peer, const cai_cli_input_wire_message *m,
                         cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  const cai_protocol_header *h = &m->header;
  const cai_cli_image_frame *frame = &m->image;
  cai_error local;
  unsigned long long session = 0U;
  uint64_t now = 0U, offset = 0U;
  const char *path = NULL;
  int rc;
  if (frame->operation >= CAI_CLI_IMAGE_CREDIT)
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "Invalid clipboard request direction");
  if (frame->operation == CAI_CLI_IMAGE_ABORT) {
    if (h->request == peer->image_id)
      close_image(peer);
    return CAI_OK;
  }
  cai_error_init(&local);
  rc = authorize_session_control(peer, h->generation, &local);
  if (rc == CAI_OK && host->input != NULL)
    rc = cai_input_controller_conversation(host->input, &session, &local);
  if (rc == CAI_OK && (session == 0U || h->conversation != session))
    rc = cai_cli_error(&local, CAI_ERR_INVALID, "Clipboard session changed");
  if (rc == CAI_OK)
    rc = clock_ms(&now, &local);
  if (rc == CAI_OK && frame->operation == CAI_CLI_IMAGE_BEGIN) {
    if (h->request <= peer->image_id || peer->upload != NULL)
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "An image transfer is already open or invalid");
    else {
      peer->image_id = h->request;
      rc = cai_cli_image_upload_begin(host->clipboard_directory,
                                      host->image_limit, frame, &peer->upload,
                                      &local);
      peer->image_generation = h->generation;
      peer->image_session = h->conversation;
    }
  } else if (rc == CAI_OK &&
             (peer->upload == NULL || peer->image_id != h->request ||
              peer->image_generation != h->generation ||
              peer->image_session != h->conversation))
    rc = cai_cli_error(&local, CAI_ERR_INVALID, "Clipboard transfer is stale");
  else if (rc == CAI_OK && frame->operation == CAI_CLI_IMAGE_DATA) {
    rc = cai_cli_image_upload_write(peer->upload, frame, &local);
    if (rc == CAI_OK)
      offset = frame->offset + frame->length;
  } else if (rc == CAI_OK)
    rc =
        cai_cli_image_upload_finish(peer->upload, frame->offset, &path, &local);
  if (rc == CAI_OK) {
    rc = send_image(peer, h,
                    path != NULL ? CAI_CLI_IMAGE_STORED : CAI_CLI_IMAGE_CREDIT,
                    offset, path, error);
    if (path == NULL)
      peer->image_deadline = now + 30000U;
    else
      close_image(peer);
  } else {
    if (peer->image_id == h->request)
      close_image(peer);
    rc = send_image(
        peer, h, CAI_CLI_IMAGE_FAILED, 0U,
        local.message != NULL ? local.message : "Image upload failed", error);
  }
  cai_error_cleanup(&local);
  return rc;
}

static int receive_form(host_peer *peer, const cai_protocol_event *event,
                        cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  const cai_cli_form_frame *frame = NULL;
  unsigned long long conversation;
  int rc;
  if (peer->form_decoder == NULL) {
    rc = cai_cli_form_decoder_open(&peer->form_decoder, error);
    if (rc != CAI_OK)
      return rc;
  }
  rc = cai_cli_form_decode(peer->form_decoder, event, &frame, error);
  if (rc != CAI_OK || frame == NULL)
    return rc;
  if (frame->operation == CAI_CLI_FORM_SUBSCRIBE) {
    peer->form_subscribed = 1;
    return CAI_OK;
  }
  if (frame->operation < CAI_CLI_FORM_ANSWER_BEGIN ||
      frame->operation > CAI_CLI_FORM_ANSWER_END)
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "unexpected workspace form action");
  if (!peer->form_subscribed || peer->input == NULL || host->input == NULL ||
      peer->binding ||
      authorize_session_control(peer, frame->header.generation, NULL) !=
          CAI_OK ||
      cai_input_controller_conversation(host->input, &conversation, NULL) !=
          CAI_OK ||
      frame->header.conversation != conversation) {
    cai_cli_form_document_clear(&peer->form_answer);
    return CAI_OK;
  }
  rc = cai_cli_form_document_read(&peer->form_answer, frame,
                                  CAI_CLI_FORM_ANSWER_BEGIN, error);
  if (rc == CAI_OK && frame->operation == CAI_CLI_FORM_ANSWER_END) {
    cai_cli_form_host_answer(host->forms, peer->attachment, &peer->form_answer);
    cai_cli_form_document_clear(&peer->form_answer);
  }
  return rc;
}

static int expire_image(host_peer *peer, const cai_attachment_state *state,
                        uint64_t now, cai_error *error) {
  cai_protocol_header h;
  if (peer->upload == NULL ||
      (now < peer->image_deadline &&
       state->generation == peer->image_generation &&
       (peer->shared || state->controller == peer->attachment) &&
       peer->host->status.conversation == peer->image_session))
    return CAI_OK;
  memset(&h, 0, sizeof(h));
  h.request = peer->image_id;
  h.conversation = peer->image_session;
  close_image(peer);
  return send_image(peer, &h, CAI_CLI_IMAGE_FAILED, 0U,
                    "Clipboard transfer timed out or lost attachment authority",
                    error);
}
static int publish(cai_cli_workspace_host *host, cai_error *error) {
  cai_attachment_state snapshot;
  int rc = cai_workspace_server_get_state(host->server, &snapshot, error);
  if (rc == CAI_OK)
    cai_app_bridge_server(host->bridge, &snapshot,
                          cai_workspace_server_instance(host->server));
  return rc;
}
int cai_cli_workspace_host_activity(cai_cli_workspace_host *host, int busy,
                                    cai_attachment_state *out,
                                    cai_error *error) {
  int rc;
  memset(out, 0, sizeof(*out));
  if (host == NULL)
    return CAI_OK;
  rc = cai_workspace_server_busy(host->server, busy, error);
  if (rc == CAI_OK)
    rc = cai_workspace_server_get_state(host->server, out, error);
  return rc == CAI_OK ? publish(host, error) : rc;
}
int cai_cli_workspace_host_draining(cai_cli_workspace_host *host) {
  cai_attachment_state state;
  return host != NULL &&
         cai_workspace_server_get_state(host->server, &state, NULL) == CAI_OK &&
         state.phase == CAI_ATTACHMENT_READY &&
         state.stop_reason == CAI_ATTACHMENT_LAST_DETACHED;
}
int cai_cli_workspace_host_status(cai_cli_workspace_host *host,
                                  const cai_app_view *source,
                                  cai_error *error) {
  cai_app_view view;
  uint64_t now;
  int rc;
  if (host == NULL)
    return CAI_OK;
  if (source == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID, "status source required");
  view = *source;
  rc = cai_cli_status_representable(&view);
  if (rc != CAI_OK) {
    memset(&view, 0, sizeof(view));
    view.conversation = source->conversation;
    view.code = rc;
    strcpy(view.reason, "Status metadata exceeds the wire profile");
  }
  if (host->status.revision != 0U && cai_cli_status_equal(&host->status, &view))
    return CAI_OK;
  if (host->status.revision == UINT64_MAX)
    return cai_cli_error(error, CAI_ERR_LIMIT, "status revision exhausted");
  rc = clock_ms(&now, error);
  if (rc != CAI_OK)
    return rc;
  view.received_ms = now;
  view.revision = host->status.revision + 1U;
  return cai_cli_status_copy(&host->status, &view, error);
}
static int shared_prompt(const char *text) {
  return text != NULL && cai_cli_command_delivery(text) == CLI_COMMAND_PROMPT;
}

/** All attachments can submit and manage ordinary prompts. Observer edits
 * preserve the input kind, and attachment-local commands keep their producer.
 */
static int observer_request(const cai_input_admission *a) {
  const cai_input_request *r = a->request;
  int prompt;
  if (r == NULL)
    return 1; /* This producer's delivery availability, never queue mutation. */
  if (r->origin[0] != '\0')
    return 0;
  if (r->operation == CAI_INPUT_OFFER)
    return !r->enabled &&
           (shared_prompt(r->text) || cai_cli_command_observer(r->text));
  if (a->entry == NULL || a->entry->origin[0] != '\0')
    return 0;
  prompt = shared_prompt(a->entry->text);
  if (!prompt && (a->entry->client_id != a->producer ||
                  !cai_cli_command_observer(a->entry->text)))
    return 0;
  switch (r->operation) {
  case CAI_INPUT_END_EDIT:
  case CAI_INPUT_REPLACE:
    return prompt ? shared_prompt(r->text) : cai_cli_command_observer(r->text);
  case CAI_INPUT_BEGIN_EDIT:
  case CAI_INPUT_ABORT_EDIT:
  case CAI_INPUT_WITHDRAW:
  case CAI_INPUT_SET_INTENT:
    return 1;
  default:
    return 0;
  }
}
static int authorize(void *context, const cai_input_admission *a,
                     cai_error *error) {
  cai_cli_workspace_host *host = context;
  cai_attachment_state state;
  size_t i;
  int rc = cai_workspace_server_get_state(host->server, &state, error);
  if (rc != CAI_OK)
    return rc;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
    if (host->peers[i].attachment == a->attachment && !host->peers[i].detached)
      break;
  if (a->attachment == 0U || i == CAI_ATTACHMENT_LIMIT ||
      state.phase != CAI_ATTACHMENT_READY || a->generation != state.generation)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "attachment is stale or stopping");
  if (!host->peers[i].shared && state.controller != a->attachment &&
      !observer_request(a))
    return cai_cli_error(
        error, CAI_ERR_INVALID,
        "attachment is observing; use /takeover to change shared state");
  if (rc == CAI_OK && host->admission.authorize != NULL)
    rc = host->admission.authorize(host->admission.authorize_context, a, error);
  if (rc == CAI_OK && a->request != NULL && a->request->text != NULL &&
      !host->peers[i].draft_subscribed &&
      cai_cli_command_revert_last(a->request->text) == 1)
    rc = cai_cli_error(error, CAI_ERR_INVALID,
                       "/revert_last requires a draft-capable editor");
  if (rc == CAI_OK && a->request != NULL &&
      a->request->operation == CAI_INPUT_OFFER_FIRST) {
    host_peer *peer = &host->peers[i];
    if (peer->producer != a->producer || peer->draft_ticket == 0U ||
        peer->draft_offer != 0U ||
        peer->draft_ticket != a->request->target_request_id)
      rc = cai_cli_error(error, CAI_ERR_INVALID,
                         "replacement draft is no longer current");
    else
      peer->draft_offer = a->request->request_id;
  }
  return rc;
}
/** Non-queue controls never acquire observer exemptions from command text. */
static int authorize_control(cai_cli_workspace_host *host, uint64_t attachment,
                             uint64_t generation, cai_error *error) {
  cai_input_admission a;
  int rc = cai_workspace_server_authorize(host->server, attachment, generation,
                                          error);
  if (rc == CAI_OK && host->admission.authorize != NULL) {
    memset(&a, 0, sizeof(a));
    a.attachment = attachment;
    a.generation = generation;
    rc =
        host->admission.authorize(host->admission.authorize_context, &a, error);
  }
  return rc;
}

static int authorize_session_control(host_peer *peer, uint64_t generation,
                                     cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  cai_attachment_state state;
  cai_input_admission admission;
  int rc;
  if (!peer->shared)
    return authorize_control(host, peer->attachment, generation, error);
  rc = cai_workspace_server_get_state(host->server, &state, error);
  if (rc != CAI_OK)
    return rc;
  if (peer->detached || state.phase != CAI_ATTACHMENT_READY ||
      state.generation != generation)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "attachment is stale or stopping");
  if (host->admission.authorize == NULL)
    return CAI_OK;
  memset(&admission, 0, sizeof(admission));
  admission.attachment = peer->attachment;
  admission.generation = generation;
  return host->admission.authorize(host->admission.authorize_context,
                                   &admission, error);
}

static int finish_pty_capture(host_peer *peer, int code,
                              cai_cli_pty_frame *reply, cai_error *error) {
  cai_agent_runtime *runtime = peer->shell_runtime;
  unsigned long long first, last;
  uint64_t now;
  int rc;
  if (!peer->pty_shared || runtime == NULL)
    return CAI_OK;
  rc = clock_ms(&now, error);
  if (rc == CAI_OK)
    rc = cai_agent_runtime_user_shell_finish(runtime, code,
                                             now - peer->shell_started, error);
  if (rc == CAI_OK) {
    peer->shell_runtime = NULL;
    peer->pty_shared = 0;
    if (reply != NULL) {
      rc = cai_agent_runtime_user_shell_range(runtime, &first, &last, error);
      if (rc == CAI_OK) {
        reply->capture_first = first;
        reply->capture_last = last;
      }
    }
  }
  return rc;
}

static int pty_request(host_peer *peer, const cai_cli_input_wire_message *m,
                       cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  const cai_cli_pty_host_ops *ops =
      host->bridge != NULL ? host->bridge->pty : NULL;
  uint64_t id = m->header.request;
  uint64_t now;
  cai_error local;
  int rc;
  if (m->pty.operation >= CAI_CLI_PTY_READY)
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "Invalid terminal request direction");
  if (m->pty.operation != CAI_CLI_PTY_OPEN &&
      (id != peer->pty_id || peer->pty == NULL || peer->pty_closing))
    return CAI_OK; /* Late credit or close after the shell has exited. */
  if (m->pty.operation == CAI_CLI_PTY_CLOSE) {
    cai_cli_pty_frame reply;
    memset(&reply, 0, sizeof(reply));
    reply.operation = CAI_CLI_PTY_EXIT;
    reply.a = 129U;
    rc = finish_pty_capture(peer, 129, &reply, error);
    close_pty(peer);
    return rc == CAI_OK ? send_pty(peer, id, &reply, error) : rc;
  }
  cai_error_init(&local);
  if (m->pty.operation == CAI_CLI_PTY_OPEN) {
    if (id <= peer->pty_id || peer->pty != NULL)
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "An attachment shell is already open or closing");
    else if (ops == NULL || host->pty_environment == NULL ||
             (m->pty.browser ? !host->browser_pty_enabled : host->pty_disabled))
      rc = cai_cli_error(
          &local, CAI_ERR_INVALID,
          m->pty.browser ? "Browser shells are disabled on this workspace owner"
                         : "TUI shells are disabled on this workspace owner");
    else if (m->pty.share)
      rc = authorize_control(host, peer->attachment, m->header.generation,
                             &local);
    else
      rc = CAI_OK; /* A private PTY belongs to this authenticated attachment. */
    if (rc == CAI_OK && m->pty.share &&
        (peer->shell_runtime != NULL || host->catalog_runtime == NULL))
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "Shell recording is unavailable");
    if (rc == CAI_OK) {
      peer->pty_id = id;
      peer->pty_generation = m->header.generation;
      peer->pty_closing = 0;
      peer->pty_shared = 0;
      peer->pty_browser = m->pty.browser;
      rc = ops->open(&peer->pty, host->directory, host->pty_environment,
                     &m->pty, &local);
      if (rc == CAI_OK && m->pty.share) {
        const char *shell = cai_environment_get(host->pty_environment, "SHELL");
        rc = clock_ms(&now, &local);
        if (rc == CAI_OK)
          rc = cai_agent_runtime_user_shell_begin(
              host->catalog_runtime,
              shell != NULL && *shell ? shell : "/bin/sh", 1, &local);
        if (rc == CAI_OK) {
          peer->shell_runtime = host->catalog_runtime;
          peer->shell_generation = m->header.generation;
          peer->shell_started = now;
          peer->pty_shared = 1;
        }
      }
      if (rc != CAI_OK)
        close_pty(peer);
    }
  } else if (m->header.generation != peer->pty_generation ||
             (peer->pty_shared &&
              authorize_control(host, peer->attachment, m->header.generation,
                                &local) != CAI_OK)) {
    close_pty(peer);
    (void)finish_pty_capture(peer, 129, NULL, NULL);
    rc = cai_cli_error(&local, CAI_ERR_INVALID,
                       "Workspace shell lost its controller");
  } else {
    rc = ops->receive(peer->pty, &m->pty, &local);
    if (rc != CAI_OK)
      close_pty(peer);
    if (rc != CAI_OK)
      (void)finish_pty_capture(peer, 129, NULL, NULL);
  }
  if (rc != CAI_OK)
    rc = reject_pty(peer, id,
                    local.message != NULL ? local.message
                                          : "Workspace shell request failed",
                    error);
  cai_error_cleanup(&local);
  return rc;
}

static int pump_pty(host_peer *peer, const cai_attachment_state *state,
                    int can_send, cai_error *error) {
  cai_cli_pty_frame frame;
  cai_error local;
  int produced, rc;
  if (peer->pty == NULL)
    return CAI_OK;
  if (peer->pty_closing || peer->detached) {
    close_pty(peer);
    return finish_pty_capture(peer, 129, NULL, error);
  }
  if ((peer->pty_browser ? !peer->host->browser_pty_enabled
                         : peer->host->pty_disabled) ||
      (peer->pty_shared && (peer->pty_generation != state->generation ||
                            peer->attachment != state->controller ||
                            peer->shell_runtime == NULL))) {
    close_pty(peer);
    (void)finish_pty_capture(peer, 129, NULL, NULL);
    return reject_pty(peer, peer->pty_id, "Workspace shell authority changed",
                      error);
  }
  memset(&frame, 0, sizeof(frame));
  cai_error_init(&local);
  rc = peer->host->bridge->pty->pump(peer->pty, can_send, &frame, &produced,
                                     &local);
  if (rc == CAI_OK && produced && frame.operation == CAI_CLI_PTY_OUTPUT &&
      peer->pty_shared && peer->shell_runtime != NULL)
    rc = cai_agent_runtime_user_shell_write(peer->shell_runtime, frame.data,
                                            frame.length, &local);
  if (rc == CAI_OK && produced && frame.operation == CAI_CLI_PTY_EXIT)
    rc = finish_pty_capture(peer, frame.a <= 255U ? (int)frame.a : 127, &frame,
                            &local);
  if (rc != CAI_OK) {
    close_pty(peer);
    (void)finish_pty_capture(peer, 127, NULL, NULL);
    rc = reject_pty(peer, peer->pty_id,
                    local.message != NULL ? local.message
                                          : "Workspace shell failed",
                    error);
  } else if (produced) {
    rc = send_pty(peer, peer->pty_id, &frame, error);
    if (frame.operation == CAI_CLI_PTY_EXIT)
      close_pty(peer);
  }
  cai_error_cleanup(&local);
  return rc;
}
/** A recording belongs to this attachment/context, never to a replacement
 * controller. Preserve its bounded tail on abandonment so it cannot hold
 * newly submitted turns indefinitely. The runtime is still alive at unbind. */
static int shell_abandon(host_peer *peer, cai_error *error) {
  uint64_t now;
  int rc;
  if (peer->shell_runtime == NULL)
    return CAI_OK;
  rc = clock_ms(&now, error);
  if (rc == CAI_OK)
    rc = cai_agent_runtime_user_shell_finish(peer->shell_runtime, 129,
                                             now - peer->shell_started, error);
  if (rc == CAI_OK) {
    peer->shell_runtime = NULL;
    peer->shell_id = peer->shell_sequence = 0U;
  }
  return rc;
}
/** Each raw chunk is acknowledged after owner-thread capture. The sender
 * waits before reading another PTY chunk: bounded end-to-end backpressure,
 * with no second output journal and no raw bytes retained by the transport. */
static int shell_request(host_peer *peer, const cai_cli_input_wire_message *m,
                         cai_error *error) {
  const cai_app_shell_request *s = &m->shell;
  cai_cli_workspace_host *host = peer->host;
  cai_cli_input_wire_message reply;
  cai_agent_runtime *recording_runtime = peer->shell_runtime;
  cai_error local;
  unsigned long long epoch = 0U;
  unsigned long long first = 0U, last = 0U;
  uint64_t now = 0U;
  int rc;
  cai_error_init(&local);
  rc = authorize_control(host, peer->attachment, m->header.generation, &local);
  if (rc == CAI_OK)
    rc = host->input != NULL && peer->input != NULL && !peer->binding
             ? cai_input_controller_conversation(host->input, &epoch, &local)
             : cai_cli_error(&local, CAI_ERR_INVALID,
                             "bound shell recording context required");
  if (rc == CAI_OK && (epoch != m->header.conversation ||
                       m->header.request <= peer->shell_high))
    rc = cai_cli_error(&local, CAI_ERR_INVALID,
                       "shell recording context or request changed");
  if (rc == CAI_OK) {
    peer->shell_high = m->header.request;
    if (s->operation == CAI_APP_SHELL_BEGIN) {
      if (peer->shell_runtime != NULL || host->catalog_runtime == NULL ||
          s->recording != 0U || s->sequence != 0U || s->length == 0U ||
          s->length > 8192U || memchr(s->data, '\0', s->length) != NULL)
        rc = cai_cli_error(&local, CAI_ERR_INVALID,
                           "a new bounded shell command is required");
      else {
        rc = clock_ms(&now, &local);
        if (rc == CAI_OK)
          rc = cai_agent_runtime_user_shell_begin(host->catalog_runtime,
                                                  s->data, 1, &local);
        if (rc == CAI_OK) {
          peer->shell_runtime = host->catalog_runtime;
          recording_runtime = peer->shell_runtime;
          peer->shell_id = m->header.request;
          peer->shell_sequence = 0U;
          peer->shell_generation = m->header.generation;
          peer->shell_conversation = epoch;
          peer->shell_started = now;
        }
      }
    } else if (peer->shell_runtime == NULL || s->recording != peer->shell_id ||
               peer->shell_generation != m->header.generation ||
               peer->shell_conversation != epoch ||
               peer->shell_sequence == UINT64_MAX ||
               s->sequence != peer->shell_sequence + 1U ||
               (s->operation == CAI_APP_SHELL_WRITE ? s->length > 4096U
                                                    : s->length != 0U))
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "shell recording identity or sequence changed");
    else {
      rc = s->operation == CAI_APP_SHELL_WRITE
               ? cai_agent_runtime_user_shell_write(peer->shell_runtime,
                                                    s->data, s->length, &local)
               : cai_agent_runtime_user_shell_finish(peer->shell_runtime,
                                                     (int)s->exit_code,
                                                     s->duration_ms, &local);
      if (rc == CAI_OK) {
        peer->shell_sequence = s->sequence;
        if (s->operation == CAI_APP_SHELL_FINISH) {
          peer->shell_runtime = NULL;
          peer->shell_id = peer->shell_sequence = 0U;
        }
      }
    }
  }
  if (rc == CAI_OK && recording_runtime != NULL)
    rc = cai_agent_runtime_user_shell_range(recording_runtime, &first, &last,
                                            &local);
  memset(&reply, 0, sizeof(reply));
  reply.header.kind = CAI_PROTOCOL_RESULT;
  reply.header.request = m->header.request;
  reply.header.conversation = m->header.conversation;
  reply.category = CAI_CLI_INPUT_SHELL_RESULT;
  reply.observation.result.item_revision = first;
  reply.observation.result.edit_token = last;
  reply.observation.result.code = rc;
  reply.observation.result.outcome =
      rc == CAI_OK ? CAI_INPUT_ACCEPTED : CAI_INPUT_REJECTED;
  reply.observation.result.item_id =
      s->operation == CAI_APP_SHELL_BEGIN ? m->header.request : s->recording;
  snprintf(reply.observation.result.reason,
           sizeof(reply.observation.result.reason), "%s",
           local.message != NULL ? local.message : "");
  cai_error_cleanup(&local);
  return send_message(peer, &reply, error);
}
static int append_prompt(host_peer *peer, const cai_cli_input_wire_message *m,
                         cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  cai_cli_input_wire_message result;
  cai_error local;
  unsigned long long epoch = 0U;
  unsigned char digest[SHA256_DIGEST_LENGTH];
  char identity[112], instance[33];
  size_t i;
  int rc;
  cai_error_init(&local);
  SHA256((const unsigned char *)m->request.text, strlen(m->request.text),
         digest);
  if (m->header.request < peer->prompt_request ||
      (m->header.request == peer->prompt_request &&
       (m->header.generation != peer->prompt_generation ||
        m->header.conversation != peer->prompt_conversation ||
        memcmp(digest, peer->prompt_digest, sizeof(digest)) != 0)))
    rc = cai_cli_error(&local, CAI_ERR_INVALID,
                       "prompt save identity is stale or changed");
  else if (m->header.request == peer->prompt_request) {
    rc = peer->prompt_code;
    if (rc != CAI_OK)
      cai_cli_error(&local, rc, peer->prompt_reason);
  } else {
    rc =
        authorize_control(host, peer->attachment, m->header.generation, &local);
    if (rc == CAI_OK)
      rc = host->input != NULL && peer->input != NULL && !peer->binding
               ? cai_input_controller_conversation(host->input, &epoch, &local)
               : cai_cli_error(&local, CAI_ERR_INVALID,
                               "bound prompt-history context required");
    if (rc == CAI_OK && epoch != m->header.conversation)
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "prompt-history session changed");
    if (rc == CAI_OK && (host->pouch == NULL || host->prompt_limit == 0U))
      rc = cai_cli_error(&local, CAI_ERR_INVALID, "prompt history is disabled");
    if (rc == CAI_OK) {
      const unsigned char *bytes = cai_workspace_server_instance(host->server);
      for (i = 0U; i < 16U; ++i)
        snprintf(instance + 2U * i, 3U, "%02x", (unsigned int)bytes[i]);
      snprintf(identity, sizeof(identity), "saved-%s-%llu-%llu", instance,
               (unsigned long long)peer->attachment,
               (unsigned long long)m->header.request);
      peer->prompt_position = 0U;
      rc = cai_cli_pouch_prompt_save(host->pouch, identity, m->request.text,
                                     &peer->prompt_position, &local);
    }
    peer->prompt_request = m->header.request;
    peer->prompt_generation = m->header.generation;
    peer->prompt_conversation = m->header.conversation;
    memcpy(peer->prompt_digest, digest, sizeof(digest));
    peer->prompt_code = rc;
    snprintf(peer->prompt_reason, sizeof(peer->prompt_reason), "%s",
             local.message != NULL ? local.message : "");
  }
  memset(&result, 0, sizeof(result));
  result.header.kind = CAI_PROTOCOL_RESULT;
  result.header.request = m->header.request;
  result.header.conversation = m->header.conversation;
  result.category = CAI_CLI_INPUT_HISTORY_RESULT;
  result.observation.result.code = rc;
  result.observation.result.item_id = rc == CAI_OK ? peer->prompt_position : 0U;
  result.observation.result.outcome =
      rc == CAI_OK ? CAI_INPUT_ACCEPTED : CAI_INPUT_REJECTED;
  snprintf(result.observation.result.reason,
           sizeof(result.observation.result.reason), "%s",
           local.message != NULL ? local.message : "");
  cai_error_cleanup(&local);
  return send_message(peer, &result, error);
}
/** Complete an explicit startup selection after the transport pump returns.
 * Runtime replacement may close readers and producers; it must never reenter
 * the socket decoder that borrowed the original request. */
static int select_peer(host_peer *peer, cai_error *error) {
  cai_cli_workspace_host *host = peer->host;
  cai_cli_input_wire_message reply;
  cai_error local;
  unsigned long long epoch = 0U;
  int rc;
  peer->selecting = 0;
  cai_error_init(&local);
  rc = authorize_control(host, peer->attachment, peer->selection_generation,
                         &local);
  if (rc == CAI_OK && peer->input != NULL)
    rc = cai_cli_error(&local, CAI_ERR_INVALID,
                       "session selection requires an unbound producer");
  if (rc == CAI_OK)
    rc = host->select != NULL
             ? host->select(host->select_context,
                            peer->selection[0] != '\0' ? peer->selection : NULL,
                            peer->selection_agent[0] != '\0'
                                ? peer->selection_agent
                                : NULL,
                            &local)
             : cai_cli_error(&local, CAI_ERR_INVALID,
                             "session selection unavailable");
  if (rc == CAI_OK)
    rc = cai_input_controller_conversation(host->input, &epoch, &local);
  if (rc == CAI_OK)
    rc = cai_input_controller_connect(host->input, peer->attachment,
                                      &peer->input, &local);
  if (rc == CAI_OK && peer->selection_managed) {
    cai_input_scope scope;
    scope.conversation = epoch;
    scope.generation = peer->selection_generation;
    rc = cai_input_connection_manage_delivery(peer->input, &scope, &local);
  }
  if (rc == CAI_OK) {
    peer->managed_delivery = peer->selection_managed;
    peer->binding_request = peer->selection_request;
    peer->binding = 1;
  } else {
    if (peer->input != NULL) {
      cai_input_connection_close(peer->input);
      peer->input = NULL;
    }
    memset(&reply, 0, sizeof(reply));
    reply.header.kind = CAI_PROTOCOL_RESULT;
    reply.header.request = peer->selection_request;
    reply.category = CAI_CLI_INPUT_BIND_REJECTED;
    reply.observation.result.outcome = CAI_INPUT_REJECTED;
    reply.observation.result.code = rc;
    snprintf(reply.observation.result.reason,
             sizeof(reply.observation.result.reason), "%s",
             local.message != NULL ? local.message
                                   : "session selection failed");
    rc = send_message(peer, &reply, error);
  }
  cai_error_cleanup(&local);
  return rc;
}
static int message(void *context, const cai_workspace_server_event *event,
                   cai_error *error) {
  cai_cli_workspace_host *host = context;
  host_peer *peer = NULL;
  const cai_cli_input_wire_message *m;
  size_t i;
  int rc;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
    if (host->peers[i].attachment == event->attachment &&
        event->attachment != 0U)
      peer = &host->peers[i];
  if (event->type == CAI_WORKSPACE_ATTACHED) {
    if (peer != NULL)
      return cai_cli_error(error, CAI_ERR_PROTOCOL,
                           "duplicate workspace attachment");
    for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
      if (host->peers[i].attachment == 0U) {
        peer = &host->peers[i];
        break;
      }
    if (peer == NULL)
      return cai_cli_error(error, CAI_ERR_LIMIT,
                           "workspace input attachment limit reached");
    peer->host = host;
    peer->attachment = event->attachment;
    peer->shared =
        cai_workspace_server_is_shared(host->server, event->attachment);
    return CAI_OK;
  }
  if (event->type == CAI_WORKSPACE_DETACHED) {
    if (peer != NULL) {
      peer->detached = 1;
      cai_cli_network_host_detach(host->network, peer->attachment);
    }
    return CAI_OK;
  }
  if (event->type == CAI_WORKSPACE_PEER_ERROR && event->error != NULL)
    cai_cli_log_error(host->logger, "workspace attachment", event->error);
  if (event->type != CAI_WORKSPACE_MESSAGE)
    return CAI_OK;
  if (peer == NULL || peer->detached)
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "workspace input attachment is unavailable");
  if (event->message->header->kind == CAI_PROTOCOL_FORM)
    return receive_form(peer, event->message, error);
  if (event->message->header->kind == CAI_PROTOCOL_NETWORK) {
    const cai_app_network_event *network = NULL;
    if (peer->network_decoder == NULL) {
      rc = cai_cli_network_decoder_open(&peer->network_decoder, error);
      if (rc != CAI_OK)
        return rc;
    }
    rc = cai_cli_network_decode(peer->network_decoder, event->message, &network,
                                error);
    if (rc == CAI_OK && network != NULL && host->network == NULL &&
        network->operation == CAI_APP_NETWORK_CAPABILITY &&
        network->address[0] && host->network_config.pouch != NULL)
      rc = cai_cli_network_host_open(&host->network_config, &host->network,
                                     error);
    return rc == CAI_OK && network != NULL
               ? cai_cli_network_host_receive(host->network, peer->attachment,
                                              peer->shared, network, error)
               : rc;
  }
  if (event->message->header->kind == CAI_PROTOCOL_HISTORY_GET ||
      event->message->header->kind == CAI_PROTOCOL_SUBSCRIBE ||
      event->message->header->kind == CAI_PROTOCOL_UNSUBSCRIBE)
    return transcript_request(peer, event->message, error);
  if (event->message->header->kind == CAI_PROTOCOL_CANCEL) {
    const cai_protocol_header *h = event->message->header;
    cai_cli_input_wire_message result;
    cai_error local;
    unsigned long long epoch = 0U;
    if (event->message->type != CAI_PROTOCOL_COMPLETE)
      return CAI_OK;
    memset(&result, 0, sizeof(result));
    cai_error_init(&local);
    if (h->request == 0U || h->request < peer->cancel_request ||
        (h->request == peer->cancel_request &&
         (h->generation != peer->cancel_generation ||
          h->conversation != peer->cancel_conversation)))
      rc = cai_cli_error(&local, CAI_ERR_INVALID,
                         "cancellation identity is stale");
    else if (h->request == peer->cancel_request) {
      rc = peer->cancel_code;
      if (rc != CAI_OK)
        cai_cli_error(&local, rc, peer->cancel_reason);
    } else {
      rc = authorize_session_control(peer, h->generation, &local);
      if (rc == CAI_OK)
        rc =
            host->input != NULL
                ? cai_input_controller_conversation(host->input, &epoch, &local)
                : cai_cli_error(&local, CAI_ERR_INVALID,
                                "foreground context unavailable");
      if (rc == CAI_OK && epoch != h->conversation)
        rc = cai_cli_error(&local, CAI_ERR_INVALID,
                           "cancellation session changed");
      if (rc == CAI_OK)
        rc = host->cancel != NULL
                 ? host->cancel(host->cancel_context, &local)
                 : cai_cli_error(&local, CAI_ERR_INVALID,
                                 "foreground context unavailable");
      peer->cancel_request = h->request;
      peer->cancel_generation = h->generation;
      peer->cancel_conversation = h->conversation;
      peer->cancel_code = rc;
      snprintf(peer->cancel_reason, sizeof(peer->cancel_reason), "%s",
               local.message != NULL ? local.message : "");
    }
    result.header.kind = CAI_PROTOCOL_RESULT;
    result.header.request = h->request;
    result.category = CAI_CLI_INPUT_CONTROL_RESULT;
    result.observation.result.code = rc;
    result.observation.result.outcome =
        rc == CAI_OK ? CAI_INPUT_ACCEPTED : CAI_INPUT_REJECTED;
    snprintf(result.observation.result.reason,
             sizeof(result.observation.result.reason), "%s",
             local.message != NULL ? local.message : "");
    cai_error_cleanup(&local);
    return send_message(peer, &result, error);
  }
  if (peer->decoder == NULL) {
    rc = cai_cli_input_wire_decoder_open(&peer->decoder, error);
    if (rc != CAI_OK)
      return rc;
  }
  rc = cai_cli_input_wire_decode(peer->decoder, event->message, &m, error);
  if (rc != CAI_OK || m == NULL)
    return rc;
  if (m->header.kind == CAI_PROTOCOL_HISTORY_APPEND)
    return append_prompt(peer, m, error);
  if (m->header.kind == CAI_PROTOCOL_USER_SHELL)
    return shell_request(peer, m, error);
  if (m->header.kind == CAI_PROTOCOL_PTY)
    return pty_request(peer, m, error);
  if (m->header.kind == CAI_PROTOCOL_IMAGE)
    return image_request(peer, m, error);
  if (m->header.kind == CAI_PROTOCOL_TYPING) {
    if (peer->typing_subscribed || m->type_text != NULL || m->typing.start_ms ||
        m->typing.pace_ms || m->typing.enter_ms || m->typing.steer)
      return cai_cli_error(error, CAI_ERR_PROTOCOL,
                           "Invalid typing subscription");
    peer->typing_subscribed = peer->typing_pending = 1;
    return CAI_OK;
  }
  if (m->header.kind == CAI_PROTOCOL_DRAFT) {
    if (m->header.request != 0U || peer->draft_subscribed)
      return cai_cli_error(error, CAI_ERR_PROTOCOL,
                           "Invalid draft subscription");
    peer->draft_subscribed = 1;
    return CAI_OK;
  }
  if (m->header.kind == CAI_PROTOCOL_COMMANDS) {
    if (m->commands_reset || m->commands_length != 0U)
      return cai_cli_error(error, CAI_ERR_PROTOCOL,
                           "Commands view is read-only");
    peer->commands_cursor = 1U;
    peer->commands_reset = 1;
    return CAI_OK;
  }
  if (m->header.kind == CAI_PROTOCOL_SYNCHRONIZE) {
    unsigned long long epoch = 0U;
    cai_error binding;
    if (peer->selecting)
      return cai_cli_error(error, CAI_ERR_PROTOCOL,
                           "session selection is already pending");
    if (m->select_session) {
      if (peer->input != NULL)
        return cai_cli_error(error, CAI_ERR_PROTOCOL,
                             "duplicate session selection");
      peer->selecting = 1;
      peer->selection_request = m->header.request;
      peer->selection_generation = m->header.generation;
      peer->selection_managed = m->managed_delivery;
      snprintf(peer->selection, sizeof(peer->selection), "%s",
               m->session != NULL ? m->session : "");
      snprintf(peer->selection_agent, sizeof(peer->selection_agent), "%s",
               m->agent != NULL ? m->agent : "");
      return CAI_OK;
    }
    cai_error_init(&binding);
    rc = host->input != NULL
             ? cai_input_controller_conversation(host->input, &epoch, &binding)
             : cai_cli_error(&binding, CAI_ERR_INVALID, "no active session");
    if (rc == CAI_OK &&
        (peer->input != NULL ||
         (m->header.conversation != 0U && m->header.conversation != epoch) ||
         (m->producer != 0U && (m->session == NULL || m->session[0] == '\0')) ||
         (m->session != NULL && m->session[0] != '\0' &&
          strcmp(m->session, host->session) != 0)))
      rc = cai_cli_error(&binding, CAI_ERR_INVALID,
                         "producer binding or session does not match");
    if (rc == CAI_OK)
      rc = m->producer != 0U
               ? cai_input_controller_resume(host->input, peer->attachment,
                                             epoch, m->producer, &peer->input,
                                             &binding)
               : cai_input_controller_connect(host->input, peer->attachment,
                                              &peer->input, &binding);
    if (rc == CAI_OK) {
      if (m->managed_delivery) {
        cai_input_scope scope;
        cai_attachment_state role;
        scope.conversation = epoch;
        rc = cai_workspace_server_get_state(host->server, &role, error);
        if (rc != CAI_OK)
          return rc;
        /* Binding is read-only. Gate the producer under the live role;
         * subsequent mutation requests retain their original generation. */
        scope.generation = role.generation;
        rc = cai_input_connection_manage_delivery(peer->input, &scope, error);
        if (rc != CAI_OK)
          return rc;
      }
      peer->managed_delivery = m->managed_delivery;
      peer->binding_request = m->header.request;
      peer->binding = 1;
    } else {
      cai_cli_input_wire_message reply;
      memset(&reply, 0, sizeof(reply));
      reply.header.kind = CAI_PROTOCOL_RESULT;
      reply.header.request = m->header.request;
      reply.header.conversation = m->header.conversation;
      reply.category = CAI_CLI_INPUT_BIND_REJECTED;
      reply.observation.result.outcome = CAI_INPUT_REJECTED;
      reply.observation.result.code = rc;
      snprintf(reply.observation.result.reason,
               sizeof(reply.observation.result.reason), "%s",
               binding.message != NULL ? binding.message
                                       : "input binding failed");
      rc = send_message(peer, &reply, error);
    }
    cai_error_cleanup(&binding);
    return rc;
  }
  /* A readiness observation can have been sent before the peer received the
   * context-closed notification. It cannot release a departed/new producer. */
  if ((peer->input == NULL || peer->binding) &&
      m->header.kind == CAI_PROTOCOL_INPUT_SETTLED)
    return CAI_OK;
  if (peer->input == NULL || peer->binding)
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "bind the input producer before submitting work");
  {
    cai_input_scope scope;
    scope.conversation = m->header.conversation;
    scope.generation = m->header.generation;
    if (m->header.kind == CAI_PROTOCOL_INPUT_SETTLED)
      return cai_input_connection_settled(peer->input, &scope,
                                          m->delivery_after, error);
    rc = cai_input_connection_request(peer->input, &scope, &m->request, error);
    return rc;
  }
}
static int release_peer(host_peer *peer, cai_error *error) {
  int rc = shell_abandon(peer, error);
  if (rc != CAI_OK)
    return rc;
  rc = peer->host != NULL && peer->host->input != NULL
           ? cai_input_controller_release_edits(peer->host->input,
                                                peer->attachment, error)
           : CAI_OK;
  if (peer->host != NULL)
    cai_cli_transcript_feed_detach(peer->host->history, peer->attachment);
  if (peer->input != NULL) {
    cai_input_connection_close(peer->input);
    peer->input = NULL;
  }
  return rc;
}
static int output_one(host_peer *peer, int *produced, cai_error *error) {
  cai_input_observation *o;
  cai_cli_input_wire_message m;
  int rc;
  *produced = 0;
  if (peer->input == NULL)
    return CAI_OK;
  rc = cai_input_connection_poll(peer->input, &o, error);
  if (rc != CAI_OK || o == NULL)
    return rc;
  *produced = 1;
  memset(&m, 0, sizeof(m));
  m.observation = *o;
  m.header.conversation = o->conversation;
  m.header.sequence = o->state.view_revision;
  switch (o->type) {
  case CAI_INPUT_OBSERVATION_SNAPSHOT_BEGIN:
    m.header.kind = CAI_PROTOCOL_QUEUE_BEGIN;
    m.session = peer->host->session;
    peer->snapshot_request = peer->binding ? peer->binding_request : 0U;
    m.header.request = peer->snapshot_request;
    break;
  case CAI_INPUT_OBSERVATION_SNAPSHOT_ITEM:
    m.header.kind = CAI_PROTOCOL_QUEUE_ITEM;
    m.header.request = peer->snapshot_request;
    break;
  case CAI_INPUT_OBSERVATION_SNAPSHOT_END:
    m.header.kind = CAI_PROTOCOL_QUEUE_END;
    m.header.request = peer->snapshot_request;
    peer->binding = 0;
    peer->producer = o->producer;
    peer->queue_stopped = o->state.stopped;
    break;
  case CAI_INPUT_OBSERVATION_CHANGE:
    m.header.kind = CAI_PROTOCOL_QUEUE_CHANGE;
    if (peer->queue_stopped && !o->state.stopped)
      peer->draft_ticket = 0U;
    peer->queue_stopped = o->state.stopped;
    break;
  case CAI_INPUT_OBSERVATION_RESULT:
    m.header.kind = CAI_PROTOCOL_RESULT;
    m.header.sequence = 0U;
    m.header.request = o->result.request_id;
    if (peer->draft_offer == o->result.request_id) {
      if (o->result.outcome != CAI_INPUT_REJECTED)
        peer->draft_ticket = 0U;
      peer->draft_offer = 0U;
    }
    break;
  case CAI_INPUT_OBSERVATION_DISCONNECTED:
    m.header.kind = CAI_PROTOCOL_RESULT;
    m.header.sequence = 0U;
    m.category = peer->binding && o->result.code != CAI_OK
                     ? CAI_CLI_INPUT_BIND_REJECTED
                     : CAI_CLI_INPUT_RESET;
    m.header.request =
        m.category == CAI_CLI_INPUT_BIND_REJECTED ? peer->binding_request : 0U;
    if (o->result.code != CAI_OK) {
      cai_input_connection_close(peer->input);
      peer->input = NULL;
      peer->binding = 0;
    }
    break;
  }
  rc = send_message(peer, &m, error);
  cai_input_observation_close(o);
  return rc;
}
int cai_cli_workspace_host_input(cai_cli_workspace_host *host,
                                 cai_input_controller *input,
                                 const char *session, cai_error *error) {
  size_t i;
  unsigned int kind;
  int result = CAI_OK;
  if (host == NULL)
    return CAI_OK;
  if (input != NULL) {
    if (host->input != NULL || session == NULL || strlen(session) > 128U)
      return cai_cli_error(error, CAI_ERR_INVALID,
                           "workspace input binding is invalid");
    host->input = input;
    strcpy(host->session, session);
    return CAI_OK;
  }
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    peer->producer = peer->draft_ticket = peer->draft_offer = 0U;
    if (!peer->detached && host->catalog_runtime != NULL)
      for (kind = 0U; kind < CAI_CLI_CATALOG_KINDS; ++kind)
        if (peer->catalogs[kind].revision != 0U)
          (void)send_catalog(peer, (cai_app_catalog_kind)kind,
                             CAI_APP_CATALOG_ERROR, "Session closed",
                             CAI_ERR_CANCELLED, NULL);
    memset(peer->catalogs, 0, sizeof(peer->catalogs));
  }
  host->catalog_runtime = NULL;
  free_catalog_names(&host->choices[CAI_APP_CATALOG_MODELS]);
  free_catalog_names(&host->choices[CAI_APP_CATALOG_REASONING]);
  host->reasoning_model[0] = '\0';
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
    if (host->peers[i].stream != 0U) {
      (void)transcript_error(&host->peers[i], host->peers[i].stream,
                             CAI_TRANSCRIPT_CONTEXT_CLOSED, CAI_ERR_CANCELLED,
                             "Session closed", NULL);
      host->peers[i].stream = 0U;
    }
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
    if (host->peers[i].prompt_stream != 0U) {
      (void)transcript_error(&host->peers[i], host->peers[i].prompt_stream,
                             CAI_TRANSCRIPT_CONTEXT_CLOSED, CAI_ERR_CANCELLED,
                             "Session closed", NULL);
      host->peers[i].prompt_stream = 0U;
    }
  cai_cli_transcript_feed_close(host->history);
  host->history = NULL;
  host->pouch = NULL;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    cai_error local;
    int rc;
    cai_error_init(&local);
    if (peer->input != NULL && !peer->detached) {
      cai_cli_input_wire_message reset;
      memset(&reset, 0, sizeof(reset));
      reset.header.kind = CAI_PROTOCOL_RESULT;
      reset.category = CAI_CLI_INPUT_RESET;
      (void)send_message(peer, &reset, NULL);
    }
    rc = release_peer(peer, &local);
    if (rc != CAI_OK && result == CAI_OK) {
      result = rc;
      cai_cli_error(error, rc,
                    local.message != NULL ? local.message
                                          : "release workspace editor");
    }
    cai_error_cleanup(&local);
  }
  host->input = NULL;
  host->session[0] = '\0';
  return result;
}
int cai_cli_workspace_host_history(cai_cli_workspace_host *host,
                                   cai_cli_pouch *pouch, cai_error *error) {
  unsigned long long epoch;
  int rc;
  if (host == NULL)
    return CAI_OK;
  if (host->history != NULL || host->input == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Open session required for transcript");
  rc = cai_input_controller_conversation(host->input, &epoch, error);
  if (rc == CAI_OK)
    rc = cai_cli_transcript_feed_open(
        pouch, cai_workspace_server_directory(host->server), host->session,
        epoch, &host->history, error);
  if (rc == CAI_OK) {
    host->pouch = pouch;
    cai_cli_transcript_feed_prompt_limit(host->history, host->prompt_limit);
  }
  return rc;
}
void cai_cli_workspace_host_prompt_limit(cai_cli_workspace_host *host,
                                         unsigned int limit) {
  if (host != NULL) {
    host->prompt_limit = limit;
    cai_cli_transcript_feed_prompt_limit(host->history, limit);
  }
}
int cai_cli_workspace_host_open(
    const char *runtime_directory, const char *workspace, const char *name,
    const cai_workspace_claim *claims, size_t claim_count,
    const cai_attachment_config *lifetime,
    const cai_input_controller_config *admission, cai_app_bridge *bridge,
    pslog_logger *logger, cai_cli_workspace_host **out, cai_error *error) {
  cai_workspace_server_config config;
  cai_cli_workspace_host *host;
  int rc;
  *out = NULL;
  host = calloc(1U, sizeof(*host));
  if (host == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate workspace host");
  host->bridge = bridge;
  host->directory = workspace;
  host->logger = logger;
  if (admission != NULL)
    host->admission = *admission;
  cai_workspace_server_config_init(&config);
  config.runtime_directory = runtime_directory;
  config.workspace = workspace;
  config.name = name;
  config.claims = claims;
  config.claim_count = claim_count;
  config.lifetime = *lifetime;
  config.event = message;
  config.context = host;
  rc = cai_cli_private_directory(runtime_directory, error);
  if (rc == CAI_OK)
    rc = cai_workspace_server_open(&config, &host->server, error);
  if (rc == CAI_OK)
    rc = cai_cli_form_host_open(publish_form, host, &host->forms, error);
  if (rc == CAI_OK && bridge != NULL && bridge->terminal_lifetime)
    rc = cai_workspace_server_allow_passive(host->server, error);
  if (rc == CAI_OK && bridge != NULL && bridge->web != NULL)
    rc = cai_workspace_server_allow_shared(host->server, error);
  if (rc == CAI_OK)
    rc = publish(host, error);
  if (rc != CAI_OK)
    cai_cli_workspace_host_close(host);
  else
    *out = host;
  return rc;
}
void cai_cli_workspace_host_selection(cai_cli_workspace_host *host,
                                      int (*select)(void *, const char *,
                                                    const char *, cai_error *),
                                      void *context) {
  if (host != NULL) {
    host->select = select;
    host->select_context = context;
  }
}
void cai_cli_workspace_host_cancel(cai_cli_workspace_host *host,
                                   int (*cancel)(void *, cai_error *),
                                   void *context) {
  if (host != NULL) {
    host->cancel = cancel;
    host->cancel_context = context;
  }
}
int cai_cli_workspace_host_ready(cai_cli_workspace_host *host,
                                 cai_error *error) {
  cai_attachment_state snapshot;
  uint64_t now;
  int rc;
  if (host == NULL)
    return CAI_OK;
  rc = cai_workspace_server_get_state(host->server, &snapshot, error);
  if (rc == CAI_OK && snapshot.phase == CAI_ATTACHMENT_STARTING) {
    rc = clock_ms(&now, error);
    if (rc == CAI_OK)
      rc = cai_workspace_server_ready(host->server, now, error);
  }
  return rc == CAI_OK ? publish(host, error) : rc;
}
int cai_cli_workspace_host_web_port(cai_cli_workspace_host *host,
                                    unsigned short port, cai_error *error) {
  cai_workspace_claim claims[2];
  int rc;
  cai_cli_workspace_web_claims(claims, port != 0U, port);
  rc = cai_workspace_server_set_claim(host->server, &claims[0], error);
  return rc == CAI_OK
             ? cai_workspace_server_set_claim(host->server, &claims[1], error)
             : rc;
}
void cai_cli_workspace_host_pty(cai_cli_workspace_host *host,
                                cai_environment *environment, int tui_disabled,
                                int browser_enabled) {
  if (host != NULL) {
    host->pty_environment = environment;
    host->pty_disabled = tui_disabled;
    host->browser_pty_enabled = browser_enabled;
  }
}
void cai_cli_workspace_host_browser_shell(cai_cli_workspace_host *host,
                                          int enabled) {
  size_t i;
  host->browser_pty_enabled = enabled;
  if (enabled)
    return;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    if (!peer->pty_browser || peer->pty == NULL || peer->pty_closing)
      continue;
    close_pty(peer);
    (void)finish_pty_capture(peer, 129, NULL, NULL);
    if (!peer->detached)
      (void)reject_pty(peer, peer->pty_id, "Browser shell access is off", NULL);
  }
}
void cai_cli_workspace_host_images(cai_cli_workspace_host *host,
                                   const char *directory, size_t limit) {
  if (host != NULL) {
    host->clipboard_directory = directory;
    host->image_limit = limit ? limit : CAI_CLI_IMAGE_DEFAULT;
  }
}
/** A single bounded transcript span, shared by ordinary dispatch and output
 * continuation. Readiness is advisory; next() owns the atomic dequeue. */
static int output_transcript(host_peer *peer, int *produced, cai_error *error) {
  cai_cli_transcript_frame frame;
  size_t pending;
  int failed, rc;
  *produced = 0;
  if (peer->stream == 0U || !cai_cli_transcript_feed_ready(
                                peer->host->history, peer->attachment, &failed))
    return CAI_OK;
  rc = cai_workspace_server_pending(peer->host->server, peer->attachment,
                                    &pending, error);
  if (rc != CAI_OK || (!failed && pending > 65536U))
    return rc;
  if (!cai_cli_transcript_feed_next(peer->host->history, peer->attachment,
                                    &frame))
    return CAI_OK;
  *produced = 1;
  rc = send_transcript(peer, &frame.event, error);
  if (frame.event.kind == CAI_TRANSCRIPT_ERROR)
    peer->stream = 0U;
  return rc;
}
int cai_cli_workspace_host_shell(cai_cli_workspace_host *host,
                                 uint64_t sequence, uint64_t offset,
                                 const void *bytes, size_t length, int final,
                                 int *accepted, cai_error *error) {
  cai_attachment_state state;
  uint64_t guard = 0U;
  if (host != NULL) {
    int rc = cai_workspace_server_get_state(host->server, &state, error);
    if (rc != CAI_OK)
      return rc;
    guard = state.controller;
  }
  return cai_cli_transcript_feed_shell(host != NULL ? host->history : NULL,
                                       guard, sequence, offset, bytes, length,
                                       final, accepted, error);
}
int cai_cli_workspace_host_terminal(cai_cli_workspace_host *host,
                                    const cai_agent_runtime_event *event,
                                    cai_error *error) {
  return cai_cli_transcript_feed_terminal(host != NULL ? host->history : NULL,
                                          event, error);
}
int cai_cli_workspace_host_progress(cai_cli_workspace_host *host,
                                    cai_error *error) {
  size_t i;
  int rc;
  if (host == NULL)
    return CAI_OK;
  rc = cai_workspace_server_flush(host->server, error);
  for (i = 0U; rc == CAI_OK && i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    cai_error local;
    unsigned int spans;
    if (peer->attachment == 0U || peer->detached)
      continue;
    cai_error_init(&local);
    /* Never wait for storage, readers or socket credit. At most 64 existing
     * bounded spans per subscriber; ordinary dispatch handles any remainder. */
    for (spans = 0U; spans < 64U; ++spans) {
      int produced;
      size_t pending;
      if (cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                       &local) != CAI_OK ||
          pending > 65536U || output_one(peer, &produced, &local) != CAI_OK)
        break;
      /* Claim/removal receipts precede the accepted command presentation;
       * the editor must stop offering an already executing item for edits. */
      if (!produced &&
          (output_transcript(peer, &produced, &local) != CAI_OK || !produced))
        break;
    }
    cai_error_cleanup(&local);
  }
  return rc == CAI_OK ? cai_workspace_server_flush(host->server, error) : rc;
}
int cai_cli_workspace_host_prepare(cai_cli_workspace_host *host,
                                   struct pollfd *fds, size_t capacity,
                                   size_t *count, long *timeout,
                                   cai_error *error) {
  uint64_t deadline, now, remaining;
  size_t i;
  int rc;
  *count = 0U;
  if (host == NULL)
    return CAI_OK;
  if (capacity < CAI_CLI_WORKSPACE_HOST_FDS)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "workspace poll capacity is insufficient");
  rc = cai_workspace_server_prepare(host->server, fds, CAI_WORKSPACE_SERVER_FDS,
                                    count, &deadline, error);
  if (rc != CAI_OK)
    return rc;
  fds[*count].fd = cai_cli_form_host_fd(host->forms);
  fds[(*count)++].events = POLLIN;
  if (host->network != NULL) {
    uint64_t network_deadline = cai_cli_network_host_deadline(host->network);
    fds[*count].fd = cai_cli_network_host_fd(host->network);
    fds[(*count)++].events = POLLIN;
    if (network_deadline && (!deadline || network_deadline < deadline))
      deadline = network_deadline;
  }
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    size_t pending;
    if (peer->pty != NULL) {
      if (peer->pty_closing || peer->detached) {
        if (*timeout < 0L || *timeout > 10L)
          *timeout = 10L;
      } else {
        struct pollfd fd;
        int writable =
            cai_workspace_server_pending(host->server, peer->attachment,
                                         &pending, NULL) == CAI_OK &&
            pending <= 65536U;
        host->bridge->pty->prepare(peer->pty, &fd, timeout, writable);
        if (fd.fd >= 0)
          fds[(*count)++] = fd;
      }
    }
    if (peer->input != NULL && !peer->detached &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     NULL) == CAI_OK &&
        pending <= 65536U) {
      fds[*count].fd = cai_input_connection_fd(peer->input);
      fds[(*count)++].events = POLLIN;
    }
    if (peer->detached && peer->pty == NULL)
      *timeout = 0L;
    if (peer->image_deadline != 0U &&
        (deadline == 0U || peer->image_deadline < deadline))
      deadline = peer->image_deadline;
    if (peer->attachment != 0U && !peer->detached &&
        (peer->status_revision < host->status.revision ||
         catalog_pending(peer) || commands_pending(peer) ||
         peer->typing_pending) &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     NULL) == CAI_OK &&
        pending <= 65536U)
      *timeout = 0L;
  }
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    size_t pending;
    int failed;
    host_peer *peer = &host->peers[i];
    if (!peer->detached && peer->stream != 0U &&
        cai_cli_transcript_feed_ready(host->history, peer->attachment,
                                      &failed) &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     NULL) == CAI_OK &&
        (failed || pending <= 65536U)) {
      *timeout = 0L;
      break;
    }
  }
  if (host->history != NULL) {
    for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
      host_peer *peer = &host->peers[i];
      size_t pending;
      int failed;
      if (!peer->detached && peer->prompt_stream != 0U &&
          cai_cli_transcript_feed_prompt_ready(host->history, peer->attachment,
                                               &failed) &&
          cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                       NULL) == CAI_OK &&
          (failed || pending <= 65536U))
        *timeout = 0L;
    }
    fds[*count].fd = cai_cli_transcript_feed_fd(host->history);
    fds[(*count)++].events = POLLIN;
  }
  if (rc != CAI_OK || deadline == 0U)
    return rc;
  rc = clock_ms(&now, error);
  if (rc != CAI_OK)
    return rc;
  remaining = deadline > now ? deadline - now : 0U;
  if (remaining > INT_MAX)
    remaining = INT_MAX;
  if (*timeout < 0L || (uint64_t)*timeout > remaining)
    *timeout = (long)remaining;
  return CAI_OK;
}
int cai_cli_workspace_host_pump(cai_cli_workspace_host *host, int *stopping,
                                cai_error *error) {
  cai_attachment_state snapshot;
  uint64_t now;
  int rc;
  size_t i;
  *stopping = 0;
  if (host == NULL)
    return CAI_OK;
  cai_cli_transcript_feed_drain(host->history);
  rc = clock_ms(&now, error);
  if (rc == CAI_OK)
    rc = cai_workspace_server_pump(host->server, now, error);
  if (rc != CAI_OK)
    return rc;
  rc = cai_workspace_server_get_state(host->server, &snapshot, error);
  if (rc != CAI_OK)
    return rc;
  if (host->input != NULL && host->generation != 0U &&
      host->generation != snapshot.generation)
    for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i)
      if (host->peers[i].attachment != 0U) {
        if (host->peers[i].attachment == host->controller) {
          rc = cai_input_controller_release_edits(
              host->input, host->peers[i].attachment, error);
          if (rc != CAI_OK)
            return rc;
        }
        if (host->peers[i].shell_runtime != NULL &&
            host->peers[i].shell_generation != snapshot.generation) {
          rc = shell_abandon(&host->peers[i], error);
          if (rc != CAI_OK)
            return rc;
        }
        if (host->peers[i].input != NULL && host->peers[i].managed_delivery) {
          cai_input_scope scope;
          rc = cai_input_controller_conversation(host->input,
                                                 &scope.conversation, error);
          scope.generation = snapshot.generation;
          if (rc == CAI_OK)
            rc = cai_input_connection_manage_delivery(host->peers[i].input,
                                                      &scope, error);
          if (rc != CAI_OK)
            return rc;
        }
      }
  host->generation = snapshot.generation;
  host->controller = snapshot.controller;
  {
    uint64_t audience[CAI_ATTACHMENT_LIMIT];
    unsigned long long conversation = 0U;
    size_t count = 0U;
    if (host->input != NULL && snapshot.phase == CAI_ATTACHMENT_READY) {
      rc = cai_input_controller_conversation(host->input, &conversation, error);
      if (rc != CAI_OK)
        return rc;
      for (i = 0U; i < CAI_ATTACHMENT_LIMIT; i++) {
        host_peer *peer = &host->peers[i];
        if (peer->attachment != 0U && !peer->detached &&
            peer->form_subscribed && peer->input != NULL && !peer->binding &&
            (peer->shared || peer->attachment == snapshot.controller))
          audience[count++] = peer->attachment;
      }
    }
    cai_cli_form_host_pump(host->forms, snapshot.generation, conversation,
                           audience, count);
  }
  rc = cai_cli_network_host_pump(host->network, error);
  if (rc != CAI_OK)
    return rc;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
    host_peer *peer = &host->peers[i];
    size_t pending;
    cai_error local;
    if (peer->attachment == 0U)
      continue;
    if (peer->detached) {
      close_image(peer);
      close_pty(peer);
      if (peer->pty != NULL)
        continue;
      rc = release_peer(peer, error);
      cai_cli_input_wire_decoder_close(peer->decoder);
      cai_cli_network_decoder_close(peer->network_decoder);
      cai_cli_form_decoder_close(peer->form_decoder);
      cai_cli_form_document_clear(&peer->form_answer);
      cai_cli_transcript_decoder_close(peer->transcript_decoder);
      memset(peer, 0, sizeof(*peer));
      if (rc != CAI_OK)
        return rc;
      continue;
    }
    cai_error_init(&local);
    if (peer->selecting) {
      rc = select_peer(peer, &local);
      if (rc != CAI_OK) {
        cai_error_cleanup(&local);
        return rc;
      }
    }
    rc = cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                      &local);
    if (rc == CAI_OK)
      rc = expire_image(peer, &snapshot, now, &local);
    if (rc == CAI_OK)
      rc = pump_pty(peer, &snapshot, pending <= 65536U, &local);
    if (rc == CAI_OK && pending <= 65536U &&
        peer->status_revision < host->status.revision) {
      rc = send_status(peer, now, &local);
      if (rc == CAI_OK) {
        peer->status_revision = host->status.revision;
        rc = cai_workspace_server_pending(host->server, peer->attachment,
                                          &pending, &local);
      }
    }
    if (rc == CAI_OK && pending <= 65536U) {
      int produced;
      rc = output_one(peer, &produced, &local);
    }
    if (rc == CAI_OK && catalog_pending(peer) &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     &local) == CAI_OK &&
        pending <= 65536U)
      rc = output_catalog(peer, &local);
    if (rc == CAI_OK) {
      int produced;
      rc = output_transcript(peer, &produced, &local);
    }
    if (rc == CAI_OK && commands_pending(peer) &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     &local) == CAI_OK &&
        pending <= 65536U)
      rc = output_commands(peer, &local);
    if (rc == CAI_OK && peer->typing_pending &&
        cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                     &local) == CAI_OK &&
        pending <= 65536U) {
      rc = send_typing(peer, NULL, &local);
      if (rc == CAI_OK)
        peer->typing_pending = 0;
    }
    if (rc != CAI_OK) {
      cai_cli_log_error(host->logger, "workspace input output", &local);
      (void)cai_workspace_server_disconnect(host->server, peer->attachment,
                                            NULL);
    }
    if (rc == CAI_OK && peer->prompt_stream != 0U) {
      cai_cli_transcript_frame frame;
      int failed;
      if (cai_workspace_server_pending(host->server, peer->attachment, &pending,
                                       &local) == CAI_OK &&
          cai_cli_transcript_feed_prompt_ready(host->history, peer->attachment,
                                               &failed) &&
          (failed || pending <= 65536U) &&
          cai_cli_transcript_feed_prompt_next(host->history, peer->attachment,
                                              &frame)) {
        rc = send_transcript(peer, &frame.event, &local);
        if (frame.event.kind == CAI_TRANSCRIPT_ERROR ||
            frame.event.kind == CAI_TRANSCRIPT_REPLAY_END)
          peer->prompt_stream = 0U;
      }
      if (rc != CAI_OK)
        (void)cai_workspace_server_disconnect(host->server, peer->attachment,
                                              NULL);
    }
    cai_error_cleanup(&local);
  }
  rc = CAI_OK;
  if (rc == CAI_OK)
    rc = cai_workspace_server_get_state(host->server, &snapshot, error);
  if (rc == CAI_OK) {
    cai_app_bridge_server(host->bridge, &snapshot,
                          cai_workspace_server_instance(host->server));
    *stopping = snapshot.phase == CAI_ATTACHMENT_STOPPING;
  }
  return rc;
}
void cai_cli_workspace_host_admission(cai_cli_workspace_host *host,
                                      cai_input_controller_config *out) {
  out->authorize = authorize;
  out->authorize_context = host;
}
void cai_cli_workspace_host_stop(cai_cli_workspace_host *host) {
  if (host != NULL) {
    cai_cli_form_host_stop(host->forms);
    (void)cai_workspace_server_stop(host->server, NULL);
    (void)publish(host, NULL);
  }
}
void cai_cli_workspace_host_close(cai_cli_workspace_host *host) {
  commands_session *session;
  size_t i;
  if (host != NULL) {
    cai_cli_workspace_host_network_close(host);
    cai_cli_form_host_close(host->forms);
    cai_cli_transcript_feed_close(host->history);
    for (i = 0U; i < CAI_ATTACHMENT_LIMIT; ++i) {
      close_image(&host->peers[i]);
      while (host->peers[i].pty != NULL) {
        close_pty(&host->peers[i]);
        if (host->peers[i].pty != NULL)
          (void)poll(NULL, 0U, 10);
      }
      cai_input_connection_close(host->peers[i].input);
      cai_cli_input_wire_decoder_close(host->peers[i].decoder);
      cai_cli_network_decoder_close(host->peers[i].network_decoder);
      cai_cli_form_decoder_close(host->peers[i].form_decoder);
      cai_cli_form_document_clear(&host->peers[i].form_answer);
      cai_cli_transcript_decoder_close(host->peers[i].transcript_decoder);
    }
    cai_workspace_server_close(host->server);
    cai_cli_status_cleanup(&host->status);
    free_catalog_names(&host->choices[CAI_APP_CATALOG_MODELS]);
    free_catalog_names(&host->choices[CAI_APP_CATALOG_REASONING]);
    while ((session = host->commands_sessions) != NULL) {
      host->commands_sessions = session->next;
      free(session);
    }
    free(host->commands);
    free(host);
  }
}
static int network_scope(void *context, cai_cli_network_scope *out,
                         cai_error *error) {
  cai_cli_workspace_host *host = context;
  cai_attachment_state state;
  unsigned long long epoch = 0U;
  int rc = cai_workspace_server_get_state(host->server, &state, error);
  if (rc != CAI_OK)
    return rc;
  memset(out, 0, sizeof(*out));
  out->controller = state.controller;
  out->generation = state.generation;
  snprintf(out->session, sizeof(out->session), "%s", host->session);
  if (host->input != NULL)
    rc = cai_input_controller_conversation(host->input, &epoch, error);
  out->epoch = epoch;
  return rc;
}
static int network_send(void *context, uint64_t attachment,
                        const cai_app_network_event *event, cai_error *error) {
  cai_cli_workspace_host *host = context;
  cai_cli_input_wire_output output;
  size_t i;
  for (i = 0U; i < CAI_ATTACHMENT_LIMIT; i++)
    if (host->peers[i].attachment == attachment && !host->peers[i].detached) {
      output.context = &host->peers[i];
      output.begin = output_begin;
      output.write = output_write;
      output.end = output_end;
      return cai_cli_network_write(&output, event, error);
    }
  return cai_cli_error(error, CAI_ERR_INVALID,
                       "selected frontend attachment disconnected");
}
int cai_cli_workspace_host_network(cai_cli_workspace_host *host,
                                   cai_cli_pouch *pouch,
                                   const cai_cli_options *options,
                                   const char *workspace, cai_error *error) {
  cai_cli_network_host_config config;
  const unsigned char *instance;
  size_t i;
  if (host == NULL || host->network != NULL)
    return CAI_OK;
  memset(&config, 0, sizeof(config));
  instance = cai_workspace_server_instance(host->server);
  for (i = 0U; i < 16U; i++)
    snprintf(host->network_instance + i * 2U, 3U, "%02x", instance[i]);
  config.pouch = pouch;
  config.options = options;
  config.workspace = workspace;
  config.instance = host->network_instance;
  config.context = host;
  config.scope = network_scope;
  config.send = network_send;
  host->network_config = config;
  /* Merely advertising an on-demand receive tool creates no network worker,
   * registry claim or extra owner-loop wake source. A listener opens this
   * adapter lazily when its attachment announces a successfully bound socket.
   */
  if (!options->network_tools &&
      (options->event_multicast == NULL || !*options->event_multicast))
    return CAI_OK;
  return cai_cli_network_host_open(&config, &host->network, error);
}
int cai_cli_workspace_host_network_call(void *context, const char *operation,
                                        const char *arguments, cai_sink *sink,
                                        cai_error *error) {
  cai_cli_workspace_host *host = context;
  return cai_cli_network_host_call(host != NULL ? host->network : NULL,
                                   operation, arguments, sink, error);
}
void cai_cli_workspace_host_network_stop(cai_cli_workspace_host *host) {
  if (host != NULL)
    cai_cli_network_host_stop(host->network);
}
void cai_cli_workspace_host_network_cancel(cai_cli_workspace_host *host) {
  if (host != NULL)
    cai_cli_network_host_cancel(host->network);
}
void cai_cli_workspace_host_network_close(cai_cli_workspace_host *host) {
  if (host != NULL) {
    cai_cli_network_host_close(host->network);
    host->network = NULL;
  }
}
