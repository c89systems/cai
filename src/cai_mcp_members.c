#include "cai_mcp_members.h"

#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

typedef struct member_storage {
  lonejson_json_value *values;
  lonejson_field *fields;
  lonejson_map map;
  char key[1025];
  size_t used, limit;
  int object;
  cai_mcp_members *out;
} member_storage;

lonejson_read_result cai_mcp_member_read(void *context, unsigned char *data,
                                         size_t capacity) {
  lonejson_spooled *spool = context;
  return spool->read(spool, data, capacity);
}

static lonejson_status member_append(void *context, const void *data,
                                     size_t length, lonejson_error *error) {
  lonejson_spooled *spool = context;
  return spool->append(spool, data, length, error);
}

int cai_mcp_member_spool(const lonejson_json_value *value,
                         lonejson_spooled *out, cai_error *error) {
  lonejson_error json_error;
  if (value == NULL || value->methods == NULL)
    return cai_set_error(error, CAI_ERR_PROTOCOL, "missing MCP JSON property");
  CAI_LJ->spooled_init(CAI_LJ, out);
  lonejson_error_init(&json_error);
  if (value->methods->write_to_sink(value, member_append, out, &json_error) !=
          LONEJSON_STATUS_OK ||
      out->rewind(out, &json_error) != LONEJSON_STATUS_OK) {
    out->cleanup(out);
    memset(out, 0, sizeof(*out));
    return cai_set_error(error, CAI_ERR_PROTOCOL, "invalid MCP JSON property");
  }
  return CAI_OK;
}

static lonejson_status object_begin(void *context,
                                    const lonejson_value_path *path,
                                    lonejson_error *error) {
  member_storage *storage = context;
  (void)error;
  if (path->segment_count == 0U)
    storage->object = 1;
  return LONEJSON_STATUS_OK;
}

static lonejson_status key_begin(void *context, const lonejson_value_path *path,
                                 lonejson_error *error) {
  member_storage *storage = context;
  (void)error;
  if (path->segment_count == 0U)
    storage->used = 0U;
  return LONEJSON_STATUS_OK;
}

static lonejson_status key_chunk(void *context, const lonejson_value_path *path,
                                 const char *data, size_t length,
                                 lonejson_error *error) {
  member_storage *storage = context;
  (void)error;
  if (path->segment_count == 0U) {
    if (length >= sizeof(storage->key) - storage->used ||
        memchr(data, '\0', length) != NULL)
      return LONEJSON_STATUS_OVERFLOW;
    memcpy(storage->key + storage->used, data, length);
    storage->used += length;
  }
  return LONEJSON_STATUS_OK;
}

static lonejson_status key_end(void *context, const lonejson_value_path *path,
                               lonejson_error *error) {
  member_storage *storage = context;
  cai_mcp_members *members = storage->out;
  size_t i;
  (void)error;
  if (path->segment_count != 0U)
    return LONEJSON_STATUS_OK;
  if (members->count == storage->limit)
    return LONEJSON_STATUS_OVERFLOW;
  if (storage->used == 0U)
    return LONEJSON_STATUS_INVALID_ARGUMENT;
  storage->key[storage->used] = '\0';
  for (i = 0U; i < members->count; i++)
    if (strcmp(members->entries[i].key, storage->key) == 0)
      return LONEJSON_STATUS_DUPLICATE_FIELD;
  members->entries[i].key = cai_strdup(NULL, storage->key);
  if (members->entries[i].key == NULL)
    return LONEJSON_STATUS_ALLOCATION_FAILED;
  ++members->count;
  return LONEJSON_STATUS_OK;
}

static int parse_values(member_storage *storage, lonejson_spooled *cursor,
                        lonejson_error *error) {
  static const lonejson_field template = {
      "value",
      5U,
      'v',
      'e',
      0U,
      LONEJSON_FIELD_KIND_JSON_VALUE,
      LONEJSON_STORAGE_FIXED,
      LONEJSON_OVERFLOW_FAIL,
      LONEJSON_FIELD_JSON_VALUE_DEFAULT_CAPTURE,
      0U,
      0U,
      NULL,
      NULL,
      0U,
      LONEJSON_SPOOL_CLASS_DEFAULT};
  cai_mcp_members *members = storage->out;
  size_t i;
  if (members->count == 0U)
    return CAI_OK;
  storage->values = calloc(members->count, sizeof(*storage->values));
  storage->fields = calloc(members->count, sizeof(*storage->fields));
  if (storage->values == NULL || storage->fields == NULL)
    return CAI_ERR_NOMEM;
  for (i = 0U; i < members->count; i++) {
    const char *name = members->entries[i].key;
    lonejson_field *field = &storage->fields[i];
    *field = template;
    field->json_key = name;
    field->json_key_len = strlen(name);
    field->json_key_first = (unsigned char)name[0];
    field->json_key_last = (unsigned char)name[field->json_key_len - 1U];
    field->struct_offset = i * sizeof(*storage->values);
    members->entries[i].value = &storage->values[i];
  }
  storage->map.name = "mcp-metadata";
  storage->map.fields = storage->fields;
  storage->map.field_count = members->count;
  storage->map.struct_size = members->count * sizeof(*storage->values);
  if (cursor->rewind(cursor, error) != LONEJSON_STATUS_OK ||
      CAI_LJ->parse_reader(CAI_LJ, &storage->map, storage->values,
                           cai_mcp_member_read, cursor,
                           error) != LONEJSON_STATUS_OK)
    return CAI_ERR_PROTOCOL;
  return CAI_OK;
}

