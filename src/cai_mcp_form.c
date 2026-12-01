#include "cai_mcp_members.h"
#include <cai/mcp.h>
#include <ctype.h>
#include <math.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>

#define FORM_FIELD_LIMIT 128U
#define FORM_OPTION_LIMIT 256U

typedef struct option_doc {
  char *value, *title;
} option_doc;
typedef struct items_doc {
  char *type;
  lonejson_string_array simple;
  lonejson_object_array titled;
} items_doc;
typedef struct property_doc {
  char *type, *title, *description, *format, *pattern;
  lonejson_int64 min_length, max_length, min_items, max_items;
  double minimum, maximum;
  int has_minimum, has_maximum, has_min_length, has_max_length;
  int has_min_items, has_max_items;
  lonejson_string_array simple;
  lonejson_object_array titled;
  items_doc items;
  lonejson_json_value initial;
} property_doc;
typedef struct schema_doc {
  char *type;
  lonejson_json_value properties;
  lonejson_string_array required;
} schema_doc;
typedef struct scalar_doc {
  double number;
  lonejson_string_array strings;
} scalar_doc;
typedef struct form_slot {
  cai_mcp_form_field view;
  property_doc doc;
  cai_mcp_form_option *options;
  size_t *default_options;
  char *initial;
  regex_t pattern;
  int pattern_ready;
} form_slot;
struct cai_mcp_form_schema {
  cai_mcp_members properties;
  form_slot *slots;
  size_t count;
};

#define STRINGS(type, member, name)                                            \
  {name,                                                                       \
   LONEJSON__KEY_LEN(name),                                                    \
   LONEJSON__KEY_FIRST(name),                                                  \
   LONEJSON__KEY_LAST(name),                                                   \
   offsetof(type, member),                                                     \
   LONEJSON_FIELD_KIND_STRING_ARRAY,                                           \
   LONEJSON_STORAGE_DYNAMIC,                                                   \
   LONEJSON_OVERFLOW_FAIL,                                                     \
   0U,                                                                         \
   0U,                                                                         \
   0U,                                                                         \
   NULL,                                                                       \
   NULL,                                                                       \
   0U,                                                                         \
   LONEJSON_SPOOL_CLASS_DEFAULT}
#define JSON_CAPTURE(type, member, name)                                       \
  {name,                                                                       \
   LONEJSON__KEY_LEN(name),                                                    \
   LONEJSON__KEY_FIRST(name),                                                  \
   LONEJSON__KEY_LAST(name),                                                   \
   offsetof(type, member),                                                     \
   LONEJSON_FIELD_KIND_JSON_VALUE,                                             \
   LONEJSON_STORAGE_FIXED,                                                     \
   LONEJSON_OVERFLOW_FAIL,                                                     \
   LONEJSON_FIELD_JSON_VALUE_DEFAULT_CAPTURE,                                  \
   0U,                                                                         \
   0U,                                                                         \
   NULL,                                                                       \
   NULL,                                                                       \
   0U,                                                                         \
   LONEJSON_SPOOL_CLASS_DEFAULT}
static const lonejson_field option_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_REQ(option_doc, value, "const"),
    LONEJSON_FIELD_STRING_ALLOC(option_doc, title, "title")};
LONEJSON_MAP_DEFINE(option_map, option_doc, option_fields);
static const lonejson_field items_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC(items_doc, type, "type"),
    STRINGS(items_doc, simple, "enum"),
    LONEJSON_FIELD_OBJECT_ARRAY(items_doc, titled, "anyOf", option_doc,
                                &option_map, LONEJSON_OVERFLOW_FAIL)};
