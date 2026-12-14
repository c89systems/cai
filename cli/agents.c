#define _GNU_SOURCE
#include "agents.h"
#include "agent_package.h"
#include "pouch.h"
#include "session_commands.h"
#include "stores.h"
#include <stdlib.h>
#include <string.h>

typedef struct agent_configuration {
  cai_config receiver;
  cai_config *base;
  cai_config *bootstrap, *seed;
  cai_cli_pouch *repository, *selection_repository;
  cai_cli_log *log;
  char *resources, *origin;
  char **requirements;
  size_t requirement_count;
  char name[65], revision[21];
  char provider[16], backend_provider[16];
  char session_id[CAI_AGENT_SESSION_ID_MAX];
  int select_provider;
} agent_configuration;

int cai_cli_agent_bootstrap_field(const char *section, const char *key) {
  if (strcmp(section, "env") == 0 && strncmp(key, "LOG_", 4U) == 0)
    return 1;
  if (strcmp(section, "ui") == 0 && strcmp(key, "temporary") == 0)
    return 1;
  if (strcmp(section, "runtime") == 0 &&
      (strcmp(key, "workspace_directory") == 0 ||
       strcmp(key, "session_scope") == 0 || strcmp(key, "session_id") == 0 ||
       strcmp(key, "resume_latest") == 0 ||
       strcmp(key, "resume_session_id") == 0 ||
       strcmp(key, "record_transcript") == 0 ||
       strcmp(key, "disable_default_session_store") == 0))
    return 1;
  if (strncmp(section, "store.", 6U) == 0 || strcmp(section, "server") == 0)
    return 1;
  if (strcmp(section, "storage") == 0)
    return strcmp(key, "conversation_retention_days") != 0;
  if (strcmp(section, "paths") != 0)
    return 0;
  return strcmp(key, "home_dir") == 0 || strcmp(key, "state_dir") == 0 ||
         strcmp(key, "cache_dir") == 0 || strcmp(key, "data_dir") == 0 ||
         strcmp(key, "runtime_dir") == 0 || strcmp(key, "config_dir") == 0 ||
         strcmp(key, "directory") == 0 || strcmp(key, "log_dir") == 0 ||
         strcmp(key, "clipboard_dir") == 0 || strcmp(key, "export_dir") == 0;
}

static void configuration_close(cai_config *self) {
  agent_configuration *owned = (agent_configuration *)self;
  size_t i;
  if (owned->repository != NULL) {
    cai_cli_pouch_close(owned->repository);
    free(owned->repository);
  }
  if (owned->selection_repository != NULL) {
    cai_cli_pouch_close(owned->selection_repository);
    free(owned->selection_repository);
  }
  cai_config_close(owned->base);
  cai_config_close(owned->bootstrap);
  cai_config_close(owned->seed);
  free(owned->resources);
  free(owned->origin);
  for (i = 0U; i < owned->requirement_count; ++i)
    free(owned->requirements[i]);
  free(owned->requirements);
  (void)cai_cli_log_release(owned->log);
  free(owned);
}

int cai_cli_agent_configuration_identity(cai_config *configuration,
                                         char name[65], char revision[21]) {
  name[0] = revision[0] = '\0';
  if (configuration != NULL && configuration->close == configuration_close) {
    agent_configuration *owned = (agent_configuration *)configuration;
    strcpy(name, owned->name);
    strcpy(revision, owned->revision);
    return 1;
  }
  return 0;
}
const char *cai_cli_agent_configuration_provider(const cai_config *config,
                                                 int *selected,
                                                 const char **backend,
                                                 const char **session_id) {
  const agent_configuration *owned = (const agent_configuration *)config;
  *selected = 0;
  *backend = NULL;
  *session_id = NULL;
  if (config == NULL || config->close != configuration_close)
    return NULL;
  *selected = owned->select_provider;
  if (owned->session_id[0] != '\0') {
    *backend = owned->backend_provider;
    *session_id = owned->session_id;
  }
  return owned->provider[0] != '\0' ? owned->provider : NULL;
}

