/* Real encrypted repository, ordinary state leases and default worker stacks.
 * The storage fixture removes fsync waits only; production CLI e2e retains
 * them. */
#define _GNU_SOURCE
#include "../cli/agent_package.h"
#include "../cli/agents.h"
#include "../cli/config.h"
#include "../cli/config_patch.h"
#include "../cli/pouch.h"
#include <assert.h>
#include <dirent.h>
#include <openssl/evp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

unsigned int cai_test_storage_open_count(void);
int __real_lc_lease_attach(lc_lease *, const lc_attach_req *, lc_source *,
                           lc_attach_res *, lc_error *);
int __wrap_lc_lease_attach(lc_lease *, const lc_attach_req *, lc_source *,
                           lc_attach_res *, lc_error *);
static int fail_instruction_upload, staged_patch;

int __wrap_lc_lease_attach(lc_lease *lease, const lc_attach_req *request,
                           lc_source *source, lc_attach_res *result,
                           lc_error *error) {
  int rc;
  if (fail_instruction_upload && strcmp(request->name, "SYSTEM_PROMPT.md") == 0)
    return lc_error_set(error, LC_ERR_TRANSPORT, 0L,
                        "fixture instruction upload failed", NULL, NULL, NULL);
  rc = __real_lc_lease_attach(lease, request, source, result, error);
  if (fail_instruction_upload && rc == LC_OK &&
      strcmp(request->name, "config.patch") == 0)
    staged_patch = 1;
  return rc;
}
typedef struct producer_input {
  const char *text;
  int calls, fail;
} producer_input;
typedef struct initializer {
  cai_cli_pouch *pouch;
  producer_input *input;
  const char *cache;
  char bytes[256];
  int rc;
} initializer;
typedef struct fixture {
  char root[4096];
  cai_cli_options options;
  cai_config *first, *second;
  cai_config_context startup;
  cai_cli_pouch session, left, right;
} fixture;
static pthread_mutex_t producer_lock = PTHREAD_MUTEX_INITIALIZER;
static int read_acquires;
static int (*real_acquire)(lc_client *, const lc_acquire_req *, lc_lease **,
                           lc_error *);
static int count_acquire(lc_client *client, const lc_acquire_req *req,
                         lc_lease **out, lc_error *error) {
  ++read_acquires;
  return real_acquire(client, req, out, error);
}

static void check_schema_additions(void) {
  static const char saved[] = "[ui]\nprompt_history_limit = 25\n";
  static const cai_config_field fields[] = {
      {"paths", "auth_json", CAI_CONFIG_STRING, "", NULL, NULL, 0U},
      {"ui", "prompt_history_limit", CAI_CONFIG_INTEGER, "200", NULL, NULL, 0U},
      {"", "new_global", CAI_CONFIG_BOOL, "true", NULL, NULL, 0U},
      {"ui", "new_option", CAI_CONFIG_STRING, "new", NULL, NULL, 0U},
      {"mcp.*", "new_option", CAI_CONFIG_BOOL, "false", NULL, NULL, 0U}};
  cai_config *schema;
  cai_error error;
  cai_sink *sink;
  static const char stamp[] =
      "\npaths/auth_json\n\nui/prompt_history_limit\n"
      "\n/new_global\n\nui/new_option\n\nmcp.*/new_option\n";
  char *configured = NULL;
  size_t length = 0U;
  FILE *file = open_memstream(&configured, &length);
  cai_error_init(&error);
  assert(file != NULL && cai_sink_file(file, 0, &sink, &error) == CAI_OK);
  assert(cai_config_open_schema(fields, sizeof(fields) / sizeof(fields[0]),
                                NULL, &schema, &error) == CAI_OK);
  assert(cai_config_set(schema, "ui", "prompt_history_limit", "25", &error) ==
         CAI_OK);
  assert(cai_cli_agent_configuration_additions(schema, NULL, 1, sink, &error) ==
         CAI_OK);
  assert(cai_sink_write(sink, saved, sizeof(saved) - 1U, &error) == CAI_OK);
  assert(cai_cli_agent_configuration_additions(schema, NULL, 0, sink, &error) ==
         CAI_OK);
  assert(cai_cli_agent_configuration_additions(schema, stamp, 1, sink,
                                               &error) == CAI_OK);
  assert(cai_cli_agent_configuration_additions(schema, stamp, 0, sink,
                                               &error) == CAI_OK);
  cai_sink_close(sink);
  assert(fclose(file) == 0);
  assert(strcmp(configured, "# new_global = true\n[ui]\n"
                            "prompt_history_limit = 25\n\n"
                            "[ui]\n# new_option = \"new\"\n\n"
                            "## Name each server section.\n"
                            "# [mcp.example]\n# new_option = false\n") == 0);
  free(configured);
  cai_config_close(schema);
  cai_error_cleanup(&error);
}

