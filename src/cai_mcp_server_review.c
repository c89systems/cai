#include "cai_mcp_server_review.h"
#include "cai_mcp_members.h"
#include <curl/curl.h>
#include <errno.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct response_doc {
  char *action;
  lonejson_json_value content;
} response_doc;

static const lonejson_field response_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_REQ(response_doc, action, "action"),
    {"content", 7U, 'c', 't', offsetof(response_doc, content),
     LONEJSON_FIELD_KIND_JSON_VALUE, LONEJSON_STORAGE_FIXED,
     LONEJSON_OVERFLOW_FAIL, LONEJSON_FIELD_JSON_VALUE_DEFAULT_CAPTURE, 0U, 0U,
     NULL, NULL, 0U, LONEJSON_SPOOL_CLASS_DEFAULT}};
LONEJSON_MAP_DEFINE(response_map, response_doc, response_fields);

typedef struct review_question {
  struct review_question *next;
  char id[33];
  const char *session;
  const char *identity;
  char *message, *url;
  cai_mcp_elicitation_mode mode;
  cai_mcp_elicitation_action action;
  lonejson_spooled schema, content;
  cai_mcp_form_schema *form;
  int requested, answered, code;
  struct timespec deadline;
} review_question;

struct cai_mcp_review_engine {
  cai_mcp_tool_review_fn callback;
  cai_mcp_review_identity_fn identify;
  void *context;
  pthread_mutex_t lock;
  pthread_cond_t available;
  review_question *first;
  long timeout_ms;
};

