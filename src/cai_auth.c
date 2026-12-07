#define _XOPEN_SOURCE 700
#include "cai_internal.h"
#include "cai_process_child.h"
#include "cai_process_environment.h"

#include <cai/auth.h>

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CAI_AUTH_STORAGE_KEY_DEFAULT "auth.json"
#define CAI_AUTH_STORAGE_MAX_BYTES (1024U * 1024U)
#define CAI_SIWC_REGISTRATION_CLIENT "dynamic_agent_client"
#define CAI_SIWC_RESOURCE "https://api.openai.com/v1"
#define CAI_SIWC_TOKEN_PATH "/api/accounts/oauth/token"
#define CAI_SIWC_PLAN_SCOPE "chatgpt.tokens.use.direct"
#define CAI_SIWC_SCOPES                                                        \
  "openid profile email offline_access resource.invoke " CAI_SIWC_PLAN_SCOPE

typedef struct cai_auth_tokens_doc {
  char *id_token;
  char *access_token;
  char *refresh_token;
  char *account_id;
  char *scope;
  char *token_type;
  long long expires_in;
  int has_expires_in;
} cai_auth_tokens_doc;

typedef struct cai_auth_file_doc {
  char *auth_mode;
  cai_auth_tokens_doc tokens;
  char *last_refresh;
  char *client_id;
  long long expires_at;
  int has_expires_at;
} cai_auth_file_doc;

typedef struct cai_auth_refresh_request_doc {
  char *client_id;
  char *grant_type;
  char *refresh_token;
} cai_auth_refresh_request_doc;

typedef struct cai_auth_jwt_claims_doc {
  long long exp;
} cai_auth_jwt_claims_doc;

typedef struct cai_auth_jwt_account_doc {
  char *account_id;
} cai_auth_jwt_account_doc;

typedef struct cai_auth_jwt_identity_doc {
  cai_auth_jwt_account_doc auth;
} cai_auth_jwt_identity_doc;

typedef struct cai_auth_buffer {
  char *data;
  size_t length;
  size_t capacity;
} cai_auth_buffer;

typedef struct cai_chatgpt_auth_impl {
  cai_allocator allocator;
  char *auth_json_path;
  cai_blob_store storage;
  char *storage_key;
  int has_storage;
  char *issuer;
  char *client_id;
  long long refresh_window_seconds;
  long http_timeout_ms;
  int insecure_skip_verify;
  char *ca_bundle_path;
  char *ca_path;
  struct pslog_logger *logger;
  int logger_disabled;
  char *id_token;
  char *access_token;
  char *refresh_token;
  char *account_id;
  char *scope;
  long long expires_at;
  int siwc;
} cai_chatgpt_auth_impl;

typedef struct cai_chatgpt_login_impl {
  cai_allocator allocator;
  char *auth_json_path;
  cai_blob_store storage;
  char *storage_key;
  int has_storage;
  char *issuer;
  char *client_id;
  char *redirect_uri;
  char *callback_path;
  char *scopes;
  char *originator;
  char *state;
  char *code_verifier;
  char *authorize_url;
  long http_timeout_ms;
  int insecure_skip_verify;
  char *ca_bundle_path;
  char *ca_path;
  struct pslog_logger *logger;
  int logger_disabled;
  int completed;
  char *host_id;
  char *nonce;
  char *subject;
  int siwc;
} cai_chatgpt_login_impl;

static cai_chatgpt_auth_impl *
cai_chatgpt_auth_impl_from_public(cai_chatgpt_auth *auth) {
  return auth != NULL ? (cai_chatgpt_auth_impl *)auth->impl : NULL;
}

static const cai_chatgpt_login_impl *
cai_chatgpt_login_impl_from_const_public(const cai_chatgpt_login *login) {
  return login != NULL ? (const cai_chatgpt_login_impl *)login->impl : NULL;
}

static cai_chatgpt_login_impl *
cai_chatgpt_login_impl_from_public(cai_chatgpt_login *login) {
  return login != NULL ? (cai_chatgpt_login_impl *)login->impl : NULL;
}

static int cai_auth_allocator_is_empty(const cai_allocator *allocator) {
  return allocator->malloc_fn == NULL && allocator->realloc_fn == NULL &&
         allocator->free_fn == NULL;
}

static int cai_auth_allocator_is_complete(const cai_allocator *allocator) {
  return allocator->malloc_fn != NULL && allocator->realloc_fn != NULL &&
         allocator->free_fn != NULL;
}

enum { CAI_AUTH_TOKEN_ACCOUNT_ID_FIELD = 3 };

static const lonejson_field cai_auth_tokens_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_tokens_doc, id_token,
                                          "id_token"),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_tokens_doc, access_token,
                                          "access_token"),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_tokens_doc, refresh_token,
                                          "refresh_token"),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_tokens_doc, account_id,
                                          "account_id"),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_tokens_doc, scope, "scope"),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_tokens_doc, token_type,
                                          "token_type"),
    LONEJSON_FIELD_I64_PRESENT(cai_auth_tokens_doc, expires_in, has_expires_in,
                               "expires_in")};
LONEJSON_MAP_DEFINE(cai_auth_tokens_map, cai_auth_tokens_doc,
                    cai_auth_tokens_fields);

static const lonejson_field cai_auth_file_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_file_doc, auth_mode,
                                          "auth_mode"),
    LONEJSON_FIELD_OBJECT(cai_auth_file_doc, tokens, "tokens",
                          &cai_auth_tokens_map),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_file_doc, last_refresh,
                                          "last_refresh"),
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_file_doc, client_id,
                                          "client_id"),
    LONEJSON_FIELD_I64_PRESENT(cai_auth_file_doc, expires_at, has_expires_at,
                               "expires_at")};
LONEJSON_MAP_DEFINE(cai_auth_file_map, cai_auth_file_doc, cai_auth_file_fields);

static const lonejson_field cai_auth_refresh_request_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC(cai_auth_refresh_request_doc, client_id,
                                "client_id"),
    LONEJSON_FIELD_STRING_ALLOC(cai_auth_refresh_request_doc, grant_type,
                                "grant_type"),
    LONEJSON_FIELD_STRING_ALLOC(cai_auth_refresh_request_doc, refresh_token,
                                "refresh_token")};
LONEJSON_MAP_DEFINE(cai_auth_refresh_request_map, cai_auth_refresh_request_doc,
                    cai_auth_refresh_request_fields);

static const lonejson_field cai_auth_jwt_claims_fields[] = {
    LONEJSON_FIELD_I64(cai_auth_jwt_claims_doc, exp, "exp")};
LONEJSON_MAP_DEFINE(cai_auth_jwt_claims_map, cai_auth_jwt_claims_doc,
                    cai_auth_jwt_claims_fields);

static const lonejson_field cai_auth_jwt_account_fields[] = {
    LONEJSON_FIELD_STRING_ALLOC_OMIT_NULL(cai_auth_jwt_account_doc, account_id,
                                          "chatgpt_account_id")};
LONEJSON_MAP_DEFINE(cai_auth_jwt_account_map, cai_auth_jwt_account_doc,
                    cai_auth_jwt_account_fields);

static const lonejson_field cai_auth_jwt_identity_fields[] = {
    LONEJSON_FIELD_OBJECT(cai_auth_jwt_identity_doc, auth,
                          "https://api.openai.com/auth",
                          &cai_auth_jwt_account_map)};
LONEJSON_MAP_DEFINE(cai_auth_jwt_identity_map, cai_auth_jwt_identity_doc,
                    cai_auth_jwt_identity_fields);

static void cai_auth_secure_clear(char *value) {
  volatile char *p;
  size_t len;

  if (value == NULL) {
    return;
  }
  len = strlen(value);
  p = (volatile char *)value;
  while (len-- > 0U) {
    *p++ = '\0';
  }
}

static void cai_auth_free_secret(const cai_allocator *allocator, char *value) {
  cai_auth_secure_clear(value);
  cai_free_mem(allocator, value);
}

static int cai_auth_replace_secret(const cai_allocator *allocator, char **slot,
                                   const char *value, cai_error *error) {
  char *copy;

  copy = cai_strdup(allocator, value);
  if (value != NULL && copy == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth token");
  }
  cai_auth_free_secret(allocator, *slot);
  *slot = copy;
  return CAI_OK;
}

static int cai_auth_secret_equal(const char *a, const char *b) {
  if (a == NULL || b == NULL) {
    return a == b;
  }
  return strcmp(a, b) == 0;
}

static lonejson_status cai_auth_buffer_write(void *user, const void *data,
                                             size_t size,
                                             lonejson_error *error) {
  cai_auth_buffer *buffer;
  char *grown;
  size_t needed;
  size_t new_capacity;

  (void)error;
  buffer = (cai_auth_buffer *)user;
  needed = buffer->length + size + 1U;
  if (needed < buffer->length || needed < size) {
    return LONEJSON_STATUS_ALLOCATION_FAILED;
  }
  if (needed > buffer->capacity) {
    new_capacity = buffer->capacity == 0U ? 512U : buffer->capacity;
    while (new_capacity < needed) {
      new_capacity *= 2U;
    }
    grown = (char *)cai_realloc_mem(NULL, buffer->data, new_capacity);
    if (grown == NULL) {
      return LONEJSON_STATUS_ALLOCATION_FAILED;
    }
    buffer->data = grown;
    buffer->capacity = new_capacity;
  }
  if (size > 0U) {
    memcpy(buffer->data + buffer->length, data, size);
    buffer->length += size;
  }
  buffer->data[buffer->length] = '\0';
  return LONEJSON_STATUS_OK;
}

static size_t cai_auth_curl_write(char *ptr, size_t size, size_t nmemb,
                                  void *userdata) {
  cai_auth_buffer *buffer;
  lonejson_error json_error;
  size_t count;

  buffer = (cai_auth_buffer *)userdata;
  count = size * nmemb;
  if ((size != 0U && count / size != nmemb) ||
      count > CAI_AUTH_STORAGE_MAX_BYTES - buffer->length) {
    return 0U;
  }
  lonejson_error_init(&json_error);
  if (cai_auth_buffer_write(buffer, ptr, count, &json_error) !=
      LONEJSON_STATUS_OK) {
    return 0U;
  }
  return count;
}

static int cai_auth_serialize_cstr(const lonejson_map *map, void *doc,
                                   char **out, cai_error *error) {
  cai_auth_buffer buffer;
  lonejson_error json_error;
  lonejson_status status;

  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth JSON output pointer is required");
  }
  *out = NULL;
  memset(&buffer, 0, sizeof(buffer));
  lonejson_error_init(&json_error);
  status = CAI_LJ->serialize_sink(CAI_LJ, map, doc, cai_auth_buffer_write,
                                  &buffer, &json_error);
  if (status != LONEJSON_STATUS_OK) {
    cai_free_mem(NULL, buffer.data);
    return cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                                "failed to serialize auth JSON",
                                json_error.message);
  }
  *out = buffer.data != NULL ? buffer.data : cai_strdup(NULL, "");
  if (*out == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth JSON");
  }
  return CAI_OK;
}

static int cai_auth_path_join(char **out, const char *left, const char *right,
                              cai_error *error) {
  char *path;
  size_t left_len;
  size_t right_len;
  size_t need_slash;

  if (out == NULL || left == NULL || left[0] == '\0' || right == NULL ||
      right[0] == '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth path components are required");
  }
  *out = NULL;
  left_len = strlen(left);
  right_len = strlen(right);
  need_slash = left[left_len - 1U] == '/' ? 0U : 1U;
  if (left_len + need_slash + right_len + 1U < left_len) {
    return cai_set_error(error, CAI_ERR_INVALID, "auth path is too long");
  }
  path = (char *)cai_alloc(NULL, left_len + need_slash + right_len + 1U);
  if (path == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth path");
  }
  memcpy(path, left, left_len);
  if (need_slash) {
    path[left_len] = '/';
  }
  memcpy(path + left_len + need_slash, right, right_len);
  path[left_len + need_slash + right_len] = '\0';
  *out = path;
  return CAI_OK;
}

static int cai_auth_is_absolute_path(const char *path) {
  return path != NULL && path[0] == '/';
}

int cai_chatgpt_auth_default_path(char **out, cai_error *error) {
  const char *xdg;
  const char *home;
  char *base;
  char *dir;
  int rc;

  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth path output pointer is required");
  }
  *out = NULL;
  xdg = getenv("XDG_STATE_HOME");
  if (cai_auth_is_absolute_path(xdg)) {
    dir = NULL;
    rc = cai_auth_path_join(&dir, xdg, "cai", error);
    if (rc == CAI_OK) {
      rc = cai_auth_path_join(out, dir, "auth.json", error);
    }
    cai_free_mem(NULL, dir);
    return rc;
  }

  home = getenv("HOME");
  if (!cai_auth_is_absolute_path(home)) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "HOME is required for default ChatGPT auth path");
  }
  base = NULL;
  dir = NULL;
  rc = cai_auth_path_join(&base, home, ".local", error);
  if (rc == CAI_OK) {
    rc = cai_auth_path_join(&dir, base, "state", error);
  }
  cai_free_mem(NULL, base);
  base = NULL;
  if (rc == CAI_OK) {
    rc = cai_auth_path_join(&base, dir, "cai", error);
  }
  cai_free_mem(NULL, dir);
  dir = NULL;
  if (rc == CAI_OK) {
    rc = cai_auth_path_join(out, base, "auth.json", error);
  }
  cai_free_mem(NULL, base);
  cai_free_mem(NULL, dir);
  return rc;
}

