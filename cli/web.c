#define _POSIX_C_SOURCE 200809L
#include "web.h"
#include "error.h"
#include "input_wire.h"
#include "log.h"
#include <cai/app_client.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <knurl/request.h>
#include <knurl/response.h>
#include <knurl/server.h>
#include <knurl/websocket.h>
#include <limits.h>
#include <openssl/evp.h>
#include <pslog.h>
#include <softline/www.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define WEB_REQUESTS 32U
#define WEB_QUEUE 128U
#define WEB_CHUNK 1536U
#define WEB_MAX_PEERS 8U
#define WEB_OUTPUT_CAPACITY (512U * 1024U)
#define WEB_OUTPUT_HIGH_WATER (128U * 1024U)
#define WEB_DRAIN_INTERVAL_MS 20U

typedef struct web_owner {
  const char *runtime, *workspace;
  int control;
  unsigned char instance[CAI_WORKSPACE_INSTANCE_BYTES];
  sl_www_t *receiver;
  pslog_logger *logger;
  unsigned int peers;
  long replay_turns;
} web_owner;

typedef struct web_request {
  uint64_t sequence;
  char id[65];
} web_request;

/** Browser presentation of the owner queue. This mirror never admits work. */
typedef struct web_queue_row {
  unsigned long long id, revision;
  cai_input_intent intent;
  int held;
  char *text;
} web_queue_row;

typedef struct web_peer {
  web_owner *owner;
  knurl_websocket *ws;
  cai_app_client *client;
  knurl_watch *watch;
  knurl_timer *timer;
  unsigned int references;
  /* The client can close its socket inside pump. The watch owns a duplicate
   * of that descriptor until cancelled, so it cannot outlive the watched fd. */
  int watch_fd;
  int binding, subscribing, ready, streaming, closing;
  uint64_t binding_epoch, request_high, browser_high, control;
  web_request takeover;
  web_request pending[WEB_REQUESTS];
  web_queue_row queue[WEB_QUEUE];
  size_t queue_count, queue_sent, queue_offset;
  int queue_ready, queue_dirty, queue_stage;
  char *input;
  size_t input_length;
  uint64_t message;
  uint64_t command_message;
  const char *role;
  int emit_event, standalone;
} web_peer;

static uint64_t now_ms(knurl_loop *loop) {
  knurl_u64 now;
  if (knurl_loop_now(loop, &now, NULL) != KNURL_OK)
    return 0U;
  return ((uint64_t)now.high << 32) | (uint64_t)now.low;
}

static int ws_write(void *context, const void *data, size_t length) {
  web_peer *peer = context;
  knurl_status rc = knurl_websocket_send_text(peer->ws, data, length, NULL);
  return rc == KNURL_OK      ? SL_OK
         : rc == KNURL_AGAIN ? SL_ERROR_NOT_READY
                             : SL_ERROR;
}

static int emit(web_peer *peer, const char *type, const sl_www_field_t *fields,
                size_t count) {
  return sl_www_emit(ws_write, peer, type, NULL, fields, count);
}

static int emit_values(web_peer *peer, const char *type, const char *key,
                       const char *value, const char *key2,
                       const char *value2) {
  sl_www_field_t fields[2];
  fields[0].name = key;
  fields[0].value = value;
  fields[0].length = 0U;
  fields[1].name = key2;
  fields[1].value = value2;
  fields[1].length = 0U;
  return emit(peer, type, fields, key2 != NULL ? 2U : 1U);
}

/** The WebSocket writer borrows a single bounded JSON frame. Encoding bytes
 * permits a decoded journal span to split a UTF-8 character. */
static int emit_data(web_peer *peer, const char *type, const char *id,
                     const char *role, const void *data, size_t length) {
  unsigned char base64[WEB_CHUNK * 4U / 3U + 1U];
  sl_www_field_t fields[4];
  int bytes;
  if (length > WEB_CHUNK)
    return SL_ERROR_INVALID;
  bytes = EVP_EncodeBlock(base64, data, (int)length);
  if (bytes < 0)
    return SL_ERROR_INVALID;
  fields[0].name = "id";
  fields[0].value = id;
  fields[0].length = 0U;
  fields[1].name = "encoding";
  fields[1].value = "base64";
  fields[1].length = 0U;
  fields[2].name = "data";
  fields[2].value = (const char *)base64;
  fields[2].length = (size_t)bytes;
  fields[3].name = "role";
  fields[3].value = role;
  fields[3].length = 0U;
  return emit(peer, type, fields, role != NULL ? 4U : 3U);
}

static int reply(web_peer *peer, const char *id, const char *reason) {
  return emit_values(peer, reason == NULL ? "accepted" : "error", "request",
                     id != NULL ? id : "", "text", reason);
}

static int output_failure(cai_error *error) {
  return cai_cli_error(error, CAI_ERR_TRANSPORT,
                       "browser cannot accept workspace output");
}

/** Render typed session output as Softline browser documents. Only the
 * current document identity is retained. Drop and replay on a slow socket. */