LONEJSON_MAP_DEFINE(items_map, items_doc, items_fields);
static const lonejson_field property_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_REQ(property_doc, type, "type"),
    LONEJSON_FIELD_STRING_ALLOC(property_doc, title, "title"),
    LONEJSON_FIELD_STRING_ALLOC(property_doc, description, "description"),
    LONEJSON_FIELD_STRING_ALLOC(property_doc, format, "format"),
    LONEJSON_FIELD_STRING_ALLOC(property_doc, pattern, "pattern"),
    LONEJSON_FIELD_I64_PRESENT(property_doc, min_length, has_min_length,
                               "minLength"),
    LONEJSON_FIELD_I64_PRESENT(property_doc, max_length, has_max_length,
                               "maxLength"),
    LONEJSON_FIELD_I64_PRESENT(property_doc, min_items, has_min_items,
                               "minItems"),
    LONEJSON_FIELD_I64_PRESENT(property_doc, max_items, has_max_items,
                               "maxItems"),
    LONEJSON_FIELD_F64_PRESENT(property_doc, minimum, has_minimum, "minimum"),
    LONEJSON_FIELD_F64_PRESENT(property_doc, maximum, has_maximum, "maximum"),
    STRINGS(property_doc, simple, "enum"),
    LONEJSON_FIELD_OBJECT_ARRAY(property_doc, titled, "oneOf", option_doc,
                                &option_map, LONEJSON_OVERFLOW_FAIL),
    LONEJSON_FIELD_OBJECT(property_doc, items, "items", &items_map),
    JSON_CAPTURE(property_doc, initial, "default")};
LONEJSON_MAP_DEFINE(property_map, property_doc, property_fields);
static const lonejson_field schema_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_REQ(schema_doc, type, "type"),
    JSON_CAPTURE(schema_doc, properties, "properties"),
    STRINGS(schema_doc, required, "required")};
LONEJSON_MAP_DEFINE(schema_map, schema_doc, schema_fields);
static const lonejson_field number_fields[] = {
    LONEJSON_FIELD_F64_REQ(scalar_doc, number, "value")};
LONEJSON_MAP_DEFINE(number_map, scalar_doc, number_fields);
static const lonejson_field array_fields[] = {
    STRINGS(scalar_doc, strings, "value")};
LONEJSON_MAP_DEFINE(array_map, scalar_doc, array_fields);
#undef STRINGS
#undef JSON_CAPTURE

static int issue(cai_error *error, const char *message) {
  return cai_set_error(error, CAI_ERR_INVALID, message);
}

static int scalar(const lonejson_json_value *value, const lonejson_map *map,
                  scalar_doc *out, cai_error *error) {
  static const char prefix[] = "{\"value\":";
  lonejson_error json_error;
  char *wrapped;
  size_t length;
  lonejson_status status;
  if (value == NULL || value->kind != LONEJSON_JSON_VALUE_BUFFER)
    return issue(error, "Incorrect form value type");
  length = sizeof(prefix) + value->len;
  wrapped = cai_alloc(NULL, length);
  if (wrapped == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate form value");
  memcpy(wrapped, prefix, sizeof(prefix) - 1U);
  memcpy(wrapped + sizeof(prefix) - 1U, value->json, value->len);
  wrapped[length - 1U] = '}';
  lonejson_error_init(&json_error);
  status = CAI_LJ->parse_buffer(CAI_LJ, map, out, wrapped, length, &json_error);
  cai_free_mem(NULL, wrapped);
  if (status != LONEJSON_STATUS_OK)
    return issue(error, "Incorrect form value type");
  return CAI_OK;
}

static size_t unicode_length(const char *text) {
  size_t length = 0U;
  while (*text) {
    if (((unsigned char)*text & 0xC0U) != 0x80U)
      ++length;
    ++text;
  }
  return length;
}

static int decimal(const char *text, size_t count) {
  size_t i;
  int result = 0;
  for (i = 0U; i < count; i++) {
    if (text[i] < '0' || text[i] > '9')
      return -1;
    result = result * 10 + text[i] - '0';
  }
  return result;
}

static int date_ok(const char *text) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int year, month, day, maximum;
  if (strlen(text) < 10U || text[4] != '-' || text[7] != '-')
    return 0;
  year = decimal(text, 4U);
  month = decimal(text + 5U, 2U);
  day = decimal(text + 8U, 2U);
  if (year < 0 || month < 1 || month > 12 || day < 1)
    return 0;
  maximum = days[month - 1];
  if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))
    ++maximum;
  return day <= maximum;
}