static int cai_auth_read_file(const char *path, int private_file, char **out,
                              cai_error *error) {
  FILE *fp;
  char *data;
  long size;
  size_t read_count;

  if (path == NULL || path[0] == '\0' || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth JSON path and output are required");
  }
  *out = NULL;
  if (private_file) {
    struct stat info;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
      return cai_set_error(error, CAI_ERR_TRANSPORT, "cannot open SIWC state");
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_uid != geteuid() || (info.st_mode & 077U) != 0U) {
      close(fd);
      return cai_set_error(error, CAI_ERR_INVALID,
                           "SIWC credentials require a private, owned file");
    }
    fp = fdopen(fd, "rb");
    if (fp == NULL)
      close(fd);
  } else
    fp = fopen(path, "rb");
  if (fp == NULL) {
    return cai_set_error(error, CAI_ERR_TRANSPORT, "failed to open auth JSON");
  }
  if (fseek(fp, 0L, SEEK_END) != 0) {
    fclose(fp);
    return cai_set_error(error, CAI_ERR_TRANSPORT, "failed to seek auth JSON");
  }
  size = ftell(fp);
  if (size < 0L || size > (long)CAI_AUTH_STORAGE_MAX_BYTES) {
    fclose(fp);
    return cai_set_error(error, CAI_ERR_TRANSPORT, "failed to size auth JSON");
  }
  if (fseek(fp, 0L, SEEK_SET) != 0) {
    fclose(fp);
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to rewind auth JSON");
  }
  data = (char *)cai_alloc(NULL, (size_t)size + 1U);
  if (data == NULL) {
    fclose(fp);
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth JSON");
  }
  read_count = fread(data, 1U, (size_t)size, fp);
  fclose(fp);
  if (read_count != (size_t)size) {
    cai_free_mem(NULL, data);
    return cai_set_error(error, CAI_ERR_TRANSPORT, "failed to read auth JSON");
  }
  data[read_count] = '\0';
  *out = data;
  return CAI_OK;
}

static int cai_siwc_private_file(const char *path, int *exists,
                                 cai_error *error) {
  struct stat info;

  *exists = 0;
  if (lstat(path, &info) == 0) {
    if (!S_ISREG(info.st_mode) || info.st_uid != geteuid() ||
        (info.st_mode & 077U) != 0U)
      return cai_set_error(error, CAI_ERR_INVALID,
                           "SIWC credentials require a private, owned file");
    *exists = 1;
    return CAI_OK;
  }
  return errno == ENOENT ? CAI_OK
                         : cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                                                "inspect SIWC credential file",
                                                strerror(errno));
}

static int cai_siwc_has_plan_scope(const char *scope) {
  while (scope != NULL && *scope != '\0') {
    size_t length = strcspn(scope, " ");
    if (length == sizeof(CAI_SIWC_PLAN_SCOPE) - 1U &&
        strncmp(scope, CAI_SIWC_PLAN_SCOPE, length) == 0)
      return 1;
    scope += length;
    scope += strspn(scope, " ");
  }
  return 0;
}

static int cai_auth_read_storage(const cai_blob_store *storage, const char *key,
                                 char **out, cai_error *error) {
  cai_auth_buffer buffer;
  cai_error source_error;
  cai_source *source;
  char chunk[4096];
  size_t nread;
  int rc;

  if (storage == NULL || storage->load == NULL || key == NULL ||
      key[0] == '\0' || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth storage and key are required");
  }
  *out = NULL;
  source = NULL;
  rc = storage->load(storage->context, key, &source, error);
  if (rc != CAI_OK) {
    return rc;
  }
  if (source == NULL) {
    return cai_set_error(error, CAI_ERR_TRANSPORT, "auth JSON is not stored");
  }
  memset(&buffer, 0, sizeof(buffer));
  cai_error_init(&source_error);
  for (;;) {
    nread = source->read(source, chunk, sizeof(chunk), &source_error);
    if (nread == 0U) {
      break;
    }
    if (nread > CAI_AUTH_STORAGE_MAX_BYTES - buffer.length) {
      cai_source_close(source);
      cai_error_cleanup(&source_error);
      cai_auth_secure_clear(buffer.data);
      cai_free_mem(NULL, buffer.data);
      return cai_set_error(error, CAI_ERR_LIMIT,
                           "auth JSON storage value exceeds CAI limit");
    }
    if (cai_auth_buffer_write(&buffer, chunk, nread, NULL) !=
        LONEJSON_STATUS_OK) {
      cai_source_close(source);
      cai_error_cleanup(&source_error);
      cai_auth_secure_clear(buffer.data);
      cai_free_mem(NULL, buffer.data);
      return cai_set_error(error, CAI_ERR_NOMEM, "failed to read auth JSON");
    }
  }
  cai_source_close(source);
  if (source_error.code != CAI_OK) {
    rc = cai_set_error_detail(error, source_error.code,
                              "failed to read auth JSON from storage",
                              source_error.message);
    cai_error_cleanup(&source_error);
    cai_auth_secure_clear(buffer.data);
    cai_free_mem(NULL, buffer.data);
    return rc;
  }
  cai_error_cleanup(&source_error);
  *out = buffer.data != NULL ? buffer.data : cai_strdup(NULL, "");
  if (*out == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth JSON");
  }
  return CAI_OK;
}

typedef struct cai_auth_memory_source {
  const char *data;
  size_t length;
  size_t offset;
} cai_auth_memory_source;

static size_t cai_auth_memory_source_read(void *context, void *buffer,
                                          size_t count, cai_error *error) {
  cai_auth_memory_source *source;
  size_t amount;

  (void)error;
  source = (cai_auth_memory_source *)context;
  if (source == NULL || buffer == NULL || source->offset >= source->length) {
    return 0U;
  }
  amount = source->length - source->offset;
  if (amount > count) {
    amount = count;
  }
  memcpy(buffer, source->data + source->offset, amount);
  source->offset += amount;
  return amount;
}

static int cai_auth_write_storage(const cai_blob_store *storage,
                                  const char *key, const char *json,
                                  cai_error *error) {
  cai_auth_memory_source context;
  cai_source_callbacks callbacks;
  cai_source *source;
  int rc;

  if (storage == NULL || storage->replace == NULL || key == NULL ||
      key[0] == '\0' || json == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth storage, key, and JSON are required");
  }
  memset(&context, 0, sizeof(context));
  context.data = json;
  context.length = strlen(json);
  memset(&callbacks, 0, sizeof(callbacks));
  callbacks.read = cai_auth_memory_source_read;
  callbacks.context = &context;
  source = NULL;
  rc = cai_source_from_callbacks(&callbacks, &source, error);
  if (rc != CAI_OK) {
    return rc;
  }
  rc = storage->replace(storage->context, key, source, error);
  cai_source_close(source);
  return rc;
}

static int cai_auth_mkdirs_for_file(const char *path, cai_error *error) {
  char *copy;
  char *p;

  copy = cai_strdup(NULL, path);
  if (copy == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth path");
  }
  for (p = copy + 1; *p != '\0'; p++) {
    if (*p == '/') {
      *p = '\0';
      if (mkdir(copy, 0700) != 0 && errno != EEXIST) {
        int rc;
        rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                                  "failed to create auth directory", copy);
        cai_free_mem(NULL, copy);
        return rc;
      }
      *p = '/';
    }
  }
  cai_free_mem(NULL, copy);
  return CAI_OK;
}

static int cai_auth_write_file(const char *path, const char *json,
                               cai_error *error) {
#if defined(__unix__) || defined(__APPLE__)
  char *template_path;
  char *slash;
  char *allocated_dir_path;
  const char *dir_path;
  size_t path_len;
  size_t suffix_len;
  size_t dir_len;
  size_t written;
  size_t json_len;
  ssize_t n;
  int fd;
  int dir_fd;
  int saved_errno;
#else
  FILE *fp;
#endif
  int rc;

  rc = cai_auth_mkdirs_for_file(path, error);
  if (rc != CAI_OK) {
    return rc;
  }
#if defined(__unix__) || defined(__APPLE__)
  path_len = strlen(path);
  suffix_len = sizeof(".tmp.XXXXXX") - 1U;
  template_path = (char *)cai_alloc(NULL, path_len + suffix_len + 1U);
  if (template_path == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate auth temp path");
  }
  memcpy(template_path, path, path_len);
  memcpy(template_path + path_len, ".tmp.XXXXXX", suffix_len + 1U);
  allocated_dir_path = NULL;
  dir_path = NULL;
  fd = mkstemp(template_path);
  if (fd < 0) {
    cai_free_mem(NULL, template_path);
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to open temporary auth JSON for writing");
  }
  if (fchmod(fd, 0600) != 0) {
    saved_errno = errno;
    close(fd);
    unlink(template_path);
    cai_free_mem(NULL, template_path);
    errno = saved_errno;
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to chmod temporary auth JSON");
  }
  json_len = strlen(json);
  written = 0U;
  while (written < json_len) {
    n = write(fd, json + written, json_len - written);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      saved_errno = errno;
      close(fd);
      unlink(template_path);
      cai_free_mem(NULL, template_path);
      errno = saved_errno;
      return cai_set_error(error, CAI_ERR_TRANSPORT,
                           "failed to write temporary auth JSON");
    }
    written += (size_t)n;
  }
  if (fsync(fd) != 0) {
    saved_errno = errno;
    close(fd);
    unlink(template_path);
    cai_free_mem(NULL, template_path);
    errno = saved_errno;
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to sync temporary auth JSON");
  }
  if (close(fd) != 0) {
    saved_errno = errno;
    unlink(template_path);
    cai_free_mem(NULL, template_path);
    errno = saved_errno;
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to close temporary auth JSON");
  }
  slash = strrchr(path, '/');
  if (slash == NULL) {
    dir_path = ".";
  } else if (slash == path) {
    dir_path = "/";
  } else {
    dir_len = (size_t)(slash - path);
    allocated_dir_path = (char *)cai_alloc(NULL, dir_len + 1U);
    if (allocated_dir_path == NULL) {
      cai_free_mem(NULL, template_path);
      return cai_set_error(error, CAI_ERR_NOMEM,
                           "failed to allocate auth directory path");
    }
    memcpy(allocated_dir_path, path, dir_len);
    allocated_dir_path[dir_len] = '\0';
    dir_path = allocated_dir_path;
  }
  if (rename(template_path, path) != 0) {
    saved_errno = errno;
    unlink(template_path);
    cai_free_mem(NULL, allocated_dir_path);
    cai_free_mem(NULL, template_path);
    errno = saved_errno;
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to replace auth JSON");
  }
  dir_fd = open(dir_path, O_RDONLY);
  if (dir_fd >= 0) {
    (void)fsync(dir_fd);
    close(dir_fd);
  }
  cai_free_mem(NULL, allocated_dir_path);
  cai_free_mem(NULL, template_path);
#else
  fp = fopen(path, "wb");
  if (fp == NULL) {
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to open auth JSON for writing");
  }
  if (fwrite(json, 1U, strlen(json), fp) != strlen(json) || fflush(fp) != 0) {
    fclose(fp);
    return cai_set_error(error, CAI_ERR_TRANSPORT, "failed to write auth JSON");
  }
  fclose(fp);
#endif
  return CAI_OK;
}

static int cai_auth_urlsafe_b64_decode(const char *text, unsigned char **out,
                                       size_t *out_len, cai_error *error) {
  unsigned char *decoded;
  size_t len;
  size_t capacity;
  size_t i;
  size_t j;
  int bits;
  unsigned int buffer;
  unsigned int value;
  char ch;

  if (text == NULL || out == NULL || out_len == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "base64 input and output are required");
  }
  *out = NULL;
  *out_len = 0U;
  len = strlen(text);
  capacity = (len * 3U) / 4U + 4U;
  decoded = (unsigned char *)cai_alloc(NULL, capacity);
  if (decoded == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate base64");
  }
  buffer = 0U;
  bits = 0;
  j = 0U;
  for (i = 0U; i < len; i++) {
    ch = text[i];
    if (ch >= 'A' && ch <= 'Z') {
      value = (unsigned int)(ch - 'A');
    } else if (ch >= 'a' && ch <= 'z') {
      value = 26U + (unsigned int)(ch - 'a');
    } else if (ch >= '0' && ch <= '9') {
      value = 52U + (unsigned int)(ch - '0');
    } else if (ch == '-') {
      value = 62U;
    } else if (ch == '_') {
      value = 63U;
    } else {
      cai_free_mem(NULL, decoded);
      return cai_set_error(error, CAI_ERR_PROTOCOL,
                           "invalid base64url character");
    }
    buffer = (buffer << 6) | value;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      decoded[j++] = (unsigned char)((buffer >> bits) & 0xFFU);
    }
  }
  *out = decoded;
  *out_len = j;
  return CAI_OK;
}

