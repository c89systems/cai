#include <cai/auth.h>
#include <cai/cai.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void query(const char *url, const char *name, char *out, size_t size) {
  const char *start = strstr(url, name);
  size_t length;
  assert(start != NULL);
  start += strlen(name);
  length = strcspn(start, "&");
  assert(length != 0U && length < size);
  memcpy(out, start, length);
  out[length] = '\0';
}

static int login(const cai_chatgpt_login_config *config, const char *host,
                 const char *test, int returning, cai_error *error) {
  cai_chatgpt_login *flow = NULL;
  cai_chatgpt_login_request request;
  cai_chatgpt_login_response response;
  char *url = NULL;
  char state[128], nonce[128], target[512];
  int rc;

  assert(cai_siwc_login_start(config, host, &flow, &url, error) == CAI_OK);
  assert(strstr(url, "/api/accounts/authorize?") != NULL);
  assert(strstr(url, "ext_agent_host_id=urn%3Auuid%3A") != NULL);
  assert(strstr(url, returning ? "client_id=oaiapp_fixture"
                               : "client_id=dynamic_agent_client") != NULL);
  assert((strstr(url, "agent_name_hint=CAI") != NULL) == !returning);
  query(url, "&state=", state, sizeof(state));
  query(url, "&nonce=", nonce, sizeof(nonce));
  snprintf(target, sizeof(target), "/auth/callback?state=%s&code=%s:%s%s",
           strcmp(test, "state") == 0 ? "wrong" : state, test, nonce,
           returning ? "" : "&client_id=oaiapp_fixture");
  request.method = "GET";
  request.target = target;
  rc = cai_chatgpt_login_handle_callback(flow, &request, &response, error);
  if (strcmp(test, "state") == 0) {
    assert(rc == CAI_OK && response.status == 400 && !response.completed);
    assert(!cai_chatgpt_login_completed(flow));
  } else if (rc == CAI_OK) {
    assert(response.status == 200);
    assert(cai_chatgpt_login_completed(flow));
  } else {
    assert(!cai_chatgpt_login_completed(flow));
  }
  cai_chatgpt_login_response_cleanup(&response);
  cai_chatgpt_login_close(flow);
  cai_string_destroy(url);
  return rc;
}

static void inference(const char *issuer, cai_chatgpt_auth *auth,
                      cai_error *error) {
  cai_client_config config;
  cai_client *client = NULL;
  cai_model_catalog *catalog = NULL;
  cai_response_create_params *params = NULL;
  cai_sink *sink = NULL;
  char base[256];
  snprintf(base, sizeof(base), "%s/v1", issuer);
  cai_client_config_init(&config);
  config.chatgpt_auth = auth;
  config.base_url = base;
  config.metadata_provider = "siwc";
  assert(cai_client_open(&config, &client, error) == CAI_OK);
  assert(cai_client_list_models(client, CAI_MODEL_CATALOG_REFRESH_ONLINE,
                                &catalog, error) == CAI_OK);
  assert(catalog->count == 1U &&
         strcmp(catalog->entries[0].slug, "fixture-model") == 0);
  cai_model_catalog_close(catalog);
  assert(cai_response_create_params_new(&params, error) == CAI_OK);
  assert(params->set_model(params, "fixture-model", error) == CAI_OK);
  assert(params->add_text(params, "user", "Check SIWC", error) == CAI_OK);
  assert(params->set_max_output_tokens(params, 512, error) == CAI_OK);
  assert(params->set_max_tool_calls(params, 5, error) == CAI_OK);
  assert(params->set_store(params, 1, error) == CAI_OK);
  assert(params->add_function_tool(params, "local_tool", "Fixture tool",
                                   "{\"type\":\"object\",\"properties\":{}}", 0,
                                   error) == CAI_OK);
  assert(params->add_hosted_tool_json(params, "{\"type\":\"image_generation\"}",
                                      error) == CAI_OK);
  assert(cai_sink_stdout(&sink, error) == CAI_OK);
  assert(cai_client_stream_response_text(client, params, sink, error) ==
         CAI_OK);
  cai_sink_close(sink);
  cai_response_create_params_destroy(params);
  cai_client_close(client);
}