static int transcript(void *context, const cai_transcript_event *event,
                      cai_error *error) {
  web_peer *peer = context;
  char id[32];
  int rc = SL_OK;
  if (event->kind == CAI_TRANSCRIPT_ERROR)
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "browser replay invalidated");
  if (event->kind == CAI_TRANSCRIPT_EVENT_BEGIN) {
    const char *type = event->type;
    int note = strcmp(type, "policy_diagnostic") == 0 ||
               strcmp(type, "reasoning_summary") == 0;
    peer->standalone = strcmp(type, "input_presented") == 0 ||
                       strcmp(type, "command_input") == 0 || note;
    peer->emit_event =
        peer->standalone || strcmp(type, "assistant_text_delta") == 0;
    if (peer->streaming &&
        (peer->standalone || strcmp(type, "assistant_text_end") == 0)) {
      snprintf(id, sizeof(id), "%" PRIu64, peer->message);
      rc = emit_values(peer, "end", "id", id, NULL, NULL);
      peer->streaming = 0;
    }
    if (rc == SL_OK && peer->emit_event && !peer->streaming) {
      peer->message = event->sequence;
      peer->role = note ? "note" : peer->standalone ? "user" : "assistant";
      peer->streaming = !peer->standalone;
      snprintf(id, sizeof(id), "%" PRIu64, peer->message);
      rc = emit_values(peer, "begin", "id", id, "role", peer->role);
    }
  } else if (event->kind == CAI_TRANSCRIPT_DATA && peer->emit_event) {
    size_t offset = 0U;
    snprintf(id, sizeof(id), "%" PRIu64, peer->message);
    while (offset < event->length && rc == SL_OK) {
      size_t length = event->length - offset;
      if (length > WEB_CHUNK)
        length = WEB_CHUNK;
      rc = emit_data(peer, "delta", id, peer->role,
                     (const unsigned char *)event->data + offset, length);
      offset += length;
    }
  } else if (event->kind == CAI_TRANSCRIPT_EVENT_END && peer->emit_event &&
             peer->standalone) {
    snprintf(id, sizeof(id), "%" PRIu64, peer->message);
    rc = emit_values(peer, "end", "id", id, NULL, NULL);
  }
  return rc == SL_OK ? CAI_OK : output_failure(error);
}

/** Commands reach all frontends through the typed execution journal. Each
 * command document has its own stream alongside any active assistant reply. */
static int execution(void *context, const cai_app_execution_event *event,
                     cai_error *error) {
  web_peer *peer = context;
  const cai_execution_record *record = event->record;
  const char *role, *data;
  char id[32];
  size_t length;
  int rc = SL_OK;
  if (record == NULL || event->subagent)
    return CAI_OK;
  if (strcmp(record->kind, "command.input") == 0)
    role = "user";
  else if (strcmp(record->kind, "command.markdown") == 0 ||
           (strcmp(record->kind, "command.failed") == 0 &&
            record->field != NULL && strcmp(record->field, "message") == 0))
    role = "note";
  else
    return CAI_OK;
  if (record->offset == 0U || peer->command_message == 0U) {
    peer->command_message = event->boundary->sequence;
    snprintf(id, sizeof(id), "%" PRIu64, peer->command_message);
    rc = emit_values(peer, "begin", "id", id, "role", role);
  } else
    snprintf(id, sizeof(id), "%" PRIu64, peer->command_message);
  data = record->data;
  length = strlen(data);
  while (length > 0U && rc == SL_OK) {
    size_t amount = length < WEB_CHUNK ? length : WEB_CHUNK;
    rc = emit_data(peer, "delta", id, role, data, amount);
    data += amount;
    length -= amount;
  }
  if (record->final && rc == SL_OK) {
    rc = emit_values(peer, "end", "id", id, NULL, NULL);
    peer->command_message = 0U;
  }
  return rc == SL_OK ? CAI_OK : output_failure(error);
}

static void clear_queue(web_peer *peer) {
  while (peer->queue_count != 0U)
    free(peer->queue[--peer->queue_count].text);
  peer->queue_ready = peer->queue_dirty = peer->queue_stage = 0;
}

