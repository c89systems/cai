#include "form_ui.h"
#include "app_internal.h"
#include "batch.h"
#include "error.h"
#include "options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct field_storage {
  char id[16];
  sl_form_option_t options[SL_FORM_OPTIONS_MAX];
  char option_ids[SL_FORM_OPTIONS_MAX][16];
  char initial[SL_FORM_OPTIONS_MAX * 16U];
} field_storage;

struct cai_cli_ui_form {
  cai_cli_ui_form *next;
  cai_cli_forms *owner;
  cai_protocol_header header;
  cai_cli_form_packet packet;
  cai_mcp_form_schema *schema;
  sl_form_request_t request;
  sl_form_field_t fields[SL_FORM_FIELDS_MAX];
  field_storage storage[SL_FORM_FIELDS_MAX];
  sl_form_t *native;
  char id[32];
  char *preview;
  int sending;
};

static void close_form(cai_cli_ui_form *form) {
  sl_form_close(form->native);
  cai_mcp_form_schema_close(form->schema);
  cai_cli_form_packet_close(&form->packet);
  free(form->preview);
  free(form);
}

void cai_cli_forms_clear(cai_cli_forms *forms) {
  while (forms->pending != NULL) {
    cai_cli_ui_form *form = forms->pending;
    forms->pending = form->next;
    close_form(form);
  }
  cai_cli_form_document_clear(&forms->incoming);
  memset(forms, 0, sizeof(*forms));
}

static const char *initial_selection(field_storage *storage,
                                     const cai_mcp_form_field *field) {
  size_t i, offset = 0U;
  for (i = 0U; i < field->default_option_count; i++) {
    const char *id = storage->options[field->default_options[i]].id;
    if (i != 0U)
      storage->initial[offset++] = '\n';
    memcpy(storage->initial + offset, id, strlen(id));
    offset += strlen(id);
  }
  storage->initial[offset] = '\0';
  return offset != 0U ? storage->initial : NULL;
}

static const sl_form_action_t confirmation_choices[] = {
    {"decline", "No", SL_FORM_DECLINE}, {"accept", "Yes", SL_FORM_COLLECT}};

static void confirmation_actions(sl_form_request_t *request) {
  request->actions = confirmation_choices;
  request->action_count =
      sizeof(confirmation_choices) / sizeof(*confirmation_choices);
}

