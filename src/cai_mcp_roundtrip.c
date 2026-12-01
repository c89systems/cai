#include "cai_mcp_roundtrip.h"

#include <limits.h>
#include <openssl/evp.h>
#include <string.h>

const char *cai_mcp_round_target_key(const char *method) {
  if (strcmp(method, "tools/call") == 0 || strcmp(method, "prompts/get") == 0)
    return "name";
  return strcmp(method, "resources/read") == 0 ? "uri" : NULL;
}

int cai_mcp_round_header(const char *text, char **encoded, cai_error *error) {
  static const char prefix[] = "=?base64?";
  size_t len = strlen(text), i, capacity;
  int written;
  *encoded = NULL;
  if (len == 0U || len > 8192U)
    return cai_set_error(error, CAI_ERR_LIMIT,
                         "invalid MCP target header size");
  for (i = 0U; i < len; ++i)
    if ((unsigned char)text[i] < 0x20U || (unsigned char)text[i] > 0x7eU)
      break;
  if (i == len && text[0] != ' ' && text[len - 1U] != ' ' &&
      !(len >= sizeof(prefix) + 1U &&
        strncmp(text, prefix, sizeof(prefix) - 1U) == 0 &&
        strcmp(text + len - 2U, "?=") == 0)) {
    *encoded = cai_strdup(NULL, text);
  } else {
    capacity = ((len + 2U) / 3U) * 4U + sizeof(prefix) + 2U;
    *encoded = cai_alloc(NULL, capacity);
    if (*encoded != NULL) {
      memcpy(*encoded, prefix, sizeof(prefix) - 1U);
      written = EVP_EncodeBlock((unsigned char *)*encoded + sizeof(prefix) - 1U,
                                (const unsigned char *)text, (int)len);
      memcpy(*encoded + sizeof(prefix) - 1U + (size_t)written, "?=", 3U);
    }
  }
  return *encoded != NULL
             ? CAI_OK
             : cai_set_error(error, CAI_ERR_NOMEM, "encode MCP target");
}

static lonejson_status append_spool(void *context, const void *bytes,
                                    size_t length, lonejson_error *error) {
  lonejson_spooled *spool = context;
  return spool->append(spool, bytes, length, error);
}

int cai_mcp_round_request_open(const lonejson_spooled *request,
                               cai_mcp_round_request *out, cai_error *error) {
  cai_mcp_members envelope = {0};
  lonejson_spooled params = {0};
  const lonejson_json_value *value;
  const char *target;
  int rc;
  memset(out, 0, sizeof(*out));
  rc = cai_mcp_members_open_limit(request, 8U, (size_t)-1, &envelope, error);
  if (rc == CAI_OK)
    rc = cai_mcp_member_string(cai_mcp_member_get(&envelope, "method"),
                               &out->method, error);
  value = cai_mcp_member_get(&envelope, "params");
  if (rc == CAI_OK && value != NULL) {
    rc = cai_mcp_member_spool(value, &params, error);
    if (rc == CAI_OK)
      rc = cai_mcp_members_open_limit(&params, 256U, (size_t)-1, &out->params,
                                      error);
  }
  if (rc == CAI_OK) {
    target = cai_mcp_round_target_key(out->method);
    if (target != NULL)
      rc = cai_mcp_member_string(cai_mcp_member_get(&out->params, target),
                                 &out->name, error);
  }
  value = cai_mcp_member_get(&out->params, "_meta");
  if (rc == CAI_OK && value != NULL)
    rc = cai_mcp_member_object(value, 256U, &out->meta, error);
  if (params.cleanup != NULL)
    params.cleanup(&params);
  cai_mcp_members_close(&envelope);
  if (rc != CAI_OK)
    cai_mcp_round_request_close(out);
  return rc;
}

void cai_mcp_round_request_close(cai_mcp_round_request *request) {
  cai_mcp_members_close(&request->meta);
  cai_mcp_members_close(&request->params);
  cai_free_mem(NULL, request->method);
  cai_free_mem(NULL, request->name);
  memset(request, 0, sizeof(*request));
}

void cai_mcp_round_reply_close(cai_mcp_round_reply *reply) {
  if (reply->state.cleanup != NULL)
    reply->state.cleanup(&reply->state);
  if (reply->answers.cleanup != NULL)
    reply->answers.cleanup(&reply->answers);
  memset(reply, 0, sizeof(*reply));
}

int cai_mcp_round_capture_state(const lonejson_json_value *value,
                                lonejson_spooled *out, cai_error *error) {
  int rc = cai_mcp_member_spool(value, out, error);
  if (rc == CAI_OK) {
    lonejson_spooled cursor = *out;
    unsigned char first = 0U;
    lonejson_read_result bytes = cursor.read(&cursor, &first, 1U);
    if (bytes.error_code != 0 || bytes.bytes_read != 1U || first != '"')
      rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                         "MCP requestState must be a string");
  }
  return rc;
}

typedef struct round_result_doc {
  char *type;
} round_result_doc;

typedef struct round_response_doc {
  round_result_doc result;
} round_response_doc;

static const lonejson_field round_result_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_REQ(round_result_doc, type, "resultType")};
LONEJSON_MAP_DEFINE(round_result_map, round_result_doc, round_result_fields);

static const lonejson_field round_response_fields[] = {LONEJSON_FIELD_OBJECT(
    round_response_doc, result, "result", &round_result_map)};
LONEJSON_MAP_DEFINE(round_response_map, round_response_doc,
                    round_response_fields);