static int queue_update(web_peer *peer, const cai_input_observation *input,
                        cai_error *error) {
  const cai_input_entry *entry = &input->entry;
  size_t index = input->index;
  int insert = input->type == CAI_INPUT_OBSERVATION_SNAPSHOT_ITEM;
  if (input->type == CAI_INPUT_OBSERVATION_SNAPSHOT_BEGIN) {
    clear_queue(peer);
    return CAI_OK;
  }
  if (input->type == CAI_INPUT_OBSERVATION_SNAPSHOT_END) {
    peer->queue_ready = 1;
    peer->queue_dirty = 1;
    return CAI_OK;
  }
  if (input->type == CAI_INPUT_OBSERVATION_CHANGE && peer->queue_ready) {
    index = input->change.index;
    entry = &input->change.entry;
    if (input->change.type == CAI_INPUT_STATE)
      return CAI_OK;
    if (input->change.type == CAI_INPUT_REMOVE) {
      if (index >= peer->queue_count)
        return cai_cli_error(error, CAI_ERR_PROTOCOL, "invalid queue removal");
      free(peer->queue[index].text);
      --peer->queue_count;
      memmove(peer->queue + index, peer->queue + index + 1U,
              (peer->queue_count - index) * sizeof(*peer->queue));
      peer->queue_dirty = 1;
      return CAI_OK;
    }
    insert = input->change.state.count > peer->queue_count;
  } else if (!insert)
    return CAI_OK;
  if (index > peer->queue_count || (insert && peer->queue_count == WEB_QUEUE) ||
      (!insert && index == peer->queue_count) || entry->text == NULL)
    return cai_cli_error(error, CAI_ERR_PROTOCOL, "invalid browser queue row");
  {
    char *text = strdup(entry->text);
    web_queue_row *row = peer->queue + index;
    if (text == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM, "copy browser queue row");
    if (insert) {
      memmove(row + 1U, row,
              (peer->queue_count - index) * sizeof(*peer->queue));
      ++peer->queue_count;
    } else
      free(row->text);
    row->id = entry->id;
    row->revision = entry->revision;
    row->intent = entry->intent;
    row->held = entry->held;
    row->text = text;
  }
  peer->queue_dirty = 1;
  return CAI_OK;
}

/** Publish the current mirror in bounded frames. A newer queue revision
 * supersedes an unfinished browser snapshot with another queue_begin. */
static int send_queue(web_peer *peer) {
  int rc;
  if (!peer->queue_ready)
    return SL_OK;
  if (peer->queue_dirty) {
    rc = emit(peer, "queue_begin", NULL, 0U);
    if (rc != SL_OK)
      return rc;
    peer->queue_dirty = 0;
    peer->queue_stage = 1;
    peer->queue_sent = peer->queue_offset = 0U;
  }
  while (peer->queue_stage && peer->queue_sent < peer->queue_count) {
    web_queue_row *row = &peer->queue[peer->queue_sent];
    char id[32], revision[32];
    size_t length = strlen(row->text);
    snprintf(id, sizeof(id), "%llu", row->id);
    snprintf(revision, sizeof(revision), "%llu", row->revision);
    if (peer->queue_stage == 1) {
      sl_www_field_t fields[4] = {{"id", NULL, 0U},
                                  {"revision", NULL, 0U},
                                  {"mode", NULL, 0U},
                                  {"held", NULL, 0U}};
      fields[0].value = id;
      fields[1].value = revision;
      fields[2].value = row->intent == CAI_INPUT_STEERING ? "steer" : "queued";
      fields[3].value = row->held ? "1" : "0";
      rc = emit(peer, "queue_item", fields, 4U);
      if (rc != SL_OK)
        return rc;
      peer->queue_stage = 2;
    }
    while (peer->queue_offset < length) {
      size_t amount = length - peer->queue_offset;
      if (amount > WEB_CHUNK)
        amount = WEB_CHUNK;
      rc = emit_data(peer, "queue_text", id, NULL,
                     row->text + peer->queue_offset, amount);
      if (rc != SL_OK)
        return rc;
      peer->queue_offset += amount;
    }
    ++peer->queue_sent;
    peer->queue_offset = 0U;
    peer->queue_stage = 1;
  }
  if (!peer->queue_stage)
    return SL_OK;
  rc = emit(peer, "queue_end", NULL, 0U);
  if (rc == SL_OK)
    peer->queue_stage = 0;
  return rc;
}

static int send_status(web_peer *peer, const cai_app_client_state *state,
                       const cai_app_view *view, cai_error *error) {
  int controller = state->transport.controller == state->transport.attachment;
  int busy =
      view != NULL && view->available &&
      (view->metrics.turn_active || view->runtime_state == CAI_AGENT_SAMPLING ||
       view->runtime_state == CAI_AGENT_DISPATCHING_TOOL);
  if (emit_values(peer, "status", "text",
                  controller ? (busy ? "Working" : "Ready")
                             : "Observing. Send /takeover to control.",
                  "busy", busy ? "1" : "0") != SL_OK)
    return output_failure(error);
  return CAI_OK;
}