static int build_request(cai_cli_ui_form *form, cai_error *error) {
  static const sl_form_action_t url_choices[] = {
      {"accept", "Continue", SL_FORM_COLLECT},
      {"decline", "Decline", SL_FORM_DECLINE},
      {"cancel", "Cancel", SL_FORM_CANCEL}};
  cai_cli_form_packet *packet = &form->packet;
  size_t count, i;
  int rc = CAI_OK;
  if (packet->source == NULL || packet->message == NULL || packet->has_action ||
      ((packet->url == NULL) != (packet->url_host == NULL)))
    return cai_cli_error(error, CAI_ERR_PROTOCOL,
                         "invalid workspace form preview");
  if (packet->data.size_fn(&packet->data) != 0U)
    rc = cai_mcp_form_schema_open(&packet->data, &form->schema, error);
  if (rc != CAI_OK)
    return rc;
  count = cai_mcp_form_schema_count(form->schema);
  if (count > SL_FORM_FIELDS_MAX)
    return cai_cli_error(error, CAI_ERR_LIMIT,
                         "too many fields for a Softline form");
  snprintf(form->id, sizeof(form->id), "mcp-%llu",
           (unsigned long long)form->header.request);
  form->request.id = form->id;
  form->request.source = packet->source;
  form->request.message = packet->message;
  if (packet->confirmation) {
    if (count != 0U || packet->url != NULL)
      return cai_cli_error(error, CAI_ERR_PROTOCOL,
                           "invalid workspace confirmation");
    confirmation_actions(&form->request);
  }
  if (packet->url != NULL) {
    size_t length = strlen(packet->message) + strlen(packet->url_host) +
                    strlen(packet->url) + 128U;
    if (length > SL_FORM_MESSAGE_MAX)
      return cai_cli_error(error, CAI_ERR_LIMIT,
                           "MCP destination preview is too large");
    form->preview = malloc(length);
    if (form->preview == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM,
                           "allocate MCP destination preview");
    snprintf(
        form->preview, length,
        "%s\n\nDestination: %s\n%s\n\nOpen this address, then choose Continue.",
        packet->message, packet->url_host, packet->url);
    form->request.message = form->preview;
    form->request.actions = url_choices;
    form->request.action_count = sizeof(url_choices) / sizeof(*url_choices);
  }
  form->request.fields = form->fields;
  form->request.field_count = count;
  for (i = 0U; i < count; i++) {
    static const sl_form_type_t softline_types[] = {
        SL_FORM_TEXT,    SL_FORM_NUMBER, SL_FORM_INTEGER,
        SL_FORM_BOOLEAN, SL_FORM_SELECT, SL_FORM_MULTI_SELECT};
    const cai_mcp_form_field *field = cai_mcp_form_schema_at(form->schema, i);
    field_storage *storage = &form->storage[i];
    sl_form_field_t *view = &form->fields[i];
    size_t j;
    if (field->option_count > SL_FORM_OPTIONS_MAX)
      return cai_cli_error(error, CAI_ERR_LIMIT,
                           "too many options for a Softline field");
    snprintf(storage->id, sizeof(storage->id), "f%u", (unsigned int)i);
    view->id = storage->id;
    view->label = field->title;
    view->type = softline_types[field->type];
    view->required = field->required;
    view->options = field->option_count != 0U ? storage->options : NULL;
    view->option_count = field->option_count;
    for (j = 0U; j < field->option_count; j++) {
      snprintf(storage->option_ids[j], sizeof(storage->option_ids[j]), "o%u",
               (unsigned int)j);
      storage->options[j].id = storage->option_ids[j];
      storage->options[j].label =
          *field->options[j].title ? field->options[j].title : "(empty)";
    }
    view->initial = initial_selection(storage, field);
    if (view->initial == NULL && field->default_text != NULL &&
        *field->default_text)
      view->initial = field->default_text;
  }
  return CAI_OK;
}

typedef struct startup_provider_form {
  sl_t *editor;
  int accepted;
} startup_provider_form;

static int startup_provider_answer(void *context,
                                   const sl_form_result_t *result) {
  startup_provider_form *form = context;
  form->accepted = strcmp(result->action, "accept") == 0;
  return sl_suspend(form->editor);
}

int cai_cli_confirm_startup_provider(const cai_cli_options *options,
                                     cai_cli_provider_approval *approval,
                                     int *proceed, cai_error *error) {
  startup_provider_form form = {0};
  sl_form_request_t request = {0};
  sl_form_t *native = NULL;
  char message[640], *line;
  int rc = SL_OK;
  memset(approval, 0, sizeof(*approval));
  *proceed = 1;
  if (!options->activate_provider)
    return CAI_OK;
  if (cai_cli_batch_mode(options) || !isatty(STDIN_FILENO) ||
      !isatty(STDOUT_FILENO)) {
    if (!options->force)
      return cai_cli_error(
          error, CAI_ERR_INVALID,
          "Provider change requires terminal approval or --yes");
  } else {
    snprintf(message, sizeof(message), "Switch from %s to %s?\n\n%s",
             options->activation_source, options->provider,
             CAI_CLI_PROVIDER_TRADEOFF);
    form.editor = sl_create();
    if (form.editor == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM,
                           "open provider confirmation editor");
    request.id = "startup-provider";
    request.source = "Change provider";
    request.message = message;
    confirmation_actions(&request);
    rc = sl_form_open(form.editor, &request, startup_provider_answer, NULL,
                      &form, &native);
    if (rc == SL_OK) {
      line = sl_readline(form.editor, "Alt+A to review provider change");
      sl_free_string(form.editor, line);
      if (sl_last_readline_status(form.editor) == SL_READLINE_ERROR)
        rc = SL_ERROR_IO;
    }
    sl_form_close(native);
    sl_destroy(form.editor);
    if (rc != SL_OK)
      return cai_cli_error(error, CAI_ERR_TRANSPORT,
                           "show startup provider confirmation");
    if (!form.accepted) {
      *proceed = 0;
      return CAI_OK;
    }
  }
  strcpy(approval->session, options->activation_session);
  snprintf(approval->source, sizeof(approval->source), "%s",
           options->activation_source);
  snprintf(approval->target, sizeof(approval->target), "%s", options->provider);
  return CAI_OK;
}