void cai_cli_agent_configuration_select_provider(cai_config *config,
                                                 const char *provider) {
  agent_configuration *owned = (agent_configuration *)config;
  strcpy(owned->provider, provider);
  owned->select_provider = 1;
}
const char *
cai_cli_agent_configuration_bootstrap_origin(const cai_config *configuration) {
  if (configuration != NULL && configuration->close == configuration_close)
    return cai_config_origin(
        ((const agent_configuration *)configuration)->bootstrap);
  return cai_config_origin(configuration);
}

int cai_cli_agent_configuration_requirement(const cai_config *configuration,
                                            const char *section,
                                            const char *key) {
  const agent_configuration *owned;
  size_t i, n = strlen(section);
  if (configuration == NULL || configuration->close != configuration_close ||
      cai_cli_agent_bootstrap_field(section, key))
    return 1;
  owned = (const agent_configuration *)configuration;
  for (i = 0U; i < owned->requirement_count; ++i)
    if (strncmp(owned->requirements[i], section, n) == 0 &&
        owned->requirements[i][n] == '.' &&
        strcmp(owned->requirements[i] + n + 1U, key) == 0)
      return 1;
  return 0;
}

int cai_cli_agent_configuration_select(cai_config *configuration,
                                       const char *name,
                                       const cai_cli_options *options,
                                       const cai_app_config *application,
                                       const cai_config_context *startup,
                                       cai_config **out, cai_error *error) {
  agent_configuration *owned;
  cai_cli_options selected = *options;
  *out = NULL;
  if (configuration == NULL || configuration->close != configuration_close)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "stored agent bootstrap is unavailable");
  owned = (agent_configuration *)configuration;
  selected.agent_use = name;
  return cai_cli_agent_configuration(owned->bootstrap, owned->seed, &selected,
                                     application, startup, out, error);
}

/** Resolve only the small session header. Context restoration remains the
 * runtime's single read, and registry/session stores may be independent. */
static int selected_name(cai_config *bootstrap, const cai_cli_options *options,
                         pslog_logger *logger, agent_configuration *owned,
                         cai_cli_pouch **retained, cai_error *error) {
  cai_cli_pouch *sessions = NULL;
  cai_cli_session *session = NULL;
  cai_cli_options *store = NULL;
  char *workspace = NULL;
  char id[CAI_AGENT_SESSION_ID_MAX];
  const char *selector =
      options->export_id != NULL ? options->export_id : options->resume_id;
  int rc, present = 0;
  *retained = NULL;
  if (options->agent_use != NULL) {
    rc = cai_cli_agent_name(options->agent_use, owned->name, error);
    if (rc != CAI_OK || !options->provider_explicit ||
        cai_cli_options_login_utility(options))
      return rc;
  } else
    strcpy(owned->name, "default");
  if (options->new_session || options->temporary || options->review ||
      options->review_and_fix ||
      (cai_cli_options_utility(options) && options->export_id == NULL &&
       !cai_cli_options_login_utility(options)))
    return CAI_OK;
  sessions = calloc(1U, sizeof(*sessions));
  session = calloc(1U, sizeof(*session));
  store = calloc(1U, sizeof(*store));
  workspace =
      realpath(options->directory != NULL ? options->directory
                                          : cai_config_directory(bootstrap),
               NULL);
  rc = sessions != NULL && session != NULL && store != NULL && workspace != NULL
           ? CAI_OK
           : cai_cli_error(error, CAI_ERR_NOMEM,
                           "allocate session agent selection");
  if (rc == CAI_OK)
    rc = cai_cli_store_options(bootstrap, options, options->sessions_store,
                               store, error);
  if (rc == CAI_OK)
    rc = cai_cli_pouch_store_present(store, &present, error);
  if (rc == CAI_OK && !present) {
    if (selector != NULL)
      rc =
          cai_cli_error(error, CAI_ERR_INVALID, "session store does not exist");
    goto done;
  }
  if (rc == CAI_OK)
    rc = cai_cli_pouch_open_options(sessions, store, logger, error);
  if (rc == CAI_OK && selector != NULL)
    rc = cai_cli_session_select(sessions, workspace, selector, id, error);
  if (rc == CAI_OK)
    rc =
        selector != NULL
            ? cai_cli_pouch_selected_session(sessions, id, session, error)
            : cai_cli_pouch_latest_session(sessions, workspace, session, error);
  if (rc == CAI_OK && options->agent_use == NULL &&
      session->agent_name[0] != '\0')
    rc = cai_cli_agent_name(session->agent_name, owned->name, error);
  if (rc == CAI_OK && session->id[0] != '\0' &&
      (options->agent_use == NULL ||
       strcmp(session->agent_name, owned->name) == 0)) {
    strcpy(owned->session_id, session->id);
    strcpy(owned->provider, session->provider);
    if (cai_cli_provider_match(session->backend_provider,
                               strlen(session->backend_provider)) != NULL)
      strcpy(owned->backend_provider, session->backend_provider);
  }
done:
  /* Keep a metadata lookup's shared client alive until the owner opens its
   * session store. Separate registry/history roots must not reopen history. */
  if (rc == CAI_OK && !cai_cli_options_login_utility(options) &&
      sessions != NULL && sessions->sessions != NULL) {
    *retained = sessions;
    sessions = NULL;
  }
  if (sessions != NULL)
    cai_cli_pouch_close(sessions);
  free(sessions);
  free(session);
  free(store);
  free(workspace);
  return rc;
}