static int cai_auth_urlsafe_b64_encode(const unsigned char *data, size_t len,
                                       char **out, cai_error *error) {
  static const char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  char *encoded;
  size_t out_len;
  size_t rem;
  size_t i;
  size_t j;
  unsigned int value;

  if (data == NULL || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "base64 input and output are required");
  }
  *out = NULL;
  out_len = ((len + 2U) / 3U) * 4U;
  rem = len % 3U;
  if (rem == 1U) {
    out_len -= 2U;
  } else if (rem == 2U) {
    out_len -= 1U;
  }
  encoded = (char *)cai_alloc(NULL, out_len + 1U);
  if (encoded == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate base64");
  }
  i = 0U;
  j = 0U;
  while (i + 3U <= len) {
    value = ((unsigned int)data[i] << 16) | ((unsigned int)data[i + 1U] << 8) |
            (unsigned int)data[i + 2U];
    encoded[j++] = alphabet[(value >> 18) & 63U];
    encoded[j++] = alphabet[(value >> 12) & 63U];
    encoded[j++] = alphabet[(value >> 6) & 63U];
    encoded[j++] = alphabet[value & 63U];
    i += 3U;
  }
  if (i < len) {
    value = (unsigned int)data[i] << 16;
    if (i + 1U < len) {
      value |= (unsigned int)data[i + 1U] << 8;
    }
    encoded[j++] = alphabet[(value >> 18) & 63U];
    encoded[j++] = alphabet[(value >> 12) & 63U];
    if (i + 1U < len) {
      encoded[j++] = alphabet[(value >> 6) & 63U];
    }
  }
  encoded[j] = '\0';
  *out = encoded;
  return CAI_OK;
}

static int cai_auth_random_bytes(unsigned char *out, size_t len,
                                 cai_error *error) {
  FILE *fp;
  size_t got;

  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID, "random output is required");
  }
  fp = fopen("/dev/urandom", "rb");
  if (fp == NULL) {
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to open system random source");
  }
  got = fread(out, 1U, len, fp);
  fclose(fp);
  if (got != len) {
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "failed to read system random source");
  }
  return CAI_OK;
}

static int cai_auth_random_b64(size_t byte_count, char **out,
                               cai_error *error) {
  unsigned char bytes[48];
  int rc;

  if (byte_count > sizeof(bytes)) {
    return cai_set_error(error, CAI_ERR_INVALID, "random request too large");
  }
  rc = cai_auth_random_bytes(bytes, byte_count, error);
  if (rc != CAI_OK) {
    return rc;
  }
  rc = cai_auth_urlsafe_b64_encode(bytes, byte_count, out, error);
  memset(bytes, 0, sizeof(bytes));
  return rc;
}

static int cai_auth_pkce_challenge(const char *verifier, char **out,
                                   cai_error *error) {
  unsigned char digest[SHA256_DIGEST_LENGTH];
  int rc;

  if (verifier == NULL || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "PKCE verifier and output are required");
  }
  SHA256((const unsigned char *)verifier, strlen(verifier), digest);
  rc = cai_auth_urlsafe_b64_encode(digest, sizeof(digest), out, error);
  memset(digest, 0, sizeof(digest));
  return rc;
}

static int cai_auth_jwt_payload(const char *jwt, char **out, cai_error *error) {
  const char *first;
  const char *second;
  char *payload_b64;
  unsigned char *payload;
  size_t payload_b64_len;
  size_t payload_len;
  int rc;

  if (jwt == NULL || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "JWT and payload output are required");
  }
  *out = NULL;
  first = strchr(jwt, '.');
  second = first != NULL ? strchr(first + 1, '.') : NULL;
  if (first == NULL || second == NULL || first[1] == '\0') {
    return cai_set_error(error, CAI_ERR_PROTOCOL, "invalid JWT format");
  }
  payload_b64_len = (size_t)(second - first - 1);
  payload_b64 = cai_strndup(NULL, first + 1, payload_b64_len);
  if (payload_b64 == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate JWT payload");
  }
  payload = NULL;
  payload_len = 0U;
  rc = cai_auth_urlsafe_b64_decode(payload_b64, &payload, &payload_len, error);
  cai_free_mem(NULL, payload_b64);
  if (rc != CAI_OK) {
    return rc;
  }
  *out = (char *)payload;
  (*out)[payload_len] = '\0';
  return CAI_OK;
}

static int cai_auth_jwt_exp(const char *jwt, long long *out_exp,
                            cai_error *error) {
  cai_auth_jwt_claims_doc claims;
  lonejson_error json_error;
  char *payload;
  lonejson_status status;

  if (out_exp == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "JWT expiry output is required");
  }
  *out_exp = 0;
  payload = NULL;
  if (cai_auth_jwt_payload(jwt, &payload, error) != CAI_OK) {
    return error != NULL ? error->code : CAI_ERR_PROTOCOL;
  }
  memset(&claims, 0, sizeof(claims));
  status = CAI_LJ->init(CAI_LJ, &cai_auth_jwt_claims_map, &claims, &json_error);
  if (status == LONEJSON_STATUS_OK)
    status = CAI_LJ->parse_cstr(CAI_LJ, &cai_auth_jwt_claims_map, &claims,
                                payload, &json_error);
  cai_free_mem(NULL, payload);
  if (status != LONEJSON_STATUS_OK) {
    CAI_LJ->cleanup(CAI_LJ, &cai_auth_jwt_claims_map, &claims, NULL);
    return cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                                "failed to parse JWT claims",
                                json_error.message);
  }
  *out_exp = claims.exp;
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_jwt_claims_map, &claims, NULL);
  return CAI_OK;
}

/** Read routing metadata from credentials already supplied by the issuer or
 * credential store. Opaque tokens and tokens without this claim are valid. */
static int cai_auth_complete_account_id(cai_auth_tokens_doc *document,
                                        cai_error *error) {
  const char *tokens[2];
  size_t i;

  if (document->account_id != NULL && document->account_id[0] != '\0')
    return CAI_OK;
  tokens[0] = document->id_token;
  tokens[1] = document->access_token;
  for (i = 0U; i < sizeof(tokens) / sizeof(tokens[0]); ++i) {
    cai_auth_jwt_identity_doc claims = {0};
    char *payload = NULL;
    lonejson_status status;
    int rc;

    if (tokens[i] == NULL)
      continue;
    rc = cai_auth_jwt_payload(tokens[i], &payload, NULL);
    if (rc == CAI_ERR_NOMEM)
      return cai_set_error(error, rc, "allocate ChatGPT token claims");
    if (rc != CAI_OK)
      continue;
    status = CAI_LJ->init(CAI_LJ, &cai_auth_jwt_identity_map, &claims, NULL);
    if (status == LONEJSON_STATUS_OK)
      status = CAI_LJ->parse_cstr(CAI_LJ, &cai_auth_jwt_identity_map, &claims,
                                  payload, NULL);
    cai_auth_free_secret(NULL, payload);
    if (status == LONEJSON_STATUS_OK && claims.auth.account_id != NULL &&
        claims.auth.account_id[0] != '\0' &&
        strpbrk(claims.auth.account_id, "\r\n") == NULL)
      status = CAI_LJ->record_assign_string(
          CAI_LJ, &cai_auth_tokens_map, document,
          &cai_auth_tokens_fields[CAI_AUTH_TOKEN_ACCOUNT_ID_FIELD],
          claims.auth.account_id, strlen(claims.auth.account_id), NULL);
    CAI_LJ->cleanup(CAI_LJ, &cai_auth_jwt_identity_map, &claims, NULL);
    if (status == LONEJSON_STATUS_ALLOCATION_FAILED)
      return cai_set_error(error, CAI_ERR_NOMEM, "allocate ChatGPT account ID");
    if (document->account_id != NULL && document->account_id[0] != '\0')
      return CAI_OK;
  }
  return CAI_OK;
}

void cai_chatgpt_auth_config_init(cai_chatgpt_auth_config *config) {
  if (config == NULL) {
    return;
  }
  memset(config, 0, sizeof(*config));
}

static int cai_chatgpt_auth_parse_file(cai_chatgpt_auth_impl *auth,
                                       cai_auth_file_doc *doc,
                                       cai_error *error) {
  char *json;
  lonejson_error json_error;
  lonejson_status status;
  int rc, exists;

  json = NULL;
  memset(doc, 0, sizeof(*doc));
  if (CAI_LJ->init(CAI_LJ, &cai_auth_file_map, doc, &json_error) !=
      LONEJSON_STATUS_OK)
    return cai_set_error_detail(error, CAI_ERR_NOMEM,
                                "initialize authentication record",
                                json_error.message);
  if (auth->siwc) {
    rc = cai_siwc_private_file(auth->auth_json_path, &exists, error);
    if (rc != CAI_OK)
      return rc;
    if (!exists)
      return cai_set_error(error, CAI_ERR_INVALID,
                           "SIWC credential file is missing");
  }
  rc = auth->has_storage
           ? cai_auth_read_storage(&auth->storage, auth->storage_key, &json,
                                   error)
           : cai_auth_read_file(auth->auth_json_path, auth->siwc, &json, error);
  if (rc != CAI_OK) {
    return rc;
  }
  lonejson_error_init(&json_error);
  status =
      CAI_LJ->parse_cstr(CAI_LJ, &cai_auth_file_map, doc, json, &json_error);
  cai_auth_secure_clear(json);
  cai_free_mem(NULL, json);
  if (status != LONEJSON_STATUS_OK) {
    if (auth->siwc)
      return cai_set_error(error, CAI_ERR_PROTOCOL,
                           "invalid saved SIWC credentials");
    return cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                                "failed to parse auth JSON",
                                json_error.message);
  }
  if (!cai_auth_secret_equal(doc->auth_mode, auth->siwc ? "siwc" : "chatgpt") ||
      doc->tokens.access_token == NULL || doc->tokens.refresh_token == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth JSON does not contain ChatGPT tokens");
  }
  if (auth->siwc) {
    if (doc->client_id == NULL || strncmp(doc->client_id, "oaiapp_", 7U) != 0 ||
        doc->tokens.account_id == NULL || !doc->has_expires_at ||
        !cai_siwc_has_plan_scope(doc->tokens.scope))
      return cai_set_error(error, CAI_ERR_INVALID,
                           "incomplete SIWC plan credentials");
    return CAI_OK;
  }
  return cai_auth_complete_account_id(&doc->tokens, error);
}

static int cai_chatgpt_auth_apply_doc(cai_chatgpt_auth_impl *auth,
                                      const cai_auth_file_doc *doc,
                                      cai_error *error) {
  int rc;

  rc = cai_auth_replace_secret(&auth->allocator, &auth->id_token,
                               doc->tokens.id_token, error);
  if (rc == CAI_OK) {
    rc = cai_auth_replace_secret(&auth->allocator, &auth->access_token,
                                 doc->tokens.access_token, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_replace_secret(&auth->allocator, &auth->refresh_token,
                                 doc->tokens.refresh_token, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_replace_secret(&auth->allocator, &auth->account_id,
                                 doc->tokens.account_id, error);
  }
  if (rc == CAI_OK && auth->siwc) {
    rc = cai_auth_replace_secret(&auth->allocator, &auth->scope,
                                 doc->tokens.scope, error);
    if (rc == CAI_OK)
      rc = cai_auth_replace_secret(&auth->allocator, &auth->client_id,
                                   doc->client_id, error);
    if (rc == CAI_OK)
      auth->expires_at = doc->expires_at;
  }
  return rc;
}

static int cai_chatgpt_auth_load(cai_chatgpt_auth_impl *auth,
                                 cai_error *error) {
  cai_auth_file_doc doc;
  int rc;

  rc = cai_chatgpt_auth_parse_file(auth, &doc, error);
  if (rc == CAI_OK) {
    rc = cai_chatgpt_auth_apply_doc(auth, &doc, error);
  }
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_file_map, &doc, NULL);
  return rc;
}

static int cai_chatgpt_auth_reload_changed(cai_chatgpt_auth_impl *auth,
                                           int *out_changed, cai_error *error) {
  cai_auth_file_doc doc;
  int changed;
  int rc;

  if (out_changed == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "reload changed output is required");
  }
  *out_changed = 0;
  rc = cai_chatgpt_auth_parse_file(auth, &doc, error);
  if (rc != CAI_OK) {
    CAI_LJ->cleanup(CAI_LJ, &cai_auth_file_map, &doc, NULL);
    return rc;
  }
  changed =
      !cai_auth_secret_equal(auth->id_token, doc.tokens.id_token) ||
      !cai_auth_secret_equal(auth->access_token, doc.tokens.access_token) ||
      !cai_auth_secret_equal(auth->refresh_token, doc.tokens.refresh_token) ||
      !cai_auth_secret_equal(auth->account_id, doc.tokens.account_id) ||
      (auth->siwc && (auth->expires_at != doc.expires_at ||
                      !cai_auth_secret_equal(auth->scope, doc.tokens.scope)));
  if ((auth->siwc && !cai_auth_secret_equal(auth->client_id, doc.client_id)) ||
      (changed && auth->account_id != NULL &&
       (doc.tokens.account_id == NULL ||
        strcmp(auth->account_id, doc.tokens.account_id) != 0))) {
    CAI_LJ->cleanup(CAI_LJ, &cai_auth_file_map, &doc, NULL);
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth JSON changed to a different ChatGPT account");
  }
  if (changed) {
    rc = cai_chatgpt_auth_apply_doc(auth, &doc, error);
  }
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_file_map, &doc, NULL);
  if (rc == CAI_OK) {
    *out_changed = changed;
  }
  return rc;
}