static void check_config_patch(void) {
  static char defaults[] =
      "[client]\n## A configured API key.\n# api_key = \"\"\n"
      "# model = \"old-default\"\n\n[ui]\n# history = 200\n# theme = \"\"\n";
  static char latest[] =
      "[client]\n## Updated API key help.\n# api_key = \"\"\n"
      "# model = \"new-default\"\n# endpoint = \"\"\n\n"
      "[ui]\n# history = 300\n# theme = \"dark\"\n# future = true\n";
  static char removed[] = "[client]\n# model = \"new-default\"\n"
                          "\n[ui]\n# history = 300\n# theme = \"dark\"\n";
  static char edited[] =
      "[client]\n## A configured API key.\n  #api_key  = \"fixture-key\"\r\n"
      "# model = \"old-default\"\n\n[ui]\nhistory = 200\n# note at EOF";
  static char masked[] =
      "[client]\n## A configured API key.\n  # api_key = \"\"\r\n"
      "# model = \"old-default\"\n\n[ui]\nhistory = 200\n# note at EOF";
  static char masking_edit[] =
      "[client]\n## A configured API key.\n  # api_key = \"\"\r\n"
      "# model = \"old-default\"\n\n[ui]\nhistory = 200\n# new note at EOF";
  cai_cli_config_text base = {defaults, sizeof(defaults) - 1U, 0U};
  cai_cli_config_text upgraded = {latest, sizeof(latest) - 1U, 0U};
  cai_cli_config_text retired = {removed, sizeof(removed) - 1U, 0U};
  cai_cli_config_text full = {edited, sizeof(edited) - 1U, 0U};
  cai_cli_config_text view = {masked, sizeof(masked) - 1U, 0U};
  cai_cli_config_text saved = {masking_edit, sizeof(masking_edit) - 1U, 0U};
  cai_cli_config_text patch = {0}, replayed = {0}, visible = {0},
                      composed = {0};
  cai_sink *sink = NULL;
  cai_error error;
  cai_error_init(&error);
  assert(cai_cli_config_text_sink(&patch, &sink, &error) == CAI_OK);
  assert(cai_cli_config_patch_write(&base, &full, &view, sink, &error) ==
         CAI_OK);
  cai_sink_close(sink);
  assert(cai_cli_config_patch_apply(&base, &patch, 0, &replayed, &visible,
                                    &error) == CAI_OK);
  assert(strcmp(replayed.data, edited) == 0);
  assert(strcmp(visible.data, masked) == 0);
  assert(cai_cli_config_patch_edit(&replayed, &visible, &saved, &composed,
                                   &error) == CAI_OK);
  assert(strstr(composed.data, "  #api_key  = \"fixture-key\"\r\n") != NULL);
  assert(strstr(composed.data, "# new note at EOF") != NULL);
  free(replayed.data);
  free(visible.data);
  memset(&replayed, 0, sizeof(replayed));
  memset(&visible, 0, sizeof(visible));
  assert(cai_cli_config_patch_apply(&upgraded, &patch, 0, &replayed, &visible,
                                    &error) == CAI_OK);
  assert(strcmp(replayed.data,
                "[client]\n## Updated API key help.\n  #api_key  = "
                "\"fixture-key\"\r\n"
                "# model = \"new-default\"\n# endpoint = \"\"\n\n[ui]\n"
                "history = 200\n# note at EOF\n# future = true\n") == 0);
  assert(strstr(visible.data, "fixture-key") == NULL);
  free(replayed.data);
  free(visible.data);
  memset(&replayed, 0, sizeof(replayed));
  memset(&visible, 0, sizeof(visible));
  assert(cai_cli_config_patch_apply(&retired, &patch, 0, &replayed, NULL,
                                    &error) == CAI_ERR_INVALID);
  assert(strstr(error.message, "resolve") != NULL);
  cai_error_cleanup(&error);
  cai_error_init(&error);
  assert(cai_cli_config_patch_apply(&retired, &patch, 1, &replayed, &visible,
                                    &error) == CAI_OK);
  assert(strstr(replayed.data, "<<<<<<< Saved agent edit") != NULL);
  assert(strstr(replayed.data, "  #api_key  = \"fixture-key\"\r\n") != NULL);
  assert(strstr(visible.data, "fixture-key") == NULL);
  assert(strstr(visible.data, "history = 200\n") != NULL);
  free(replayed.data);
  free(visible.data);
  free(patch.data);
  free(composed.data);
  cai_error_cleanup(&error);
}

static void check_section_rebase(void) {
  static char defaults[] = "[ui]\n# theme = \"\"\n\n[client]\n# model = \"\"\n";
  static char latest[] = "[ui]\n# theme = \"\"\n# future = true\n\n"
                         "[client]\n# model = \"\"\n";
  static char edited[] = "[client]\n# model = \"\"\n";
  cai_cli_config_text base = {defaults, sizeof(defaults) - 1U, 0U};
  cai_cli_config_text updated = {latest, sizeof(latest) - 1U, 0U};
  cai_cli_config_text saved = {edited, sizeof(edited) - 1U, 0U};
  cai_cli_config_text patch = {0}, replayed = {0};
  cai_sink *sink = NULL;
  cai_error error;
  cai_error_init(&error);
  assert(cai_cli_config_text_sink(&patch, &sink, &error) == CAI_OK);
  assert(cai_cli_config_patch_write(&base, &saved, &saved, sink, &error) ==
         CAI_OK);
  cai_sink_close(sink);
  assert(cai_cli_config_patch_apply(&updated, &patch, 0, &replayed, NULL,
                                    &error) == CAI_ERR_INVALID);
  cai_error_cleanup(&error);
  cai_error_init(&error);
  assert(cai_cli_config_patch_apply(&updated, &patch, 1, &replayed, NULL,
                                    &error) == CAI_OK);
  assert(strstr(replayed.data, "<<<<<<< Saved agent edit") != NULL);
  assert(strstr(replayed.data, "\n[ui]\n>>>>>>> ") != NULL);
  assert(strstr(replayed.data, "\n# future = true\n[client]\n") != NULL);
  free(replayed.data);
  free(patch.data);
  cai_error_cleanup(&error);
}

