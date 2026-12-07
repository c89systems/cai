#include "form_json.h"
#include "error.h"
#include <stdlib.h>
#include <string.h>

static const lonejson_field fields[] = {
    LONEJSON_FIELD_STRING_ALLOC(cai_cli_form_packet, source, "source"),
    LONEJSON_FIELD_STRING_ALLOC(cai_cli_form_packet, message, "message"),
    LONEJSON_FIELD_STRING_ALLOC(cai_cli_form_packet, url, "url"),
    LONEJSON_FIELD_STRING_ALLOC(cai_cli_form_packet, url_host, "urlHost"),
    LONEJSON_FIELD_U64_PRESENT(cai_cli_form_packet, action, has_action,
                               "action"),
    LONEJSON_FIELD_BOOL(cai_cli_form_packet, confirmation, "confirmation"),
    LONEJSON_FIELD_JSON_VALUE(cai_cli_form_packet, raw, "data")};
LONEJSON_MAP_DEFINE(packet_map, cai_cli_form_packet, fields);

lonejson_status cai_cli_form_spool_append(void *context, const void *bytes,
                                          size_t length,
                                          lonejson_error *error) {
  lonejson_spooled *spool = context;
  return spool->append(spool, bytes, length, error);
}

static lonejson_status append(void *context, const void *bytes, size_t length,
                              lonejson_error *error) {
  cai_cli_form_document *document = context;
  size_t need, capacity;
  char *data;
  (void)error;
  if (length > CAI_CLI_FORM_DOCUMENT_MAX - document->used)
    return LONEJSON_STATUS_OVERFLOW;
  need = document->used + length + 1U;
  if (document->capacity < need) {
    capacity = document->capacity ? document->capacity : 1024U;
    while (capacity < need && capacity < CAI_CLI_FORM_DOCUMENT_MAX)
      capacity *= 2U;
    if (capacity < need)
      capacity = need;
    data = realloc(document->data, capacity);
    if (data == NULL)
      return LONEJSON_STATUS_ALLOCATION_FAILED;
    document->data = data;
    document->capacity = capacity;
  }
  memcpy(document->data + document->used, bytes, length);
  document->used += length;
  document->data[document->used] = '\0';
  return LONEJSON_STATUS_OK;
}

static lonejson_status write_string(lonejson_writer *writer, const char *name,
                                    const char *text, lonejson_error *error) {
  lonejson_status rc = writer->key(writer, name, strlen(name), error);
  return rc == LONEJSON_STATUS_OK
             ? writer->string(writer, text, strlen(text), error)
             : rc;
}

static int write_packet(const char *source,
                        const cai_mcp_elicitation_request *request,
                        cai_mcp_elicitation_action action,
                        const lonejson_spooled *data, int confirmation,
                        cai_cli_form_document *document, cai_error *error) {
  lonejson *runtime;
  lonejson_writer writer;
  lonejson_error json_error;
  lonejson_status rc;
  memset(document, 0, sizeof(*document));
  memset(&writer, 0, sizeof(writer));
  lonejson_error_init(&json_error);
  runtime = lonejson_new(NULL, &json_error);
  if (runtime == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "allocate workspace form writer");
  rc = lonejson_writer_init_sink(runtime, &writer, append, document,
                                 &json_error);
  if (rc == LONEJSON_STATUS_OK)
    rc = writer.begin_object(&writer, &json_error);
  if (rc == LONEJSON_STATUS_OK && request != NULL)
    rc = write_string(&writer, "source", source, &json_error);
  if (rc == LONEJSON_STATUS_OK && request != NULL)
    rc = write_string(&writer, "message", request->message, &json_error);
  if (rc == LONEJSON_STATUS_OK && confirmation) {
    rc = writer.key(&writer, "confirmation", 12U, &json_error);
    if (rc == LONEJSON_STATUS_OK)
      rc = writer.bool_fn(&writer, 1, &json_error);
  }
  if (rc == LONEJSON_STATUS_OK && request != NULL && request->url != NULL)
    rc = write_string(&writer, "url", request->url, &json_error);
  if (rc == LONEJSON_STATUS_OK && request != NULL && request->url_host != NULL)
    rc = write_string(&writer, "urlHost", request->url_host, &json_error);
  if (rc == LONEJSON_STATUS_OK && request == NULL) {
    rc = writer.key(&writer, "action", 6U, &json_error);
    if (rc == LONEJSON_STATUS_OK)
      rc = writer.u64(&writer, action, &json_error);
  }
  if (rc == LONEJSON_STATUS_OK && data != NULL) {
    rc = writer.key(&writer, "data", 4U, &json_error);
    if (rc == LONEJSON_STATUS_OK)
      rc = writer.json_value_spooled(&writer, data, &json_error);
  }
  if (rc == LONEJSON_STATUS_OK)
    rc = writer.end_object(&writer, &json_error);
  if (writer.cleanup != NULL)
    writer.cleanup(&writer);
  lonejson_free(runtime);
  if (rc != LONEJSON_STATUS_OK) {
    cai_cli_form_document_clear(document);
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "invalid or oversized workspace form document");
  }
  return CAI_OK;
}

int cai_cli_form_offer_json(const char *source,
                            const cai_mcp_elicitation_request *request,
                            cai_cli_form_document *out, cai_error *error) {
  return write_packet(source, request, CAI_MCP_ELICITATION_CANCEL,
                      request->requested_schema, 0, out, error);
}

int cai_cli_form_confirm_json(const char *source, const char *message,
                              cai_cli_form_document *out, cai_error *error) {
  cai_mcp_elicitation_request request = {0};
  request.message = message;
  return write_packet(source, &request, CAI_MCP_ELICITATION_CANCEL, NULL, 1,
                      out, error);
}

int cai_cli_form_answer_json(cai_mcp_elicitation_action action,
                             const lonejson_spooled *content,
                             cai_cli_form_document *out, cai_error *error) {
  return write_packet(NULL, NULL, action, content, 0, out, error);
}

int cai_cli_form_packet_open(const char *bytes, size_t length,
                             cai_cli_form_packet *out, cai_error *error) {
  lonejson_error json_error;
  lonejson *runtime;
  memset(out, 0, sizeof(*out));
  if (bytes == NULL || length == 0U || length > CAI_CLI_FORM_DOCUMENT_MAX)
    return cai_cli_error(error, CAI_ERR_LIMIT, "invalid workspace form size");
  lonejson_error_init(&json_error);
  runtime = lonejson_new(NULL, &json_error);
  if (runtime == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "allocate workspace form parser");
  if (runtime->init(runtime, &packet_map, out, &json_error) !=
      LONEJSON_STATUS_OK) {
    lonejson_free(runtime);
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "initialize workspace form parser");
  }
  out->runtime = runtime;
  runtime->spooled_init(runtime, &out->data);
  if (out->raw.methods->set_parse_sink(&out->raw, cai_cli_form_spool_append,
                                       &out->data,
                                       &json_error) != LONEJSON_STATUS_OK ||
      runtime->parse_buffer(runtime, &packet_map, out, bytes, length,
                            &json_error) != LONEJSON_STATUS_OK) {
    cai_cli_form_packet_close(out);
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "invalid workspace form document");
  }
  return CAI_OK;
}

void cai_cli_form_packet_close(cai_cli_form_packet *packet) {
  if (packet->runtime != NULL) {
    lonejson *runtime = packet->runtime;
    packet->data.cleanup(&packet->data);
    runtime->cleanup(runtime, &packet_map, packet, NULL);
    lonejson_free(runtime);
  }
  memset(packet, 0, sizeof(*packet));
}
