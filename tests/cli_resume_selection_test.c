#define _POSIX_C_SOURCE 200809L
#include "../cli/session_commands.h"
#include <assert.h>
#include <cai/dtg.h>
#include <stdlib.h>
#include <string.h>

static cai_cli_pouch store;
static int queries, fail_query;
int __wrap_cai_cli_pouch_list(cai_cli_pouch *pouch, const char *scope,
                              cai_cli_session **out, size_t *count,
                              cai_error *error);
int __wrap_cai_cli_pouch_list(cai_cli_pouch *pouch, const char *scope,
                              cai_cli_session **out, size_t *count,
                              cai_error *error) {
  assert(pouch == &store && strcmp(scope, "/project") == 0);
  queries++;
  if (fail_query)
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "listing failed");
  *out = calloc(3U, sizeof(**out));
  assert(*out != NULL);
  *count = 3U;
  strcpy((*out)[0].id, "newest");
  strcpy((*out)[1].id, "previous");
  strcpy((*out)[2].id, "2");
  return CAI_OK;
}
static void select_choice(const char *choice, const char *expected,
                          int status) {
  cai_error error;
  char id[CAI_AGENT_SESSION_ID_MAX];
  cai_error_init(&error);
  strcpy(id, "unchanged");
  assert(cai_cli_session_select(&store, "/project", choice, id, &error) ==
         status);
  assert(strcmp(id, expected != NULL ? expected : "unchanged") == 0);
  if (status != CAI_OK)
    assert(error.message != NULL);
  cai_error_cleanup(&error);
}

static void session_row_columns(void) {
  static const size_t counts[] = {9U, 10U, 99U, 100U};
  cai_cli_session *sessions = calloc(100U, sizeof(*sessions));
  const time_t now = time(NULL);
  size_t i, listing;
  char recent[CAI_DTG_CAPACITY];
  assert(sessions != NULL && now > 0);
  assert(cai_dtg_format_time(now, now, 1, recent, sizeof(recent)) ==
         CAI_DTG_OK);
  for (i = 0U; i < 100U; ++i) {
    strcpy(sessions[i].id, "session-id");
    strcpy(sessions[i].workspace, "/home/fixture/project");
    strcpy(sessions[i].first_prompt, "Saved prompt");
    sessions[i].commit_ns = (unsigned long long)now * 1000000000ULL;
  }
  sessions[0].commit_ns = 946684800000000000ULL;
  sessions[1].commit_ns = 0U;
  strcpy(sessions[0].workspace, "/home/fixture");
  strcpy(sessions[2].workspace, "/home/fixture-other");
  for (listing = 0U; listing < sizeof(counts) / sizeof(counts[0]); ++listing) {
    char *text = NULL, *line;
    size_t length = 0U;
    cai_sink *sink;
    FILE *file = open_memstream(&text, &length);
    assert(file != NULL && cai_sink_file(file, 0, &sink, NULL) == CAI_OK);
    assert(cai_cli_sessions_print(sink, sessions, counts[listing], 1, 80, 1,
                                  "/home/fixture/", NULL) == CAI_OK);
    cai_sink_close(sink);
    assert(fclose(file) == 0);
    line = text;
    for (i = 0U; i < counts[listing]; ++i) {
      char *end = strchr(line, '\n');
      const char *stamp = i == 0U ? "010000ZJAN00" : i == 1U ? "-" : recent;
      const char *directory = i == 0U   ? " ~ Saved prompt"
                              : i == 2U ? " /home/fixture-other Saved prompt"
                                        : " ~/project Saved prompt";
      assert(end != NULL && end - line <= 80);
      *end = '\0';
      assert(strtoul(line, NULL, 10) == i + 1U);
      assert(strstr(line, "session-id") == line + 5U);
      assert(strncmp(line + 16U, stamp, strlen(stamp)) == 0);
      assert(strcmp(line + 16U + strlen(stamp), directory) == 0);
      line = end + 1;
    }
    assert(*line == '\0');
    free(text);
  }
  free(sessions);
}
int main(void) {
  char long_id[CAI_AGENT_SESSION_ID_MAX + 1U];
  session_row_columns();
  select_choice("saved-id", "saved-id", CAI_OK);
  assert(queries == 0);
  select_choice("1", "newest", CAI_OK);
  select_choice("2", "2", CAI_OK);
  select_choice("02", "previous", CAI_OK);
  select_choice("3", "2", CAI_OK);
  select_choice("0", NULL, CAI_ERR_INVALID);
  select_choice("4", NULL, CAI_ERR_INVALID);
  select_choice("9999999999999999999999999999999999", NULL, CAI_ERR_INVALID);
  select_choice("", NULL, CAI_ERR_INVALID);
  select_choice(NULL, NULL, CAI_ERR_INVALID);
  memset(long_id, 'x', sizeof(long_id) - 1U);
  long_id[sizeof(long_id) - 1U] = '\0';
  select_choice(long_id, NULL, CAI_ERR_INVALID);
  fail_query = 1;
  select_choice("1", NULL, CAI_ERR_TRANSPORT);
  return 0;
}