static int cai_auth_open(const cai_chatgpt_auth_config *config, int siwc,
                         cai_chatgpt_auth **out, cai_error *error) {
  cai_chatgpt_auth_config defaults;
  const cai_chatgpt_auth_config *effective;
  cai_chatgpt_auth *auth;
  cai_chatgpt_auth_impl *impl;
  char *default_auth_json_path;
  const char *auth_json_path;
  int rc;

  default_auth_json_path = NULL;
  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth output pointer is required");
  }
  *out = NULL;
  if (config == NULL) {
    cai_chatgpt_auth_config_init(&defaults);
    effective = &defaults;
  } else {
    effective = config;
  }
  if (!cai_auth_allocator_is_empty(&effective->allocator) &&
      !cai_auth_allocator_is_complete(&effective->allocator)) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "custom allocator requires malloc, realloc, and free");
  }
  auth_json_path = effective->auth_json_path;
  if (siwc && (effective->storage != NULL || auth_json_path == NULL ||
               auth_json_path[0] != '/'))
    return cai_set_error(error, CAI_ERR_INVALID,
                         "SIWC requires an absolute local credential file");
  if (effective->storage != NULL && auth_json_path != NULL &&
      auth_json_path[0] != '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth storage and auth_json_path are exclusive");
  }
  if (effective->storage != NULL && (effective->storage->load == NULL ||
                                     effective->storage->replace == NULL)) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth storage requires load and replace callbacks");
  }
  if (effective->storage == NULL && effective->storage_key != NULL &&
      effective->storage_key[0] != '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth storage_key requires auth storage");
  }
  if (effective->storage == NULL &&
      (auth_json_path == NULL || auth_json_path[0] == '\0')) {
    rc = cai_chatgpt_auth_default_path(&default_auth_json_path, error);
    if (rc != CAI_OK) {
      return rc;
    }
    auth_json_path = default_auth_json_path;
  }
  auth = (cai_chatgpt_auth *)cai_alloc(&effective->allocator, sizeof(*auth));
  if (auth == NULL) {
    cai_free_mem(NULL, default_auth_json_path);
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth");
  }
  memset(auth, 0, sizeof(*auth));
  auth->allocator = effective->allocator;
  auth->access_token = cai_chatgpt_auth_access_token;
  auth->account_id = cai_chatgpt_auth_account_id;
  auth->refresh = cai_chatgpt_auth_refresh;
  auth->close = cai_chatgpt_auth_close;
  impl =
      (cai_chatgpt_auth_impl *)cai_alloc(&effective->allocator, sizeof(*impl));
  if (impl == NULL) {
    cai_free_mem(&effective->allocator, auth);
    cai_free_mem(NULL, default_auth_json_path);
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth");
  }
  memset(impl, 0, sizeof(*impl));
  auth->impl = impl;
  impl->allocator = effective->allocator;
  impl->siwc = siwc;
  impl->has_storage = effective->storage != NULL ? 1 : 0;
  if (impl->has_storage) {
    impl->storage = *effective->storage;
    impl->storage_key =
        cai_strdup(&impl->allocator, effective->storage_key != NULL &&
                                             effective->storage_key[0] != '\0'
                                         ? effective->storage_key
                                         : CAI_AUTH_STORAGE_KEY_DEFAULT);
  } else {
    impl->auth_json_path = cai_strdup(&impl->allocator, auth_json_path);
  }
  cai_free_mem(NULL, default_auth_json_path);
  impl->issuer =
      cai_strdup(&impl->allocator, effective->issuer != NULL
                                       ? effective->issuer
                                       : CAI_CHATGPT_AUTH_DEFAULT_ISSUER);
  impl->client_id =
      cai_strdup(&impl->allocator, effective->client_id != NULL
                                       ? effective->client_id
                                       : CAI_CHATGPT_AUTH_DEFAULT_CLIENT_ID);
  impl->refresh_window_seconds =
      effective->refresh_window_seconds > 0
          ? effective->refresh_window_seconds
          : CAI_CHATGPT_AUTH_DEFAULT_REFRESH_WINDOW_SECONDS;
  impl->http_timeout_ms = effective->http_timeout_ms > 0
                              ? effective->http_timeout_ms
                              : CAI_CHATGPT_AUTH_DEFAULT_HTTP_TIMEOUT_MS;
  impl->insecure_skip_verify = effective->insecure_skip_verify;
  impl->ca_bundle_path =
      cai_strdup(&impl->allocator, effective->ca_bundle_path);
  impl->ca_path = cai_strdup(&impl->allocator, effective->ca_path);
  impl->logger = effective->logger;
  impl->logger_disabled = effective->logger_disabled;
  if ((!impl->has_storage && impl->auth_json_path == NULL) ||
      (impl->has_storage && impl->storage_key == NULL) ||
      impl->issuer == NULL || impl->client_id == NULL ||
      (effective->ca_bundle_path != NULL && impl->ca_bundle_path == NULL) ||
      (effective->ca_path != NULL && impl->ca_path == NULL)) {
    auth->close(auth);
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth");
  }
  rc = cai_chatgpt_auth_load(impl, error);
  if (rc != CAI_OK) {
    auth->close(auth);
    return rc;
  }
  *out = auth;
  return CAI_OK;
}

int cai_chatgpt_auth_open(const cai_chatgpt_auth_config *config,
                          cai_chatgpt_auth **out, cai_error *error) {
  return cai_auth_open(config, 0, out, error);
}

int cai_siwc_auth_open(const cai_chatgpt_auth_config *config,
                       cai_chatgpt_auth **out, cai_error *error) {
  return cai_auth_open(config, 1, out, error);
}

static int cai_chatgpt_auth_should_refresh(cai_chatgpt_auth_impl *auth,
                                           cai_error *error) {
  long long exp;
  time_t now;

  if (auth == NULL || auth->access_token == NULL) {
    return 1;
  }
  if (auth->siwc) {
    exp = auth->expires_at;
  } else if (cai_auth_jwt_exp(auth->access_token, &exp, error) != CAI_OK) {
    cai_error_cleanup(error);
    return 1;
  }
  now = time(NULL);
  return exp <= (long long)now + auth->refresh_window_seconds;
}

static int cai_auth_refresh_endpoint(cai_chatgpt_auth_impl *auth, char **out,
                                     cai_error *error) {
  static const char suffix[] = "/oauth/token";
  size_t issuer_len;
  size_t suffix_len;
  char *url;

  issuer_len = strlen(auth->issuer);
  while (issuer_len > 0U && auth->issuer[issuer_len - 1U] == '/') {
    issuer_len--;
  }
  suffix_len = sizeof(suffix) - 1U;
  url = (char *)cai_alloc(&auth->allocator, issuer_len + suffix_len + 1U);
  if (url == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate refresh endpoint");
  }
  memcpy(url, auth->issuer, issuer_len);
  memcpy(url + issuer_len, suffix, suffix_len);
  url[issuer_len + suffix_len] = '\0';
  *out = url;
  return CAI_OK;
}

static int cai_auth_issuer_url(const cai_allocator *allocator,
                               const char *issuer, const char *suffix,
                               char **out, cai_error *error) {
  size_t issuer_len;
  size_t suffix_len;
  char *url;

  if (issuer == NULL || suffix == NULL || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "issuer, suffix, and output are required");
  }
  issuer_len = strlen(issuer);
  while (issuer_len > 0U && issuer[issuer_len - 1U] == '/') {
    issuer_len--;
  }
  suffix_len = strlen(suffix);
  url = (char *)cai_alloc(allocator, issuer_len + suffix_len + 1U);
  if (url == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth URL");
  }
  memcpy(url, issuer, issuer_len);
  memcpy(url + issuer_len, suffix, suffix_len);
  url[issuer_len + suffix_len] = '\0';
  *out = url;
  return CAI_OK;
}

static int cai_auth_buffer_append(cai_auth_buffer *buffer, const char *text,
                                  cai_error *error) {
  lonejson_error json_error;

  if (text == NULL) {
    return CAI_OK;
  }
  lonejson_error_init(&json_error);
  if (cai_auth_buffer_write(buffer, text, strlen(text), &json_error) !=
      LONEJSON_STATUS_OK) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth URL");
  }
  return CAI_OK;
}

static int cai_auth_hex_value(char ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'A' && ch <= 'F') {
    return 10 + ch - 'A';
  }
  if (ch >= 'a' && ch <= 'f') {
    return 10 + ch - 'a';
  }
  return -1;
}

static int cai_auth_url_encode(const char *value, char **out,
                               cai_error *error) {
  static const char hex[] = "0123456789ABCDEF";
  const unsigned char *src;
  char *encoded;
  size_t len;
  size_t capacity;
  size_t i;
  size_t j;
  unsigned char ch;

  if (value == NULL || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "URL encode input and output are required");
  }
  *out = NULL;
  len = strlen(value);
  capacity = len * 3U + 1U;
  encoded = (char *)cai_alloc(NULL, capacity);
  if (encoded == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate URL value");
  }
  src = (const unsigned char *)value;
  j = 0U;
  for (i = 0U; i < len; i++) {
    ch = src[i];
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' ||
        ch == '~') {
      encoded[j++] = (char)ch;
    } else {
      encoded[j++] = '%';
      encoded[j++] = hex[(ch >> 4) & 15U];
      encoded[j++] = hex[ch & 15U];
    }
  }
  encoded[j] = '\0';
  *out = encoded;
  return CAI_OK;
}

static int cai_auth_url_decode(const char *value, size_t len, char **out,
                               cai_error *error) {
  char *decoded;
  size_t i;
  size_t j;
  int hi;
  int lo;
  char ch;

  if (value == NULL || out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "URL decode input and output are required");
  }
  *out = NULL;
  decoded = (char *)cai_alloc(NULL, len + 1U);
  if (decoded == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate URL value");
  }
  i = 0U;
  j = 0U;
  while (i < len) {
    ch = value[i++];
    if (ch == '+') {
      decoded[j++] = ' ';
    } else if (ch == '%' && i + 1U < len) {
      hi = cai_auth_hex_value(value[i]);
      lo = cai_auth_hex_value(value[i + 1U]);
      if (hi < 0 || lo < 0) {
        cai_free_mem(NULL, decoded);
        return cai_set_error(error, CAI_ERR_PROTOCOL,
                             "invalid URL escape in OAuth callback");
      }
      decoded[j++] = (char)((hi << 4) | lo);
      i += 2U;
    } else if (ch == '%') {
      cai_free_mem(NULL, decoded);
      return cai_set_error(error, CAI_ERR_PROTOCOL,
                           "truncated URL escape in OAuth callback");
    } else {
      decoded[j++] = ch;
    }
  }
  decoded[j] = '\0';
  *out = decoded;
  return CAI_OK;
}

static int cai_auth_append_query_param(cai_auth_buffer *buffer,
                                       const char *name, const char *value,
                                       int *first, cai_error *error) {
  char *encoded;
  int rc;

  if (value == NULL || value[0] == '\0') {
    return CAI_OK;
  }
  encoded = NULL;
  rc = cai_auth_url_encode(value, &encoded, error);
  if (rc != CAI_OK) {
    return rc;
  }
  rc = cai_auth_buffer_append(buffer, *first ? "?" : "&", error);
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(buffer, name, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(buffer, "=", error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(buffer, encoded, error);
  }
  cai_free_mem(NULL, encoded);
  *first = 0;
  return rc;
}

static int cai_auth_query_param(const char *target, const char *name,
                                char **out, cai_error *error) {
  const char *query;
  const char *p;
  const char *key;
  const char *value;
  size_t name_len;
  size_t key_len;
  size_t value_len;

  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "query output pointer is required");
  }
  *out = NULL;
  if (target == NULL || name == NULL) {
    return CAI_OK;
  }
  query = strchr(target, '?');
  if (query == NULL) {
    return CAI_OK;
  }
  query++;
  name_len = strlen(name);
  p = query;
  while (*p != '\0') {
    key = p;
    while (*p != '\0' && *p != '=' && *p != '&') {
      p++;
    }
    key_len = (size_t)(p - key);
    if (*p == '=') {
      p++;
      value = p;
      while (*p != '\0' && *p != '&') {
        p++;
      }
      value_len = (size_t)(p - value);
    } else {
      value = p;
      value_len = 0U;
    }
    if (key_len == name_len && strncmp(key, name, name_len) == 0) {
      return cai_auth_url_decode(value, value_len, out, error);
    }
    if (*p == '&') {
      p++;
    }
  }
  return CAI_OK;
}