static int observe(void *context, const cai_app_client_event *event,
                   cai_error *error) {
  web_peer *peer = context;
  const cai_input_observation *input = event->input;
  size_t i;
  if (event->type == CAI_APP_CLIENT_BIND_REJECTED)
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "browser queue bind rejected");
  if (event->type == CAI_APP_CLIENT_CONTROL_RESULT) {
    if (peer->takeover.sequence != 0U &&
        peer->takeover.sequence == event->request) {
      const char *reason =
          input->result.code == CAI_OK ? NULL : input->result.reason;
      peer->takeover.sequence = 0U;
      if (reply(peer, peer->takeover.id, reason) != SL_OK)
        return output_failure(error);
    } else if (input->result.code != CAI_OK &&
               reply(peer, NULL, input->result.reason) != SL_OK) {
      return output_failure(error);
    }
  } else if (event->type == CAI_APP_CLIENT_CONNECTION && peer->ready &&
             event->state->transport.phase == CAI_WORKSPACE_CONNECTED) {
    const cai_app_view *view = NULL;
    /* The workspace protocol confirms takeover with a correlated ROLE. */
    if (peer->takeover.sequence != 0U &&
        peer->takeover.sequence == event->request &&
        event->state->transport.controller ==
            event->state->transport.attachment) {
      peer->takeover.sequence = 0U;
      if (reply(peer, peer->takeover.id, NULL) != SL_OK)
        return output_failure(error);
    }
    (void)cai_app_client_get_view(peer->client, &view, NULL);
    return send_status(peer, event->state, view, error);
  } else if (event->type == CAI_APP_CLIENT_STATUS && peer->ready &&
             event->status->available) {
    return send_status(peer, event->state, event->status, error);
  } else if (event->type == CAI_APP_CLIENT_INPUT && input != NULL) {
    if (input->type == CAI_INPUT_OBSERVATION_DISCONNECTED) {
      if (peer->binding_epoch != 0U && input->conversation == 0U)
        return cai_cli_error(error, CAI_ERR_TRANSPORT,
                             "active session changed");
      clear_queue(peer);
    } else if (input->type == CAI_INPUT_OBSERVATION_RESULT) {
      for (i = 0U; i < WEB_REQUESTS; ++i)
        if (peer->pending[i].sequence != 0U &&
            peer->pending[i].sequence == input->result.request_id) {
          const char *reason = input->result.outcome == CAI_INPUT_ACCEPTED
                                   ? NULL
                                   : input->result.reason;
          int rc = reply(peer, peer->pending[i].id, reason);
          peer->pending[i].sequence = 0U;
          if (rc != SL_OK)
            return output_failure(error);
          break;
        }
      if (i == WEB_REQUESTS && input->result.outcome != CAI_INPUT_ACCEPTED &&
          reply(peer, NULL, input->result.reason) != SL_OK)
        return output_failure(error);
    } else
      return queue_update(peer, input, error);
  }
  return CAI_OK;
}

static int positive(const char *text, uint64_t *out) {
  char *end;
  unsigned long long value;
  if (text == NULL || text[0] < '0' || text[0] > '9')
    return 0;
  errno = 0;
  value = strtoull(text, &end, 10);
  if (errno || *end != '\0' || value == 0U)
    return 0;
  *out = value;
  return 1;
}

/** All new offers use the current attachment and its original generation.
 * Browser receipts are transient. Reconnect creates a new producer with auto
 * resend disabled, so uncertain work is never submitted against that producer.
 */
static int action(void *context, const sl_www_request_t *message) {
  web_peer *peer = message->peer;
  const char *operation = sl_www_field(message, "action");
  const char *id = sl_www_field(message, "request");
  const char *text = sl_www_field(message, "text");
  cai_app_client_state state;
  cai_input_scope scope;
  cai_input_request request;
  cai_error error;
  uint64_t sequence, value;
  int result, rc;
  size_t i;
  (void)context;
  if (id != NULL && (strlen(id) > 64U || id[0] == '\0'))
    return SL_ERROR_INVALID;
  if (operation == NULL || !peer->ready ||
      cai_app_client_get_state(peer->client, &state, NULL) != CAI_OK ||
      state.transport.phase != CAI_WORKSPACE_CONNECTED || !state.ready)
    return reply(peer, id, "Workspace input is synchronizing.");
  memset(&request, 0, sizeof(request));
  scope.conversation = state.conversation;
  scope.generation = state.transport.generation;
  cai_error_init(&error);
  if (strcmp(operation, "cancel") == 0) {
    rc = cai_app_client_cancel(peer->client, ++peer->control, scope.generation,
                               &error);
  } else if (strcmp(operation, "approve") == 0 ||
             strcmp(operation, "reject") == 0) {
    if (!positive(sl_www_field(message, "id"), &value))
      return reply(peer, id, "Invalid queue entry.");
    request.item_id = value;
    if (!positive(sl_www_field(message, "revision"), &value))
      return reply(peer, id, "Invalid queue revision.");
    request.item_revision = value;
    request.queue_revision = state.queue.revision;
    request.operation = strcmp(operation, "approve") == 0 ? CAI_INPUT_APPROVE
                                                          : CAI_INPUT_WITHDRAW;
    request.request_id = ++peer->request_high;
    rc = cai_app_client_request(peer->client, &scope, &request, &error);
  } else if (strcmp(operation, "send") == 0 ||
             strcmp(operation, "steer") == 0) {
    if (id == NULL ||
        !positive(sl_www_field(message, "request_seq"), &sequence) ||
        text == NULL || text[0] == '\0' ||
        strlen(text) > CAI_CLI_INPUT_TEXT_MAX)
      return reply(peer, id, "Invalid or oversized prompt.");
    if (sequence <= peer->browser_high)
      return SL_OK;
    peer->browser_high = sequence;
    if (strcmp(text, "/takeover") == 0) {
      if (peer->takeover.sequence != 0U)
        return reply(peer, id, "Wait for the pending takeover.");
      rc = cai_app_client_takeover(peer->client, ++peer->control,
                                   scope.generation, &error);
      if (rc == CAI_OK) {
        peer->takeover.sequence = peer->control;
        strcpy(peer->takeover.id, id);
      }
    } else {
      for (i = 0U; i < WEB_REQUESTS && peer->pending[i].sequence != 0U; ++i) {
      }
      if (i == WEB_REQUESTS)
        return reply(peer, id, "Wait for the pending prompts to settle.");
      request.request_id = ++peer->request_high;
      request.operation = CAI_INPUT_OFFER;
      request.intent = strcmp(operation, "steer") == 0 ? CAI_INPUT_STEERING
                                                       : CAI_INPUT_QUEUED;
      request.text = text;
      rc = cai_app_client_request(peer->client, &scope, &request, &error);
      if (rc == CAI_OK) {
        peer->pending[i].sequence = request.request_id;
        strcpy(peer->pending[i].id, id);
      }
    }
  } else
    return reply(peer, id, "Action unavailable in this view.");
  result = rc == CAI_OK
               ? SL_OK
               : reply(peer, id,
                       error.message != NULL ? error.message
                                             : "Workspace rejected input.");
  cai_error_cleanup(&error);
  return result;
}