cai_cli_log *cai_cli_agent_configuration_log(cai_config *configuration,
                                             int interactive) {
  if (configuration != NULL && configuration->close == configuration_close) {
    agent_configuration *owned = (agent_configuration *)configuration;
    if (owned->log != NULL && owned->log->initialized) {
      pthread_mutex_lock(&owned->log->lock);
      owned->log->interactive = interactive;
      pthread_mutex_unlock(&owned->log->lock);
    }
    return owned->log != NULL ? cai_cli_log_retain(owned->log->logger) : NULL;
  }
  return NULL;
}

int cai_cli_agent_configuration_has_login(cai_config *configuration,
                                          const char *agent, const char *key,
                                          int *present, cai_error *error) {
  agent_configuration *owned = (agent_configuration *)configuration;
  cai_cli_agent_auth auth;
  cai_source *source = NULL;
  int rc;
  *present = 0;
  if (configuration == NULL || configuration->close != configuration_close ||
      owned->repository == NULL)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "stored agent repository is unavailable");
  rc = cai_cli_agent_auth_init(&auth, owned->repository, agent, error);
  if (rc == CAI_OK)
    rc = auth.storage.load(auth.storage.context, key, &source, error);
  if (rc == CAI_OK)
    *present = source != NULL;
  cai_source_close(source);
  return rc;
}

void cai_cli_agent_configuration_detach(cai_config *configuration) {
  if (configuration != NULL && configuration->close == configuration_close) {
    agent_configuration *owned = (agent_configuration *)configuration;
    if (owned->repository != NULL) {
      cai_cli_pouch_close(owned->repository);
      free(owned->repository);
      owned->repository = NULL;
    }
    if (owned->selection_repository != NULL) {
      cai_cli_pouch_close(owned->selection_repository);
      free(owned->selection_repository);
      owned->selection_repository = NULL;
    }
    (void)cai_cli_log_release(owned->log);
    owned->log = NULL;
  }
}

typedef struct configuration_writer {
  cai_sink *sink;
  const cai_config *config;
  int secrets, additions;
  const char *section;
  const char *known;
} configuration_writer;

static int write_text(cai_sink *sink, const char *text, cai_error *error) {
  return cai_sink_write(sink, text, strlen(text), error);
}