static cai_cli_config_text borrowed_text(char *bytes) {
  cai_cli_config_text text = {0};
  text.data = bytes;
  text.length = strlen(bytes);
  return text;
}

static cai_cli_config_text write_patch(const cai_cli_config_text *base,
                                       const cai_cli_config_text *full,
                                       const cai_cli_config_text *masked,
                                       cai_error *error) {
  cai_cli_config_text patch = {0};
  cai_sink *sink = NULL;
  assert(cai_cli_config_text_sink(&patch, &sink, error) == CAI_OK);
  assert(cai_cli_config_patch_write(base, full, masked, sink, error) == CAI_OK);
  cai_sink_close(sink);
  return patch;
}

static void check_damaged_patch(void) {
  static char original[] = "[client]\n# api_key = \"\"\n";
  static char private[] = "[client]\napi_key = \"fixture-secret\"\n";
  cai_cli_config_text base = borrowed_text(original);
  cai_cli_config_text full = borrowed_text(private);
  cai_cli_config_text patch, unchanged, damaged, replayed;
  cai_error error;
  size_t i;
  cai_error_init(&error);
  unchanged = write_patch(&base, &base, &base, &error);
  patch = write_patch(&base, &full, &base, &error);
  damaged = patch;
  /* A prefix that ends at the empty-patch header is itself a valid no-op. */
  for (i = 0U; i < patch.length; ++i) {
    if (i == unchanged.length)
      continue;
    damaged.length = i;
    memset(&replayed, 0, sizeof(replayed));
    assert(cai_cli_config_patch_apply(&base, &damaged, 1, &replayed, NULL,
                                      &error) == CAI_ERR_INVALID);
    assert(strstr(error.message, "invalid stored agent patch") != NULL);
    assert(replayed.length == 0U);
    free(replayed.data);
    cai_error_cleanup(&error);
    cai_error_init(&error);
  }
  patch.data[0] ^= 1;
  memset(&replayed, 0, sizeof(replayed));
  assert(cai_cli_config_patch_apply(&base, &patch, 0, &replayed, NULL,
                                    &error) == CAI_ERR_INVALID);
  assert(replayed.length == 0U);
  free(replayed.data);
  free(unchanged.data);
  free(patch.data);
  cai_error_cleanup(&error);
}

static void check_masked_scope(void) {
  static char full[] = "[client]\napi_key = \"fixture-main\"\n"
                       "[mcp.other]\napi_key = \"fixture-other\"\n";
  static char shown[] = "[client]\n# api_key = \"\"\n"
                        "[mcp.other]\n# api_key = \"\"\n";
  static char moved[] = "[client]\n[mcp.other]\napi_key = \"new-other\"\n";
  static char replacement[] = "[client]\napi_key = \"new-main\"\n"
                              "[mcp.other]\n# api_key = \"\"\n";
  cai_cli_config_text original = borrowed_text(full);
  cai_cli_config_text masked = borrowed_text(shown);
  cai_cli_config_text altered = borrowed_text(moved);
  cai_cli_config_text result = {0};
  cai_error error;
  cai_error_init(&error);
  assert(cai_cli_config_patch_edit(&original, &masked, &altered, &result,
                                   &error) == CAI_ERR_INVALID);
  assert(strstr(error.message, "--include-credentials") != NULL);
  free(result.data);
  memset(&result, 0, sizeof(result));
  cai_error_cleanup(&error);
  cai_error_init(&error);
  altered = borrowed_text(replacement);
  assert(cai_cli_config_patch_edit(&original, &masked, &altered, &result,
                                   &error) == CAI_OK);
  assert(strcmp(result.data,
                "[client]\napi_key = \"new-main\"\n"
                "[mcp.other]\napi_key = \"fixture-other\"\n") == 0);
  free(result.data);
  cai_error_cleanup(&error);
}

static void check_reordered_defaults(void) {
  static char original[] =
      "[client]\n# model = \"auto\"\n\n[ui]\n# theme = \"dark\"\n";
  static char edited[] =
      "[client]\nmodel = \"pinned\"\n\n[ui]\ntheme = \"light\"\n";
  static char reordered[] =
      "[ui]\n# theme = \"other\"\n\n[client]\n# model = \"new\"\n";
  static char anchors[] = "[client]\n# left = false\n# right = false\n";
  static char inserted[] =
      "[client]\n# left = false\n# deliberate insertion\n# right = false\n";
  static char reversed[] = "[client]\n# right = true\n# left = true\n";
  cai_cli_config_text base = borrowed_text(original);
  cai_cli_config_text full = borrowed_text(edited);
  cai_cli_config_text latest = borrowed_text(reordered);
  cai_cli_config_text patch, replayed = {0};
  cai_error error;
  cai_error_init(&error);
  patch = write_patch(&base, &full, &full, &error);
  assert(cai_cli_config_patch_apply(&latest, &patch, 0, &replayed, NULL,
                                    &error) == CAI_OK);
  assert(strcmp(replayed.data, "[ui]\ntheme = \"light\"\n\n"
                               "[client]\nmodel = \"pinned\"\n") == 0);
  free(patch.data);
  free(replayed.data);
  memset(&replayed, 0, sizeof(replayed));
  base = borrowed_text(anchors);
  full = borrowed_text(inserted);
  latest = borrowed_text(reversed);
  patch = write_patch(&base, &full, &full, &error);
  assert(cai_cli_config_patch_apply(&latest, &patch, 0, &replayed, NULL,
                                    &error) == CAI_ERR_INVALID);
  assert(strstr(error.message, "resolve") != NULL);
  cai_error_cleanup(&error);
  cai_error_init(&error);
  assert(cai_cli_config_patch_apply(&latest, &patch, 1, &replayed, NULL,
                                    &error) == CAI_OK);
  assert(strstr(replayed.data, "\n# deliberate insertion\n") != NULL);
  assert(strstr(replayed.data, "\n<<<<<<< ") != NULL);
  free(patch.data);
  free(replayed.data);
  cai_error_cleanup(&error);
}