static int cai_auth_http_post(cai_allocator *allocator, const char *url,
                              const char *content_type, const char *body_text,
                              long timeout_ms, int insecure_skip_verify,
                              const char *ca_bundle_path, const char *ca_path,
                              char **out_json, long *out_status,
                              cai_error *error) {
  CURL *curl;
  CURLcode curl_rc;
  struct curl_slist *headers;
  cai_auth_buffer body;
  char content_header[128];

  if (out_json == NULL || out_status == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "HTTP response outputs are required");
  }
  *out_json = NULL;
  *out_status = 0L;
  headers = NULL;
  memset(&body, 0, sizeof(body));
  if (content_type == NULL) {
    content_type = "application/json";
  }
  if (snprintf(content_header, sizeof(content_header), "Content-Type: %s",
               content_type) < 0 ||
      strlen(content_header) >= sizeof(content_header)) {
    return cai_set_error(error, CAI_ERR_INVALID, "content type is too long");
  }
  if (cai_append_header(&headers, content_header, error) != CAI_OK) {
    return error != NULL ? error->code : CAI_ERR_NOMEM;
  }
  curl = curl_easy_init();
  if (curl == NULL) {
    curl_slist_free_all(headers);
    return cai_set_error(error, CAI_ERR_TRANSPORT, "failed to initialize curl");
  }
  curl_easy_setopt(curl, CURLOPT_URL, url);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  if (body_text != NULL) {
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body_text);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                     (curl_off_t)strlen(body_text));
  }
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, cai_auth_curl_write);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  if (timeout_ms <= 0L) {
    timeout_ms = CAI_CHATGPT_AUTH_DEFAULT_HTTP_TIMEOUT_MS;
  }
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, timeout_ms);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout_ms);
  cai_configure_curl_tls(curl, insecure_skip_verify, ca_bundle_path, ca_path);
  curl_rc = curl_easy_perform(curl);
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, out_status);
  curl_easy_cleanup(curl);
  curl_slist_free_all(headers);
  if (curl_rc != CURLE_OK) {
    cai_free_mem(NULL, body.data);
    return cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                                "auth HTTP request failed",
                                curl_easy_strerror(curl_rc));
  }
  (void)allocator;
  *out_json = body.data != NULL ? body.data : cai_strdup(NULL, "");
  if (*out_json == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate auth HTTP body");
  }
  return CAI_OK;
}

static int cai_auth_http_post_json(cai_chatgpt_auth_impl *auth, const char *url,
                                   const char *request_json, char **out_json,
                                   long *out_status, cai_error *error) {
  return cai_auth_http_post(&auth->allocator, url, "application/json",
                            request_json, auth->http_timeout_ms,
                            auth->insecure_skip_verify, auth->ca_bundle_path,
                            auth->ca_path, out_json, out_status, error);
}

#include "cai_siwc_identity.inc"

static int cai_chatgpt_auth_save(cai_chatgpt_auth_impl *auth,
                                 cai_error *error) {
  cai_auth_file_doc doc;
  char refreshed_at[64];
  char *json;
  char *mode;
  time_t now;
  struct tm *tm_utc;
  int rc;

  memset(&doc, 0, sizeof(doc));
  mode = cai_strdup(NULL, auth->siwc ? "siwc" : "chatgpt");
  if (mode == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate auth mode");
  }
  now = time(NULL);
  tm_utc = gmtime(&now);
  if (tm_utc == NULL || strftime(refreshed_at, sizeof(refreshed_at),
                                 "%Y-%m-%dT%H:%M:%SZ", tm_utc) == 0U) {
    strcpy(refreshed_at, "1970-01-01T00:00:00Z");
  }
  doc.auth_mode = mode;
  doc.tokens.id_token = auth->id_token;
  doc.tokens.access_token = auth->access_token;
  doc.tokens.refresh_token = auth->refresh_token;
  doc.tokens.account_id = auth->account_id;
  doc.last_refresh = refreshed_at;
  if (auth->siwc) {
    doc.client_id = auth->client_id;
    doc.expires_at = auth->expires_at;
    doc.has_expires_at = 1;
    doc.tokens.scope = auth->scope;
  }
  json = NULL;
  rc = cai_auth_serialize_cstr(&cai_auth_file_map, &doc, &json, error);
  if (rc == CAI_OK) {
    rc = auth->has_storage
             ? cai_auth_write_storage(&auth->storage, auth->storage_key, json,
                                      error)
             : cai_auth_write_file(auth->auth_json_path, json, error);
  }
  cai_auth_secure_clear(json);
  cai_free_mem(NULL, json);
  cai_free_mem(NULL, mode);
  return rc;
}

static int cai_auth_append_form_param(cai_auth_buffer *, const char *,
                                      const char *, int *, cai_error *);

static int cai_siwc_lock(const char *path, int *out, cai_error *error) {
  char *lock_path;
  struct stat info;
  int fd, rc;

  *out = -1;
  rc = cai_auth_mkdirs_for_file(path, error);
  if (rc != CAI_OK)
    return rc;
  lock_path = cai_alloc(NULL, strlen(path) + sizeof(".lock"));
  if (lock_path == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate SIWC lock path");
  strcpy(lock_path, path);
  strcat(lock_path, ".lock");
  fd = open(lock_path, O_NOFOLLOW | O_CLOEXEC | O_CREAT | O_RDWR, 0600);
  cai_free_mem(NULL, lock_path);
  if (fd < 0)
    return cai_set_error_detail(error, CAI_ERR_TRANSPORT, "open SIWC lock",
                                strerror(errno));
  if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) ||
      info.st_uid != geteuid() || (info.st_mode & 077U) != 0U) {
    close(fd);
    return cai_set_error(error, CAI_ERR_INVALID,
                         "SIWC lock must be private and owned");
  }
  do {
    rc = flock(fd, LOCK_EX);
  } while (rc != 0 && errno == EINTR);
  if (rc != 0) {
    close(fd);
    return cai_set_error(error, CAI_ERR_TRANSPORT,
                         "acquire SIWC credential lock");
  }
  *out = fd;
  return CAI_OK;
}

static int cai_siwc_token_response(const char *json, const char *prior_scope,
                                   cai_auth_tokens_doc *token, long long *exp,
                                   cai_error *error) {
  long long now = (long long)time(NULL);
  int rc = cai_siwc_json(&cai_auth_tokens_map, token, json, error);
  if (rc != CAI_OK)
    return rc;
  if (token->access_token == NULL || token->access_token[0] == '\0' ||
      strcspn(token->access_token, "\r\n\t ") != strlen(token->access_token) ||
      token->refresh_token == NULL || token->refresh_token[0] == '\0' ||
      token->token_type == NULL ||
      strcasecmp(token->token_type, "Bearer") != 0 || !token->has_expires_in ||
      token->expires_in <= 0 || token->expires_in > 86400 || now < 0)
    return cai_set_error(error, CAI_ERR_PROTOCOL,
                         "incomplete SIWC token response");
  if (!cai_siwc_has_plan_scope(token->scope != NULL ? token->scope
                                                    : prior_scope))
    return cai_set_error(error, CAI_ERR_INVALID,
                         "ChatGPT plan usage was not granted");
  *exp = now + token->expires_in;
  return CAI_OK;
}

static int cai_siwc_auth_refresh(cai_chatgpt_auth_impl *auth,
                                 cai_error *error) {
  cai_auth_tokens_doc token = {0};
  cai_auth_buffer form = {0};
  char *url = NULL, *json = NULL;
  long status = 0L;
  long long exp = 0;
  int first = 1, fd, changed;
  int rc = cai_siwc_lock(auth->auth_json_path, &fd, error);

  if (rc != CAI_OK)
    return rc;
  rc = cai_chatgpt_auth_reload_changed(auth, &changed, error);
  if (rc == CAI_OK && changed && !cai_chatgpt_auth_should_refresh(auth, error))
    goto done;
  if (rc == CAI_OK)
    rc = cai_auth_append_form_param(&form, "grant_type", "refresh_token",
                                    &first, error);
  if (rc == CAI_OK)
    rc = cai_auth_append_form_param(&form, "client_id", auth->client_id, &first,
                                    error);
  if (rc == CAI_OK)
    rc = cai_auth_append_form_param(&form, "refresh_token", auth->refresh_token,
                                    &first, error);
  if (rc == CAI_OK)
    rc = cai_auth_append_form_param(&form, "resource", CAI_SIWC_RESOURCE,
                                    &first, error);
  if (rc == CAI_OK)
    rc = cai_auth_issuer_url(NULL, auth->issuer, CAI_SIWC_TOKEN_PATH, &url,
                             error);
  if (rc == CAI_OK)
    rc = cai_auth_http_post(NULL, url, "application/x-www-form-urlencoded",
                            form.data, auth->http_timeout_ms,
                            auth->insecure_skip_verify, auth->ca_bundle_path,
                            auth->ca_path, &json, &status, error);
  if (rc == CAI_OK && status != 200L)
    rc = cai_set_error_http(
        error, status < 500L ? CAI_ERR_INVALID : CAI_ERR_TRANSPORT, status,
        status < 500L ? "SIWC renewal failed. Run cai --login"
                      : "SIWC token service unavailable",
        NULL, NULL, NULL);
  if (rc == CAI_OK)
    rc = cai_siwc_token_response(json, auth->scope, &token, &exp, error);
  if (rc == CAI_OK) {
    cai_chatgpt_auth_impl view = *auth;
    view.access_token = token.access_token;
    view.refresh_token = token.refresh_token;
    view.scope = token.scope != NULL ? token.scope : auth->scope;
    view.expires_at = exp;
    rc = cai_chatgpt_auth_save(&view, error);
    if (rc == CAI_OK)
      rc = cai_chatgpt_auth_reload_changed(auth, &changed, error);
  }
done:
  cai_auth_free_secret(NULL, form.data);
  cai_auth_free_secret(NULL, json);
  cai_free_mem(NULL, url);
  cai_auth_secure_clear(token.access_token);
  cai_auth_secure_clear(token.refresh_token);
  cai_auth_secure_clear(token.id_token);
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &token, NULL);
  close(fd);
  return rc;
}

int cai_chatgpt_auth_refresh(cai_chatgpt_auth *auth, cai_error *error) {
  cai_chatgpt_auth_impl *impl;
  cai_auth_refresh_request_doc request;
  cai_auth_tokens_doc response;
  char *request_json;
  char *response_json;
  char *url;
  long status;
  lonejson_error json_error;
  lonejson_status json_status;
  int rc;
  char *grant_type;
  int reloaded;

  impl = cai_chatgpt_auth_impl_from_public(auth);
  if (impl != NULL && impl->siwc)
    return cai_siwc_auth_refresh(impl, error);
  if (impl == NULL || impl->refresh_token == NULL ||
      impl->refresh_token[0] == '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "ChatGPT refresh token is required");
  }
  rc = cai_chatgpt_auth_reload_changed(impl, &reloaded, error);
  if (rc != CAI_OK) {
    return rc;
  }
  if (reloaded && !cai_chatgpt_auth_should_refresh(impl, error)) {
    return CAI_OK;
  }
  grant_type = cai_strdup(NULL, "refresh_token");
  if (grant_type == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate refresh grant type");
  }
  memset(&request, 0, sizeof(request));
  request.client_id = impl->client_id;
  request.grant_type = grant_type;
  request.refresh_token = impl->refresh_token;
  request_json = NULL;
  response_json = NULL;
  url = NULL;
  rc = cai_auth_serialize_cstr(&cai_auth_refresh_request_map, &request,
                               &request_json, error);
  cai_free_mem(NULL, grant_type);
  if (rc == CAI_OK) {
    rc = cai_auth_refresh_endpoint(impl, &url, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_http_post_json(impl, url, request_json, &response_json,
                                 &status, error);
  }
  cai_auth_secure_clear(request_json);
  cai_free_mem(NULL, request_json);
  cai_free_mem(&impl->allocator, url);
  if (rc != CAI_OK) {
    return rc;
  }
  if (status < 200L || status >= 300L) {
    cai_auth_secure_clear(response_json);
    cai_free_mem(NULL, response_json);
    return cai_set_error_http(
        error,
        (status == 400L || status == 401L || status == 403L)
            ? CAI_ERR_INVALID
            : CAI_ERR_TRANSPORT,
        status,
        (status == 400L || status == 401L || status == 403L)
            ? "ChatGPT token refresh failed; login again with chatgpt-login"
            : "ChatGPT token refresh failed",
        NULL, NULL, NULL);
  }
  memset(&response, 0, sizeof(response));
  json_status =
      CAI_LJ->init(CAI_LJ, &cai_auth_tokens_map, &response, &json_error);
  if (json_status == LONEJSON_STATUS_OK)
    json_status = CAI_LJ->parse_cstr(CAI_LJ, &cai_auth_tokens_map, &response,
                                     response_json, &json_error);
  cai_auth_secure_clear(response_json);
  cai_free_mem(NULL, response_json);
  if (json_status != LONEJSON_STATUS_OK) {
    CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &response, NULL);
    return cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                                "failed to parse refresh response",
                                json_error.message);
  }
  rc = cai_auth_complete_account_id(&response, error);
  if (rc == CAI_OK && impl->account_id != NULL && response.account_id != NULL &&
      strcmp(impl->account_id, response.account_id) != 0)
    rc = cai_set_error(error, CAI_ERR_INVALID,
                       "refresh returned a different ChatGPT account");
  if (rc == CAI_OK && response.id_token != NULL) {
    rc = cai_auth_replace_secret(&impl->allocator, &impl->id_token,
                                 response.id_token, error);
  }
  if (rc == CAI_OK && response.access_token != NULL) {
    rc = cai_auth_replace_secret(&impl->allocator, &impl->access_token,
                                 response.access_token, error);
  }
  if (rc == CAI_OK && response.refresh_token != NULL) {
    rc = cai_auth_replace_secret(&impl->allocator, &impl->refresh_token,
                                 response.refresh_token, error);
  }
  if (rc == CAI_OK && response.account_id != NULL) {
    rc = cai_auth_replace_secret(&impl->allocator, &impl->account_id,
                                 response.account_id, error);
  }
  if (rc == CAI_OK && impl->access_token == NULL) {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "refresh response omitted access token");
  }
  if (rc == CAI_OK) {
    rc = cai_chatgpt_auth_save(impl, error);
  }
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &response, NULL);
  return rc;
}