static int write_section(cai_sink *sink, const char *section,
                         cai_error *error) {
  int rc = write_text(sink, "[", error);
  if (rc == CAI_OK)
    rc = write_text(sink, section, error);
  if (rc == CAI_OK)
    rc = write_text(sink, "]\n", error);
  return rc;
}

static int write_values(cai_sink *sink, const char *key,
                        const char *const *values, size_t count, int commented,
                        cai_error *error) {
  size_t i;
  int rc = CAI_OK;
  /* Escaping can expand a valid decoded value beyond the decoder's 1 MiB
   * line contract. Reject before publishing an attachment we cannot reload. */
  for (i = 0U; i < count; ++i) {
    const unsigned char *p = (const unsigned char *)values[i];
    size_t encoded = strlen(key) + 6U;
    for (; *p != '\0'; ++p) {
      encoded +=
          *p == '\n' || *p == '\r' || *p == '\t' || *p == '\\' || *p == '"'
              ? 2U
              : 1U;
      if (encoded > 1024U * 1024U)
        return cai_cli_error(error, CAI_ERR_LIMIT,
                             "stored agent setting exceeds encoded INI line "
                             "limit");
    }
  }
  for (i = 0U; i < count && rc == CAI_OK; ++i) {
    const char *p = values[i];
    if (commented)
      rc = write_text(sink, "# ", error);
    if (rc == CAI_OK)
      rc = write_text(sink, key, error);
    if (rc == CAI_OK)
      rc = write_text(sink, " = \"", error);
    while (*p != '\0' && rc == CAI_OK) {
      const char *begin = p;
      const char *escape;
      while (*p != '\0' && *p != '\n' && *p != '\r' && *p != '\t' &&
             *p != '\\' && *p != '"')
        ++p;
      if (p != begin)
        rc = cai_sink_write(sink, begin, (size_t)(p - begin), error);
      if (*p == '\0' || rc != CAI_OK)
        break;
      escape = *p == '\n'   ? "\\n"
               : *p == '\r' ? "\\r"
               : *p == '\t' ? "\\t"
               : *p == '\\' ? "\\\\"
               : *p == '"'  ? "\\\""
                            : NULL;
      rc = write_text(sink, escape, error);
      ++p;
    }
    if (rc == CAI_OK)
      rc = write_text(sink, "\"\n", error);
  }
  return rc;
}

/** Named instances preserve their explicit settings in the source template. */
static int write_entry(void *context, const char *section, const char *key,
                       const cai_config_field *field, const char *const *values,
                       size_t count, cai_error *error) {
  configuration_writer *writer = context;
  const char *blank = "";
  (void)field;
  if (strcmp(section, writer->section) != 0 ||
      cai_cli_agent_bootstrap_field(section, key))
    return CAI_OK;
  if (!writer->secrets &&
      cai_config_is_credential(writer->config, section, key))
    return write_values(writer->sink, key, &blank, 1U, 1, error);
  return write_values(writer->sink, key, values, count, 0, error);
}

static int field_identity(const cai_config_field *field, char **out,
                          cai_error *error) {
  return asprintf(out, "\n%s/%s\n", field->section, field->key) >= 0
             ? CAI_OK
             : cai_cli_error(error, CAI_ERR_NOMEM,
                             "allocate agent setting identity");
}

/* The first saved-editor format had no schema stamp. Its template already
 * offered these fields, even if the user later removed their comments. */
static const char *const first_editor_schema[] = {
#include "agent_edit_schema_v1.inc"
};

static int known_field(const char *known, const char *id) {
  size_t i;
  if (known != NULL)
    return strstr(known, id) != NULL;
  for (i = 0U; i < sizeof(first_editor_schema) / sizeof(first_editor_schema[0]);
       ++i)
    if (strcmp(first_editor_schema[i], id) == 0)
      return 1;
  return 0;
}

