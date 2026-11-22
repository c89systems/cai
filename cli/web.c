#define _POSIX_C_SOURCE 200809L
#include "web.h"
#include "commands.h"
#include "completion.h"
#include "error.h"
#include "input_wire.h"
#include "log.h"
#include "network_wire.h"
#include "prompt_receipt.h"
#include "pty_wire.h"
#include "theme.h"
#include <cai/app_client.h>
#include <cai/skills.h>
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

typedef struct web_peer web_peer;
typedef struct web_owner {
  const char *runtime, *workspace;
  int control;
  unsigned char instance[CAI_WORKSPACE_INSTANCE_BYTES];
  sl_www_t *receiver;
  pslog_logger *logger;
  unsigned int peers;
  long replay_turns;
  const char *prompt_advertise;
  long typing_ms;
  int browser_shell;
  cai_net *prompt_listener;
  cai_cli_prompt_receipt prompt_receipt;
  knurl_watch *listener_watch, *prompt_watch;
  web_peer *controller;
  cai_input_scope receipt_scope;
  uint64_t simulation_id;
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

struct web_peer {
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
  uint64_t capability_generation, capability_epoch;
  unsigned int capability_flags;
  int terminal, terminal_started, terminal_ready, terminal_input_credit;
  unsigned int terminal_rows, terminal_columns;
  uint64_t terminal_generation;
  size_t terminal_output_pending;
  uint64_t image_id, image_offset;
  cai_input_scope image_scope;
  char image_browser_id[65];
  int image_credit;
  char *skills[CAI_SKILLS_MAX_PACKAGES];
  size_t skill_count;
  int skills_ready, skill_provider;
  char simulation_id[32];
  char *simulation_text;
  cai_input_scope simulation_scope;
  uint64_t simulation_until;
  const char *role;
  int emit_event, standalone;
};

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

static int completion_provider(web_peer *peer, const char *trigger, int word,
                               int strip, int expand) {
  sl_www_field_t fields[] = {{"trigger", NULL, 0U},
                             {"scope", NULL, 0U},
                             {"strip", NULL, 0U},
                             {"expand", NULL, 0U}};
  fields[0].value = trigger;
  fields[1].value = word ? "word" : "start";
  fields[2].value = strip ? "1" : "0";
  fields[3].value = expand ? "1" : "0";
  return emit(peer, "completion_provider", fields,
              sizeof(fields) / sizeof(fields[0]));
}

static void clear_skills(web_peer *peer) {
  while (peer->skill_count != 0U)
    free(peer->skills[--peer->skill_count]);
  peer->skills_ready = 0;
}

static int completion_catalog(void *context, const cai_app_catalog_event *row,
                              cai_error *error) {
  web_peer *peer = context;
  if (row->phase == CAI_APP_CATALOG_BEGIN ||
      row->phase == CAI_APP_CATALOG_ERROR)
    clear_skills(peer);
  if (row->phase == CAI_APP_CATALOG_ITEM &&
      cai_cli_completion_printable(row->text)) {
    if (peer->skill_count >= CAI_SKILLS_MAX_PACKAGES)
      return cai_cli_error(error, CAI_ERR_LIMIT, "Browser skill catalog limit");
    peer->skills[peer->skill_count] = strdup(row->text);
    if (peer->skills[peer->skill_count] == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM, "Copy browser skill name");
    ++peer->skill_count;
  }
  if (row->phase == CAI_APP_CATALOG_END || row->phase == CAI_APP_CATALOG_ERROR)
    peer->skills_ready = 1;
  return CAI_OK;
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

static int commands_output(void *context, int reset, const void *data,
                           size_t length, cai_error *error) {
  web_peer *peer = context;
  int rc =
      reset
          ? emit_values(peer, "transcript_reset", "id", "commands", NULL, NULL)
          : emit_data(peer, "transcript_data", "commands", NULL, data, length);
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

static int number(const char *text, uint64_t *out) {
  char *end;
  unsigned long long value;
  if (text == NULL || text[0] < '0' || text[0] > '9')
    return 0;
  errno = 0;
  value = strtoull(text, &end, 10);
  if (errno || *end != '\0')
    return 0;
  *out = value;
  return 1;
}

static int positive(const char *text, uint64_t *out) {
  return number(text, out) && *out != 0U;
}

typedef struct web_completion_request {
  web_peer *peer;
  const char *id, *prefix;
  char start[24], end[24];
  size_t count;
  int all;
} web_completion_request;

static int completion_item(const char *candidate, void *context) {
  web_completion_request *completion = context;
  int strip = candidate[0] == '@' || candidate[0] == '$';
  int expand =
      candidate[0] == '@' &&
      (candidate[1] == '\0' || candidate[strlen(candidate) - 1U] == '/');
  sl_www_field_t fields[] = {{"request", NULL, 0U}, {"candidate", NULL, 0U},
                             {"value", NULL, 0U},   {"label", NULL, 0U},
                             {"start", NULL, 0U},   {"end", NULL, 0U},
                             {"continue", NULL, 0U}};
  if (!completion->all &&
      strncmp(candidate, completion->prefix, strlen(completion->prefix)))
    return SL_OK;
  if (++completion->count > 4096U ||
      knurl_websocket_queued_bytes(completion->peer->ws) >=
          WEB_OUTPUT_CAPACITY - 8192U)
    return SL_ERROR_FULL;
  fields[0].value = completion->id;
  fields[1].value = fields[3].value = candidate;
  fields[2].value = strip && !expand ? candidate + 1 : candidate;
  fields[4].value = completion->start;
  fields[5].value = completion->end;
  fields[6].value = expand ? "1" : "0";
  return emit(completion->peer, "complete", fields,
              sizeof(fields) / sizeof(fields[0]));
}

static int completion_action(web_peer *peer, const sl_www_request_t *message,
                             const char *id, const char *text) {
  web_completion_request completion;
  const char *resolve = sl_www_field(message, "resolve");
  const char *cursor_text = sl_www_field(message, "cursor");
  const char *all = sl_www_field(message, "all");
  uint64_t cursor = 0U, start, end;
  size_t length, i;
  int rc = SL_OK;
  if (id == NULL || text == NULL || !number(cursor_text, &cursor))
    return SL_ERROR_INVALID;
  length = strlen(text);
  if (cursor > length || ((unsigned char)text[cursor] & 0xc0U) == 0x80U)
    return SL_ERROR_INVALID;
  start = end = cursor;
  memset(&completion, 0, sizeof(completion));
  completion.peer = peer;
  completion.id = id;
  completion.prefix = resolve;
  completion.all = all != NULL && strcmp(all, "1") == 0;
  if (!completion.all) {
    const char *left = sl_www_field(message, "start");
    size_t prefix = resolve != NULL ? strlen(resolve) : 0U;
    if ((prefix == 0U || prefix > 4096U || !number(left, &start) ||
         !positive(sl_www_field(message, "end"), &end) || start >= cursor ||
         end < cursor || end > length || prefix > cursor - start ||
         memcmp(text + start, resolve, prefix) ||
         ((unsigned char)text[end] & 0xc0U) == 0x80U))
      return emit_values(peer, "complete_end", "request", id, "status",
                         "error");
  }
  snprintf(completion.start, sizeof(completion.start), "%" PRIu64, start);
  snprintf(completion.end, sizeof(completion.end), "%" PRIu64, end);
  if (completion.all || resolve[0] == '/') {
    for (i = 0U; rc == SL_OK && i < cai_cli_command_count(); ++i)
      rc = completion_item(cai_cli_command_at(i), &completion);
    if (rc == SL_OK)
      rc = completion_item("/takeover", &completion);
    if (rc == SL_OK && !completion.all)
      rc = cai_cli_theme_completions(completion_item, &completion);
  }
  if (rc == SL_OK && (completion.all || resolve[0] == '$') &&
      peer->skills_ready) {
    for (i = 0U; rc == SL_OK && i < peer->skill_count; ++i) {
      char name[CAI_SKILL_NAME_MAX + 2U];
      snprintf(name, sizeof(name), "$%s", peer->skills[i]);
      rc = completion_item(name, &completion);
    }
  }
  if (rc == SL_OK && (completion.all || resolve[0] == '@'))
    rc = completion.all
             ? completion_item("@", &completion)
             : cai_cli_completion_files(peer->owner->workspace, resolve, 1,
                                        completion_item, &completion);
  return emit_values(peer, "complete_end", "request", id, "status",
                     rc == SL_OK ? "ok" : "error");
}

static int terminal_send(web_peer *peer, cai_cli_pty_operation operation,
                         unsigned int a, unsigned int b, const void *data,
                         size_t length, cai_error *error) {
  cai_cli_pty_frame request;
  memset(&request, 0, sizeof(request));
  request.operation = operation;
  request.browser = operation == CAI_CLI_PTY_OPEN;
  request.a = a;
  request.b = b;
  request.data = data;
  request.length = length;
  return cai_cli_app_client_pty(peer->client, 1U, peer->terminal_generation,
                                &request, error);
}

static int terminal_receive(void *context, uint64_t id,
                            const cai_cli_pty_frame *frame, cai_error *error) {
  web_peer *peer = context;
  int rc = SL_ERROR_INVALID;
  if (id != 1U || !peer->terminal_started)
    return output_failure(error);
  switch (frame->operation) {
  case CAI_CLI_PTY_READY:
    peer->terminal_ready = 1;
    peer->terminal_input_credit = 1;
    rc = emit(peer, "ready", NULL, 0U);
    if (rc == SL_OK)
      rc = emit(peer, "input_credit", NULL, 0U);
    break;
  case CAI_CLI_PTY_INPUT_DONE:
    peer->terminal_input_credit = 1;
    rc = emit(peer, "input_credit", NULL, 0U);
    break;
  case CAI_CLI_PTY_OUTPUT:
    if (peer->terminal_output_pending != 0U || frame->length == 0U)
      break;
    if (knurl_websocket_send_binary(peer->ws, frame->data, frame->length,
                                    NULL) == KNURL_OK) {
      peer->terminal_output_pending = frame->length;
      rc = SL_OK;
    }
    break;
  case CAI_CLI_PTY_EXIT:
    peer->terminal_ready = 0;
    if (frame->length != 0U)
      rc = emit_values(peer, "error", "text", frame->data, NULL, NULL);
    else {
      char status[8];
      snprintf(status, sizeof(status), "%u", frame->a);
      rc = emit_values(peer, "exit", "status", status, NULL, NULL);
    }
    break;
  default:
    break;
  }
  return rc == SL_OK ? CAI_OK : output_failure(error);
}

static int terminal_action(web_peer *peer, const sl_www_request_t *message,
                           const char *operation) {
  uint64_t rows, columns, bytes;
  if (operation == NULL)
    return SL_ERROR_INVALID;
  if (strcmp(operation, "open") == 0 || strcmp(operation, "resize") == 0) {
    int opening = strcmp(operation, "open") == 0;
    if ((opening ? peer->terminal_rows != 0U : !peer->terminal_ready) ||
        !positive(sl_www_field(message, "rows"), &rows) || rows > 65535U ||
        !positive(sl_www_field(message, "columns"), &columns) ||
        columns > 65535U)
      return SL_ERROR_INVALID;
    if (!opening)
      return terminal_send(peer, CAI_CLI_PTY_RESIZE, (unsigned int)rows,
                           (unsigned int)columns, NULL, 0U, NULL) == CAI_OK
                 ? SL_OK
                 : SL_ERROR_IO;
    peer->terminal_rows = (unsigned int)rows;
    peer->terminal_columns = (unsigned int)columns;
    return SL_OK;
  }
  if (strcmp(operation, "ack") == 0 && peer->terminal_started &&
      positive(sl_www_field(message, "bytes"), &bytes) &&
      bytes == peer->terminal_output_pending) {
    peer->terminal_output_pending = 0U;
    return terminal_send(peer, CAI_CLI_PTY_CREDIT, 0U, 0U, NULL, 0U, NULL) ==
                   CAI_OK
               ? SL_OK
               : SL_ERROR_IO;
  }
  return SL_ERROR_INVALID;
}

static int image_send(web_peer *peer, cai_cli_image_operation operation,
                      uint64_t offset, const void *data, size_t length) {
  cai_cli_image_frame frame;
  memset(&frame, 0, sizeof(frame));
  frame.operation = operation;
  frame.offset = offset;
  frame.data = data;
  frame.length = length;
  return cai_cli_app_client_image(peer->client, peer->image_id,
                                  &peer->image_scope, &frame, NULL) == CAI_OK
             ? SL_OK
             : SL_ERROR_IO;
}

static int image_result(void *context, uint64_t id,
                        const cai_cli_image_frame *frame, cai_error *error) {
  web_peer *peer = context;
  int rc;
  if (peer->image_browser_id[0] == '\0' || id != peer->image_id)
    return CAI_OK;
  if (frame->operation == CAI_CLI_IMAGE_CREDIT) {
    if (frame->offset != peer->image_offset)
      return output_failure(error);
    peer->image_credit = 1;
    rc = emit_values(peer, "image_credit", "id", peer->image_browser_id, NULL,
                     NULL);
  } else {
    int stored = frame->operation == CAI_CLI_IMAGE_STORED;
    rc = emit_values(peer, stored ? "image_done" : "image_error", "id",
                     peer->image_browser_id, stored ? "path" : "text",
                     frame->data);
    peer->image_browser_id[0] = '\0';
    peer->image_credit = 0;
  }
  return rc == SL_OK ? CAI_OK : output_failure(error);
}

static int image_action(web_peer *peer, const sl_www_request_t *message,
                        const char *operation, const cai_input_scope *scope) {
  const char *id = sl_www_field(message, "id");
  if (id == NULL || id[0] == '\0' || strlen(id) > 64U)
    return SL_ERROR_INVALID;
  if (strcmp(operation, "image_begin") == 0) {
    const char *media = sl_www_field(message, "media_type");
    uint64_t size;
    if (peer->image_browser_id[0] != '\0' || peer->image_id == UINT64_MAX ||
        !positive(sl_www_field(message, "size"), &size) || media == NULL ||
        (strcmp(media, "image/png") && strcmp(media, "image/jpeg")))
      return emit_values(peer, "image_error", "id", id, "text",
                         "Unsupported image or upload already in progress.");
    strcpy(peer->image_browser_id, id);
    ++peer->image_id;
    peer->image_scope = *scope;
    peer->image_offset = 0U;
    peer->image_credit = 0;
    return image_send(peer, CAI_CLI_IMAGE_BEGIN, size, media, strlen(media));
  }
  if (strcmp(id, peer->image_browser_id))
    return SL_OK;
  if (strcmp(operation, "image_cancel") == 0) {
    peer->image_browser_id[0] = '\0';
    return image_send(peer, CAI_CLI_IMAGE_ABORT, 0U, NULL, 0U);
  }
  if (strcmp(operation, "image_end") == 0 && peer->image_credit) {
    peer->image_credit = 0;
    return image_send(peer, CAI_CLI_IMAGE_END, peer->image_offset, NULL, 0U);
  }
  return SL_ERROR_INVALID;
}

static int image_binary(void *context, const sl_www_request_t *request,
                        const void *bytes, size_t length) {
  web_peer *peer = request->peer;
  uint64_t offset = peer->image_offset;
  (void)context;
  if (peer->image_browser_id[0] == '\0')
    return SL_OK; /* Late buffered bytes after a rejected or cancelled image. */
  if (!peer->image_credit || length > CAI_CLI_IMAGE_CHUNK ||
      length > UINT64_MAX - offset)
    return SL_ERROR_INVALID;
  peer->image_credit = 0;
  peer->image_offset += length;
  return image_send(peer, CAI_CLI_IMAGE_DATA, offset, bytes, length);
}

static void clear_simulation(web_peer *peer) {
  free(peer->simulation_text);
  peer->simulation_text = NULL;
  peer->simulation_id[0] = '\0';
  peer->simulation_until = 0U;
}

static int track_request(web_peer *peer, const cai_input_scope *scope,
                         const char *id, cai_input_request *request,
                         cai_error *error) {
  size_t i;
  int rc;
  for (i = 0U; i < WEB_REQUESTS && peer->pending[i].sequence != 0U; ++i) {
  }
  if (i == WEB_REQUESTS)
    return cai_cli_error(error, CAI_ERR_LIMIT,
                         "Wait for the pending prompts to settle.");
  request->request_id = ++peer->request_high;
  rc = cai_app_client_request(peer->client, scope, request, error);
  if (rc == CAI_OK && id != NULL) {
    peer->pending[i].sequence = request->request_id;
    strcpy(peer->pending[i].id, id);
  }
  return rc;
}

static int simulation_status(web_peer *peer, const sl_www_request_t *message,
                             const cai_app_client_state *state) {
  const char *id = sl_www_field(message, "id");
  const char *status = sl_www_field(message, "status");
  const char *reason = sl_www_field(message, "reason");
  if (id == NULL || status == NULL || strcmp(id, peer->simulation_id) != 0)
    return SL_OK;
  if (strcmp(status, "started") == 0)
    return SL_OK;
  if (strcmp(status, "declined") == 0 && reason != NULL &&
      strcmp(reason, "draft_present") == 0 && peer->simulation_text != NULL &&
      state->transport.controller == state->transport.attachment &&
      state->transport.generation == peer->simulation_scope.generation &&
      state->conversation == peer->simulation_scope.conversation) {
    cai_input_request request;
    cai_error error;
    int rc;
    cai_error_init(&error);
    memset(&request, 0, sizeof(request));
    request.operation = CAI_INPUT_OFFER;
    request.intent = CAI_INPUT_QUEUED;
    request.text = peer->simulation_text;
    rc = track_request(peer, &peer->simulation_scope, NULL, &request, &error);
    if (rc != CAI_OK)
      rc = reply(peer, NULL,
                 error.message != NULL ? error.message
                                       : "TCP prompt queue failed.");
    cai_error_cleanup(&error);
    clear_simulation(peer);
    return rc == CAI_OK ? SL_OK : rc;
  }
  if (!strcmp(status, "submitted") || !strcmp(status, "declined") ||
      !strcmp(status, "cancelled"))
    clear_simulation(peer);
  return SL_OK;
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
  (void)context;
  if (peer->terminal)
    return terminal_action(peer, message, operation);
  if (id != NULL && (strlen(id) > 64U || id[0] == '\0'))
    return SL_ERROR_INVALID;
  if (operation == NULL || !peer->ready ||
      cai_app_client_get_state(peer->client, &state, NULL) != CAI_OK ||
      state.transport.phase != CAI_WORKSPACE_CONNECTED || !state.ready)
    return reply(peer, id, "Workspace input is synchronizing.");
  if (strcmp(operation, "simulation_status") == 0)
    return simulation_status(peer, message, &state);
  if (strcmp(operation, "complete") == 0)
    return completion_action(peer, message, id, text);
  memset(&request, 0, sizeof(request));
  scope.conversation = state.conversation;
  scope.generation = state.transport.generation;
  if (strncmp(operation, "image_", 6U) == 0)
    return image_action(peer, message, operation, &scope);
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
             strcmp(operation, "steer") == 0 ||
             strcmp(operation, "edit") == 0) {
    int edit = strcmp(operation, "edit") == 0;
    if (id == NULL ||
        !positive(sl_www_field(message, "request_seq"), &sequence) ||
        text == NULL || text[0] == '\0' ||
        strlen(text) > CAI_CLI_INPUT_TEXT_MAX)
      return reply(peer, id, "Invalid or oversized prompt.");
    if (sequence <= peer->browser_high)
      return SL_OK;
    peer->browser_high = sequence;
    if (!edit && peer->simulation_text != NULL &&
        !strcmp(text, peer->simulation_text)) {
      /* The browser sends the actual prompt before its advisory status.
       * Bind that prompt to the receipt even if the status is lost. */
      scope = peer->simulation_scope;
      clear_simulation(peer);
      request.operation = CAI_INPUT_OFFER;
      request.text = text;
      rc = track_request(peer, &scope, id, &request, &error);
    } else if (!edit && strcmp(text, "/takeover") == 0) {
      if (peer->takeover.sequence != 0U)
        return reply(peer, id, "Wait for the pending takeover.");
      rc = cai_app_client_takeover(peer->client, ++peer->control,
                                   scope.generation, &error);
      if (rc == CAI_OK) {
        peer->takeover.sequence = peer->control;
        strcpy(peer->takeover.id, id);
      }
    } else {
      if (edit) {
        if (!positive(sl_www_field(message, "id"), &value))
          return reply(peer, id, "Invalid queue item.");
        request.item_id = value;
        if (!positive(sl_www_field(message, "revision"), &value))
          return reply(peer, id, "Invalid queue item revision.");
        request.item_revision = value;
      }
      request.operation = edit ? CAI_INPUT_REPLACE : CAI_INPUT_OFFER;
      request.intent = strcmp(operation, "steer") == 0 ? CAI_INPUT_STEERING
                                                       : CAI_INPUT_QUEUED;
      request.text = text;
      rc = track_request(peer, &scope, id, &request, &error);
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
    static const sl_www_field_t commands[] = {{"id", "commands", 0U},
                                              {"title", "Commands", 0U},
                                              {"rows", "32", 0U},
                                              {"columns", "120", 0U}};
    for (i = 0U; i < sizeof(state.transport.instance); ++i)
      snprintf(epoch + i * 2U, sizeof(epoch) - i * 2U, "%02x",
               (unsigned int)state.transport.instance[i]);
    snprintf(epoch + i * 2U, sizeof(epoch) - i * 2U, ":%" PRIu64,
             view->conversation);
    if (emit_values(peer, "session", "id", epoch, "disable_auto_resend", "1") !=
            SL_OK ||
        emit(peer, "reset", NULL, 0U) != SL_OK ||
        emit(peer, "transcript_open", commands,
             sizeof(commands) / sizeof(commands[0])) != SL_OK ||
        emit_values(peer, "prompt_state", "disabled", "1", "text",
                    "Synchronizing workspace") != SL_OK)
      return output_failure(error);
    rc =
        cai_cli_app_client_commands(peer->client, commands_output, peer, error);
    if (rc != CAI_OK)
      return rc;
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
    if (emit_values(peer, "capabilities", "edit", "1",
                    peer->owner->browser_shell ? "terminal" : NULL,
                    peer->owner->browser_shell ? "/terminal" : NULL) != SL_OK)
      return output_failure(error);
    if (completion_provider(peer, "/", 0, 0, 0) != SL_OK ||
        completion_provider(peer, "@", 1, 1, 1) != SL_OK)
      return output_failure(error);
    return send_status(peer, &state, view, error);
  }
  return rc;
}

static void release_peer(void *context) {
  web_peer *peer = context;
  if (--peer->references == 0U) {
    clear_queue(peer);
    clear_skills(peer);
    clear_simulation(peer);
    free(peer->input);
    free(peer);
  }
}

static int prompt_scope(web_peer *peer, cai_app_client_state *state) {
  return peer != NULL && peer->ready && !peer->closing &&
         cai_app_client_get_state(peer->client, state, NULL) == CAI_OK &&
         state->ready && state->transport.phase == CAI_WORKSPACE_CONNECTED &&
         state->transport.attachment == state->transport.controller;
}

static void finish_receipt(web_owner *owner, const char *reason) {
  if (owner->prompt_watch != NULL) {
    knurl_watch_cancel(owner->prompt_watch);
    owner->prompt_watch = NULL;
  }
  cai_cli_prompt_receipt_close(&owner->prompt_receipt, reason != NULL);
  if (reason != NULL && owner->logger != NULL)
    owner->logger->warn(owner->logger, reason, NULL, 0U);
}

static int capability(web_peer *peer, const cai_app_client_state *state,
                      int available, cai_error *error) {
  cai_app_network_event capability;
  int rc;
  unsigned int flags = available ? CAI_APP_NETWORK_AVAILABLE : 0U;
  if (peer->capability_generation == state->transport.generation &&
      peer->capability_epoch == state->conversation &&
      peer->capability_flags == flags)
    return CAI_OK;
  memset(&capability, 0, sizeof(capability));
  capability.header.kind = CAI_PROTOCOL_NETWORK;
  capability.header.attachment = state->transport.attachment;
  capability.header.generation = state->transport.generation;
  capability.header.conversation = state->conversation;
  capability.operation = CAI_APP_NETWORK_CAPABILITY;
  capability.flags = flags;
  capability.address =
      available ? cai_net_local(peer->owner->prompt_listener) : "";
  capability.advertise = available ? peer->owner->prompt_advertise : "";
  rc = cai_app_client_network_write(peer->client, &capability, error);
  if (rc != CAI_OK)
    return rc;
  peer->capability_generation = state->transport.generation;
  peer->capability_epoch = state->conversation;
  peer->capability_flags = flags;
  return CAI_OK;
}

static void remove_controller(web_peer *peer) {
  if (peer->owner->controller == peer) {
    peer->owner->controller = NULL;
    if (peer->owner->prompt_receipt.peer != NULL)
      finish_receipt(peer->owner, "Browser TCP prompt discarded: attachment "
                                  "authority or active session changed.");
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
  remove_controller(peer);
  unwatch(peer);
  cai_app_client_close(peer->client);
  peer->client = NULL;
  (void)knurl_websocket_close(peer->ws, code, empty, NULL);
}

static void step(web_peer *peer, int pump);

static int synchronize_terminal(web_peer *peer, cai_error *error) {
  cai_app_client_state state;
  int rc = cai_app_client_get_state(peer->client, &state, error);
  if (rc != CAI_OK)
    return rc;
  if (state.transport.phase == CAI_WORKSPACE_DISCONNECTED ||
      state.transport.phase == CAI_WORKSPACE_FAILED)
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "workspace disconnected");
  if (state.transport.phase != CAI_WORKSPACE_CONNECTED ||
      peer->terminal_started || peer->terminal_rows == 0U)
    return CAI_OK;
  peer->terminal_generation = state.transport.generation;
  rc = terminal_send(peer, CAI_CLI_PTY_OPEN, peer->terminal_rows,
                     peer->terminal_columns, NULL, 0U, error);
  if (rc == CAI_OK)
    peer->terminal_started = 1;
  return rc;
}

static void receipt_ready(knurl_watch *watch, unsigned int events,
                          void *context) {
  web_owner *owner = context;
  web_peer *peer = owner->controller;
  cai_app_client_state state;
  const char *reason = NULL;
  int rc;
  (void)watch;
  (void)events;
  if (!prompt_scope(peer, &state) ||
      owner->receipt_scope.conversation != state.conversation ||
      owner->receipt_scope.generation != state.transport.generation) {
    finish_receipt(owner, "Browser TCP prompt discarded: attachment authority "
                          "or active session changed.");
    return;
  }
  rc = cai_cli_prompt_receipt_read(&owner->prompt_receipt, &reason);
  if (rc == 0)
    return;
  if (rc > 0 && owner->prompt_receipt
                    .text[strspn(owner->prompt_receipt.text, " \t\r\n")]) {
    sl_prompt_simulation_options_t options;
    uint64_t now = now_ms(knurl_websocket_loop(peer->ws));
    if (peer->simulation_id[0] != '\0' && now >= peer->simulation_until) {
      finish_receipt(owner, "Browser TCP simulation outcome unknown; "
                            "reconnecting the attachment.");
      close_peer(peer, 1008);
      return;
    }
    if (peer->simulation_id[0] != '\0')
      reason = "Browser TCP prompt rejected: simulation is already pending.";
    else {
      memset(&options, 0, sizeof(options));
      options.mode = SL_PROMPT_QUEUE_MODE_QUEUED;
      options.character_delay_ms = (unsigned long)owner->typing_ms;
      snprintf(peer->simulation_id, sizeof(peer->simulation_id), "%" PRIu64,
               ++owner->simulation_id);
      if (sl_www_simulate_prompt_tracked(
              owner->receiver, ws_write, peer, peer->simulation_id,
              owner->prompt_receipt.text, &options) == SL_OK) {
        peer->simulation_scope = owner->receipt_scope;
        peer->simulation_text = owner->prompt_receipt.text;
        peer->simulation_until =
            now + 30000U +
            owner->prompt_receipt.length * (uint64_t)owner->typing_ms;
        owner->prompt_receipt.text = NULL;
      } else {
        clear_simulation(peer);
        reason = "Browser TCP prompt handoff failed.";
      }
    }
  }
  finish_receipt(owner, reason);
  if (reason != NULL)
    (void)reply(peer, NULL, reason);
}

static void listener_ready(knurl_watch *watch, unsigned int events,
                           void *context) {
  web_owner *owner = context;
  unsigned int accepted;
  (void)watch;
  (void)events;
  for (accepted = 0U; accepted < 8U; ++accepted) {
    cai_net *socket = NULL;
    cai_app_client_state state;
    if (cai_net_accept(owner->prompt_listener, &socket, NULL) != CAI_OK ||
        socket == NULL)
      break;
    if (owner->prompt_receipt.peer != NULL ||
        !prompt_scope(owner->controller, &state) ||
        cai_cli_prompt_receipt_begin(&owner->prompt_receipt, socket) != 0) {
      cai_net_close(socket, 1);
      continue;
    }
    owner->receipt_scope.conversation = state.conversation;
    owner->receipt_scope.generation = state.transport.generation;
    if (knurl_loop_watch(knurl_websocket_loop(owner->controller->ws),
                         cai_net_fd(socket), KNURL_READABLE, receipt_ready,
                         NULL, owner, &owner->prompt_watch, NULL) != KNURL_OK)
      finish_receipt(owner, "Cannot watch browser TCP prompt connection.");
  }
}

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
    rc = peer->terminal ? synchronize_terminal(peer, &error)
                        : synchronize(peer, &error);
  if (rc == CAI_OK && peer->owner->prompt_listener != NULL && peer->ready) {
    cai_app_client_state state;
    int available;
    memset(&state, 0, sizeof(state));
    available = prompt_scope(peer, &state);
    if (peer->simulation_id[0] != '\0' &&
        (!available ||
         state.conversation != peer->simulation_scope.conversation ||
         state.transport.generation != peer->simulation_scope.generation)) {
      /* An ordinary browser send carries no simulation provenance. Retire
       * the old attachment if authority changed during tracked typing. */
      close_peer(peer, 1008);
      goto done;
    }
    if (available) {
      if (peer->owner->controller != NULL && peer->owner->controller != peer)
        remove_controller(peer->owner->controller);
      peer->owner->controller = peer;
    } else
      remove_controller(peer);
    if (state.transport.phase == CAI_WORKSPACE_CONNECTED && !peer->closing)
      rc = capability(peer, &state, available, &error);
  }
  if (rc == CAI_OK && peer->ready && !draining) {
    int skill_provider = peer->skills_ready && peer->skill_count != 0U;
    if (skill_provider != peer->skill_provider) {
      if (completion_provider(peer, "$", 1, skill_provider, 0) != SL_OK) {
        close_peer(peer, 1011);
        goto done;
      }
      peer->skill_provider = skill_provider;
    }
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

static knurl_status open_peer(knurl_websocket *ws, void *context,
                              knurl_error *error, int terminal) {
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
  peer->terminal = terminal;
  peer->ws = ws;
  peer->watch_fd = -1;
  peer->references = 1U;
  cai_app_client_config_init(&config);
  config.workspace = owner->workspace;
  config.runtime_directory = owner->runtime;
  config.expected_instance = owner->instance;
  config.handshake_timeout_ms = 5000U;
  if (!terminal) {
    config.event = observe;
    config.context = peer;
    config.transcript = transcript;
    config.transcript_context = peer;
    config.execution = execution;
    config.execution_context = peer;
    config.catalog = completion_catalog;
    config.catalog_context = peer;
  }
  if (cai_app_client_open(&config, now_ms(knurl_websocket_loop(ws)),
                          &peer->client, NULL) != CAI_OK)
    return KNURL_IO;
  if (terminal)
    cai_cli_app_client_pty_receiver(peer->client, terminal_receive, peer);
  else
    cai_cli_app_client_image_receiver(peer->client, image_result, peer);
  step(peer, 0);
  return KNURL_OK;
}

static knurl_status opened(knurl_websocket *ws, void *context,
                           knurl_error *error) {
  return open_peer(ws, context, error, 0);
}

static knurl_status opened_terminal(knurl_websocket *ws, void *context,
                                    knurl_error *error) {
  return open_peer(ws, context, error, 1);
}

static void closed(knurl_websocket *ws, const knurl_websocket_outcome *outcome,
                   void *context) {
  web_peer *peer = context;
  (void)ws;
  if (!outcome->opened || peer == NULL)
    return;
  --peer->owner->peers;
  remove_controller(peer);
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
  if (peer->terminal && opcode == KNURL_WEBSOCKET_BINARY) {
    if (!final || !peer->terminal_ready || !peer->terminal_input_credit ||
        bytes.length == 0U || bytes.length > CAI_CLI_PTY_CHUNK)
      return KNURL_INVALID;
    peer->terminal_input_credit = 0;
    if (terminal_send(peer, CAI_CLI_PTY_INPUT, 0U, 0U, bytes.data, bytes.length,
                      NULL) != CAI_OK)
      return KNURL_IO;
    step(peer, 0);
    return KNURL_OK;
  }
  if (!peer->terminal && opcode == KNURL_WEBSOCKET_BINARY) {
    if (!final || peer->input != NULL ||
        sl_www_binary(peer->owner->receiver, peer, bytes.data, bytes.length,
                      ws_write, peer) != SL_OK)
      return KNURL_INVALID;
    step(peer, 0);
    return KNURL_OK;
  }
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
  if (owner->prompt_listener != NULL)
    snprintf(message.prompt_address, sizeof(message.prompt_address), "%s",
             cai_net_local(owner->prompt_listener));
  if (failure != NULL)
    snprintf(message.failure, sizeof(message.failure), "%s", failure);
  do {
    count = send(owner->control, &message, sizeof(message), MSG_NOSIGNAL);
  } while (count < 0 && errno == EINTR);
}

static knurl_status start_prompt_listener(knurl_server *server,
                                          const knurl_process_context *process,
                                          void *context, knurl_error *error) {
  web_owner *owner = context;
  (void)process;
  if (owner->prompt_listener == NULL)
    return KNURL_OK;
  return knurl_loop_watch(knurl_server_loop(server),
                          cai_net_fd(owner->prompt_listener), KNURL_READABLE,
                          listener_ready, NULL, owner, &owner->listener_watch,
                          error);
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
    pslog_field fields[3];
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/", (unsigned)listener.port);
    fields[0] = pslog_str("event", "web_ready");
    fields[1] = pslog_str("url", url);
    fields[2] =
        pslog_str("prompt_listener", cai_net_local(owner->prompt_listener));
    owner->logger->info(owner->logger, "Web UI listening", fields,
                        owner->prompt_listener != NULL ? 3U : 2U);
  }
  return rc;
}

int cai_cli_web_run(int control, const char *runtime, const char *workspace,
                    unsigned short port, long replay_turns,
                    const char *prompt_listener, const char *prompt_advertise,
                    long typing_ms, int prompt_ipv6, int browser_shell,
                    size_t image_limit) {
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
  owner.prompt_advertise = prompt_advertise;
  owner.typing_ms = typing_ms;
  owner.browser_shell = browser_shell;
  if (cai_cli_log_new(&log, PSLOG_LEVEL_INFO, 0, NULL, NULL) == CAI_OK)
    owner.logger = log->logger;
  sl_www_config_init(&ui);
  ui.enabled = 1;
  ui.title = "CAI";
  ui.welcome = "CAI workspace";
  ui.action = action;
  ui.binary = image_binary;
  ui.image_max_bytes = image_limit ? image_limit : CAI_CLI_IMAGE_DEFAULT;
  owner.receiver = sl_www_create(&ui);
  knurl_error_clear(&error);
  if (owner.receiver == NULL || owner.logger == NULL)
    goto done;
  if (prompt_listener[0] != '\0') {
    cai_net_config input;
    cai_error input_error;
    cai_net_config_init(&input);
    cai_error_init(&input_error);
    input.address = prompt_listener;
    input.ipv6 = prompt_ipv6;
    if (cai_net_open(&input, &owner.prompt_listener, &input_error) != CAI_OK) {
      snprintf(error.message, sizeof(error.message), "%s%s%s",
               input_error.message != NULL ? input_error.message
                                           : "Open browser TCP prompt listener",
               input_error.detail != NULL ? ": " : "",
               input_error.detail != NULL ? input_error.detail : "");
      cai_error_cleanup(&input_error);
      rc = KNURL_IO;
      goto done;
    }
    cai_error_cleanup(&input_error);
  }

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
  config.callbacks.on_worker_start = start_prompt_listener;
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
  if (rc == KNURL_OK && owner.browser_shell) {
    websocket.path = "/terminal/events";
    websocket.websocket.on_open = opened_terminal;
    websocket.websocket.max_frame_bytes = CAI_CLI_PTY_CHUNK;
    websocket.websocket.max_message_bytes = CAI_CLI_PTY_CHUNK;
    rc = knurl_router_websocket(knurl_server_router(server), &websocket, NULL,
                                &error);
  }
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
  cai_net_close(owner.prompt_listener, 0);
  sl_www_destroy(owner.receiver);
  if (log != NULL)
    (void)cai_cli_log_release(log);
  if (supervisor_fd >= 0)
    close(supervisor_fd);
  close(control);
  return rc == KNURL_OK ? 0 : 1;
}
