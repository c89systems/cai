/* Route the real sign-in and inference clients to the loopback SIWC peer. */
#include <cai/auth.h>
#include <cai/cai.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int __real_cai_siwc_login_start(const cai_chatgpt_login_config *, const char *,
                                cai_chatgpt_login **, char **, cai_error *);
int __real_cai_siwc_auth_open(const cai_chatgpt_auth_config *,
                              cai_chatgpt_auth **, cai_error *);
int __real_cai_client_open(const cai_client_config *, cai_client **,
                           cai_error *);
int __real_cai_client_open_deferred_auth(const cai_client_config *,
                                         cai_client **, cai_error *);
int __wrap_cai_siwc_login_start(const cai_chatgpt_login_config *, const char *,
                                cai_chatgpt_login **, char **, cai_error *);
int __wrap_cai_siwc_auth_open(const cai_chatgpt_auth_config *,
                              cai_chatgpt_auth **, cai_error *);
int __wrap_cai_client_open(const cai_client_config *, cai_client **,
                           cai_error *);
int __wrap_cai_client_open_deferred_auth(const cai_client_config *,
                                         cai_client **, cai_error *);

int __wrap_cai_siwc_login_start(const cai_chatgpt_login_config *config,
                                const char *host, cai_chatgpt_login **out,
                                char **url, cai_error *error) {
  cai_chatgpt_login_config selected = *config;
  const char *issuer = getenv("CAI_TEST_SIWC_ISSUER");
  if (issuer != NULL)
    selected.issuer = issuer;
  return __real_cai_siwc_login_start(&selected, host, out, url, error);
}

int __wrap_cai_siwc_auth_open(const cai_chatgpt_auth_config *config,
                              cai_chatgpt_auth **out, cai_error *error) {
  cai_chatgpt_auth_config selected = *config;
  const char *issuer = getenv("CAI_TEST_SIWC_ISSUER");
  if (issuer != NULL)
    selected.issuer = issuer;
  return __real_cai_siwc_auth_open(&selected, out, error);
}

static int open_client(const cai_client_config *config, cai_client **out,
                       cai_error *error, int deferred) {
  cai_client_config selected = *config;
  const char *issuer = getenv("CAI_TEST_SIWC_ISSUER");
  const char *berget = getenv("CAI_TEST_BERGET_BASE_URL");
  char base[128];
  if (issuer != NULL && selected.metadata_provider != NULL &&
      (strcmp(selected.metadata_provider, "siwc") == 0 ||
       strcmp(selected.metadata_provider, "chatgpt") == 0)) {
    snprintf(base, sizeof(base), "%s/v1", issuer);
    selected.base_url = base;
  }
  if (berget != NULL && selected.metadata_provider != NULL &&
      strcmp(selected.metadata_provider, "berget") == 0)
    selected.base_url = berget;
  return deferred ? __real_cai_client_open_deferred_auth(&selected, out, error)
                  : __real_cai_client_open(&selected, out, error);
}

int __wrap_cai_client_open(const cai_client_config *config, cai_client **out,
                           cai_error *error) {
  return open_client(config, out, error, 0);
}

int __wrap_cai_client_open_deferred_auth(const cai_client_config *config,
                                         cai_client **out, cai_error *error) {
  return open_client(config, out, error, 1);
}