static int write_documented_section(cai_config *config, size_t first,
                                    const char *name, int editing,
                                    configuration_writer *writer,
                                    cai_error *error) {
  const char *section = cai_config_field_at(config, first)->section;
  size_t length = strlen(section), i;
  int named = length > 2U && strcmp(section + length - 2U, ".*") == 0;
  int heading = 0, rc = CAI_OK;
  for (i = first; rc == CAI_OK && i < cai_config_field_count(config); ++i) {
    const cai_config_field *field = cai_config_field_at(config, i);
    const char *const *values = NULL;
    const char *value, *description = field->description;
    size_t count = 0U;
    if (strcmp(field->section, section) != 0 ||
        cai_cli_agent_bootstrap_field(section, field->key))
      continue;
    if (writer->additions) {
      char *id = NULL;
      int known;
      rc = field_identity(field, &id, error);
      if (rc != CAI_OK)
        break;
      known = known_field(writer->known, id);
      free(id);
      if (known || cai_config_get(config, section, field->key) != NULL ||
          (strcmp(section, "agent") == 0 && strcmp(field->key, "name") == 0))
        continue;
    }
    if (!heading && section[0] != '\0') {
      if (named) {
        rc = write_text(writer->sink, "\n## Name each server section.\n# [",
                        error);
        if (rc == CAI_OK)
          rc = cai_sink_write(writer->sink, section, length - 1U, error);
        if (rc == CAI_OK)
          rc = write_text(writer->sink, "example]\n", error);
      } else {
        rc = write_text(writer->sink, "\n", error);
        if (rc == CAI_OK)
          rc = write_section(writer->sink, section, error);
      }
      heading = 1;
    }
    if (strcmp(section, "agent") == 0 && strcmp(field->key, "name") == 0) {
      description = editing ? "Stored agent name. Keep this name when editing."
                            : "Agent name for --make. Empty uses the source "
                              "directory basename.";
      value = name;
      values = &value;
      count = 1U;
    } else if (writer->secrets || (field->flags & CAI_CONFIG_SECRET) == 0U) {
      values = cai_config_get_list(config, section, field->key, &count);
    }
    if (rc == CAI_OK && description != NULL) {
      rc = write_text(writer->sink, "## ", error);
      if (rc == CAI_OK)
        rc = write_text(writer->sink, description, error);
      if (rc == CAI_OK)
        rc = write_text(writer->sink, "\n", error);
    }
    if (rc != CAI_OK)
      break;
    if (count != 0U) {
      rc = write_values(writer->sink, field->key, values, count, 0, error);
    } else if (field->default_value != NULL &&
               (field->flags & CAI_CONFIG_SECRET) == 0U &&
               field->type != CAI_CONFIG_STRING &&
               field->type != CAI_CONFIG_STRINGS) {
      rc = write_text(writer->sink, "# ", error);
      if (rc == CAI_OK)
        rc = write_text(writer->sink, field->key, error);
      if (rc == CAI_OK)
        rc = write_text(writer->sink, " = ", error);
      if (rc == CAI_OK)
        rc = write_text(writer->sink, field->default_value, error);
      if (rc == CAI_OK)
        rc = write_text(writer->sink, "\n", error);
    } else {
      value = field->default_value;
      if (value == NULL || (field->flags & CAI_CONFIG_SECRET) != 0U)
        value = "";
      rc = write_values(writer->sink, field->key, &value, 1U, 1, error);
    }
  }
  return rc;
}

static int write_template_fields(cai_config *config, const char *name,
                                 int editing, int globals,
                                 configuration_writer *writer,
                                 cai_error *error) {
  size_t i, j, field_count = cai_config_field_count(config);
  int rc = CAI_OK;
  for (i = 0U; rc == CAI_OK && i < field_count; ++i) {
    const char *section = cai_config_field_at(config, i)->section;
    if ((section[0] == '\0') != globals)
      continue;
    for (j = 0U; j < i; ++j)
      if (strcmp(section, cai_config_field_at(config, j)->section) == 0)
        break;
    if (j == i)
      rc = write_documented_section(config, i, name, editing, writer, error);
  }
  return rc;
}