static int synchronize(web_peer *peer, cai_error *error) {
  cai_app_client_state state;
  const cai_app_view *view;
  int rc = cai_app_client_get_state(peer->client, &state, error);
  if (rc != CAI_OK)
    return rc;
  if (state.transport.phase == CAI_WORKSPACE_DISCONNECTED ||
      state.transport.phase == CAI_WORKSPACE_FAILED)
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "workspace disconnected");
  if (state.transport.phase != CAI_WORKSPACE_CONNECTED)
    return CAI_OK;
  rc = cai_app_client_get_view(peer->client, &view, error);
  if (rc != CAI_OK || view == NULL || !view->available)
    return rc;
  if (!peer->binding) {
    char epoch[CAI_WORKSPACE_INSTANCE_BYTES * 2U + 32U];
    size_t i;
    for (i = 0U; i < sizeof(state.transport.instance); ++i)
      snprintf(epoch + i * 2U, sizeof(epoch) - i * 2U, "%02x",
               (unsigned int)state.transport.instance[i]);
    snprintf(epoch + i * 2U, sizeof(epoch) - i * 2U, ":%" PRIu64,
             view->conversation);
    if (emit_values(peer, "session", "id", epoch, "disable_auto_resend", "1") !=
            SL_OK ||
        emit(peer, "reset", NULL, 0U) != SL_OK ||
        emit_values(peer, "prompt_state", "disabled", "1", "text",
                    "Synchronizing workspace") != SL_OK)
      return output_failure(error);
    peer->binding = 1;
    peer->binding_epoch = view->conversation;
    return cai_app_client_bind(peer->client, 1U, 0U, 0U, NULL, error);
  }
  if (view->conversation != peer->binding_epoch)
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "active session changed");
  if (state.ready && !peer->subscribing) {
    peer->subscribing = 1;
    rc = cai_app_client_subscribe(peer->client, 1U, state.conversation,
                                  state.session, NULL, 0U, 0U,
                                  peer->owner->replay_turns, error);
  }
  if (rc == CAI_OK && state.ready && !peer->ready) {
    peer->ready = 1;
    if (emit_values(peer, "prompt_state", "disabled", "0", NULL, NULL) != SL_OK)
      return output_failure(error);
    return send_status(peer, &state, view, error);
  }
  return rc;
}

static void release_peer(void *context) {
  web_peer *peer = context;
  if (--peer->references == 0U) {
    clear_queue(peer);
    free(peer->input);
    free(peer);
  }
}

static void unwatch(web_peer *peer) {
  if (peer->watch != NULL) {
    knurl_watch_cancel(peer->watch);
    peer->watch = NULL;
    close(peer->watch_fd);
    peer->watch_fd = -1;
  }
  if (peer->timer != NULL) {
    knurl_timer_cancel(peer->timer);
    peer->timer = NULL;
  }
}

static void close_peer(web_peer *peer, unsigned short code) {
  knurl_bytes empty = {NULL, 0U};
  if (peer->closing)
    return;
  peer->closing = 1;
  unwatch(peer);
  cai_app_client_close(peer->client);
  peer->client = NULL;
  (void)knurl_websocket_close(peer->ws, code, empty, NULL);
}

static void step(web_peer *peer, int pump);

static void watched(knurl_watch *watch, unsigned int events, void *context) {
  (void)watch;
  (void)events;
  step(context, 1);
}

static void timed(knurl_timer *timer, void *context) {
  web_peer *peer = context;
  (void)timer;
  peer->timer = NULL;
  step(peer, 1);
}