static lonejson_status write_option(lonejson_writer *writer,
                                    const cai_mcp_form_field *field,
                                    const sl_form_field_t *view,
                                    const char *text, size_t length,
                                    lonejson_error *error) {
  size_t i;
  for (i = 0U; i < view->option_count; i++)
    if (strlen(view->options[i].id) == length &&
        memcmp(view->options[i].id, text, length) == 0) {
      const char *value = field->options[i].value;
      return writer->string(writer, value, strlen(value), error);
    }
  return LONEJSON_STATUS_INVALID_ARGUMENT;
}

static lonejson_status write_value(lonejson_writer *writer,
                                   const cai_mcp_form_field *field,
                                   const sl_form_field_t *view,
                                   const char *value, lonejson_error *error) {
  lonejson_status rc;
  switch (view->type) {
  case SL_FORM_TEXT:
    return writer->string(writer, value, strlen(value), error);
  case SL_FORM_NUMBER:
  case SL_FORM_INTEGER:
    return lonejson_writer_number_text(writer, value, strlen(value), error);
  case SL_FORM_BOOLEAN:
    if (strcmp(value, "true") != 0 && strcmp(value, "false") != 0)
      return LONEJSON_STATUS_INVALID_ARGUMENT;
    return writer->bool_fn(writer, strcmp(value, "true") == 0, error);
  case SL_FORM_SELECT:
    return write_option(writer, field, view, value, strlen(value), error);
  default:
    rc = writer->begin_array(writer, error);
    while (rc == LONEJSON_STATUS_OK && *value) {
      size_t length = strcspn(value, "\n");
      rc = write_option(writer, field, view, value, length, error);
      value += length;
      if (*value == '\n')
        ++value;
    }
    return rc == LONEJSON_STATUS_OK ? writer->end_array(writer, error) : rc;
  }
}

static int build_content(cai_cli_ui_form *form, const sl_form_result_t *result,
                         lonejson *runtime, lonejson_spooled *content,
                         cai_error *error) {
  lonejson_writer writer;
  lonejson_error json_error;
  lonejson_status rc;
  size_t i, j;
  lonejson_error_init(&json_error);
  memset(&writer, 0, sizeof(writer));
  rc = lonejson_writer_init_sink(runtime, &writer, cai_cli_form_spool_append,
                                 content, &json_error);
  if (rc == LONEJSON_STATUS_OK)
    rc = writer.begin_object(&writer, &json_error);
  for (i = 0U; rc == LONEJSON_STATUS_OK && i < result->count; i++) {
    for (j = 0U; j < form->request.field_count; j++)
      if (strcmp(result->values[i].field, form->fields[j].id) == 0)
        break;
    if (j == form->request.field_count)
      rc = LONEJSON_STATUS_INVALID_ARGUMENT;
    else {
      const cai_mcp_form_field *field = cai_mcp_form_schema_at(form->schema, j);
      rc = writer.key(&writer, field->name, strlen(field->name), &json_error);
      if (rc == LONEJSON_STATUS_OK)
        rc = write_value(&writer, field, &form->fields[j],
                         result->values[i].text, &json_error);
    }
  }
  if (rc == LONEJSON_STATUS_OK)
    rc = writer.end_object(&writer, &json_error);
  if (writer.cleanup != NULL)
    writer.cleanup(&writer);
  return rc == LONEJSON_STATUS_OK
             ? CAI_OK
             : cai_cli_error(error, CAI_ERR_INVALID,
                             "Invalid operator form values");
}