static int time_ok(const char *text) {
  int hour, minute, second;
  if (strlen(text) < 9U || text[2] != ':' || text[5] != ':')
    return 0;
  hour = decimal(text, 2U);
  minute = decimal(text + 3U, 2U);
  second = decimal(text + 6U, 2U);
  if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 ||
      second > 60)
    return 0;
  text += 8U;
  if (*text == '.') {
    if (!isdigit((unsigned char)*++text))
      return 0;
    while (isdigit((unsigned char)*text))
      ++text;
  }
  if ((*text == 'Z' || *text == 'z') && text[1] == '\0')
    return 1;
  if ((*text != '+' && *text != '-') || strlen(text) != 6U || text[3] != ':')
    return 0;
  hour = decimal(text + 1U, 2U);
  minute = decimal(text + 4U, 2U);
  return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

static int format_ok(const char *text, const char *format) {
  const char *separator;
  if (format == NULL)
    return 1;
  if (strcmp(format, "date") == 0)
    return date_ok(text) && text[10] == '\0';
  if (strcmp(format, "date-time") == 0)
    return date_ok(text) && (text[10] == 'T' || text[10] == 't') &&
           time_ok(text + 11U);
  if (strpbrk(text, " \r\n\t") != NULL)
    return 0;
  if (strcmp(format, "email") == 0) {
    separator = strchr(text, '@');
    return separator != NULL && separator != text && separator[1] != '\0' &&
           strchr(separator + 1U, '@') == NULL;
  }
  if (!isalpha((unsigned char)*text))
    return 0;
  while (isalnum((unsigned char)*text) || (*text && strchr("+.-", *text)))
    ++text;
  return *text == ':' && text[1] != '\0';
}

static int choices(const form_slot *slot, const lonejson_json_value *raw,
                   size_t **initial, size_t *initial_count, cai_error *error) {
  scalar_doc doc;
  char *single = NULL;
  char *const *values;
  unsigned char seen[FORM_OPTION_LIMIT];
  size_t *indexes = NULL;
  size_t count, i, j;
  int rc;
  memset(&doc, 0, sizeof(doc));
  memset(seen, 0, sizeof(seen));
  if (slot->view.type == CAI_MCP_FORM_SELECT) {
    rc = cai_mcp_member_string(raw, &single, error);
    count = 1U;
    values = &single;
  } else {
    rc = scalar(raw, &array_map, &doc, error);
    count = doc.strings.count;
    values = doc.strings.items;
  }
  if (rc == CAI_OK &&
      (count > slot->view.option_count ||
       (slot->doc.has_min_items && count < (size_t)slot->doc.min_items) ||
       (slot->doc.has_max_items && count > (size_t)slot->doc.max_items)))
    rc = issue(error, "Select the requested number of options");
  if (rc == CAI_OK && count != 0U && initial != NULL) {
    indexes = calloc(count, sizeof(*indexes));
    if (indexes == NULL)
      rc = cai_set_error(error, CAI_ERR_NOMEM, "allocate form defaults");
  }
  for (i = 0U; rc == CAI_OK && i < count; i++) {
    for (j = 0U; j < slot->view.option_count; j++)
      if (strcmp(values[i], slot->options[j].value) == 0)
        break;
    if (j == slot->view.option_count || seen[j])
      rc = issue(error, "Select distinct options from the list");
    else {
      seen[j] = 1U;
      if (indexes != NULL)
        indexes[i] = j;
    }
  }
  if (rc == CAI_OK && initial != NULL) {
    *initial = indexes;
    *initial_count = count;
    indexes = NULL;
  }
  free(indexes);
  cai_free_mem(NULL, single);
  CAI_LJ->cleanup(CAI_LJ, &array_map, &doc, NULL);
  return rc;
}