static char legacy_config[] = "[agent]\nname = \"legacy_agent\"\n"
                              "[client]\napi_key = \"legacy-fixture-key\"\n";
static char legacy_editor[] = "[agent]\nname = \"legacy_agent\"\n"
                              "[client]\n# api_key = \"\"\n# Legacy layout.\n";
static char legacy_prompt[] = "Legacy agent instructions.\n";

static void fixture_attach(lc_lease *lease, const char *name,
                           const cai_cli_config_text *text, char digest[65],
                           cai_error *error) {
  lc_attach_req request;
  lc_attach_res result = {0};
  lc_error local;
  cai_source *source = NULL;
  lc_source *input = NULL;
  lc_error_init(&local);
  lc_attach_req_init(&request);
  request.name = name;
  request.content_type = "application/octet-stream";
  assert(cai_cli_config_text_source(text, &source, error) == CAI_OK);
  assert(cai_cli_lc_source(source, &input, error) == CAI_OK);
  assert(lc_lease_attach(lease, &request, input, &result, &local) == LC_OK);
  if (digest != NULL) {
    unsigned char bytes[EVP_MAX_MD_SIZE];
    unsigned int size, i;
    assert(EVP_Digest(text->data, text->length, bytes, &size, EVP_sha256(),
                      NULL) == 1 &&
           size == 32U);
    for (i = 0U; i < size; ++i)
      snprintf(digest + 2U * i, 3U, "%02x", (unsigned int)bytes[i]);
  }
  lc_attach_res_cleanup(&result);
  lc_source_close(input);
  cai_source_close(source);
  lc_error_cleanup(&local);
}

static int publish_legacy(void *context, lc_lease *lease, cai_error *error) {
  cai_cli_config_text config = borrowed_text(legacy_config);
  cai_cli_config_text editor = borrowed_text(legacy_editor);
  cai_cli_config_text prompt = borrowed_text(legacy_prompt);
  char metadata[1024], config_hash[65], editor_hash[65], prompt_hash[65];
  char *revision = context;
  cai_cli_config_text document;
  cai_source *source = NULL;
  lc_source *input = NULL;
  lc_error local;
  int size;
  lc_error_init(&local);
  assert(lc_xid_new(revision, &local) == LC_OK);
  fixture_attach(lease, "config.ini", &config, config_hash, error);
  fixture_attach(lease, "config.editor.ini", &editor, editor_hash, error);
  fixture_attach(lease, "SYSTEM_PROMPT.md", &prompt, prompt_hash, error);
  size = snprintf(
      metadata, sizeof(metadata),
      "{\"kind\":\"agent\",\"name\":\"legacy_agent\",\"revision\":\"%s\","
      "\"edit_schema\":\"\\nclient/api_key\\n\",\"files\":["
      "{\"path\":\"config.ini\",\"sha256\":\"%s\",\"mode\":384},"
      "{\"path\":\"config.editor.ini\",\"sha256\":\"%s\",\"mode\":384},"
      "{\"path\":\"SYSTEM_PROMPT.md\",\"sha256\":\"%s\",\"mode\":384}]}",
      revision, config_hash, editor_hash, prompt_hash);
  assert(size > 0 && (size_t)size < sizeof(metadata));
  document = borrowed_text(metadata);
  assert(cai_cli_config_text_source(&document, &source, error) == CAI_OK);
  assert(cai_cli_lc_source(source, &input, error) == CAI_OK);
  assert(lc_lease_update(lease, input, NULL, &local) == LC_OK);
  lc_source_close(input);
  cai_source_close(source);
  lc_error_cleanup(&local);
  return CAI_OK;
}

static cai_cli_config_text
legacy_attachment(cai_cli_pouch *pouch, const char *name, cai_error *error) {
  cai_cli_config_text text = {0};
  cai_source *source = NULL;
  assert(cai_cli_pouch_agent_read(pouch, "legacy_agent", name, &source,
                                  error) == CAI_OK);
  assert(cai_cli_config_text_read(&text, source, error) == CAI_OK);
  cai_source_close(source);
  return text;
}

static void missing_legacy_attachment(cai_cli_pouch *pouch, const char *name) {
  cai_source *source = NULL;
  cai_error error;
  int rc;
  cai_error_init(&error);
  rc = cai_cli_pouch_agent_read(pouch, "legacy_agent", name, &source, &error);
  if (rc == CAI_OK)
    rc = cai_cli_stream_ready(source, &error);
  assert(rc != CAI_OK);
  cai_source_close(source);
  cai_error_cleanup(&error);
}

static int replace_legacy_patch(void *context, lc_lease *lease,
                                cai_error *error) {
  fixture_attach(lease, "config.patch", context, NULL, error);
  return CAI_OK;
}

static void check_empty_directory(const char *path) {
  DIR *directory = opendir(path);
  struct dirent *entry;
  assert(directory != NULL);
  while ((entry = readdir(directory)) != NULL)
    assert(strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0);
  closedir(directory);
}