static int write_documented_configuration(cai_config *config, const char *name,
                                          int editing,
                                          configuration_writer *writer,
                                          cai_error *error) {
  size_t i, j;
  size_t section_count = cai_config_section_count(config);
  size_t field_count = cai_config_field_count(config);
  int rc = write_text(writer->sink,
                      "## Agent configuration. Uncomment a default to set "
                      "it explicitly.\n",
                      error);
  /* Global settings must precede every section. */
  if (rc == CAI_OK)
    rc = write_template_fields(config, name, editing, 1, writer, error);
  if (rc == CAI_OK)
    rc = write_template_fields(config, name, editing, 0, writer, error);
  /* The schema lists wildcard sections once. Preserve the actual named
   * instances and the literal environment assignments separately. */
  for (i = 0U; rc == CAI_OK && i < section_count; ++i) {
    const char *section = cai_config_section_at(config, i);
    for (j = 0U; j < field_count; ++j)
      if (strcmp(section, cai_config_field_at(config, j)->section) == 0)
        break;
    if (j != field_count || strncmp(section, "store.", 6U) == 0)
      continue;
    writer->section = section;
    rc = write_text(writer->sink, "\n", error);
    if (rc == CAI_OK)
      rc = write_section(writer->sink, section, error);
    if (rc == CAI_OK)
      rc = cai_config_visit(config, write_entry, writer, error);
  }
  return rc;
}

int cai_cli_agent_configuration_export(cai_config *config, const char *name,
                                       int include_credentials, int editing,
                                       cai_sink *sink, cai_error *error) {
  configuration_writer writer = {0};
  writer.sink = sink;
  writer.config = config;
  writer.secrets = include_credentials;
  return write_documented_configuration(config, name, editing, &writer, error);
}

int cai_cli_agent_configuration_additions(cai_config *config, const char *known,
                                          int globals, cai_sink *sink,
                                          cai_error *error) {
  configuration_writer writer = {0};
  writer.sink = sink;
  writer.additions = 1;
  writer.known = known;
  return write_template_fields(config, NULL, 1, globals, &writer, error);
}

static int copy_host(void *context, const char *section, const char *key,
                     const cai_config_field *field, const char *const *values,
                     size_t count, cai_error *error) {
  size_t i;
  (void)field;
  if (!cai_cli_agent_bootstrap_field(section, key))
    return CAI_OK;
  for (i = 0U; i < count; ++i) {
    int rc = cai_config_set(context, section, key, values[i], error);
    if (rc != CAI_OK)
      return rc;
  }
  return CAI_OK;
}

static int validate_agent(void *context, const char *section, const char *key,
                          const cai_config_field *field,
                          const char *const *values, size_t count,
                          cai_error *error) {
  (void)context;
  (void)field;
  (void)values;
  (void)count;
  return cai_cli_agent_bootstrap_field(section, key)
             ? cai_cli_error(error, CAI_ERR_INVALID,
                             "stored agent contains host bootstrap settings")
             : CAI_OK;
}

static size_t empty_read(void *context, void *bytes, size_t count,
                         cai_error *error) {
  (void)context;
  (void)bytes;
  (void)count;
  (void)error;
  return 0U;
}