int cai_chatgpt_auth_access_token(cai_chatgpt_auth *auth, char **out,
                                  cai_error *error) {
  cai_chatgpt_auth_impl *impl;
  int rc;

  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "access token output pointer is required");
  }
  *out = NULL;
  impl = cai_chatgpt_auth_impl_from_public(auth);
  if (impl == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID, "auth is required");
  }
  if (cai_chatgpt_auth_should_refresh(impl, error)) {
    rc = auth->refresh(auth, error);
    if (rc != CAI_OK) {
      return rc;
    }
  }
  *out = cai_strdup(NULL, impl->access_token);
  if (*out == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate access token");
  }
  return CAI_OK;
}

int cai_chatgpt_auth_account_id(cai_chatgpt_auth *auth, char **out,
                                cai_error *error) {
  cai_chatgpt_auth_impl *impl = cai_chatgpt_auth_impl_from_public(auth);
  if (out != NULL)
    *out = NULL;
  if (out == NULL || impl == NULL)
    return cai_set_error(error, CAI_ERR_INVALID,
                         "auth and account ID output are required");
  if (impl->siwc && impl->account_id != NULL) {
    size_t size = strlen(impl->client_id) + strlen(impl->account_id) + 2U;
    *out = cai_alloc(NULL, size);
    if (*out != NULL)
      snprintf(*out, size, "%s:%s", impl->client_id, impl->account_id);
  } else
    *out = cai_strdup(NULL, impl->account_id);
  return impl->account_id != NULL && *out == NULL
             ? cai_set_error(error, CAI_ERR_NOMEM, "copy ChatGPT account ID")
             : CAI_OK;
}

void cai_chatgpt_login_config_init(cai_chatgpt_login_config *config) {
  if (config == NULL) {
    return;
  }
  memset(config, 0, sizeof(*config));
}

void cai_chatgpt_login_browser_config_init(
    cai_chatgpt_login_browser_config *config) {
  if (config == NULL) {
    return;
  }
  memset(config, 0, sizeof(*config));
}

static const char *cai_chatgpt_login_default_browser_command(void) {
#if defined(__APPLE__)
  return "open";
#else
  return "xdg-open";
#endif
}

int cai_chatgpt_login_browser_command(char *out, size_t out_size,
                                      cai_error *error) {
  const char *command;
  size_t length;

  if (out == NULL || out_size == 0U) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "browser command output buffer is required");
  }
  command = cai_chatgpt_login_default_browser_command();
  length = strlen(command);
  if (length + 1U > out_size) {
    out[0] = '\0';
    return cai_set_error(error, CAI_ERR_INVALID,
                         "browser command output buffer is too small");
  }
  memcpy(out, command, length + 1U);
  return CAI_OK;
}

/** Prepared before fork: children perform only descriptor/signal setup and
 * exec. In particular no allocator, environment installation or PATH search
 * runs in the multithreaded host's forked address space. */
typedef struct cai_browser_process {
  char **environment;
  char *arguments[3];
  char executable[4096], directory[4096];
} cai_browser_process;
static void cai_browser_process_free(cai_browser_process *process) {
  cai_process_environment_free(process->environment);
  cai_free_mem(NULL, process->arguments[0]);
  cai_free_mem(NULL, process->arguments[1]);
  cai_free_mem(NULL, process);
}

int cai_chatgpt_login_open_browser_with_config(
    const cai_chatgpt_login_browser_config *config, const char *authorize_url,
    cai_error *error) {
  const char *command;
  ssize_t count;
  ssize_t ignored_write;
  int child_errno;
  int child_status;
  int pipe_fds[2] = {-1, -1};
  pid_t pid;
  pid_t opener_pid;
  cai_browser_process *process;
  const char *cwd = config != NULL ? config->directory : NULL;
  size_t i, j;
  int rc, workdir = -1;

  if (authorize_url == NULL || authorize_url[0] == '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "authorization URL is required");
  }
  command = config != NULL ? config->command : NULL;
  if (command == NULL || command[0] == '\0') {
    command = cai_chatgpt_login_default_browser_command();
  }
  if (cwd != NULL && cwd[0] != '/')
    return cai_set_error(error, CAI_ERR_INVALID,
                         "browser directory must be absolute");
  process = cai_alloc(NULL, sizeof(*process));
  if (process == NULL)
    return cai_set_error(error, CAI_ERR_NOMEM, "allocate browser command");
  memset(process, 0, sizeof(*process));
  if (realpath(cwd != NULL ? cwd : ".", process->directory) == NULL) {
    rc = cai_set_error(error, CAI_ERR_INVALID,
                       "browser directory is unavailable");
    goto cleanup;
  }
  rc = cai_process_environment_new(config != NULL ? config->environment : NULL,
                                   1, NULL, &process->environment, error);
  if (rc != CAI_OK)
    goto cleanup;
  for (i = 0U; process->environment[i] != NULL; ++i)
    if (strncmp(process->environment[i], "LD_PRELOAD=", 11U) == 0) {
      cai_free_mem(NULL, process->environment[i]);
      for (j = i;; ++j) {
        process->environment[j] = process->environment[j + 1U];
        if (process->environment[j] == NULL)
          break;
      }
      break;
    }
  process->arguments[0] = cai_strdup(NULL, command);
  process->arguments[1] = cai_strdup(NULL, authorize_url);
  if (process->arguments[0] == NULL || process->arguments[1] == NULL) {
    rc = cai_set_error(error, CAI_ERR_NOMEM, "copy browser arguments");
    goto cleanup;
  }
  rc = cai_process_program(command, process->environment, process->directory,
                           process->executable, error);
  if (rc != CAI_OK) {
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to execute browser opener", command);
    goto cleanup;
  }
  workdir = open(process->directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (workdir < 0) {
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to open browser directory",
                              strerror(errno));
    goto cleanup;
  }
  if (pipe(pipe_fds) != 0) {
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to create browser opener pipe",
                              strerror(errno));
    goto cleanup;
  }
  if (fcntl(pipe_fds[0], F_SETFD, FD_CLOEXEC) != 0 ||
      fcntl(pipe_fds[1], F_SETFD, FD_CLOEXEC) != 0) {
    child_errno = errno;
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to configure browser opener pipe",
                              strerror(child_errno));
    goto cleanup;
  }
  pid = fork();
  if (pid < 0) {
    child_errno = errno;
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to launch browser opener",
                              strerror(child_errno));
    goto cleanup;
  }
  if (pid == 0) {
    close(pipe_fds[0]);
    opener_pid = fork();
    if (opener_pid < 0) {
      child_errno = errno;
      ignored_write = write(pipe_fds[1], &child_errno, sizeof(child_errno));
      (void)ignored_write;
      _exit(127);
    }
    if (opener_pid > 0) {
      close(pipe_fds[1]);
      _exit(0);
    }
    if (fchdir(workdir) != 0 || cai_process_child_signals() != 0) {
      child_errno = errno;
      ignored_write = write(pipe_fds[1], &child_errno, sizeof(child_errno));
      (void)ignored_write;
      _exit(127);
    }
    close(workdir);
    execve(process->executable, process->arguments, process->environment);
    child_errno = errno;
    ignored_write = write(pipe_fds[1], &child_errno, sizeof(child_errno));
    (void)ignored_write;
    _exit(127);
  }
  close(pipe_fds[1]);
  pipe_fds[1] = -1;
  child_errno = 0;
  do {
    count = read(pipe_fds[0], &child_errno, sizeof(child_errno));
  } while (count < 0 && errno == EINTR);
  while (waitpid(pid, &child_status, 0) < 0 && errno == EINTR) {
  }
  if (count > 0) {
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to execute browser opener",
                              strerror(child_errno));
  }
  if (count < 0) {
    rc = cai_set_error_detail(error, CAI_ERR_TRANSPORT,
                              "failed to observe browser opener launch",
                              strerror(errno));
  }
cleanup:
  if (workdir >= 0)
    close(workdir);
  if (pipe_fds[0] >= 0)
    close(pipe_fds[0]);
  if (pipe_fds[1] >= 0)
    close(pipe_fds[1]);
  cai_browser_process_free(process);
  return rc;
}

int cai_chatgpt_login_open_browser(const char *authorize_url,
                                   cai_error *error) {
  return cai_chatgpt_login_open_browser_with_config(NULL, authorize_url, error);
}