static void step(web_peer *peer, int pump) {
  knurl_loop *loop;
  cai_error error;
  struct pollfd fd;
  uint64_t now, deadline;
  int rc, queue_rc, draining;
  unsigned int interest = 0U;
  if (peer->closing)
    return;
  loop = knurl_websocket_loop(peer->ws);
  now = now_ms(loop);
  cai_error_init(&error);
  draining = knurl_websocket_queued_bytes(peer->ws) >= WEB_OUTPUT_HIGH_WATER;
  rc = pump && !draining ? cai_app_client_pump(peer->client, now, &error)
                         : CAI_OK;
  if (rc == CAI_OK)
    rc = synchronize(peer, &error);
  if (rc == CAI_OK && peer->ready && !draining) {
    queue_rc = send_queue(peer);
    if (queue_rc != SL_OK && queue_rc != SL_ERROR_NOT_READY)
      rc = output_failure(&error);
  }
  if (rc == CAI_OK)
    rc = cai_app_client_prepare(peer->client, &fd, &deadline, &error);
  if (rc != CAI_OK || fd.fd < 0) {
    if (error.message != NULL && peer->owner->logger != NULL)
      peer->owner->logger->debug(peer->owner->logger, error.message, NULL, 0U);
    close_peer(peer, 1011);
    goto done;
  }
  /* Stop reading ahead once the browser falls behind. Leave room for one
   * owner pump, and only check for drain while its buffered output is high. */
  if (knurl_websocket_queued_bytes(peer->ws) >= WEB_OUTPUT_HIGH_WATER) {
    if (deadline == 0U || deadline > now + WEB_DRAIN_INTERVAL_MS)
      deadline = now + WEB_DRAIN_INTERVAL_MS;
  } else {
    if (fd.events & POLLIN)
      interest |= KNURL_READABLE;
    if (fd.events & POLLOUT)
      interest |= KNURL_WRITABLE;
  }
  if (peer->watch == NULL) {
    peer->watch_fd = fcntl(fd.fd, F_DUPFD_CLOEXEC, 3);
    if (peer->watch_fd < 0 ||
        knurl_loop_watch(loop, peer->watch_fd, interest, watched, release_peer,
                         peer, &peer->watch, NULL) != KNURL_OK) {
      if (peer->watch_fd >= 0)
        close(peer->watch_fd);
      close_peer(peer, 1011);
      goto done;
    }
    ++peer->references;
  } else if (knurl_watch_update(peer->watch, interest, NULL) != KNURL_OK) {
    close_peer(peer, 1011);
    goto done;
  }
  if (peer->timer != NULL) {
    knurl_timer_cancel(peer->timer);
    peer->timer = NULL;
  }
  if (deadline != 0U) {
    long delay = deadline > now ? (long)(deadline - now) : 0L;
    if (knurl_loop_timer(loop, delay, 0L, timed, release_peer, peer,
                         &peer->timer, NULL) != KNURL_OK)
      close_peer(peer, 1011);
    else
      ++peer->references;
  }
done:
  cai_error_cleanup(&error);
}

static knurl_status opened(knurl_websocket *ws, void *context,
                           knurl_error *error) {
  web_owner *owner = context;
  web_peer *peer;
  cai_app_client_config config;
  (void)knurl_websocket_set_userdata(ws, NULL, NULL);
  if (owner->peers == WEB_MAX_PEERS)
    return KNURL_LIMIT;
  peer = calloc(1U, sizeof(*peer));
  if (peer == NULL)
    return KNURL_NOMEM;
  if (knurl_websocket_set_userdata(ws, peer, error) != KNURL_OK) {
    free(peer);
    return KNURL_STATE;
  }
  ++owner->peers;
  peer->owner = owner;
  peer->ws = ws;
  peer->watch_fd = -1;
  peer->references = 1U;
  cai_app_client_config_init(&config);
  config.workspace = owner->workspace;
  config.runtime_directory = owner->runtime;
  config.expected_instance = owner->instance;
  config.handshake_timeout_ms = 5000U;
  config.event = observe;
  config.context = peer;
  config.transcript = transcript;
  config.transcript_context = peer;
  config.execution = execution;
  config.execution_context = peer;
  if (cai_app_client_open(&config, now_ms(knurl_websocket_loop(ws)),
                          &peer->client, NULL) != CAI_OK)
    return KNURL_IO;
  step(peer, 0);
  return KNURL_OK;
}

static void closed(knurl_websocket *ws, const knurl_websocket_outcome *outcome,
                   void *context) {
  web_peer *peer = context;
  (void)ws;
  if (!outcome->opened || peer == NULL)
    return;
  --peer->owner->peers;
  unwatch(peer);
  cai_app_client_close(peer->client);
  release_peer(peer);
}

static void writable(knurl_websocket *ws, void *context) {
  (void)ws;
  if (context != NULL)
    step(context, 0);
}

/** Softline consumes one complete bounded URL-encoded action. WebSocket
 * fragmentation is handled only for that action, never for response streams. */