static void check_legacy_migration(fixture *f, cai_error *error) {
  cai_cli_options *options = malloc(sizeof(*options));
  cai_cli_config_text before, after, patch, wrong = {0};
  cai_source *source = NULL;
  cai_cli_pouch pouch = {0};
  char original[LC_XID_STRING_SIZE], revision[LC_XID_STRING_SIZE];
  char *directory = NULL, *tmp = NULL, *output = NULL, *changed;
  const char *environment[] = {"EDITOR=/bin/true", "PATH=/usr/bin:/bin", NULL,
                               NULL};
  assert(options != NULL);
  *options = f->options;
  assert(asprintf(&tmp, "TMPDIR=%s/edit", f->root) >= 0);
  assert(mkdir(tmp + 7U, 0700) == 0);
  assert(asprintf(&output, "%s/legacy_agent", f->root) >= 0);
  environment[2] = tmp;
  assert(cai_environment_open(environment, &options->environment, error) ==
         CAI_OK);
  assert(cai_cli_pouch_open_options(&pouch, options, NULL, error) == CAI_OK);
  assert(cai_cli_pouch_agent_publish(&pouch, "legacy_agent", 0, publish_legacy,
                                     original, error) == CAI_OK);
  before = legacy_attachment(&pouch, NULL, error);
  options->agent_edit = "legacy_agent";
  options->include_credentials = 1;
  fail_instruction_upload = 1;
  assert(cai_cli_agent_package_run(options, f->first, NULL, &f->startup, -1,
                                   NULL, NULL, error) == CAI_ERR_TRANSPORT);
  fail_instruction_upload = 0;
  assert(staged_patch &&
         strstr(error->message, "fixture instruction upload failed"));
  cai_error_cleanup(error);
  cai_error_init(error);
  after = legacy_attachment(&pouch, NULL, error);
  assert(before.length == after.length &&
         memcmp(before.data, after.data, before.length) == 0);
  free(before.data);
  free(after.data);
  after = legacy_attachment(&pouch, "config.editor.ini", error);
  assert(strcmp(after.data, legacy_editor) == 0);
  free(after.data);
  after = legacy_attachment(&pouch, "config.ini", error);
  assert(strcmp(after.data, legacy_config) == 0);
  free(after.data);
  missing_legacy_attachment(&pouch, "config.patch");
  assert(cai_cli_agent_package_run(options, f->first, NULL, &f->startup, -1,
                                   NULL, NULL, error) == CAI_OK);
  missing_legacy_attachment(&pouch, "config.ini");
  missing_legacy_attachment(&pouch, "config.editor.ini");
  assert(cai_cli_agent_package_load(&pouch, "legacy_agent", options->cache_dir,
                                    &source, &directory, revision,
                                    error) == CAI_OK);
  assert(strcmp(original, revision) != 0);
  memset(&after, 0, sizeof(after));
  assert(cai_cli_config_text_read(&after, source, error) == CAI_OK);
  assert(strstr(after.data, "api_key = \"legacy-fixture-key\"\n") != NULL);
  assert(strstr(after.data, "# Legacy layout.\n") != NULL);
  cai_source_close(source);
  free(after.data);
  free(directory);
  check_empty_directory(tmp + 7U);

  patch = legacy_attachment(&pouch, "config.patch", error);
  wrong.length = patch.length;
  wrong.data = malloc(wrong.length);
  assert(wrong.data != NULL);
  memcpy(wrong.data, patch.data, wrong.length);
  changed = memmem(wrong.data, wrong.length, "Legacy layout.", 14U);
  assert(changed != NULL);
  *changed = 'X';
  assert(cai_cli_pouch_agent_publish(&pouch, "legacy_agent", 1,
                                     replace_legacy_patch, &wrong,
                                     error) == CAI_OK);
  options->agent_edit = NULL;
  options->agent_dump = "legacy_agent";
  assert(cai_cli_agent_package_run(options, f->first, NULL, &f->startup, -1,
                                   NULL, NULL, error) == CAI_ERR_INVALID);
  assert(strstr(error->message, "changed during loading") != NULL);
  cai_error_cleanup(error);
  cai_error_init(error);
  check_empty_directory(output);
  assert(cai_cli_pouch_agent_publish(&pouch, "legacy_agent", 1,
                                     replace_legacy_patch, &patch,
                                     error) == CAI_OK);
  assert(cai_cli_agent_package_run(options, f->first, NULL, &f->startup, -1,
                                   NULL, NULL, error) == CAI_OK);
  free(wrong.data);
  free(patch.data);
  cai_cli_pouch_close(&pouch);
  cai_environment_close(options->environment);
  free(options);
  free(output);
  free(tmp);
}

static int produce(void *context, cai_sink *sink, cai_error *error) {
  producer_input *input = context;
  int rc;
  pthread_mutex_lock(&producer_lock);
  ++input->calls;
  pthread_mutex_unlock(&producer_lock);
  rc = cai_sink_write(sink, input->text, strlen(input->text), error);
  return rc == CAI_OK && input->fail
             ? cai_cli_error(error, CAI_ERR_TRANSPORT,
                             "injected agent upload failure")
             : rc;
}

static int default_agent(cai_cli_pouch *pouch, cai_cli_producer writer,
                         void *context, const char *cache, cai_source **out,
                         cai_error *error) {
  char *directory = NULL, revision[21];
  int rc =
      cai_cli_agent_package_initialize(pouch, writer, context, NULL, error);
  *out = NULL;
  if (rc == CAI_OK)
    rc = cai_cli_agent_package_load(pouch, "default", cache, out, &directory,
                                    revision, error);
  free(directory);
  return rc;
}