static int send_answer_frame(void *context, const cai_cli_form_frame *frame,
                             cai_error *error) {
  return cai_cli_app_client_form_write(context, frame, error);
}

static int send_answer(cai_cli_ui_form *form, const sl_form_result_t *result,
                       cai_error *error) {
  cai_mcp_elicitation_action action;
  cai_cli_form_document document;
  lonejson_spooled state = {0};
  lonejson *runtime = NULL;
  lonejson_error json_error;
  int rc = CAI_OK;
  if (strcmp(result->action, "accept") == 0)
    action = CAI_MCP_ELICITATION_ACCEPT;
  else if (strcmp(result->action, "decline") == 0)
    action = CAI_MCP_ELICITATION_DECLINE;
  else if (strcmp(result->action, "cancel") == 0)
    action = CAI_MCP_ELICITATION_CANCEL;
  else
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Unknown operator form action");
  if (action == CAI_MCP_ELICITATION_ACCEPT && form->schema != NULL) {
    lonejson_error_init(&json_error);
    runtime = lonejson_new(NULL, &json_error);
    if (runtime == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM,
                           "Allocate operator form answer");
    runtime->spooled_init(runtime, &state);
    rc = build_content(form, result, runtime, &state, error);
  }
  if (rc == CAI_OK)
    rc = cai_cli_form_answer_json(action, runtime != NULL ? &state : NULL,
                                  &document, error);
  if (runtime != NULL) {
    state.cleanup(&state);
    lonejson_free(runtime);
  }
  if (rc == CAI_OK) {
    rc = cai_cli_form_document_send(send_answer_frame, form->owner->client,
                                    &form->header, CAI_CLI_FORM_ANSWER_BEGIN,
                                    document.data, document.used, error);
    cai_cli_form_document_clear(&document);
  }
  if (rc == CAI_OK && form->owner->wakeup != NULL)
    form->owner->wakeup(form->owner->context);
  return rc;
}

static int display_error(cai_cli_ui_form *form, const char *field,
                         const char *message) {
  if (form->owner->editor != NULL)
    return sl_form_set_error(form->native, field, message);
  return sl_www_form_error(form->owner->web, form->owner->context,
                           form->request.id, field, message);
}

static int submit(cai_cli_ui_form *form, const sl_form_result_t *result) {
  cai_error error;
  int rc;
  if (form->sending)
    return SL_OK;
  cai_error_init(&error);
  rc = send_answer(form, result, &error);
  if (rc == CAI_OK)
    form->sending = 1;
  else
    (void)display_error(form, NULL,
                        error.message != NULL ? error.message
                                              : "Could not submit form");
  cai_error_cleanup(&error);
  return SL_OK;
}

static int native_answer(void *context, const sl_form_result_t *result) {
  cai_cli_ui_form *form = context;
  (void)submit(form, result);
  if (form->packet.confirmation && form->sending)
    return SL_OK;
  /* The owner validates before settling. Keep the editor and its values until
   * it sends DISMISS or a field error. */
  return SL_ERROR_NOT_READY;
}