static int field_value(form_slot *slot, const lonejson_json_value *raw,
                       int initial, cai_error *error) {
  scalar_doc number;
  char *text = NULL;
  size_t length;
  int rc;
  memset(&number, 0, sizeof(number));
  switch (slot->view.type) {
  case CAI_MCP_FORM_SELECT:
  case CAI_MCP_FORM_MULTI_SELECT:
    rc = choices(slot, raw, initial ? &slot->default_options : NULL,
                 initial ? &slot->view.default_option_count : NULL, error);
    if (rc == CAI_OK && initial)
      slot->view.default_options = slot->default_options;
    return rc;
  case CAI_MCP_FORM_TEXT:
    rc = cai_mcp_member_string(raw, &text, error);
    if (rc != CAI_OK)
      return rc;
    length = unicode_length(text);
    if ((slot->doc.has_min_length && length < (size_t)slot->doc.min_length) ||
        (slot->doc.has_max_length && length > (size_t)slot->doc.max_length))
      rc = issue(error, "Text length is outside the requested range");
    else if (!format_ok(text, slot->doc.format))
      rc = issue(error, "Text does not match the requested format");
    else if (slot->pattern_ready &&
             regexec(&slot->pattern, text, 0U, NULL, 0) != 0)
      rc = issue(error, "Text does not match the requested pattern");
    break;
  case CAI_MCP_FORM_BOOLEAN:
    rc = raw->kind == LONEJSON_JSON_VALUE_BUFFER &&
                 (strcmp(raw->json, "true") == 0 ||
                  strcmp(raw->json, "false") == 0)
             ? CAI_OK
             : issue(error, "Choose true or false");
    break;
  default:
    rc = scalar(raw, &number_map, &number, error);
    if (rc == CAI_OK && slot->view.type == CAI_MCP_FORM_INTEGER &&
        floor(number.number) != number.number)
      rc = issue(error, "Enter a whole number");
    if (rc == CAI_OK &&
        ((slot->doc.has_minimum && number.number < slot->doc.minimum) ||
         (slot->doc.has_maximum && number.number > slot->doc.maximum)))
      rc = issue(error, "Number is outside the requested range");
    break;
  }
  if (rc == CAI_OK && initial) {
    if (text == NULL)
      text = cai_strdup(NULL, raw->json);
    if (text == NULL)
      rc = cai_set_error(error, CAI_ERR_NOMEM, "allocate form default");
    else {
      slot->initial = text;
      slot->view.default_text = text;
      text = NULL;
    }
  }
  cai_free_mem(NULL, text);
  return rc;
}

