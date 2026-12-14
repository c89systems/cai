#include <cai/auth.h>
#include <cai/cai.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct login_blob {
  char *bytes;
  size_t size;
} login_blob;

typedef struct login_source {
  const login_blob *blob;
  size_t offset;
} login_source;

static size_t read_login(void *context, void *out, size_t count,
                         cai_error *error) {
  login_source *input = context;
  size_t available = input->blob->size - input->offset;
  (void)error;
  if (count > available)
    count = available;
  memcpy(out, input->blob->bytes + input->offset, count);
  input->offset += count;
  return count;
}

static int load_login(void *context, const char *key, cai_source **out,
                      cai_error *error) {
  const login_blob *blob = context;
  login_source *input;
  cai_source_callbacks callbacks = {0};
  assert(strcmp(key, "siwc") == 0 || strcmp(key, "auth.json") == 0);
  *out = NULL;
  if (blob->bytes == NULL || strcmp(key, "siwc") != 0)
    return CAI_OK;
  input = calloc(1U, sizeof(*input));
  assert(input != NULL);
  input->blob = blob;
  callbacks.context = input;
  callbacks.read = read_login;
  callbacks.close = free;
  return cai_source_from_callbacks(&callbacks, out, error);
}

static int replace_login(void *context, const char *key, cai_source *input,
                         cai_error *error) {
  login_blob *blob = context;
  size_t size = 0U, count;
  char *bytes = malloc(8192U);
  assert(bytes != NULL && strcmp(key, "siwc") == 0);
  while (size < 8192U) {
    count = cai_source_read(input, bytes + size, 8192U - size, error);
    if (count == 0U)
      break;
    size += count;
  }
  assert(size < 8192U && error->code == CAI_OK);
  free(blob->bytes);
  blob->bytes = bytes;
  blob->size = size;
  return CAI_OK;
}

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
  assert(strstr(url, "ext_agent_host_id=urn%3Auuid%3A"
                     "01234567-89ab-4cde-8123-456789abcdef") != NULL);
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
  const char *host = "urn:uuid:01234567-89ab-4cde-8123-456789abcdef";
  cai_chatgpt_login *flow = NULL;
  char *url = NULL;
  login_blob blob = {0};
  cai_blob_store storage = {load_login, replace_login, NULL};
  char credential[1024], *token = NULL;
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
  storage.context = &blob;
  assert(snprintf(credential, sizeof(credential), "%s/siwc.json", argv[2]) <
         (int)sizeof(credential));
  cai_error_init(&error);
  cai_chatgpt_login_config_init(&config);
  config.storage = &storage;
  config.issuer = argv[1];
  config.redirect_uri = "http://127.0.0.1:1455/auth/callback";
  assert(cai_siwc_login_start(&config, credential, &flow, &url, &error) ==
         CAI_ERR_INVALID);
  assert(access(credential, F_OK) != 0);
  cai_error_cleanup(&error);
  assert(cai_siwc_login_start(&config,
                              "urn:uuid:01234567X89ab-4cde-8123-456789abcdef",
                              &flow, &url, &error) == CAI_ERR_INVALID);
  cai_error_cleanup(&error);
  assert(login(&config, host, "state", 0, &error) == CAI_OK);
  assert(blob.bytes == NULL);
  for (i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    assert(login(&config, host, invalid[i].kind, 0, &error) != CAI_OK);
    assert(error.message != NULL &&
           strcmp(error.message, invalid[i].message) == 0);
    if (invalid[i].detail != NULL)
      assert(error.detail != NULL &&
             strcmp(error.detail, invalid[i].detail) == 0);
    assert(blob.bytes == NULL);
    cai_error_cleanup(&error);
  }
  assert(login(&config, host, "valid", 0, &error) == CAI_OK);
  assert(blob.bytes != NULL && access(credential, F_OK) != 0);
  assert(login(&config, host, "account", 1, &error) != CAI_OK);
  assert(strcmp(error.message, "SIWC sign-in returned a different account") ==
         0);
  cai_error_cleanup(&error);
  assert(login(&config, host, "array", 1, &error) == CAI_OK);
  assert(login(&config, host, "plain-key", 1, &error) == CAI_OK);
  cai_chatgpt_auth_config_init(&auth_config);
  auth_config.storage = &storage;
  auth_config.issuer = argv[1];
  assert(cai_chatgpt_auth_open(&auth_config, &auth, &error) != CAI_OK);
  cai_error_cleanup(&error);
  auth_config.storage = NULL;
  auth_config.auth_json_path = credential;
  assert(cai_siwc_auth_open(&auth_config, &auth, &error) != CAI_OK);
  cai_error_cleanup(&error);
  auth_config.auth_json_path = NULL;
  auth_config.storage = &storage;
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
  free(blob.bytes);
  cai_error_cleanup(&error);
  return 0;
}