int cai_cli_forms_browser_answer(cai_cli_forms *forms,
                                 const sl_www_request_t *message) {
  const char *id = sl_www_field(message, "id");
  cai_cli_ui_form *form;
  sl_form_result_t result;
  for (form = forms->pending; id != NULL && form != NULL; form = form->next) {
    if (strcmp(form->id, id) != 0)
      continue;
    if (sl_www_form_result(message, &form->request, &result) != SL_OK)
      return display_error(form, NULL, "Invalid or incomplete form response");
    return submit(form, &result);
  }
  /* Stale tab replies must not settle a different request. */
  return id != NULL ? sl_www_dismiss_form(forms->web, forms->context, id)
                    : SL_OK;
}

static int present(cai_cli_forms *forms, cai_error *error) {
  cai_cli_ui_form *form = calloc(1U, sizeof(*form));
  int rc;
  if (form == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate operator form");
  form->owner = forms;
  form->header = forms->incoming.header;
  rc = cai_cli_form_packet_open(forms->incoming.data, forms->incoming.used,
                                &form->packet, error);
  if (rc == CAI_OK)
    rc = build_request(form, error);
  if (rc == CAI_OK) {
    int status =
        forms->editor != NULL
            ? sl_form_open(forms->editor, &form->request, native_answer, NULL,
                           form, &form->native)
            : sl_www_show_form(forms->web, forms->context, &form->request);
    if (status != SL_OK)
      rc = cai_cli_error(error, CAI_ERR_INVALID,
                         "Could not present operator form");
  }
  if (rc == CAI_OK) {
    form->next = forms->pending;
    forms->pending = form;
  } else {
    sl_form_result_t result = {0};
    result.action = "cancel";
    cai_error_cleanup(error);
    rc = send_answer(form, &result, error);
    close_form(form);
  }
  return rc;
}

static int receive(void *context, const cai_cli_form_frame *frame,
                   cai_error *error) {
  cai_cli_forms *forms = context;
  cai_cli_ui_form **link = &forms->pending;
  int rc;
  if (frame->operation >= CAI_CLI_FORM_SHOW_BEGIN &&
      frame->operation <= CAI_CLI_FORM_SHOW_END) {
    rc = cai_cli_form_document_read(&forms->incoming, frame,
                                    CAI_CLI_FORM_SHOW_BEGIN, error);
    if (rc == CAI_OK && frame->operation == CAI_CLI_FORM_SHOW_END) {
      rc = present(forms, error);
      cai_cli_form_document_clear(&forms->incoming);
    }
    return rc;
  }
  if (frame->operation == CAI_CLI_FORM_DISMISS &&
      forms->incoming.header.request == frame->header.request)
    cai_cli_form_document_clear(&forms->incoming);
  while (*link != NULL && (*link)->header.request != frame->header.request)
    link = &(*link)->next;
  if (*link == NULL)
    return CAI_OK;
  if (frame->operation == CAI_CLI_FORM_DISMISS) {
    cai_cli_ui_form *form = *link;
    if (forms->web != NULL)
      (void)sl_www_dismiss_form(forms->web, forms->context, form->id);
    *link = form->next;
    close_form(form);
  } else if (frame->operation == CAI_CLI_FORM_ERROR) {
    cai_cli_ui_form *form = *link;
    const char *field = NULL;
    char text[1025];
    if (frame->header.sequence != 0U &&
        frame->header.sequence <= form->request.field_count)
      field = form->fields[frame->header.sequence - 1U].id;
    memcpy(text, frame->data, frame->length);
    text[frame->length] = '\0';
    form->sending = 0;
    (void)display_error(form, field, text);
  }
  return CAI_OK;
}

int cai_cli_forms_bind(cai_cli_forms *forms, cai_app_client *client,
                       sl_t *editor, sl_www_write_t web, void *context,
                       void (*wakeup)(void *), cai_error *error) {
  if (forms->client == client && forms->editor == editor)
    return CAI_OK;
  cai_cli_forms_clear(forms);
  forms->client = client;
  forms->editor = editor;
  forms->web = web;
  forms->context = context;
  forms->wakeup = wakeup;
  return cai_cli_app_client_form_subscribe(client, receive, forms, error);
}