static knurl_status frame(knurl_websocket *ws, knurl_websocket_opcode opcode,
                          int final, knurl_bytes bytes, void *context,
                          knurl_error *error) {
  web_peer *peer = context;
  int rc;
  (void)ws;
  (void)error;
  if (peer == NULL || peer->closing)
    return KNURL_OK;
  if (opcode != KNURL_WEBSOCKET_TEXT &&
      !(opcode == KNURL_WEBSOCKET_CONTINUATION && peer->input != NULL))
    return KNURL_INVALID;
  if (!final || peer->input != NULL) {
    char *input;
    if (bytes.length > SL_WWW_REQUEST_MAX - peer->input_length)
      return KNURL_LIMIT;
    input = realloc(peer->input, peer->input_length + bytes.length + 1U);
    if (input == NULL)
      return KNURL_NOMEM;
    if (bytes.length != 0U)
      memcpy(input + peer->input_length, bytes.data, bytes.length);
    peer->input = input;
    peer->input_length += bytes.length;
    if (!final)
      return KNURL_OK;
    bytes.data = peer->input;
    bytes.length = peer->input_length;
  }
  rc = sl_www_message(peer->owner->receiver, peer, bytes.data, bytes.length,
                      ws_write, peer);
  free(peer->input);
  peer->input = NULL;
  peer->input_length = 0U;
  if (rc != SL_OK) {
    close_peer(peer, rc == SL_ERROR_INVALID ? 1008 : 1011);
    return KNURL_OK;
  }
  step(peer, 0);
  return KNURL_OK;
}

static int span_equal(knurl_bytes bytes, const char *text) {
  return bytes.length == strlen(text) &&
         (bytes.length == 0U || memcmp(bytes.data, text, bytes.length) == 0);
}

static int authority(knurl_request *request, int check_origin) {
  static const char *const hosts[] = {"127.0.0.1", "localhost"};
  knurl_bound_listener listener;
  knurl_bytes host, origin;
  size_t i;
  char address[32];
  if (knurl_server_listener_at(knurl_request_server(request),
                               knurl_request_listener_index(request), &listener,
                               NULL) != KNURL_OK)
    return 0;
  host = knurl_request_authority(request);
  for (i = 0U; i < sizeof(hosts) / sizeof(hosts[0]); ++i) {
    snprintf(address, sizeof(address), "http://%s:%u", hosts[i],
             (unsigned)listener.port);
    if (!span_equal(host, address + 7U) &&
        !(listener.port == 80U && span_equal(host, hosts[i])))
      continue;
    if (!check_origin)
      return 1;
    if (knurl_request_header_first(request, "origin", &origin, NULL) !=
        KNURL_OK)
      return 0;
    if (span_equal(origin, address))
      return 1;
    snprintf(address, sizeof(address), "http://%s", hosts[i]);
    return listener.port == 80U && span_equal(origin, address);
  }
  return 0;
}

static knurl_status assets(knurl_request *request, knurl_reply *reply_out,
                           void *context, knurl_error *error) {
  web_owner *owner = context;
  knurl_bytes path = knurl_request_path(request), body;
  sl_www_asset_t asset;
  char name[256];
  if (!authority(request, 0))
    return knurl_reply_text(reply_out, 403, "text/plain",
                            "Loopback host required", error);
  if (path.length >= sizeof(name))
    return knurl_reply_text(reply_out, 404, "text/plain", "Asset not found",
                            error);
  memcpy(name, path.data, path.length);
  name[path.length] = '\0';
  if (sl_www_asset(owner->receiver, name, &asset) != SL_OK)
    return knurl_reply_text(reply_out, 404, "text/plain", "Asset not found",
                            error);
  body.data = asset.data;
  body.length = asset.length;
  return knurl_reply_bytes(reply_out, 200, asset.content_type, body, error);
}

static knurl_status handshake(knurl_request *request,
                              knurl_websocket_config *config,
                              knurl_request_plan *plan, void *context,
                              knurl_error *error) {
  static const char denied[] = "Same-origin loopback connection required";
  knurl_bytes body = {denied, sizeof(denied) - 1U};
  (void)config;
  (void)context;
  if (authority(request, 1)) {
    plan->disposition = KNURL_REQUEST_MANAGED;
    return KNURL_OK;
  }
  plan->disposition = KNURL_REQUEST_REPLY;
  return knurl_response_bytes(knurl_request_response(request), 403,
                              "text/plain", body, error);
}

static knurl_status owner_closed(knurl_server *server, unsigned int events,
                                 void *context, knurl_error *error) {
  (void)events;
  (void)context;
  return knurl_server_request_stop(server, error);
}

static void report_web(const web_owner *owner, unsigned short port,
                       const char *failure) {
  cai_cli_web_observation message;
  ssize_t count;
  memset(&message, 0, sizeof(message));
  message.port = port;
  if (failure != NULL)
    snprintf(message.failure, sizeof(message.failure), "%s", failure);
  do {
    count = send(owner->control, &message, sizeof(message), MSG_NOSIGNAL);
  } while (count < 0 && errno == EINTR);
}

static knurl_status listening(knurl_server *server,
                              const knurl_process_context *process,
                              void *context, knurl_error *error) {
  web_owner *owner = context;
  knurl_bound_listener listener;
  knurl_status rc = knurl_server_listener_at(server, 0U, &listener, error);
  (void)process;
  if (rc == KNURL_OK)
    report_web(owner, listener.port, NULL);
  if (rc == KNURL_OK && owner->logger != NULL) {
    char url[48];
    pslog_field fields[2];
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/", (unsigned)listener.port);
    fields[0] = pslog_str("event", "web_ready");
    fields[1] = pslog_str("url", url);
    owner->logger->info(owner->logger, "Web UI listening", fields, 2U);
  }
  return rc;
}