static void *initialize(void *context) {
  initializer *i = context;
  cai_source *source = NULL;
  cai_error error;
  size_t used = 0U, n;
  cai_error_init(&error);
  i->rc = default_agent(i->pouch, produce, i->input, i->cache, &source, &error);
  while (i->rc == CAI_OK &&
         (n = cai_source_read(source, i->bytes + used,
                              sizeof(i->bytes) - used - 1U, &error)) != 0U) {
    used += n;
    assert(used < sizeof(i->bytes) - 1U);
  }
  if (i->rc == CAI_OK)
    i->rc = error.code;
  i->bytes[used] = '\0';
  cai_source_close(source);
  if (i->rc != CAI_OK)
    fprintf(stderr, "initialize agent: %d: %s\n", i->rc,
            error.message != NULL ? error.message : "");
  cai_error_cleanup(&error);
  return NULL;
}

typedef struct auth_input {
  const char *text;
  size_t offset;
  int fail;
} auth_input;
static size_t auth_read(void *context, void *buffer, size_t count,
                        cai_error *error) {
  auth_input *input = context;
  size_t left = strlen(input->text) - input->offset;
  if (input->fail && input->offset != 0U) {
    cai_cli_error(error, CAI_ERR_TRANSPORT,
                  "injected credential source failure");
    return 0U;
  }
  if (count > left)
    count = left;
  if (input->fail && count > 8U)
    count = 8U;
  memcpy(buffer, input->text + input->offset, count);
  input->offset += count;
  return count;
}
static void check_auth(cai_cli_pouch *pouch, cai_error *error) {
  static const char saved[] =
      "{\"tokens\":{\"refresh_token\":\"native-secret\"}}";
  cai_cli_agent_auth auth;
  cai_source_callbacks callbacks = {0};
  cai_source *source = NULL;
  auth_input input;
  char bytes[256];
  size_t used = 0U, n;
  assert(cai_cli_agent_auth_init(&auth, pouch, "default", error) == CAI_OK);
  assert(auth.storage.load(&auth, "auth.json", &source, error) == CAI_OK);
  assert(source == NULL);
  input.text = saved;
  input.offset = 0U;
  input.fail = 0;
  callbacks.context = &input;
  callbacks.read = auth_read;
  assert(cai_source_from_callbacks(&callbacks, &source, error) == CAI_OK);
  assert(auth.storage.replace(&auth, "auth.json", source, error) == CAI_OK);
  cai_source_close(source);
  source = NULL;
  input.offset = 0U;
  input.fail = 1;
  assert(cai_source_from_callbacks(&callbacks, &source, error) == CAI_OK);
  assert(auth.storage.replace(&auth, "auth.json", source, error) != CAI_OK);
  cai_source_close(source);
  cai_error_cleanup(error);
  cai_error_init(error);
  source = NULL;
  assert(auth.storage.load(&auth, "auth.json", &source, error) == CAI_OK);
  assert(source != NULL);
  while ((n = cai_source_read(source, bytes + used, sizeof(bytes) - used - 1U,
                              error)) != 0U) {
    used += n;
    assert(used < sizeof(bytes) - 1U);
  }
  bytes[used] = '\0';
  assert(error->code == CAI_OK && strcmp(bytes, saved) == 0);
  cai_source_close(source);
}

static void check_remote_login_refused(const fixture *f,
                                       cai_error *error) {
  cai_cli_options *options = malloc(sizeof(*options));
  cai_cli_pouch *remote = calloc(1U, sizeof(*remote));
  cai_cli_agent_auth auth;
  assert(options != NULL && remote != NULL);
  *options = f->options;
  options->lockd = "http://127.0.0.1:1";
  assert(cai_cli_pouch_open_options(remote, options, NULL, error) == CAI_OK);
  assert(cai_cli_agent_auth_init(&auth, remote, "default", error) ==
         CAI_ERR_INVALID);
  assert(auth.storage.load == NULL && auth.storage.replace == NULL);
  assert(strstr(error->message, "local encrypted Pouch") != NULL);
  cai_error_cleanup(error);
  cai_error_init(error);
  cai_cli_pouch_close(remote);
  free(remote);
  free(options);
}