static int cai_chatgpt_login_build_authorize_url(cai_chatgpt_login_impl *login,
                                                 char **out, cai_error *error) {
  cai_auth_buffer url;
  char *base;
  char *challenge;
  int first;
  int rc;

  if (out == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "authorize URL output pointer is required");
  }
  *out = NULL;
  base = NULL;
  challenge = NULL;
  memset(&url, 0, sizeof(url));
  rc = cai_auth_issuer_url(&login->allocator, login->issuer,
                           login->siwc ? "/api/accounts/authorize"
                                       : "/oauth/authorize",
                           &base, error);
  if (rc == CAI_OK) {
    rc = cai_auth_pkce_challenge(login->code_verifier, &challenge, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(&url, base, error);
  }
  first = 1;
  if (rc == CAI_OK) {
    rc = cai_auth_append_query_param(&url, "client_id", login->client_id,
                                     &first, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_query_param(&url, "response_type", "code", &first,
                                     error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_query_param(&url, "redirect_uri", login->redirect_uri,
                                     &first, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_query_param(&url, "scope", login->scopes, &first,
                                     error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_query_param(&url, "code_challenge", challenge, &first,
                                     error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_query_param(&url, "code_challenge_method", "S256",
                                     &first, error);
  }
  if (rc == CAI_OK) {
    rc =
        cai_auth_append_query_param(&url, "state", login->state, &first, error);
  }
  if (rc == CAI_OK && login->siwc)
    rc =
        cai_auth_append_query_param(&url, "nonce", login->nonce, &first, error);
  if (rc == CAI_OK && login->siwc)
    rc = cai_auth_append_query_param(&url, "resource", CAI_SIWC_RESOURCE,
                                     &first, error);
  if (rc == CAI_OK && login->siwc)
    rc = cai_auth_append_query_param(&url, "ext_agent_host_id", login->host_id,
                                     &first, error);
  if (rc == CAI_OK && login->siwc && login->subject == NULL)
    rc = cai_auth_append_query_param(&url, "agent_name_hint", "CAI", &first,
                                     error);
  if (rc == CAI_OK && !login->siwc) {
    rc = cai_auth_append_query_param(&url, "id_token_add_organizations", "true",
                                     &first, error);
  }
  if (rc == CAI_OK && !login->siwc) {
    rc = cai_auth_append_query_param(&url, "codex_cli_simplified_flow", "true",
                                     &first, error);
  }
  if (rc == CAI_OK && !login->siwc) {
    rc = cai_auth_append_query_param(&url, "originator", login->originator,
                                     &first, error);
  }
  cai_free_mem(&login->allocator, base);
  cai_free_mem(NULL, challenge);
  if (rc != CAI_OK) {
    cai_free_mem(NULL, url.data);
    return rc;
  }
  *out = url.data;
  return CAI_OK;
}

static int cai_siwc_load_host_id(const char *path, char **out,
                                 cai_error *error) {
  unsigned char bytes[16];
  char id[46];
  int fd, exists, rc;

  *out = NULL;
  rc = cai_siwc_lock(path, &fd, error);
  if (rc != CAI_OK)
    return rc;
  rc = cai_siwc_private_file(path, &exists, error);
  if (rc == CAI_OK && !exists) {
    rc = cai_auth_random_bytes(bytes, sizeof(bytes), error);
    if (rc == CAI_OK) {
      bytes[6] = (unsigned char)((bytes[6] & 15U) | 64U);
      bytes[8] = (unsigned char)((bytes[8] & 63U) | 128U);
      snprintf(id, sizeof(id),
               "urn:uuid:%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%"
               "02x%02x%02x%02x",
               bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5],
               bytes[6], bytes[7], bytes[8], bytes[9], bytes[10], bytes[11],
               bytes[12], bytes[13], bytes[14], bytes[15]);
      rc = cai_auth_write_file(path, id, error);
    }
  }
  if (rc == CAI_OK)
    rc = cai_auth_read_file(path, 1, out, error);
  if (rc == CAI_OK &&
      (strlen(*out) != sizeof(id) - 1U || strncmp(*out, "urn:uuid:", 9U) != 0 ||
       strspn(*out + 9U, "0123456789abcdef-") != sizeof(id) - 10U)) {
    cai_free_mem(NULL, *out);
    *out = NULL;
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "invalid saved SIWC host identifier");
  }
  close(fd);
  return rc;
}

static int cai_siwc_login_seed(cai_chatgpt_login_impl *login, const char *path,
                               cai_error *error) {
  cai_auth_file_doc doc = {0};
  cai_chatgpt_auth_impl view = {0};
  char *host = NULL, *nonce = NULL;
  int exists;
  int rc = cai_siwc_load_host_id(path, &host, error);

  if (rc == CAI_OK)
    rc = cai_auth_random_b64(32U, &nonce, error);
  if (rc == CAI_OK)
    rc = cai_siwc_private_file(login->auth_json_path, &exists, error);
  if (rc == CAI_OK && exists) {
    view.siwc = 1;
    view.auth_json_path = login->auth_json_path;
    rc = cai_chatgpt_auth_parse_file(&view, &doc, error);
  }
  if (rc == CAI_OK)
    rc = cai_auth_replace_secret(
        &login->allocator, &login->client_id,
        exists ? doc.client_id : CAI_SIWC_REGISTRATION_CLIENT, error);
  if (rc == CAI_OK)
    rc = cai_auth_replace_secret(&login->allocator, &login->subject,
                                 doc.tokens.account_id, error);
  if (rc == CAI_OK)
    rc = cai_auth_replace_secret(&login->allocator, &login->scopes,
                                 CAI_SIWC_SCOPES, error);
  if (rc == CAI_OK)
    rc = cai_auth_replace_secret(&login->allocator, &login->host_id, host,
                                 error);
  if (rc == CAI_OK)
    rc =
        cai_auth_replace_secret(&login->allocator, &login->nonce, nonce, error);
  cai_free_mem(NULL, host);
  cai_auth_free_secret(NULL, nonce);
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_file_map, &doc, NULL);
  return rc;
}

static int cai_login_start(const cai_chatgpt_login_config *config,
                           const char *host_id_path, cai_chatgpt_login **out,
                           char **out_authorize_url, cai_error *error) {
  cai_chatgpt_login_config defaults;
  const cai_chatgpt_login_config *effective;
  cai_chatgpt_login *login;
  cai_chatgpt_login_impl *impl;
  char *default_auth_json_path;
  const char *auth_json_path;
  char *generated_state;
  char *generated_verifier;
  int rc;

  default_auth_json_path = NULL;
  if (out == NULL || out_authorize_url == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "login and authorize URL outputs are required");
  }
  *out = NULL;
  *out_authorize_url = NULL;
  if (config == NULL) {
    cai_chatgpt_login_config_init(&defaults);
    effective = &defaults;
  } else {
    effective = config;
  }
  if (!cai_auth_allocator_is_empty(&effective->allocator) &&
      !cai_auth_allocator_is_complete(&effective->allocator)) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "custom allocator requires malloc, realloc, and free");
  }
  auth_json_path = effective->auth_json_path;
  if (host_id_path != NULL &&
      (effective->storage != NULL || auth_json_path == NULL ||
       auth_json_path[0] != '/' || host_id_path[0] != '/' ||
       strcmp(auth_json_path, host_id_path) == 0))
    return cai_set_error(
        error, CAI_ERR_INVALID,
        "SIWC requires distinct absolute local credential and host paths");
  if (effective->storage != NULL && auth_json_path != NULL &&
      auth_json_path[0] != '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "login storage and auth_json_path are exclusive");
  }
  if (effective->storage != NULL && effective->storage->replace == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "login storage requires a replace callback");
  }
  if (effective->storage == NULL && effective->storage_key != NULL &&
      effective->storage_key[0] != '\0') {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "login storage_key requires login storage");
  }
  if (effective->storage == NULL &&
      (auth_json_path == NULL || auth_json_path[0] == '\0')) {
    rc = cai_chatgpt_auth_default_path(&default_auth_json_path, error);
    if (rc != CAI_OK) {
      return rc;
    }
    auth_json_path = default_auth_json_path;
  }
  if (effective->redirect_uri == NULL || effective->redirect_uri[0] == '\0') {
    cai_free_mem(NULL, default_auth_json_path);
    return cai_set_error(error, CAI_ERR_INVALID, "redirect URI is required");
  }
  generated_state = NULL;
  generated_verifier = NULL;
  login = (cai_chatgpt_login *)cai_alloc(&effective->allocator, sizeof(*login));
  if (login == NULL) {
    cai_free_mem(NULL, default_auth_json_path);
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate login");
  }
  memset(login, 0, sizeof(*login));
  login->allocator = effective->allocator;
  login->handle_callback = cai_chatgpt_login_handle_callback;
  login->completed = cai_chatgpt_login_completed;
  login->close = cai_chatgpt_login_close;
  impl =
      (cai_chatgpt_login_impl *)cai_alloc(&effective->allocator, sizeof(*impl));
  if (impl == NULL) {
    cai_free_mem(&effective->allocator, login);
    cai_free_mem(NULL, default_auth_json_path);
    return cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate login");
  }
  memset(impl, 0, sizeof(*impl));
  login->impl = impl;
  impl->allocator = effective->allocator;
  impl->siwc = host_id_path != NULL;
  rc = CAI_OK;
  if (effective->state == NULL) {
    rc = cai_auth_random_b64(24U, &generated_state, error);
  }
  if (rc == CAI_OK && effective->code_verifier == NULL) {
    rc = cai_auth_random_b64(32U, &generated_verifier, error);
  }
  if (rc == CAI_OK) {
    impl->has_storage = effective->storage != NULL ? 1 : 0;
    if (impl->has_storage) {
      impl->storage = *effective->storage;
      impl->storage_key =
          cai_strdup(&impl->allocator, effective->storage_key != NULL &&
                                               effective->storage_key[0] != '\0'
                                           ? effective->storage_key
                                           : CAI_AUTH_STORAGE_KEY_DEFAULT);
    } else {
      impl->auth_json_path = cai_strdup(&impl->allocator, auth_json_path);
    }
    impl->issuer =
        cai_strdup(&impl->allocator, effective->issuer != NULL
                                         ? effective->issuer
                                         : CAI_CHATGPT_AUTH_DEFAULT_ISSUER);
    impl->client_id =
        cai_strdup(&impl->allocator, effective->client_id != NULL
                                         ? effective->client_id
                                         : CAI_CHATGPT_AUTH_DEFAULT_CLIENT_ID);
    impl->redirect_uri = cai_strdup(&impl->allocator, effective->redirect_uri);
    impl->callback_path = cai_strdup(
        &impl->allocator, effective->callback_path != NULL
                              ? effective->callback_path
                              : CAI_CHATGPT_AUTH_DEFAULT_CALLBACK_PATH);
    impl->scopes =
        cai_strdup(&impl->allocator, effective->scopes != NULL
                                         ? effective->scopes
                                         : CAI_CHATGPT_AUTH_DEFAULT_SCOPES);
    impl->originator =
        cai_strdup(&impl->allocator, effective->originator != NULL
                                         ? effective->originator
                                         : CAI_CHATGPT_AUTH_DEFAULT_ORIGINATOR);
    impl->state = cai_strdup(&impl->allocator, effective->state != NULL
                                                   ? effective->state
                                                   : generated_state);
    impl->code_verifier =
        cai_strdup(&impl->allocator, effective->code_verifier != NULL
                                         ? effective->code_verifier
                                         : generated_verifier);
    impl->http_timeout_ms = effective->http_timeout_ms > 0
                                ? effective->http_timeout_ms
                                : CAI_CHATGPT_AUTH_DEFAULT_HTTP_TIMEOUT_MS;
    impl->insecure_skip_verify = effective->insecure_skip_verify;
    impl->ca_bundle_path =
        cai_strdup(&impl->allocator, effective->ca_bundle_path);
    impl->ca_path = cai_strdup(&impl->allocator, effective->ca_path);
    impl->logger = effective->logger;
    impl->logger_disabled = effective->logger_disabled;
    if ((!impl->has_storage && impl->auth_json_path == NULL) ||
        (impl->has_storage && impl->storage_key == NULL) ||
        impl->issuer == NULL || impl->client_id == NULL ||
        impl->redirect_uri == NULL || impl->callback_path == NULL ||
        impl->scopes == NULL || impl->originator == NULL ||
        impl->state == NULL || impl->code_verifier == NULL ||
        (effective->ca_bundle_path != NULL && impl->ca_bundle_path == NULL) ||
        (effective->ca_path != NULL && impl->ca_path == NULL)) {
      rc = cai_set_error(error, CAI_ERR_NOMEM, "failed to allocate login");
    }
  }
  cai_auth_secure_clear(generated_verifier);
  cai_free_mem(NULL, generated_verifier);
  cai_free_mem(NULL, generated_state);
  cai_free_mem(NULL, default_auth_json_path);
  if (rc == CAI_OK && impl->siwc)
    rc = cai_siwc_login_seed(impl, host_id_path, error);
  if (rc == CAI_OK) {
    rc = cai_chatgpt_login_build_authorize_url(impl, &impl->authorize_url,
                                               error);
  }
  if (rc != CAI_OK) {
    login->close(login);
    return rc;
  }
  *out_authorize_url = cai_strdup(NULL, impl->authorize_url);
  if (*out_authorize_url == NULL) {
    login->close(login);
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate authorize URL");
  }
  *out = login;
  return CAI_OK;
}

int cai_chatgpt_login_start(const cai_chatgpt_login_config *config,
                            cai_chatgpt_login **out, char **out_authorize_url,
                            cai_error *error) {
  return cai_login_start(config, NULL, out, out_authorize_url, error);
}

int cai_siwc_login_start(const cai_chatgpt_login_config *config,
                         const char *host_id_path, cai_chatgpt_login **out,
                         char **out_authorize_url, cai_error *error) {
  if (host_id_path == NULL)
    return cai_set_error(error, CAI_ERR_INVALID, "SIWC host path is required");
  return cai_login_start(config, host_id_path, out, out_authorize_url, error);
}

static int cai_chatgpt_login_target_matches(cai_chatgpt_login_impl *login,
                                            const char *target) {
  const char *query;
  size_t path_len;

  if (login == NULL || target == NULL) {
    return 0;
  }
  query = strchr(target, '?');
  path_len = query != NULL ? (size_t)(query - target) : strlen(target);
  return strlen(login->callback_path) == path_len &&
         strncmp(target, login->callback_path, path_len) == 0;
}

static int cai_chatgpt_login_set_response(cai_chatgpt_login_response *response,
                                          int status, const char *body,
                                          int completed, cai_error *error) {
  if (response == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "login response output is required");
  }
  memset(response, 0, sizeof(*response));
  response->status = status;
  response->content_type = "text/html; charset=utf-8";
  response->body = cai_strdup(NULL, body != NULL ? body : "");
  if (response->body == NULL) {
    return cai_set_error(error, CAI_ERR_NOMEM,
                         "failed to allocate login response body");
  }
  response->completed = completed;
  return CAI_OK;
}

