#include "../cli/form_host.h"
#include <assert.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>

typedef struct fixture {
  cai_cli_form_host *host;
  cai_protocol_header shown;
  unsigned int begins, shown_count, dismissals, errors, validations;
  uint64_t error_attachment;
  int throttle, settlement;
} fixture;

static int publish(void *context, const cai_cli_form_frame *frame,
                   cai_error *error) {
  fixture *test = context;
  (void)error;
  switch (frame->operation) {
  case CAI_CLI_FORM_SHOW_BEGIN:
    ++test->begins;
    break;
  case CAI_CLI_FORM_SHOW_DATA:
    if (test->throttle)
      return CAI_ERR_LIMIT;
    assert(frame->header.sequence == 0U);
    assert(frame->length == 2U && memcmp(frame->data, "{}", 2U) == 0);
    break;
  case CAI_CLI_FORM_SHOW_END:
    ++test->shown_count;
    test->shown = frame->header;
    break;
  case CAI_CLI_FORM_ERROR:
    ++test->errors;
    test->error_attachment = frame->header.attachment;
    assert(frame->header.sequence == 1U);
    break;
  case CAI_CLI_FORM_DISMISS:
    ++test->dismissals;
    break;
  default:
    assert(0);
  }
  return CAI_OK;
}

static int validate(void *context, const char *content, size_t length,
                    unsigned int *field, cai_error *error) {
  fixture *test = context;
  (void)error;
  ++test->validations;
  if (length == 2U && memcmp(content, "{}", 2U) == 0)
    return CAI_OK;
  *field = 1U;
  return CAI_ERR_INVALID;
}

static void *collect(void *context) {
  fixture *test = context;
  cai_error error;
  cai_error_init(&error);
  test->settlement = cai_cli_form_host_wait(test->host, "{}", 2U, 2000L, NULL,
                                            validate, test, &error);
  cai_error_cleanup(&error);
  return NULL;
}

static pthread_t start(fixture *test) {
  pthread_t thread;
  struct pollfd wake;
  assert(pthread_create(&thread, NULL, collect, test) == 0);
  wake.fd = cai_cli_form_host_fd(test->host);
  wake.events = POLLIN;
  assert(poll(&wake, 1, 1000) == 1 && (wake.revents & POLLIN) != 0);
  return thread;
}

int main(void) {
  uint64_t audience[] = {7U, 8U};
  char answer_json[] = "{}";
  fixture test = {0};
  cai_cli_form_document answer = {0};
  pthread_t thread;
  assert(cai_cli_form_host_open(publish, &test, &test.host, NULL) == CAI_OK);
  thread = start(&test);
  test.throttle = 1;
  cai_cli_form_host_pump(test.host, 3U, 11U, audience, 2U);
  assert(test.begins == 2U && test.shown_count == 0U);
  test.throttle = 0;
  cai_cli_form_host_pump(test.host, 3U, 11U, audience, 2U);
  assert(test.begins == 2U && test.shown_count == 2U);
  answer.header = test.shown;
  answer.data = answer_json;
  answer.used = sizeof(answer_json) - 1U;
  cai_cli_form_host_answer(test.host, 99U, &answer);
  ++answer.header.conversation;
  cai_cli_form_host_answer(test.host, 7U, &answer);
  --answer.header.conversation;
  ++answer.header.generation;
  cai_cli_form_host_answer(test.host, 7U, &answer);
  --answer.header.generation;
  assert(test.validations == 0U);
  answer.used = 0U;
  cai_cli_form_host_answer(test.host, 7U, &answer);
  assert(test.errors == 1U && test.error_attachment == 7U);
  answer.used = sizeof(answer_json) - 1U;
  cai_cli_form_host_answer(test.host, 8U, &answer);
  cai_cli_form_host_answer(test.host, 7U, &answer);
  assert(pthread_join(thread, NULL) == 0 && test.settlement == CAI_OK);
  assert(test.validations == 2U && test.dismissals == 2U);
  thread = start(&test);
  cai_cli_form_host_pump(test.host, 3U, 11U, audience, 2U);
  answer.header = test.shown;
  cai_cli_form_host_pump(test.host, 4U, 11U, audience, 2U);
  cai_cli_form_host_answer(test.host, 8U, &answer);
  assert(pthread_join(thread, NULL) == 0 &&
         test.settlement == CAI_ERR_CANCELLED);
  assert(test.validations == 2U && test.dismissals == 4U);
  thread = start(&test);
  cai_cli_form_host_pump(test.host, 4U, 11U, NULL, 0U);
  assert(pthread_join(thread, NULL) == 0 &&
         test.settlement == CAI_ERR_CANCELLED);
  assert(test.shown_count == 4U);
  cai_cli_form_host_close(test.host);
  return 0;
}