int cai_mcp_review_engine_open(cai_mcp_tool_review_fn callback,
                               cai_mcp_review_identity_fn identify,
                               void *context, long timeout_ms,
                               cai_mcp_review_engine **out, cai_error *error) {
  cai_mcp_review_engine *engine;
  *out = NULL;
  if (callback == NULL)
    return CAI_OK;
  if (timeout_ms < 0L || timeout_ms > 3600000L)
    return cai_set_error(error, CAI_ERR_INVALID,
                         "invalid MCP server elicitation timeout");
  engine = cai_alloc(NULL, sizeof(*engine));
  if (engine == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate MCP server reviews");
  memset(engine, 0, sizeof(*engine));
  if (pthread_mutex_init(&engine->lock, NULL) == 0) {
    if (pthread_cond_init(&engine->available, NULL) == 0) {
      engine->callback = callback;
      engine->identify = identify;
      engine->context = context;
      engine->timeout_ms = timeout_ms != 0L ? timeout_ms : 120000L;
      *out = engine;
      return CAI_OK;
    }
    pthread_mutex_destroy(&engine->lock);
  }
  cai_free_mem(NULL, engine);
  return cai_set_error(error, CAI_ERR_TRANSPORT,
                       "initialize MCP server reviews");
}

void cai_mcp_review_engine_close(cai_mcp_review_engine *engine) {
  if (engine != NULL) {
    pthread_cond_destroy(&engine->available);
    pthread_mutex_destroy(&engine->lock);
    cai_free_mem(NULL, engine);
  }
}

static lonejson_status append_spool(void *context, const void *bytes,
                                    size_t length, lonejson_error *error) {
  lonejson_spooled *out = context;
  return out->append(out, bytes, length, error);
}

static void question_clear(review_question *question) {
  if (question->schema.cleanup != NULL)
    question->schema.cleanup(&question->schema);
  if (question->content.cleanup != NULL)
    question->content.cleanup(&question->content);
  cai_mcp_form_schema_close(question->form);
  cai_free_mem(NULL, question->message);
  cai_free_mem(NULL, question->url);
  memset(question, 0, sizeof(*question));
}

int cai_mcp_tool_review_ask(cai_mcp_tool_review *review,
                            cai_mcp_elicitation_mode mode, const char *message,
                            const lonejson_spooled *schema, const char *url,
                            cai_error *error) {
  review_question *question = review != NULL ? review->impl : NULL;
  lonejson_error json_error;
  if (question == NULL || question->requested)
    return cai_set_error(error, CAI_ERR_INVALID,
                         "MCP review can ask one question per step");
  question->requested = 1;
  question->code = CAI_ERR_INVALID;
  if (mode != CAI_MCP_ELICITATION_FORM && mode != CAI_MCP_ELICITATION_URL)
    return cai_set_error(error, CAI_ERR_INVALID,
                         "invalid MCP elicitation mode");
  if ((review->elicitation_modes & (unsigned int)mode) == 0U)
    return cai_set_error(
        error, CAI_ERR_INVALID,
        "the MCP client does not support this elicitation mode");
  if (message == NULL || !*message || strlen(message) > 128U * 1024U ||
      (mode == CAI_MCP_ELICITATION_FORM && (schema == NULL || url != NULL)) ||
      (mode == CAI_MCP_ELICITATION_URL && (schema != NULL || url == NULL)))
    return cai_set_error(error, CAI_ERR_INVALID, "invalid MCP review question");
  if (mode == CAI_MCP_ELICITATION_URL) {
    char *host = NULL;
    question->code = cai_mcp_elicitation_destination(url, &host, error);
    curl_free(host);
    if (question->code != CAI_OK)
      return question->code;
  }
  question->mode = mode;
  if (schema != NULL) {
    question->code = cai_mcp_form_schema_open(schema, &question->form, error);
    if (question->code != CAI_OK)
      return question->code;
    CAI_LJ->spooled_init(CAI_LJ, &question->schema);
    lonejson_error_init(&json_error);
    if (schema->write_to_sink(schema, append_spool, &question->schema,
                              &json_error) != LONEJSON_STATUS_OK) {
      question->code = CAI_ERR_TRANSPORT;
      return cai_set_error(error, question->code, "copy MCP review schema");
    }
  }
  question->message = cai_strdup(NULL, message);
  question->url = cai_strdup(NULL, url);
  if (question->message == NULL || (url != NULL && question->url == NULL)) {
    question->code = CAI_ERR_NOMEM;
    return cai_set_error(error, question->code, "copy MCP review question");
  }
  question->code = CAI_OK;
  return CAI_OK;
}

static int capability_object(const lonejson_json_value *value) {
  return value != NULL && value->kind == LONEJSON_JSON_VALUE_BUFFER &&
         value->len != 0U && value->json[0] == '{';
}

int cai_mcp_review_capabilities(const lonejson_json_value *value,
                                unsigned int *modes, cai_error *error) {
  cai_mcp_members capabilities = {0}, elicitation = {0};
  lonejson_spooled spool = {0};
  const lonejson_json_value *member;
  int rc = CAI_OK;
  *modes = 0U;
  if (value == NULL || value->kind == LONEJSON_JSON_VALUE_NULL)
    return CAI_OK;
  rc = cai_mcp_member_spool(value, &spool, error);
  if (rc == CAI_OK)
    rc = cai_mcp_members_open(&spool, 128U, &capabilities, error);
  if (spool.cleanup != NULL) {
    spool.cleanup(&spool);
    memset(&spool, 0, sizeof(spool));
  }
  member = cai_mcp_member_get(&capabilities, "elicitation");
  if (rc == CAI_OK && member != NULL) {
    rc = cai_mcp_member_spool(member, &spool, error);
    if (rc == CAI_OK)
      rc = cai_mcp_members_open(&spool, 32U, &elicitation, error);
    if (rc == CAI_OK) {
      if (elicitation.count == 0U ||
          capability_object(cai_mcp_member_get(&elicitation, "form")))
        *modes |= CAI_MCP_ELICITATION_FORM;
      if (capability_object(cai_mcp_member_get(&elicitation, "url")))
        *modes |= CAI_MCP_ELICITATION_URL;
    }
  }
  if (spool.cleanup != NULL)
    spool.cleanup(&spool);
  cai_mcp_members_close(&elicitation);
  cai_mcp_members_close(&capabilities);
  return rc;
}

typedef struct sink_context {
  cai_sink *sink;
  cai_error *error;
} sink_context;

static lonejson_status write_sink(void *context, const void *bytes,
                                  size_t length, lonejson_error *error) {
  sink_context *target = context;
  const unsigned char *text = bytes;
  size_t i, start = 0U;
  (void)error;
  /* Literal line breaks in JSON outside of strings are whitespace. */
  for (i = 0U; i < length; ++i) {
    if (text[i] != '\n' && text[i] != '\r')
      continue;
    if (i != start && cai_sink_write(target->sink, text + start, i - start,
                                     target->error) != CAI_OK)
      return LONEJSON_STATUS_IO_ERROR;
    start = i + 1U;
  }
  return (length == start ||
          cai_sink_write(target->sink, text + start, length - start,
                         target->error) == CAI_OK)
             ? LONEJSON_STATUS_OK
             : LONEJSON_STATUS_IO_ERROR;
}

static int write_question(cai_sink *sink, review_question *question,
                          cai_error *error) {
  lonejson_writer writer;
  lonejson_error json_error;
  lonejson_status status;
  sink_context target;
  int rc;
  memset(&writer, 0, sizeof(writer));
  lonejson_error_init(&json_error);
  target.sink = sink;
  target.error = error;
  rc = cai_sink_write(sink, "data: ", 6U, error);
  if (rc != CAI_OK)
    return rc;
  status = CAI_LJ->writer_init_sink(CAI_LJ, &writer, write_sink, &target,
                                    &json_error);
#define WRITE(expression)                                                      \
  do {                                                                         \
    if (status == LONEJSON_STATUS_OK)                                          \
      status = (expression);                                                   \
  } while (0)
#define KEY(name)                                                              \
  WRITE(writer.key(&writer, name, sizeof(name) - 1U, &json_error))
#define TEXT(name, value)                                                      \
  do {                                                                         \
    KEY(name);                                                                 \
    WRITE(writer.string(&writer, value, strlen(value), &json_error));          \
  } while (0)
  WRITE(writer.begin_object(&writer, &json_error));
  TEXT("jsonrpc", "2.0");
  TEXT("id", question->id);
  TEXT("method", "elicitation/create");
  KEY("params");
  WRITE(writer.begin_object(&writer, &json_error));
  TEXT("message", question->message);
  if (question->mode == CAI_MCP_ELICITATION_FORM) {
    TEXT("mode", "form");
    KEY("requestedSchema");
    WRITE(writer.json_value_spooled(&writer, &question->schema, &json_error));
  } else {
    TEXT("mode", "url");
    TEXT("url", question->url);
    TEXT("elicitationId", question->id);
  }
  WRITE(writer.end_object(&writer, &json_error));
  WRITE(writer.end_object(&writer, &json_error));
#undef TEXT
#undef KEY
#undef WRITE
  if (writer.cleanup != NULL)
    writer.cleanup(&writer);
  return status == LONEJSON_STATUS_OK
             ? cai_sink_write(sink, "\n\n", 2U, error)
             : cai_set_error(error, CAI_ERR_TRANSPORT,
                             "write MCP elicitation request");
}

static int exchange(cai_mcp_review_engine *engine, review_question *question,
                    const char *session, const char *identity, cai_sink *sink,
                    const struct timespec *deadline, cai_error *error) {
  unsigned char nonce[16];
  review_question **link;
  size_t i;
  int wait_status = 0, rc;
  if (RAND_bytes(nonce, (int)sizeof(nonce)) != 1)
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "generate MCP elicitation identity");
  for (i = 0U; i < sizeof(nonce); i++)
    snprintf(question->id + 2U * i, 3U, "%02x", (unsigned int)nonce[i]);
  question->session = session;
  question->identity = identity;
  question->deadline = *deadline;
  pthread_mutex_lock(&engine->lock);
  question->next = engine->first;
  engine->first = question;
  pthread_mutex_unlock(&engine->lock);
  rc = write_question(sink, question, error);
  pthread_mutex_lock(&engine->lock);
  while (rc == CAI_OK && !question->answered && wait_status == 0)
    wait_status =
        pthread_cond_timedwait(&engine->available, &engine->lock, deadline);
  for (link = &engine->first; *link != question; link = &(*link)->next) {
  }
  *link = question->next;
  if (rc == CAI_OK && (!question->answered || question->code != CAI_OK))
    rc = cai_set_error(error, CAI_ERR_INVALID,
                       wait_status == ETIMEDOUT ? "MCP operator review expired"
                                                : "MCP operator review failed");
  pthread_mutex_unlock(&engine->lock);
  return rc;
}