static int cai_auth_append_form_param(cai_auth_buffer *buffer, const char *name,
                                      const char *value, int *first,
                                      cai_error *error) {
  char *encoded;
  int rc;

  encoded = NULL;
  rc = cai_auth_url_encode(value != NULL ? value : "", &encoded, error);
  if (rc != CAI_OK) {
    return rc;
  }
  if (!*first) {
    rc = cai_auth_buffer_append(buffer, "&", error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(buffer, name, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(buffer, "=", error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_buffer_append(buffer, encoded, error);
  }
  cai_free_mem(NULL, encoded);
  *first = 0;
  return rc;
}

static int cai_chatgpt_login_exchange_code(cai_chatgpt_login_impl *login,
                                           const char *code, cai_error *error) {
  cai_auth_tokens_doc response;
  cai_chatgpt_auth_impl auth_view;
  cai_auth_buffer form;
  char *url;
  char *response_json;
  long status;
  lonejson_error json_error;
  lonejson_status json_status;
  int first;
  int rc;
  long long expiry = 0;
  char *subject = NULL;

  memset(&form, 0, sizeof(form));
  url = NULL;
  response_json = NULL;
  first = 1;
  rc = cai_auth_append_form_param(&form, "grant_type", "authorization_code",
                                  &first, error);
  if (rc == CAI_OK) {
    rc = cai_auth_append_form_param(&form, "code", code, &first, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_form_param(&form, "redirect_uri", login->redirect_uri,
                                    &first, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_form_param(&form, "client_id", login->client_id,
                                    &first, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_append_form_param(&form, "code_verifier",
                                    login->code_verifier, &first, error);
  }
  if (rc == CAI_OK && login->siwc)
    rc = cai_auth_append_form_param(&form, "resource", CAI_SIWC_RESOURCE,
                                    &first, error);
  if (rc == CAI_OK) {
    rc = cai_auth_issuer_url(&login->allocator, login->issuer,
                             login->siwc ? CAI_SIWC_TOKEN_PATH : "/oauth/token",
                             &url, error);
  }
  if (rc == CAI_OK) {
    rc = cai_auth_http_post(
        &login->allocator, url, "application/x-www-form-urlencoded", form.data,
        login->http_timeout_ms, login->insecure_skip_verify,
        login->ca_bundle_path, login->ca_path, &response_json, &status, error);
  }
  cai_auth_secure_clear(form.data);
  cai_free_mem(NULL, form.data);
  cai_free_mem(&login->allocator, url);
  if (rc != CAI_OK) {
    return rc;
  }
  if (status < 200L || status >= 300L) {
    cai_auth_secure_clear(response_json);
    cai_free_mem(NULL, response_json);
    return cai_set_error_http(error, CAI_ERR_TRANSPORT, status,
                              "ChatGPT authorization-code exchange failed",
                              NULL, NULL, NULL);
  }
  memset(&response, 0, sizeof(response));
  if (login->siwc) {
    rc =
        cai_siwc_token_response(response_json, NULL, &response, &expiry, error);
    cai_auth_free_secret(NULL, response_json);
    if (rc == CAI_OK)
      rc = cai_siwc_verify_identity(login, response.id_token, &subject, error);
    if (rc != CAI_OK)
      goto cleanup;
  } else {
    json_status =
        CAI_LJ->init(CAI_LJ, &cai_auth_tokens_map, &response, &json_error);
    if (json_status == LONEJSON_STATUS_OK)
      json_status = CAI_LJ->parse_cstr(CAI_LJ, &cai_auth_tokens_map, &response,
                                       response_json, &json_error);
    cai_auth_secure_clear(response_json);
    cai_free_mem(NULL, response_json);
    if (json_status != LONEJSON_STATUS_OK) {
      CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &response, NULL);
      return cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                                  "failed to parse code exchange response",
                                  json_error.message);
    }
    if (response.access_token == NULL || response.refresh_token == NULL) {
      CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &response, NULL);
      return cai_set_error(error, CAI_ERR_PROTOCOL,
                           "code exchange response omitted required tokens");
    }
    rc = cai_auth_complete_account_id(&response, error);
    if (rc != CAI_OK) {
      CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &response, NULL);
      return rc;
    }
  }
  memset(&auth_view, 0, sizeof(auth_view));
  auth_view.allocator = login->allocator;
  auth_view.auth_json_path = login->auth_json_path;
  auth_view.storage = login->storage;
  auth_view.storage_key = login->storage_key;
  auth_view.has_storage = login->has_storage;
  auth_view.id_token = response.id_token;
  auth_view.access_token = response.access_token;
  auth_view.refresh_token = response.refresh_token;
  auth_view.account_id = login->siwc ? subject : response.account_id;
  if (login->siwc) {
    cai_auth_file_doc current = {0};
    int fd, exists;
    auth_view.siwc = 1;
    auth_view.client_id = login->client_id;
    auth_view.scope = response.scope;
    auth_view.expires_at = expiry;
    rc = cai_siwc_lock(auth_view.auth_json_path, &fd, error);
    if (rc == CAI_OK) {
      rc = cai_siwc_private_file(auth_view.auth_json_path, &exists, error);
      if (rc == CAI_OK && exists)
        rc = cai_chatgpt_auth_parse_file(&auth_view, &current, error);
      if (rc == CAI_OK && exists &&
          (!cai_auth_secret_equal(current.client_id, login->client_id) ||
           !cai_auth_secret_equal(current.tokens.account_id, subject)))
        rc = cai_set_error(error, CAI_ERR_INVALID,
                           "SIWC credentials changed during sign-in");
      if (rc == CAI_OK)
        rc = cai_chatgpt_auth_save(&auth_view, error);
      close(fd);
    }
    CAI_LJ->cleanup(CAI_LJ, &cai_auth_file_map, &current, NULL);
  } else
    rc = cai_chatgpt_auth_save(&auth_view, error);
cleanup:
  cai_auth_free_secret(NULL, subject);
  cai_auth_secure_clear(response.id_token);
  cai_auth_secure_clear(response.access_token);
  cai_auth_secure_clear(response.refresh_token);
  CAI_LJ->cleanup(CAI_LJ, &cai_auth_tokens_map, &response, NULL);
  return rc;
}

int cai_chatgpt_login_handle_callback(cai_chatgpt_login *login,
                                      const cai_chatgpt_login_request *request,
                                      cai_chatgpt_login_response *response,
                                      cai_error *error) {
  cai_chatgpt_login_impl *impl;
  char *state;
  char *code;
  char *oauth_error;
  char *issued_id = NULL;
  int rc;

  if (response != NULL) {
    memset(response, 0, sizeof(*response));
  }
  impl = cai_chatgpt_login_impl_from_public(login);
  if (impl == NULL || request == NULL || response == NULL ||
      request->method == NULL || request->target == NULL) {
    return cai_set_error(error, CAI_ERR_INVALID,
                         "login, request, and response are required");
  }
  if (strcmp(request->method, "GET") != 0) {
    return cai_chatgpt_login_set_response(
        response, 405,
        "<!doctype html><title>Method Not Allowed</title>"
        "<h1>Method Not Allowed</h1>",
        0, error);
  }
  if (!cai_chatgpt_login_target_matches(impl, request->target)) {
    return cai_chatgpt_login_set_response(
        response, 404,
        "<!doctype html><title>Not Found</title><h1>Not Found</h1>", 0, error);
  }
  state = NULL;
  code = NULL;
  oauth_error = NULL;
  rc = cai_auth_query_param(request->target, "error", &oauth_error, error);
  if (rc == CAI_OK && impl->siwc)
    rc = cai_auth_query_param(request->target, "state", &state, error);
  if (rc == CAI_OK && impl->siwc && !cai_auth_secret_equal(state, impl->state))
    rc = cai_chatgpt_login_set_response(
        response, 400,
        "<!doctype html><title>ChatGPT login callback ignored</title>"
        "<h1>ChatGPT login callback ignored</h1>"
        "<p>This callback does not match the current sign-in attempt.</p>",
        0, error);
  if (rc == CAI_OK && oauth_error != NULL && response->body == NULL) {
    rc = cai_chatgpt_login_set_response(
        response, 400,
        "<!doctype html><title>ChatGPT login failed</title>"
        "<h1>ChatGPT login failed</h1><p>The OAuth issuer returned an "
        "error.</p>",
        1, error);
  }
  if (rc == CAI_OK && oauth_error == NULL && !impl->siwc) {
    rc = cai_auth_query_param(request->target, "state", &state, error);
  }
  if (rc == CAI_OK && oauth_error == NULL && response->body == NULL &&
      (state == NULL || strcmp(state, impl->state) != 0)) {
    rc = cai_chatgpt_login_set_response(
        response, 400,
        "<!doctype html><title>ChatGPT login failed</title>"
        "<h1>ChatGPT login failed</h1><p>OAuth state did not match.</p>",
        1, error);
  }
  if (rc == CAI_OK && impl->siwc && response->body == NULL) {
    rc = cai_auth_query_param(request->target, "client_id", &issued_id, error);
    if (rc == CAI_OK && impl->subject == NULL) {
      if (issued_id == NULL || strncmp(issued_id, "oaiapp_", 7U) != 0 ||
          issued_id[7] == '\0' ||
          strspn(issued_id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwx"
                            "yz0123456789_-") != strlen(issued_id))
        rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                           "SIWC callback omitted a valid issued client ID");
      else
        rc = cai_auth_replace_secret(&impl->allocator, &impl->client_id,
                                     issued_id, error);
    } else if (rc == CAI_OK && issued_id != NULL &&
               strcmp(issued_id, impl->client_id) != 0)
      rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                         "SIWC callback changed client ID");
  }
  if (rc == CAI_OK && oauth_error == NULL && response->body == NULL) {
    rc = cai_auth_query_param(request->target, "code", &code, error);
  }
  if (rc == CAI_OK && oauth_error == NULL && response->body == NULL &&
      (code == NULL || code[0] == '\0')) {
    rc = cai_chatgpt_login_set_response(
        response, 400,
        "<!doctype html><title>ChatGPT login failed</title>"
        "<h1>ChatGPT login failed</h1><p>OAuth callback omitted code.</p>",
        1, error);
  }
  if (rc == CAI_OK && oauth_error == NULL && response->body == NULL) {
    rc = cai_chatgpt_login_exchange_code(impl, code, error);
    if (rc == CAI_OK) {
      impl->completed = 1;
      rc = cai_chatgpt_login_set_response(
          response, 200,
          "<!doctype html><title>ChatGPT login complete</title>"
          "<h1>ChatGPT login complete</h1>"
          "<p>You can close this browser tab and return to the terminal.</p>",
          1, error);
    }
  }
  cai_auth_secure_clear(code);
  cai_free_mem(NULL, code);
  cai_free_mem(NULL, state);
  cai_free_mem(NULL, oauth_error);
  cai_free_mem(NULL, issued_id);
  return rc;
}

void cai_chatgpt_login_response_cleanup(cai_chatgpt_login_response *response) {
  if (response == NULL) {
    return;
  }
  cai_auth_secure_clear(response->body);
  cai_free_mem(NULL, response->body);
  memset(response, 0, sizeof(*response));
}

int cai_chatgpt_login_completed(const cai_chatgpt_login *login) {
  const cai_chatgpt_login_impl *impl;

  impl = cai_chatgpt_login_impl_from_const_public(login);
  return impl != NULL ? impl->completed : 0;
}

void cai_chatgpt_login_close(cai_chatgpt_login *login) {
  cai_chatgpt_login_impl *impl;
  cai_allocator allocator;

  if (login == NULL) {
    return;
  }
  allocator = login->allocator;
  impl = cai_chatgpt_login_impl_from_public(login);
  if (impl != NULL) {
    cai_free_mem(&impl->allocator, impl->auth_json_path);
    cai_free_mem(&impl->allocator, impl->storage_key);
    cai_free_mem(&impl->allocator, impl->issuer);
    cai_free_mem(&impl->allocator, impl->client_id);
    cai_free_mem(&impl->allocator, impl->redirect_uri);
    cai_free_mem(&impl->allocator, impl->host_id);
    cai_auth_free_secret(&impl->allocator, impl->nonce);
    cai_auth_free_secret(&impl->allocator, impl->subject);
    cai_free_mem(&impl->allocator, impl->callback_path);
    cai_free_mem(&impl->allocator, impl->scopes);
    cai_free_mem(&impl->allocator, impl->originator);
    cai_free_mem(&impl->allocator, impl->state);
    cai_auth_free_secret(&impl->allocator, impl->code_verifier);
    cai_free_mem(&impl->allocator, impl->authorize_url);
    cai_free_mem(&impl->allocator, impl->ca_bundle_path);
    cai_free_mem(&impl->allocator, impl->ca_path);
    memset(impl, 0, sizeof(*impl));
    cai_free_mem(&allocator, impl);
  }
  memset(login, 0, sizeof(*login));
  cai_free_mem(&allocator, login);
}

void cai_chatgpt_auth_close(cai_chatgpt_auth *auth) {
  cai_chatgpt_auth_impl *impl;
  cai_allocator allocator;

  if (auth == NULL) {
    return;
  }
  allocator = auth->allocator;
  impl = cai_chatgpt_auth_impl_from_public(auth);
  if (impl != NULL) {
    cai_free_mem(&impl->allocator, impl->auth_json_path);
    cai_free_mem(&impl->allocator, impl->storage_key);
    cai_free_mem(&impl->allocator, impl->issuer);
    cai_free_mem(&impl->allocator, impl->client_id);
    cai_free_mem(&impl->allocator, impl->ca_bundle_path);
    cai_free_mem(&impl->allocator, impl->ca_path);
    cai_auth_free_secret(&impl->allocator, impl->id_token);
    cai_auth_free_secret(&impl->allocator, impl->access_token);
    cai_auth_free_secret(&impl->allocator, impl->refresh_token);
    cai_auth_free_secret(&impl->allocator, impl->account_id);
    cai_auth_free_secret(&impl->allocator, impl->scope);
    memset(impl, 0, sizeof(*impl));
    cai_free_mem(&allocator, impl);
  }
  memset(auth, 0, sizeof(*auth));
  cai_free_mem(&allocator, auth);
}