static int read_choices(form_slot *slot, const lonejson_string_array *simple,
                        const lonejson_object_array *titled, cai_error *error) {
  const option_doc *entries = titled->items;
  int labeled = titled->count != 0U;
  size_t i, j, count = simple->count + titled->count;
  if (count == 0U || count > FORM_OPTION_LIMIT ||
      (simple->count && titled->count))
    return issue(error, "Invalid MCP form choice list");
  slot->options = calloc(count, sizeof(*slot->options));
  if (slot->options == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate form choices");
  for (i = 0U; i < count; i++) {
    const char *value = labeled ? entries[i].value : simple->items[i];
    const char *title = labeled ? entries[i].title : NULL;
    for (j = 0U; j < i; j++)
      if (strcmp(slot->options[j].value, value) == 0)
        return issue(error, "Duplicate MCP form choice");
    slot->options[i].value = value;
    slot->options[i].title = title != NULL && *title ? title : value;
  }
  slot->view.options = slot->options;
  slot->view.option_count = count;
  return CAI_OK;
}

static int read_field(form_slot *slot, const cai_mcp_member *member,
                      cai_error *error) {
  property_doc *doc = &slot->doc;
  lonejson_error json_error;
  const lonejson_json_value *raw = member->value;
  int rc = CAI_OK;
  lonejson_error_init(&json_error);
  if (raw->kind != LONEJSON_JSON_VALUE_BUFFER ||
      CAI_LJ->parse_buffer(CAI_LJ, &property_map, doc, raw->json, raw->len,
                           &json_error) != LONEJSON_STATUS_OK)
    return issue(error, "Invalid MCP form field schema");
  slot->view.name = member->key;
  slot->view.title =
      doc->title != NULL && *doc->title ? doc->title : member->key;
  slot->view.description = doc->description;
  if (strcmp(doc->type, "string") == 0) {
    slot->view.type = CAI_MCP_FORM_TEXT;
    if (doc->simple.count || doc->titled.count) {
      slot->view.type = CAI_MCP_FORM_SELECT;
      rc = read_choices(slot, &doc->simple, &doc->titled, error);
    }
    if ((doc->has_min_length && doc->min_length < 0) ||
        (doc->has_max_length && doc->max_length < doc->min_length))
      rc = issue(error, "Invalid MCP form text length");
    if (rc == CAI_OK && doc->format != NULL &&
        strcmp(doc->format, "email") != 0 && strcmp(doc->format, "uri") != 0 &&
        strcmp(doc->format, "date") != 0 &&
        strcmp(doc->format, "date-time") != 0)
      rc = issue(error, "Unsupported MCP form text format");
    if (rc == CAI_OK && doc->pattern != NULL) {
      if (strlen(doc->pattern) > 256U ||
          regcomp(&slot->pattern, doc->pattern, REG_EXTENDED | REG_NOSUB) != 0)
        rc = issue(error, "Unsupported MCP form pattern");
      else
        slot->pattern_ready = 1;
    }
  } else if (strcmp(doc->type, "boolean") == 0) {
    slot->view.type = CAI_MCP_FORM_BOOLEAN;
  } else if (strcmp(doc->type, "number") == 0 ||
             strcmp(doc->type, "integer") == 0) {
    slot->view.type =
        doc->type[0] == 'i' ? CAI_MCP_FORM_INTEGER : CAI_MCP_FORM_NUMBER;
    if (doc->has_minimum && doc->has_maximum && doc->minimum > doc->maximum)
      rc = issue(error, "Invalid MCP form numeric range");
  } else if (strcmp(doc->type, "array") == 0 &&
             (doc->items.type == NULL ||
              strcmp(doc->items.type, "string") == 0)) {
    slot->view.type = CAI_MCP_FORM_MULTI_SELECT;
    if ((doc->has_min_items && doc->min_items < 0) ||
        (doc->has_max_items && doc->max_items < doc->min_items))
      rc = issue(error, "Invalid MCP form selection range");
    else
      rc = read_choices(slot, &doc->items.simple, &doc->items.titled, error);
  } else {
    rc = issue(error, "Unsupported MCP form field type");
  }
  if (rc == CAI_OK && doc->initial.kind != LONEJSON_JSON_VALUE_NULL)
    rc = field_value(slot, &doc->initial, 1, error);
  return rc;
}

int cai_mcp_form_schema_open(const lonejson_spooled *json,
                             cai_mcp_form_schema **out, cai_error *error) {
  cai_mcp_form_schema *form;
  schema_doc doc;
  lonejson_spooled cursor, properties;
  lonejson_error json_error;
  size_t i, j;
  int rc = CAI_OK;
  if (out == NULL)
    return issue(error, "MCP form schema output is required");
  *out = NULL;
  if (json == NULL || json->size_fn == NULL || json->size_fn(json) == 0U ||
      json->size_fn(json) > 1024U * 1024U)
    return issue(error, "Invalid MCP form schema size");
  form = calloc(1U, sizeof(*form));
  if (form == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate MCP form schema");
  memset(&doc, 0, sizeof(doc));
  memset(&properties, 0, sizeof(properties));
  cursor = *json;
  lonejson_error_init(&json_error);
  if (cursor.rewind(&cursor, &json_error) != LONEJSON_STATUS_OK ||
      CAI_LJ->parse_reader(CAI_LJ, &schema_map, &doc, cai_mcp_member_read,
                           &cursor, &json_error) != LONEJSON_STATUS_OK ||
      strcmp(doc.type, "object") != 0)
    rc = issue(error, "MCP form requires a flat object schema");
  if (rc == CAI_OK && doc.properties.kind != LONEJSON_JSON_VALUE_NULL) {
    rc = cai_mcp_member_spool(&doc.properties, &properties, error);
    if (rc == CAI_OK)
      rc = cai_mcp_members_open(&properties, FORM_FIELD_LIMIT,
                                &form->properties, error);
  }
  if (rc == CAI_OK && form->properties.count != 0U) {
    form->slots = calloc(form->properties.count, sizeof(*form->slots));
    if (form->slots == NULL)
      rc = cai_set_error(error, CAI_ERR_NOMEM, "allocate MCP form fields");
    else
      form->count = form->properties.count;
  }
  for (i = 0U; rc == CAI_OK && i < form->count; i++)
    rc = read_field(&form->slots[i], &form->properties.entries[i], error);
  for (i = 0U; rc == CAI_OK && i < doc.required.count; i++) {
    for (j = 0U; j < form->count; j++)
      if (strcmp(form->slots[j].view.name, doc.required.items[i]) == 0)
        break;
    if (j == form->count || form->slots[j].view.required)
      rc = issue(error, "Invalid required field in MCP form schema");
    else
      form->slots[j].view.required = 1;
  }
  CAI_LJ->cleanup(CAI_LJ, &schema_map, &doc, NULL);
  if (properties.cleanup != NULL)
    properties.cleanup(&properties);
  if (rc == CAI_OK)
    *out = form;
  else
    cai_mcp_form_schema_close(form);
  return rc;
}

size_t cai_mcp_form_schema_count(const cai_mcp_form_schema *form) {
  return form != NULL ? form->count : 0U;
}

const cai_mcp_form_field *
cai_mcp_form_schema_at(const cai_mcp_form_schema *form, size_t index) {
  return form != NULL && index < form->count ? &form->slots[index].view : NULL;
}

int cai_mcp_form_schema_validate(const cai_mcp_form_schema *form,
                                 const lonejson_spooled *content,
                                 unsigned int *invalid_field,
                                 cai_error *error) {
  cai_mcp_members members;
  size_t i, n = 0U;
  int rc;
  if (invalid_field != NULL)
    *invalid_field = 0U;
  if (form == NULL)
    return issue(error, "MCP form schema is required");
  rc = cai_mcp_members_open(content, FORM_FIELD_LIMIT, &members, error);
  if (rc != CAI_OK)
    return rc;
  for (i = 0U; rc == CAI_OK && i < form->count; i++) {
    form_slot *slot = &form->slots[i];
    const lonejson_json_value *raw =
        cai_mcp_member_get(&members, slot->view.name);
    if (raw != NULL) {
      ++n;
      rc = field_value(slot, raw, 0, error);
    } else if (slot->view.required) {
      rc = issue(error, "Complete this required field");
    }
    if (rc != CAI_OK && invalid_field != NULL)
      *invalid_field = (unsigned int)(i + 1U);
  }
  if (rc == CAI_OK && n != members.count)
    rc = issue(error, "Form response contains an unknown field");
  cai_mcp_members_close(&members);
  return rc;
}

void cai_mcp_form_schema_close(cai_mcp_form_schema *form) {
  size_t i;
  if (form == NULL)
    return;
  for (i = 0U; i < form->count; i++) {
    form_slot *slot = &form->slots[i];
    if (slot->pattern_ready)
      regfree(&slot->pattern);
    CAI_LJ->cleanup(CAI_LJ, &property_map, &slot->doc, NULL);
    cai_free_mem(NULL, slot->initial);
    free(slot->default_options);
    free(slot->options);
  }
  free(form->slots);
  cai_mcp_members_close(&form->properties);
  free(form);
}