int cai_mcp_members_open_limit(const lonejson_spooled *json, size_t max_members,
                               size_t max_bytes, cai_mcp_members *members,
                               cai_error *error) {
  lonejson_path_value_visitor visitor;
  lonejson_error json_error;
  lonejson_spooled cursor;
  member_storage *storage;
  int rc;
  memset(members, 0, sizeof(*members));
  if (json == NULL || json->size_fn == NULL || json->size_fn(json) == 0U ||
      json->size_fn(json) > max_bytes || max_members == 0U ||
      max_members > 256U)
    return cai_set_error(error, CAI_ERR_LIMIT,
                         "invalid MCP metadata object size");
  storage = calloc(1U, sizeof(*storage));
  members->entries = calloc(max_members, sizeof(*members->entries));
  members->storage = storage;
  if (storage == NULL || members->entries == NULL) {
    cai_mcp_members_close(members);
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate MCP JSON properties");
  }
  storage->limit = max_members;
  storage->out = members;
  cursor = *json;
  visitor = lonejson_default_path_value_visitor();
  visitor.object_begin = object_begin;
  visitor.object_key_begin = key_begin;
  visitor.object_key_chunk = key_chunk;
  visitor.object_key_end = key_end;
  lonejson_error_init(&json_error);
  if (cursor.rewind(&cursor, &json_error) != LONEJSON_STATUS_OK ||
      CAI_LJ->visit_path_value_reader(CAI_LJ, cai_mcp_member_read, &cursor,
                                      &visitor, storage,
                                      &json_error) != LONEJSON_STATUS_OK ||
      !storage->object)
    rc = CAI_ERR_PROTOCOL;
  else
    rc = parse_values(storage, &cursor, &json_error);
  if (rc != CAI_OK) {
    cai_mcp_members_close(members);
    return cai_set_error_detail(error, rc, "invalid MCP metadata object",
                                json_error.message);
  }
  return CAI_OK;
}

int cai_mcp_members_open(const lonejson_spooled *json, size_t max_members,
                         cai_mcp_members *members, cai_error *error) {
  return cai_mcp_members_open_limit(json, max_members, 1024U * 1024U, members,
                                    error);
}

int cai_mcp_member_object(const lonejson_json_value *value, size_t max_members,
                          cai_mcp_members *members, cai_error *error) {
  lonejson_spooled spool = {0};
  int rc = cai_mcp_member_spool(value, &spool, error);
  if (rc == CAI_OK) {
    rc = cai_mcp_members_open(&spool, max_members, members, error);
    spool.cleanup(&spool);
  }
  return rc;
}

const lonejson_json_value *cai_mcp_member_get(const cai_mcp_members *members,
                                              const char *name) {
  size_t i;
  for (i = 0U; i < members->count; i++)
    if (strcmp(members->entries[i].key, name) == 0)
      return members->entries[i].value;
  return NULL;
}

void cai_mcp_members_close(cai_mcp_members *members) {
  member_storage *storage = members->storage;
  size_t i;
  if (storage != NULL) {
    if (storage->map.fields != NULL)
      CAI_LJ->cleanup(CAI_LJ, &storage->map, storage->values, NULL);
    free(storage->values);
    free(storage->fields);
    free(storage);
  }
  for (i = 0U; i < members->count; i++)
    cai_free_mem(NULL, members->entries[i].key);
  free(members->entries);
  memset(members, 0, sizeof(*members));
}

static lonejson_status string_chunk(void *context, const char *data,
                                    size_t length, lonejson_error *error) {
  cai_buffer_builder *builder = context;
  (void)error;
  if (memchr(data, '\0', length) != NULL)
    return LONEJSON_STATUS_INVALID_ARGUMENT;
  return cai_buffer_append(builder, data, length, NULL) == CAI_OK
             ? LONEJSON_STATUS_OK
             : LONEJSON_STATUS_ALLOCATION_FAILED;
}

int cai_mcp_member_string(const lonejson_json_value *value, char **out,
                          cai_error *error) {
  lonejson_value_visitor visitor;
  lonejson_error json_error;
  cai_buffer_builder builder;
  *out = NULL;
  if (value == NULL || value->kind != LONEJSON_JSON_VALUE_BUFFER ||
      value->len == 0U || value->json[0] != '"')
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "MCP property must be a string");
  memset(&builder, 0, sizeof(builder));
  visitor = lonejson_default_value_visitor();
  visitor.string_chunk = string_chunk;
  lonejson_error_init(&json_error);
  if (CAI_LJ->visit_value_buffer(CAI_LJ, value->json, value->len, &visitor,
                                 &builder, &json_error) != LONEJSON_STATUS_OK ||
      cai_buffer_append(&builder, "", 1U, NULL) != CAI_OK) {
    cai_free_mem(NULL, builder.data);
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "invalid MCP property string");
  }
  *out = builder.data;
  return CAI_OK;
}

int cai_mcp_elicitation_destination(const char *url, char **host,
                                    cai_error *error) {
  CURLU *parsed;
  char *scheme = NULL;
  int rc = CAI_OK;

  if (url == NULL ||
      (strncmp(url, "https://", 8U) != 0 && strncmp(url, "http://", 7U) != 0))
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "MCP elicitation requires an HTTP(S) URL");
  parsed = curl_url();
  if (parsed == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate MCP elicitation URL");
  if (curl_url_set(parsed, CURLUPART_URL, url, CURLU_DISALLOW_USER) !=
          CURLUE_OK ||
      curl_url_get(parsed, CURLUPART_SCHEME, &scheme, 0) != CURLUE_OK ||
      (strcmp(scheme, "http") != 0 && strcmp(scheme, "https") != 0) ||
      curl_url_get(parsed, CURLUPART_HOST, host, CURLU_PUNYCODE) != CURLUE_OK)
    rc = cai_set_error(error, CAI_ERR_PROTOCOL, "invalid MCP elicitation URL");
  curl_free(scheme);
  curl_url_cleanup(parsed);
  return rc;
}