int cai_cli_web_run(int control, const char *runtime, const char *workspace,
                    unsigned short port, long replay_turns) {
  knurl_server_config config;
  knurl_server *server = NULL;
  knurl_listener_config listener;
  knurl_websocket_route_config websocket;
  knurl_route_config asset_route;
  knurl_supervision_config supervision;
  knurl_run_result outcome;
  knurl_error error;
  knurl_status rc = KNURL_NOMEM;
  sl_www_config_t ui;
  cai_cli_log *log = NULL;
  web_owner owner;
  ssize_t count;
  int supervisor_fd = -1;
  memset(&owner, 0, sizeof(owner));
  owner.control = control;
  do {
    count = recv(control, owner.instance, sizeof(owner.instance), MSG_WAITALL);
  } while (count < 0 && errno == EINTR);
  if (count != (ssize_t)sizeof(owner.instance)) {
    close(control);
    return count == 0 ? 0 : 1;
  }
  owner.runtime = runtime;
  owner.workspace = workspace;
  owner.replay_turns = replay_turns;
  if (cai_cli_log_new(&log, PSLOG_LEVEL_INFO, 0, NULL, NULL) == CAI_OK)
    owner.logger = log->logger;
  sl_www_config_init(&ui);
  ui.enabled = 1;
  ui.title = "CAI";
  ui.welcome = "CAI workspace";
  ui.action = action;
  owner.receiver = sl_www_create(&ui);
  knurl_error_clear(&error);
  if (owner.receiver == NULL || owner.logger == NULL)
    goto done;

  knurl_listener_config_init(&listener);
  listener.bind = "127.0.0.1";
  listener.port = port;
  knurl_server_config_init(&config);
  config.listeners = &listener;
  config.listener_count = 1U;
  config.workers.count = 1U;
  config.workers.affinity_disabled = 1;
  config.workers.shutdown_timeout_ms = 1000L;
  config.signals.mode = KNURL_SIGNALS_LIBRARY;
  config.http.backend_quiet = 1;
  config.limits.websocket_max_frame_bytes = SL_WWW_REQUEST_MAX;
  config.timeouts.websocket_idle.disabled = 1;
  config.callbacks.on_parent_ready = listening;
  config.callbacks.userdata = &owner;
  rc = knurl_server_new(&config, &server, &error);
  if (rc != KNURL_OK)
    goto done;
  rc = server->set_pslog(server, owner.logger, NULL, &error);
  if (rc != KNURL_OK)
    goto done;
  /* Libknurl takes and may close its control descriptor before reporting a
   * listener failure. Keep the original available for the final observation. */
  supervisor_fd = fcntl(control, F_DUPFD_CLOEXEC, control + 1);
  if (supervisor_fd < 0) {
    snprintf(error.message, sizeof(error.message), "monitor Web UI owner: %s",
             strerror(errno));
    rc = KNURL_IO;
    goto done;
  }
  memset(&supervision, 0, sizeof(supervision));
  supervision.enabled = 1;
  supervision.control_fd = supervisor_fd;
  supervision.interest = KNURL_CONTROL_READ;
  supervision.on_event = owner_closed;
  rc = knurl_server_supervision_take(server, &supervision, &error);
  if (rc != KNURL_OK)
    goto done;
  supervisor_fd = -1;

  knurl_websocket_route_config_init(&websocket);
  websocket.path = "/events";
  websocket.on_headers = handshake;
  websocket.websocket.max_frame_bytes = SL_WWW_REQUEST_MAX;
  websocket.websocket.max_message_bytes = SL_WWW_REQUEST_MAX;
  websocket.websocket.output_queue_bytes = WEB_OUTPUT_CAPACITY;
  websocket.websocket.on_open = opened;
  websocket.websocket.on_frame = frame;
  websocket.websocket.on_close = closed;
  websocket.websocket.on_writable = writable;
  websocket.websocket.userdata = &owner;
  rc = knurl_router_websocket(knurl_server_router(server), &websocket, NULL,
                              &error);
  if (rc != KNURL_OK)
    goto done;
  knurl_route_config_init(&asset_route);
  asset_route.path = "^/.*$";
  asset_route.path_kind = KNURL_PATH_REGEX;
  asset_route.methods = KNURL_HTTP_METHODS_GET | KNURL_HTTP_METHODS_HEAD;
  asset_route.handler = assets;
  asset_route.userdata = &owner;
  rc = knurl_router_route(knurl_server_router(server), &asset_route, NULL,
                          &error);
  if (rc == KNURL_OK)
    rc = knurl_server_run(server, &outcome, &error);
done:
  if (rc != KNURL_OK) {
    const char *message =
        error.message[0] != '\0' ? error.message : knurl_status_string(rc);
    report_web(&owner, 0U, message);
    if (owner.logger != NULL)
      owner.logger->error(owner.logger, message, NULL, 0U);
  }
  if (server != NULL)
    (void)knurl_server_destroy(server, NULL);
  sl_www_destroy(owner.receiver);
  if (log != NULL)
    (void)cai_cli_log_release(log);
  if (supervisor_fd >= 0)
    close(supervisor_fd);
  close(control);
  return rc == KNURL_OK ? 0 : 1;
}