int cai_mcp_review_run(cai_mcp_review_engine *engine,
                       const cai_mcp_http_request *http, const char *session,
                       unsigned int capabilities, cai_sink *sse_body,
                       const char *name, lonejson_spooled *arguments,
                       cai_error *error) {
  review_question next = {0}, prior = {0};
  cai_mcp_tool_review review;
  lonejson_spooled replacement;
  struct timespec deadline;
  const char *principal;
  char *identity;
  int rc;
  if (engine == NULL)
    return CAI_OK;
  memset(&review, 0, sizeof(review));
  review.http_request = http;
  review.tool_name = name;
  review.arguments = arguments;
  principal =
      engine->identify != NULL ? engine->identify(engine->context, http) : NULL;
  identity =
      principal != NULL && *principal ? cai_strdup(NULL, principal) : NULL;
  review.elicitation_modes =
      session != NULL && sse_body != NULL && identity != NULL ? capabilities
                                                              : 0U;
  if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
    cai_free_mem(NULL, identity);
    return cai_set_error(error, CAI_ERR_TRANSPORT, "time MCP operator review");
  }
  deadline.tv_sec += engine->timeout_ms / 1000L;
  deadline.tv_nsec += (engine->timeout_ms % 1000L) * 1000000L;
  if (deadline.tv_nsec >= 1000000000L) {
    ++deadline.tv_sec;
    deadline.tv_nsec -= 1000000000L;
  }
  CAI_LJ->spooled_init(CAI_LJ, &replacement);
  for (;;) {
    review.impl = &next;
    rc = engine->callback(engine->context, &review, error);
    if (review.has_response && review.action != CAI_MCP_ELICITATION_ACCEPT) {
      rc = cai_set_error(error, CAI_ERR_INVALID,
                         "operator did not approve the MCP tool");
      break;
    }
    if (rc != CAI_OK)
      break;
    if (replacement.size_fn(&replacement) != 0U) {
      if (next.requested || !review.has_response) {
        rc = cai_set_error(
            error, CAI_ERR_INVALID,
            "Replace arguments only after the final accepted MCP review");
      } else {
        cai_mcp_members object = {0};
        rc = cai_mcp_members_open(&replacement, 256U, &object, error);
        cai_mcp_members_close(&object);
        if (rc == CAI_OK) {
          arguments->cleanup(arguments);
          *arguments = replacement;
          memset(&replacement, 0, sizeof(replacement));
        }
      }
      break;
    }
    if (!next.requested)
      break;
    if (next.code != CAI_OK) {
      rc = cai_set_error(error, next.code,
                         "MCP review request could not be collected");
      break;
    }
    rc = exchange(engine, &next, session, identity, sse_body, &deadline, error);
    if (rc != CAI_OK)
      break;
    question_clear(&prior);
    prior = next;
    memset(&next, 0, sizeof(next));
    review.has_response = 1;
    review.action = prior.action;
    review.content = prior.content.cleanup != NULL ? &prior.content : NULL;
    if (review.action == CAI_MCP_ELICITATION_ACCEPT)
      review.replacement_arguments = &replacement;
  }
  question_clear(&next);
  question_clear(&prior);
  if (replacement.cleanup != NULL)
    replacement.cleanup(&replacement);
  cai_free_mem(NULL, identity);
  return rc;
}