int cai_cli_agent_bootstrap_configuration(const cai_config *bootstrap,
                                          const cai_config_context *startup,
                                          cai_config **out, cai_error *error) {
  cai_config_context context = {0};
  cai_source_callbacks callbacks = {0};
  cai_config_field *fields;
  cai_source *origin = NULL;
  size_t i, count = cai_config_field_count(bootstrap);
  int rc;
  *out = NULL;
  fields = calloc(count, sizeof(*fields));
  if (fields == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate bootstrap schema");
  for (i = 0U; i < count; ++i)
    fields[i] = *cai_config_field_at(bootstrap, i);
  context.directory = cai_config_directory(bootstrap);
  context.environment = startup != NULL ? startup->environment : NULL;
  rc = cai_config_open_schema(fields, count, &context, out, error);
  free(fields);
  /* Establish the diagnostic/source identity without rereading a file. All
   * copied host paths have already resolved against the original source. */
  if (rc == CAI_OK && cai_config_origin(bootstrap) != NULL) {
    callbacks.read = empty_read;
    rc = cai_source_from_callbacks(&callbacks, &origin, error);
    if (rc == CAI_OK)
      rc = cai_config_load(*out, origin, cai_config_origin(bootstrap), error);
    cai_source_close(origin);
  }
  if (rc == CAI_OK)
    rc = cai_config_visit(bootstrap, copy_host, *out, error);
  if (rc != CAI_OK) {
    cai_config_close(*out);
    *out = NULL;
  }
  return rc;
}

int cai_cli_agent_configuration(cai_config *bootstrap, cai_config *seed,
                                const cai_cli_options *options,
                                const cai_app_config *application,
                                const cai_config_context *startup,
                                cai_config **out, cai_error *error) {
  agent_configuration *owned = calloc(1U, sizeof(*owned));
  cai_config_field *fields = NULL;
  cai_config_context context = {0};
  cai_environment *logging_environment = NULL;
  cai_environment *export_environment = NULL;
  cai_cli_options selected;
  cai_source *source = NULL;
  size_t i, count = cai_config_field_count(bootstrap);
  int rc;
  *out = NULL;
  if (owned == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate stored agent");
  owned->repository = calloc(1U, sizeof(*owned->repository));
  fields = calloc(count, sizeof(*fields));
  if (owned->repository == NULL || fields == NULL) {
    rc = cai_cli_error(error, CAI_ERR_NOMEM, "allocate agent repository");
    goto done;
  }
  for (i = 0U; i < count; ++i)
    fields[i] = *cai_config_field_at(bootstrap, i);
  rc = cai_config_clone(bootstrap, &owned->bootstrap, error);
  if (rc == CAI_OK)
    rc = cai_config_clone(seed, &owned->seed, error);
  if (rc == CAI_OK && application != NULL && application->setting_count != 0U) {
    owned->requirements =
        calloc(application->setting_count, sizeof(*owned->requirements));
    if (owned->requirements == NULL)
      rc = cai_cli_error(error, CAI_ERR_NOMEM,
                         "allocate explicit agent requirements");
    for (i = 0U; rc == CAI_OK && i < application->setting_count; ++i) {
      const cai_app_setting *setting = &application->settings[i];
      if (asprintf(&owned->requirements[i], "%s.%s", setting->section,
                   setting->key) < 0)
        rc = cai_cli_error(error, CAI_ERR_NOMEM,
                           "retain explicit agent requirement");
      else
        ++owned->requirement_count;
    }
  }
  if (rc != CAI_OK)
    goto done;
  context.directory = cai_config_directory(bootstrap);
  if (startup != NULL && startup->environment != NULL) {
    context.environment = startup->environment;
    rc = cai_environment_retain(context.environment, error);
    if (rc != CAI_OK)
      context.environment = NULL;
  } else
    rc = cai_environment_open(NULL, &context.environment, error);
  if (rc == CAI_OK)
    rc = cai_config_open_schema(fields, count, &context, &owned->base, error);
  if (rc == CAI_OK)
    rc = cai_config_environment(bootstrap, &logging_environment, error);
  if (rc == CAI_OK && options->export_login) {
    cai_environment_change change = {"LOG_OUTPUT", NULL};
    rc = cai_environment_derive(logging_environment, &change, 1U,
                                &export_environment, error);
  }
  if (rc == CAI_OK)
    rc = cai_cli_log_new_at(&owned->log, PSLOG_LEVEL_TRACE, 1,
                            application != NULL ? application->logger : NULL,
                            export_environment != NULL ? export_environment
                                                       : logging_environment,
                            options->directory, error);
  if (rc == CAI_OK)
    rc = cai_cli_store_options(bootstrap, options, options->agents_store,
                               &selected, error);
  if (rc == CAI_OK)
    rc = cai_cli_pouch_open_options(owned->repository, &selected,
                                    owned->log->logger, error);
  if (rc == CAI_OK)
    rc = selected_name(bootstrap, options, owned->log->logger, owned,
                       &owned->selection_repository, error);
  /* Persist declared paths against their source, not incidental startup
   * defaults such as an optional models.json discovered on this invocation. */
  for (i = 0U; rc == CAI_OK && i < cai_config_field_count(seed); ++i) {
    const cai_config_field *field = cai_config_field_at(seed, i);
    const char *resolved;
    if ((field->flags & CAI_CONFIG_PATH) != 0U &&
        strchr(field->section, '*') == NULL &&
        !cai_cli_agent_bootstrap_field(field->section, field->key) &&
        cai_config_get(seed, field->section, field->key) != NULL)
      rc = cai_config_resolve_path(seed, field->section, field->key, &resolved,
                                   error);
  }
  if (rc == CAI_OK && strcmp(owned->name, "default") == 0)
    rc = cai_cli_agent_package_initialize(owned->repository, NULL, NULL, seed,
                                          error);
  if (rc == CAI_OK)
    rc = cai_cli_agent_package_load(owned->repository, owned->name,
                                    options->cache_dir, &source,
                                    &owned->resources, owned->revision, error);
  if (rc == CAI_OK && owned->resources != NULL &&
      asprintf(&owned->origin, "%s/config.ini", owned->resources) < 0)
    rc = cai_cli_error(error, CAI_ERR_NOMEM,
                       "allocate agent configuration origin");
  if (rc == CAI_OK)
    rc = cai_config_load(owned->base, source,
                         owned->origin != NULL ? owned->origin
                                               : cai_config_origin(bootstrap),
                         error);
  cai_source_close(source);
  if (rc == CAI_OK)
    rc = cai_config_visit(owned->base, validate_agent, NULL, error);
  if (rc == CAI_OK)
    rc = cai_config_visit(bootstrap, copy_host, owned->base, error);
  if (rc == CAI_OK && owned->resources != NULL)
    rc = cai_cli_agent_package_configure(owned->base, owned->resources, error);
  if (rc == CAI_OK)
    rc = cai_config_set(owned->base, "agent", "name", owned->name, error);
done:
  cai_environment_close(export_environment);
  cai_environment_close(logging_environment);
  cai_environment_close(context.environment);
  free(fields);
  if (rc != CAI_OK) {
    configuration_close(&owned->receiver);
    return rc;
  }
  owned->receiver = *owned->base;
  owned->receiver.close = configuration_close;
  *out = &owned->receiver;
  return CAI_OK;
}

int cai_cli_siwc_credential(cai_config *configuration,
                            const cai_cli_options *options, cai_error *error) {
  const char *agent = options->source_agent_name != NULL
                          ? options->source_agent_name
                          : "default";
  int present;
  int rc = cai_cli_agent_configuration_has_login(configuration, agent, "siwc",
                                                 &present, error);
  if (rc == CAI_OK && !present) {
    char message[320];
    int explicit = options->agent_use != NULL || options->resume_id != NULL ||
                   options->new_session || options->temporary ||
                   options->review || options->review_and_fix;
    snprintf(message, sizeof(message),
             "Agent '%s' has no SIWC login. Run %s%s%s%s --login", agent,
             options->program_name, explicit ? " --use " : "",
             explicit ? agent : "",
             options->provider_explicit ? " --provider siwc" : "");
    return cai_cli_error(error, CAI_ERR_INVALID, message);
  }
  return rc;
}