int main(int argc, char **argv) {
  cai_chatgpt_login_config config;
  cai_chatgpt_auth_config auth_config;
  cai_chatgpt_auth *auth = NULL, *second = NULL;
  cai_error error;
  struct stat status;
  char credential[1024], host[1024], *token = NULL;
  size_t i;
  static const struct {
    const char *kind, *message, *detail;
  } invalid[] = {
      {"nonce", "SIWC ID token claims did not validate",
       "JWT nonce is not accepted"},
      {"scope", "ChatGPT plan usage was not granted", NULL},
      {"signature", "SIWC ID token signature did not validate", NULL},
      {"issuer", "SIWC ID token claims did not validate",
       "JWT issuer is not accepted"},
      {"audience", "SIWC ID token claims did not validate",
       "JWT audience is not accepted"},
      {"expired", "SIWC ID token claims did not validate", "JWT is expired"},
      {"azp", "SIWC ID token account or authorized party is invalid", NULL},
      {"unknown-key", "SIWC ID token has no matching RSA signing key", NULL}};

  assert(argc == 3);
  assert(snprintf(credential, sizeof(credential), "%s/siwc.json", argv[2]) <
         (int)sizeof(credential));
  assert(snprintf(host, sizeof(host), "%s/host-id", argv[2]) <
         (int)sizeof(host));
  cai_error_init(&error);
  cai_chatgpt_login_config_init(&config);
  config.auth_json_path = credential;
  config.issuer = argv[1];
  config.redirect_uri = "http://127.0.0.1:1455/auth/callback";
  assert(login(&config, host, "state", 0, &error) == CAI_OK);
  assert(access(credential, F_OK) != 0);
  for (i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    assert(login(&config, host, invalid[i].kind, 0, &error) != CAI_OK);
    assert(error.message != NULL &&
           strcmp(error.message, invalid[i].message) == 0);
    if (invalid[i].detail != NULL)
      assert(error.detail != NULL &&
             strcmp(error.detail, invalid[i].detail) == 0);
    assert(access(credential, F_OK) != 0);
    cai_error_cleanup(&error);
  }
  assert(login(&config, host, "valid", 0, &error) == CAI_OK);
  assert(stat(credential, &status) == 0 && (status.st_mode & 0777U) == 0600U);
  assert(login(&config, host, "account", 1, &error) != CAI_OK);
  assert(strcmp(error.message, "SIWC sign-in returned a different account") ==
         0);
  cai_error_cleanup(&error);
  assert(login(&config, host, "array", 1, &error) == CAI_OK);
  assert(login(&config, host, "plain-key", 1, &error) == CAI_OK);
  cai_chatgpt_auth_config_init(&auth_config);
  auth_config.auth_json_path = credential;
  auth_config.issuer = argv[1];
  assert(cai_chatgpt_auth_open(&auth_config, &auth, &error) != CAI_OK);
  cai_error_cleanup(&error);
  assert(chmod(credential, 0644) == 0);
  assert(cai_siwc_auth_open(&auth_config, &auth, &error) != CAI_OK);
  cai_error_cleanup(&error);
  assert(chmod(credential, 0600) == 0);
  assert(cai_siwc_auth_open(&auth_config, &auth, &error) == CAI_OK);
  assert(cai_siwc_auth_open(&auth_config, &second, &error) == CAI_OK);
  assert(cai_chatgpt_auth_account_id(auth, &token, &error) == CAI_OK);
  assert(strcmp(token, "oaiapp_fixture:fixture-subject") == 0);
  cai_string_destroy(token);
  token = NULL;
  assert(cai_chatgpt_auth_refresh(auth, &error) == CAI_OK);
  assert(cai_chatgpt_auth_refresh(second, &error) == CAI_OK);
  assert(cai_chatgpt_auth_access_token(second, &token, &error) == CAI_OK);
  assert(strcmp(token, "renewed-access") == 0);
  cai_string_destroy(token);
  inference(argv[1], second, &error);
  cai_chatgpt_auth_close(second);
  cai_chatgpt_auth_close(auth);
  cai_error_cleanup(&error);
  return 0;
}