static int parse_response(review_question *question,
                          const lonejson_spooled *result, cai_error *error) {
  response_doc doc;
  lonejson_spooled cursor = *result;
  lonejson_error json_error;
  int rc = CAI_OK;
  memset(&doc, 0, sizeof(doc));
  lonejson_error_init(&json_error);
  if (cursor.rewind(&cursor, &json_error) != LONEJSON_STATUS_OK ||
      CAI_LJ->parse_reader(CAI_LJ, &response_map, &doc, cai_mcp_member_read,
                           &cursor, &json_error) != LONEJSON_STATUS_OK)
    rc =
        cai_set_error(error, CAI_ERR_PROTOCOL, "invalid MCP elicitation reply");
  if (rc == CAI_OK) {
    if (strcmp(doc.action, "accept") == 0)
      question->action = CAI_MCP_ELICITATION_ACCEPT;
    else if (strcmp(doc.action, "decline") == 0)
      question->action = CAI_MCP_ELICITATION_DECLINE;
    else if (strcmp(doc.action, "cancel") == 0)
      question->action = CAI_MCP_ELICITATION_CANCEL;
    else
      rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                         "unknown MCP elicitation action");
  }
  if (rc == CAI_OK && question->action == CAI_MCP_ELICITATION_ACCEPT &&
      question->mode == CAI_MCP_ELICITATION_FORM) {
    rc = cai_mcp_member_spool(&doc.content, &question->content, error);
    if (rc == CAI_OK)
      rc = cai_mcp_form_schema_validate(question->form, &question->content,
                                        NULL, error);
  } else if (rc == CAI_OK && doc.content.kind != LONEJSON_JSON_VALUE_NULL) {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "unexpected MCP elicitation content");
  }
  CAI_LJ->cleanup(CAI_LJ, &response_map, &doc, NULL);
  return rc;
}