static void *run(void *context) {
  fixture *f = context;
  char *args[9];
  cai_error error;
  cai_config *bootstrap = NULL, *quoted = NULL;
  cai_config *environment_agent = NULL;
  cai_app_config application;
  static const cai_app_setting allowed[] = {
      {"review", "allowed_models", "example"}};
  size_t allowed_count;
  cai_source *source = NULL;
  cai_cli_options bootstrap_options;
  producer_input input;
  initializer a, b;
  pthread_t one, two;
  char *large;
  size_t size = 96U * 1024U;
  int rc;
  static const char *const empty_environment[] = {NULL};
  cai_error_init(&error);
  cai_app_config_init(&application);
  application.settings = allowed;
  application.setting_count = 1U;
  f->startup.directory = f->root;
  assert(cai_environment_open(empty_environment, &f->startup.environment,
                              &error) == CAI_OK);
  args[0] = strdup("cai");
  args[1] = strdup("--no-config");
  args[2] = strdup("--home");
  args[3] = f->root;
  args[4] = strdup("-C");
  args[5] = f->root;
  args[6] = NULL;
  rc = cai_cli_configure_agent_at(6, args, &f->options, &f->first, &application,
                                  &f->startup, &error);
  if (rc != 1)
    fprintf(stderr, "agent configure: %s\n", error.message);
  assert(rc == 1 && cai_test_storage_open_count() == 1U);
  assert(cai_config_get_list(f->first, "review", "allowed_models",
                             &allowed_count) != NULL);
  assert(allowed_count == 1U);
  assert(cai_config_set(f->first, "agent", "developer_instructions", "seed",
                        &error) == CAI_OK);
  assert(cai_config_set(f->first, "env", "AGENT_ONLY", "seed", &error) ==
         CAI_OK);
  assert(cai_cli_agent_bootstrap_configuration(f->first, &f->startup,
                                               &f->second, &error) == CAI_OK);
  assert(cai_test_storage_open_count() == 1U);
  assert(cai_config_get(f->second, "agent", "developer_instructions") == NULL);
  assert(cai_config_getenv(f->second, "AGENT_ONLY") == NULL);
  assert(strcmp(cai_config_get(f->second, "paths", "state_dir"),
                cai_config_get(f->first, "paths", "state_dir")) == 0);
  cai_config_close(f->second);
  f->second = NULL;
  assert(cai_cli_pouch_open_options(&f->session, &f->options, NULL, &error) ==
         CAI_OK);
  real_acquire = f->session.sessions->acquire;
  f->session.sessions->acquire = count_acquire;
  assert(cai_cli_configure_agent_at(6, args, &bootstrap_options, &f->second,
                                    NULL, &f->startup, &error) == 1);
  assert(read_acquires == 0); /* Existing definitions use public reads only. */
  assert(cai_config_get_list(f->second, "review", "allowed_models",
                             &allowed_count) == NULL &&
         allowed_count == 0U);
  f->session.sessions->acquire = real_acquire;
  assert(cai_test_storage_open_count() == 1U);
  cai_config_close(f->second);
  f->second = NULL;
  assert(cai_test_storage_open_count() ==
         1U); /* Session still owns the shared client. */

  /* Two default creators race on a fresh namespace, sharing only the client. */
  bootstrap_options = f->options;
  bootstrap_options.namespace_prefix = "race";
  assert(cai_cli_pouch_open_options(&f->left, &bootstrap_options, NULL,
                                    &error) == CAI_OK);
  assert(cai_cli_pouch_open_options(&f->right, &bootstrap_options, NULL,
                                    &error) == CAI_OK);
  memset(&input, 0, sizeof(input));
  input.text = "[agent]\nmodel = \"winner\"\n";
  memset(&a, 0, sizeof(a));
  memset(&b, 0, sizeof(b));
  a.pouch = &f->left;
  b.pouch = &f->right;
  a.input = b.input = &input;
  a.cache = b.cache = f->options.cache_dir;
  assert(pthread_create(&one, NULL, initialize, &a) == 0);
  assert(pthread_create(&two, NULL, initialize, &b) == 0);
  assert(pthread_join(one, NULL) == 0 && pthread_join(two, NULL) == 0);
  if (a.rc != CAI_OK || b.rc != CAI_OK || input.calls != 1)
    fprintf(stderr, "initializers: %d / %d; producer calls: %d\n", a.rc, b.rc,
            input.calls);
  assert(a.rc == CAI_OK && b.rc == CAI_OK && input.calls == 1);
  assert(strcmp(a.bytes, input.text) == 0 && strcmp(a.bytes, b.bytes) == 0);
  check_auth(&f->left, &error);
  /* Credential refresh preserves the definition and its configuration bytes. */
  assert(default_agent(&f->left, produce, &input, f->options.cache_dir, &source,
                       &error) == CAI_OK);
  {
    char bytes[128];
    size_t n = cai_source_read(source, bytes, sizeof(bytes) - 1U, &error);
    bytes[n] = '\0';
    assert(strcmp(bytes, input.text) == 0);
  }
  cai_source_close(source);
  source = NULL;
  cai_cli_pouch_close(&f->left);
  cai_cli_pouch_close(&f->right);

  /* A failed streamed attachment must not publish a half-created default. */
  bootstrap_options.namespace_prefix = "failed";
  assert(cai_cli_pouch_open_options(&f->left, &bootstrap_options, NULL,
                                    &error) == CAI_OK);
  input.calls = 0;
  input.fail = 1;
  assert(default_agent(&f->left, produce, &input, f->options.cache_dir, &source,
                       &error) != CAI_OK);
  assert(source == NULL);
  cai_error_cleanup(&error);
  cai_error_init(&error);
  input.fail = 0;
  assert(default_agent(&f->left, produce, &input, f->options.cache_dir, &source,
                       &error) == CAI_OK);
  cai_source_close(source);
  source = NULL;
  assert(input.calls == 2);
  cai_cli_pouch_close(&f->left);

  /* Bootstrap settings found in an existing stored attachment fail closed. */
  bootstrap_options.namespace_prefix = "bad";
  assert(cai_cli_pouch_open_options(&f->left, &bootstrap_options, NULL,
                                    &error) == CAI_OK);
  input.text = "[storage]\nsessions_store = \"elsewhere\"\n";
  assert(default_agent(&f->left, produce, &input, f->options.cache_dir, &source,
                       &error) == CAI_OK);
  cai_source_close(source);
  source = NULL;
  assert(cai_cli_configure_at(6, args, &bootstrap_options, &bootstrap, NULL,
                              &f->startup, &error) == 1);
  bootstrap_options.namespace_prefix = "bad";
  assert(cai_cli_agent_configuration(bootstrap, bootstrap, &bootstrap_options,
                                     NULL, &f->startup, &quoted,
                                     &error) == CAI_ERR_INVALID);
  assert(quoted == NULL && strstr(error.message, "bootstrap settings") != NULL);
  cai_error_cleanup(&error);
  cai_error_init(&error);
  cai_cli_pouch_close(&f->left);

  /* A command environment must never be reapplied as bootstrap selectors. */
  bootstrap_options = f->options;
  bootstrap_options.namespace_prefix = "environment";
  assert(cai_cli_pouch_open_options(&f->left, &bootstrap_options, NULL,
                                    &error) == CAI_OK);
  input.text = "[env]\nCAI_STORAGE_SESSIONS_STORE = \"elsewhere\"\n";
  assert(default_agent(&f->left, produce, &input, f->options.cache_dir, &source,
                       &error) == CAI_OK);
  cai_source_close(source);
  source = NULL;
  args[6] = strdup("--namespace-prefix");
  args[7] = strdup("environment");
  args[8] = NULL;
  assert(args[6] != NULL && args[7] != NULL);
  assert(cai_cli_configure_agent_at(8, args, &bootstrap_options,
                                    &environment_agent, NULL, &f->startup,
                                    &error) == 1);
  assert(strcmp(bootstrap_options.sessions_store, "default") == 0);
  assert(
      strcmp(cai_config_getenv(environment_agent, "CAI_STORAGE_SESSIONS_STORE"),
             "elsewhere") == 0);
  cai_config_close(environment_agent);
  cai_cli_pouch_close(&f->left);
  free(args[6]);
  free(args[7]);
  args[6] = NULL;
  bootstrap_options = f->options;

  /* Escaped values span multiple transport chunks, without a full INI spool. */
  large = malloc(size + 1U);
  assert(large != NULL);
  memset(large, 'x', size);
  large[size] = '\0';
  large[13] = '\n';
  large[26] = '\t';
  large[40] = '"';
  large[55] = '\\';
  assert(cai_config_set(bootstrap, "agent", "developer_instructions", large,
                        &error) == CAI_OK);
  assert(cai_config_set(bootstrap, "", "config_env_has_precedence", "true",
                        &error) == CAI_OK);
  bootstrap_options.namespace_prefix = "quoted";
  assert(cai_cli_agent_configuration(bootstrap, bootstrap, &bootstrap_options,
                                     NULL, &f->startup, &quoted,
                                     &error) == CAI_OK);
  assert(strcmp(cai_config_get(quoted, "agent", "developer_instructions"),
                large) == 0);
  assert(cai_config_get_bool(quoted, "", "config_env_has_precedence", 0));
  free(large);
  cai_config_close(quoted);
  large = malloc(1024U * 1024U + 1U);
  assert(large != NULL);
  memset(large, '\\', 1024U * 1024U);
  large[1024U * 1024U] = '\0';
  assert(cai_config_set(bootstrap, "agent", "developer_instructions", large,
                        &error) == CAI_OK);
  free(large);
  bootstrap_options.namespace_prefix = "line-limit";
  assert(cai_cli_agent_configuration(bootstrap, bootstrap, &bootstrap_options,
                                     NULL, &f->startup, &quoted,
                                     &error) != CAI_OK);
  assert(quoted == NULL);
  assert(error.message != NULL && strstr(error.message, "encoded INI line"));
  cai_error_cleanup(&error);
  cai_error_init(&error);
  assert(cai_config_set(bootstrap, "agent", "developer_instructions", "retry",
                        &error) == CAI_OK);
  assert(cai_cli_agent_configuration(bootstrap, bootstrap, &bootstrap_options,
                                     NULL, &f->startup, &quoted,
                                     &error) == CAI_OK);
  assert(strcmp(cai_config_get(quoted, "agent", "developer_instructions"),
                "retry") == 0);
  cai_config_close(quoted);
  cai_config_close(bootstrap);
  cai_config_close(f->first);
  f->first = NULL;
  cai_cli_pouch_close(&f->session);
  assert(cai_test_storage_open_count() == 1U);
  /* close() dispatch released the last repository reference, allowing reopen.
   */
  assert(cai_cli_configure_agent_at(6, args, &f->options, &f->first, NULL,
                                    &f->startup, &error) == 1);
  assert(cai_test_storage_open_count() == 2U);
  check_legacy_migration(f, &error);
  check_remote_login_refused(f, &error);
  cai_cli_agent_configuration_detach(f->first);
  assert(cai_config_get(f->first, "paths", "state_dir") != NULL);
  cai_config_close(f->first);
  free(args[0]);
  free(args[1]);
  free(args[2]);
  free(args[4]);
  cai_environment_close(f->startup.environment);
  cai_error_cleanup(&error);
  return NULL;
}

int main(int argc, char **argv) {
  fixture *f = calloc(1U, sizeof(*f));
  pthread_t worker;
  assert(argc == 2 && f != NULL);
  check_schema_additions();
  check_config_patch();
  check_section_rebase();
  check_damaged_patch();
  check_masked_scope();
  check_reordered_defaults();
  assert(snprintf(f->root, sizeof(f->root), "%s/stored-agents.XXXXXX",
                  argv[1]) < (int)sizeof(f->root));
  assert(mkdtemp(f->root) != NULL);
  assert(pthread_create(&worker, NULL, run, f) == 0);
  assert(pthread_join(worker, NULL) == 0);
  free(f);
  return 0;
}