int cai_mcp_round_complete_response(const lonejson_spooled *body,
                                    cai_error *error) {
  round_response_doc doc = {0};
  lonejson_spooled cursor = *body;
  lonejson_error json_error;
  int rc = CAI_OK;
  lonejson_error_init(&json_error);
  if (cursor.rewind(&cursor, &json_error) != LONEJSON_STATUS_OK ||
      CAI_LJ->parse_reader(CAI_LJ, &round_response_map, &doc,
                           cai_mcp_member_read, &cursor,
                           &json_error) != LONEJSON_STATUS_OK)
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "invalid MCP response resultType");
  if (rc == CAI_OK && doc.result.type != NULL &&
      strcmp(doc.result.type, "complete") != 0)
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "MCP method does not support input_required");
  CAI_LJ->cleanup(CAI_LJ, &round_response_map, &doc, NULL);
  return rc;
}

#define W(call)                                                                \
  do {                                                                         \
    if (status == LONEJSON_STATUS_OK)                                          \
      status = (call);                                                         \
  } while (0)
#define KEY(label) W(writer->key(writer, label, strlen(label), error))
#define STRING(text) W(writer->string(writer, text, strlen(text), error))
#define BEGIN() W(writer->begin_object(writer, error))
#define END() W(writer->end_object(writer, error))

lonejson_status
cai_mcp_round_write_meta(lonejson_writer *writer, const char *client,
                         const char *version, unsigned int modes, long long id,
                         const cai_mcp_members *old, lonejson_error *error) {
  lonejson_status status = LONEJSON_STATUS_OK;
  size_t i;
  KEY("_meta");
  BEGIN();
  KEY(CAI_MCP_META_VERSION);
  STRING(CAI_MCP_PROTOCOL_VERSION_MR);
  KEY(CAI_MCP_META_CLIENT);
  BEGIN();
  KEY("name");
  STRING(client);
  KEY("version");
  STRING(version);
  END();
  KEY(CAI_MCP_META_CAPS);
  BEGIN();
  if (modes != 0U) {
    KEY("elicitation");
    BEGIN();
    if (modes & CAI_MCP_ELICITATION_FORM) {
      KEY("form");
      BEGIN();
      END();
    }
    if (modes & CAI_MCP_ELICITATION_URL) {
      KEY("url");
      BEGIN();
      END();
    }
    END();
  }
  END();
  if (id > 0) {
    KEY("progressToken");
    W(writer->i64(writer, id, error));
  }
  for (i = 0U; old != NULL && i < old->count; ++i) {
    const char *key = old->entries[i].key;
    if (strcmp(key, CAI_MCP_META_VERSION) == 0 ||
        strcmp(key, CAI_MCP_META_CLIENT) == 0 ||
        strcmp(key, CAI_MCP_META_CAPS) == 0 ||
        strcmp(key, "progressToken") == 0)
      continue;
    KEY(key);
    W(writer->json_value(writer, old->entries[i].value, error));
  }
  END();
  return status;
}

lonejson_status
cai_mcp_round_write_answer_fields(lonejson_writer *writer,
                                  const cai_mcp_round_reply *reply,
                                  lonejson_error *error) {
  lonejson_status status = LONEJSON_STATUS_OK;
  if (reply != NULL && reply->state.cleanup != NULL) {
    KEY("requestState");
    W(writer->json_value_spooled(writer, &reply->state, error));
  }
  if (reply != NULL && reply->answers.cleanup != NULL) {
    KEY("inputResponses");
    W(writer->json_value_spooled(writer, &reply->answers, error));
  }
  return status;
}

static lonejson_status write_request(const cai_mcp_round_request *request,
                                     const char *client, const char *version,
                                     unsigned int modes, long long id,
                                     const cai_mcp_round_reply *reply,
                                     lonejson_writer *writer,
                                     lonejson_error *error) {
  lonejson_status status = LONEJSON_STATUS_OK;
  size_t i;
  BEGIN();
  KEY("jsonrpc");
  STRING("2.0");
  if (id > 0) {
    KEY("id");
    W(writer->i64(writer, id, error));
  }
  KEY("method");
  STRING(request->method);
  KEY("params");
  BEGIN();
  W(cai_mcp_round_write_meta(writer, client, version, modes, id, &request->meta,
                             error));
  for (i = 0U; i < request->params.count; ++i) {
    const char *key = request->params.entries[i].key;
    if (strcmp(key, "_meta") == 0 ||
        (reply != NULL && (strcmp(key, "requestState") == 0 ||
                           strcmp(key, "inputResponses") == 0)))
      continue;
    KEY(key);
    W(writer->json_value(writer, request->params.entries[i].value, error));
  }
  W(cai_mcp_round_write_answer_fields(writer, reply, error));
  END();
  END();
  W(writer->finish(writer, error));
  return status;
}
#undef END
#undef BEGIN
#undef STRING
#undef KEY
#undef W

int cai_mcp_round_write_request(const cai_mcp_round_request *request,
                                const char *client, const char *version,
                                unsigned int modes, long long id,
                                const cai_mcp_round_reply *reply,
                                lonejson_spooled *out, cai_error *error) {
  lonejson_writer writer = {0};
  lonejson_error json_error;
  lonejson_status status;
  CAI_LJ->spooled_init(CAI_LJ, out);
  lonejson_error_init(&json_error);
  status =
      CAI_LJ->writer_init_sink(CAI_LJ, &writer, append_spool, out, &json_error);
  if (status == LONEJSON_STATUS_OK)
    status = write_request(request, client, version, modes, id, reply, &writer,
                           &json_error);
  if (writer.cleanup != NULL)
    writer.cleanup(&writer);
  if (status == LONEJSON_STATUS_OK)
    return CAI_OK;
  out->cleanup(out);
  memset(out, 0, sizeof(*out));
  return cai_set_error_detail(error, CAI_ERR_PROTOCOL, "encode MCP request",
                              json_error.message);
}