int cai_mcp_review_receive(cai_mcp_review_engine *engine,
                           const cai_mcp_http_request *http,
                           const char *session, const lonejson_spooled *id,
                           const lonejson_spooled *result,
                           const lonejson_spooled *remote_error,
                           cai_error *error) {
  review_question *question;
  lonejson_json_value token;
  lonejson_spooled cursor = *id;
  lonejson_error json_error;
  lonejson_read_result bytes;
  char id_json[128], *decoded = NULL;
  struct timespec now;
  const char *identity;
  int rc;
  if (engine == NULL || session == NULL || engine->identify == NULL ||
      id->size_fn(id) >= sizeof(id_json))
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "unknown MCP elicitation response");
  identity = engine->identify(engine->context, http);
  if (identity == NULL || !*identity)
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "MCP elicitation requires an authenticated identity");
  lonejson_error_init(&json_error);
  if (cursor.rewind(&cursor, &json_error) != LONEJSON_STATUS_OK)
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "invalid MCP elicitation response id");
  bytes = cursor.read(&cursor, (unsigned char *)id_json, sizeof(id_json) - 1U);
  if (bytes.error_code || bytes.bytes_read != id->size_fn(id))
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "invalid MCP elicitation response id");
  id_json[bytes.bytes_read] = '\0';
  memset(&token, 0, sizeof(token));
  token.kind = LONEJSON_JSON_VALUE_BUFFER;
  token.json = id_json;
  token.len = bytes.bytes_read;
  rc = cai_mcp_member_string(&token, &decoded, error);
  if (rc != CAI_OK)
    return rc;
  pthread_mutex_lock(&engine->lock);
  for (question = engine->first; question != NULL; question = question->next)
    if (!question->answered && strcmp(question->id, decoded) == 0 &&
        strcmp(question->session, session) == 0 &&
        strcmp(question->identity, identity) == 0)
      break;
  if (question == NULL || clock_gettime(CLOCK_REALTIME, &now) != 0 ||
      now.tv_sec > question->deadline.tv_sec ||
      (now.tv_sec == question->deadline.tv_sec &&
       now.tv_nsec >= question->deadline.tv_nsec)) {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "unknown or settled MCP elicitation response");
  } else if (remote_error->size_fn(remote_error) != 0U &&
             result->size_fn(result) == 0U) {
    question->code = CAI_ERR_INVALID;
    question->answered = 1;
    pthread_cond_broadcast(&engine->available);
  } else {
    rc = result->size_fn(result) == 0U ||
                 remote_error->size_fn(remote_error) != 0U
             ? cai_set_error(error, CAI_ERR_PROTOCOL,
                             "invalid MCP elicitation response envelope")
             : parse_response(question, result, error);
    question->code = rc;
    question->answered = 1;
    pthread_cond_broadcast(&engine->available);
  }
  pthread_mutex_unlock(&engine->lock);
  cai_free_mem(NULL, decoded);
  return rc;
}

void cai_mcp_review_session_close(cai_mcp_review_engine *engine,
                                  const char *session) {
  review_question *question;
  if (engine == NULL)
    return;
  pthread_mutex_lock(&engine->lock);
  for (question = engine->first; question != NULL; question = question->next) {
    if (strcmp(question->session, session) == 0) {
      question->code = CAI_ERR_CANCELLED;
      question->answered = 1;
    }
  }
  pthread_cond_broadcast(&engine->available);
  pthread_mutex_unlock(&engine->lock);
}
