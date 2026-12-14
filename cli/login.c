#define _POSIX_C_SOURCE 200809L

#include "login.h"
#include "error.h"
#include "log.h"
#include <cai/auth.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

static int listen_localhost(int requested_port, int *out_port) {
  struct sockaddr_in addr;
  socklen_t addr_len;
  int fd;
  int one;

  fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return -1;
  }
  one = 1;
  (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons((unsigned short)requested_port);
  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  if (listen(fd, 4) != 0) {
    close(fd);
    return -1;
  }
  addr_len = (socklen_t)sizeof(addr);
  if (getsockname(fd, (struct sockaddr *)&addr, &addr_len) != 0) {
    close(fd);
    return -1;
  }
  *out_port = (int)ntohs(addr.sin_port);
  return fd;
}

/* 0: readable, 1: host STOP, -1: socket/poll failure. No periodic polling. */
static int wait_readable(int fd, int stop_fd, cai_cli_login_stop_fn stop,
                         void *context) {
  struct pollfd fds[2];
  int rc;
  for (;;) {
    if (stop != NULL && stop(context))
      return 1;
    memset(fds, 0, sizeof(fds));
    fds[0].fd = fd;
    fds[1].fd = stop_fd;
    fds[0].events = fds[1].events = POLLIN;
    rc = poll(fds, 2U, -1);
    if (rc < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    if (fds[1].revents != 0) {
      if (stop != NULL && stop(context))
        return 1;
      if (fds[1].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        errno = EIO;
        return -1;
      }
    }
    if (fds[0].revents & (POLLIN | POLLHUP))
      return 0;
    if (fds[0].revents & (POLLERR | POLLNVAL)) {
      errno = EIO;
      return -1;
    }
  }
}

static int read_http_request(int fd, char *buffer, size_t capacity, int stop_fd,
                             cai_cli_login_stop_fn stop, void *context) {
  size_t length;
  ssize_t nread;
  int rc;

  length = 0U;
  while (length + 1U < capacity) {
    rc = wait_readable(fd, stop_fd, stop, context);
    if (rc != 0)
      return rc;
    nread = read(fd, buffer + length, capacity - length - 1U);
    if (nread < 0) {
      if (errno == EINTR) {
        continue;
      }
      return -1;
    }
    if (nread == 0) {
      break;
    }
    length += (size_t)nread;
    buffer[length] = '\0';
    if (strstr(buffer, "\r\n\r\n") != NULL || strstr(buffer, "\n\n") != NULL) {
      return 0;
    }
  }
  buffer[length] = '\0';
  return 0;
}

static int parse_request_line(char *request, char **method, char **target) {
  char *sp1;
  char *sp2;

  sp1 = strchr(request, ' ');
  if (sp1 == NULL) {
    return 0;
  }
  *sp1 = '\0';
  sp2 = strchr(sp1 + 1, ' ');
  if (sp2 == NULL) {
    return 0;
  }
  *sp2 = '\0';
  *method = request;
  *target = sp1 + 1;
  return 1;
}

static int write_all(int fd, const char *data, size_t length) {
  size_t written;
  ssize_t count;

  written = 0U;
  while (written < length) {
    count = send(fd, data + written, length - written, MSG_NOSIGNAL);
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      return -1;
    }
    if (count == 0) {
      errno = EIO;
      return -1;
    }
    written += (size_t)count;
  }
  return 0;
}

int cai_cli_login_write_response(int fd,
                                 const cai_chatgpt_login_response *response) {
  const char *body;
  const char *content_type;
  const char *status_text;
  char header[512];
  int status;
  int header_len;

  status = response != NULL && response->status != 0 ? response->status : 500;
  status_text = status == 200   ? "OK"
                : status == 400 ? "Bad Request"
                : status == 404 ? "Not Found"
                : status == 405 ? "Method Not Allowed"
                                : "Internal Server Error";
  body = response != NULL && response->body != NULL ? response->body : "";
  content_type = response != NULL && response->content_type != NULL
                     ? response->content_type
                     : "text/plain; charset=utf-8";
  header_len =
      snprintf(header, sizeof(header),
               "HTTP/1.1 %d %s\r\n"
               "Content-Type: %s\r\n"
               "Content-Length: %lu\r\n"
               "Connection: close\r\n\r\n",
               status, status_text, content_type, (unsigned long)strlen(body));
  if (header_len <= 0 || (size_t)header_len >= sizeof(header)) {
    errno = EOVERFLOW;
    return -1;
  }
  if (write_all(fd, header, (size_t)header_len) != 0)
    return -1;
  return write_all(fd, body, strlen(body));
}

static void write_http_response(int fd,
                                const cai_chatgpt_login_response *response,
                                pslog_logger *logger) {
  if (cai_cli_login_write_response(fd, response) != 0) {
    pslog_field field = pslog_str("detail", strerror(errno));
    logger->warn(logger, "Could not write OAuth callback response", &field, 1U);
  }
}

/** Per-invocation scratch belongs to the heap, including callback reentry. */
typedef struct cai_cli_login_scratch {
  char request_buffer[16384];
} cai_cli_login_scratch;
static int cai_cli_login_with_scratch(
    cai_cli_agent_auth *stored, const char *auth_json, const char *siwc_host,
    const char *agent, pslog_logger *logger, int stop_fd,
    cai_cli_login_stop_fn stop, void *context, cai_environment *environment,
    const char *directory, cai_cli_login_scratch *scratch) {
  char redirect_uri[256];
  int port = 0;
  int server_fd;
  int client_fd;
  int rc;
  int exit_code = 1;
  char *authorize_url = NULL;

  char bad_request_body[] = "Bad Request\n";
  char callback_failed_body[] =
      "Sign-in failed. See the CAI terminal for details.\n";
  char *method;
  char *target;
  int response_owned;
  int callback_completed;
  cai_chatgpt_login_config login_config;
  cai_chatgpt_login_request login_request;
  cai_chatgpt_login_response login_response;
  cai_chatgpt_login *login = NULL;
  cai_chatgpt_login_browser_config browser;
  cai_error error;
  pslog_field field;

  server_fd = listen_localhost(
      siwc_host != NULL ? 0 : CAI_CHATGPT_AUTH_DEFAULT_CALLBACK_PORT, &port);
  if (server_fd < 0 && siwc_host == NULL)
    server_fd =
        listen_localhost(CAI_CHATGPT_AUTH_FALLBACK_CALLBACK_PORT, &port);
  if (server_fd < 0) {
    field = pslog_str("detail", strerror(errno));
    logger->error(logger, "cannot listen for ChatGPT login callback", &field,
                  1U);
    return 1;
  }
  snprintf(redirect_uri, sizeof(redirect_uri), "http://%s:%d%s",
           siwc_host != NULL ? "127.0.0.1" : "localhost", port,
           CAI_CHATGPT_AUTH_DEFAULT_CALLBACK_PATH);
  cai_error_init(&error);
  cai_chatgpt_login_config_init(&login_config);
  login_config.storage = stored != NULL ? &stored->storage : NULL;
  login_config.auth_json_path = auth_json;
  login_config.logger = logger;
  login_config.redirect_uri = redirect_uri;
  rc = siwc_host != NULL ? cai_siwc_login_start(&login_config, siwc_host,
                                                &login, &authorize_url, &error)
                         : cai_chatgpt_login_start(&login_config, &login,
                                                   &authorize_url, &error);
  if (rc != CAI_OK) {
    cai_cli_log_error(logger, "start ChatGPT login", &error);
    goto done;
  }
  if (stop != NULL && stop(context)) {
    exit_code = 0;
    goto done;
  }
  /* Login instructions are utility output, independent of the log threshold. */
  if (printf("Signing in for agent '%s' using %s.\n\n"
             "Open this URL to authenticate:\n%s\n\n",
             agent,
             siwc_host != NULL ? "Sign in with ChatGPT"
                               : "Codex-compatible ChatGPT",
             authorize_url) < 0 ||
      fflush(stdout) != 0) {
    logger->error(logger, "write login instructions", NULL, 0U);
    goto done;
  }
  cai_chatgpt_login_browser_config_init(&browser);
  browser.environment = environment;
  browser.directory = directory;
  if (cai_chatgpt_login_open_browser_with_config(&browser, authorize_url,
                                                 &error) != CAI_OK) {
    field = pslog_str("detail", error.message);
    logger->warn(logger, "browser did not open; use the URL above", &field, 1U);
    cai_error_cleanup(&error);
    cai_error_init(&error);
  }
  if (printf("Waiting for OAuth callback on %s\n", redirect_uri) < 0 ||
      fflush(stdout) != 0) {
    logger->error(logger, "write login callback location", NULL, 0U);
    goto done;
  }
  field = pslog_str("redirect_uri", redirect_uri);
  logger->info(logger, "Waiting for OAuth callback", &field, 1U);
  for (;;) {
    lc_lease *lease = NULL;
    rc = wait_readable(server_fd, stop_fd, stop, context);
    if (rc == 1) {
      exit_code = 0;
      break;
    }
    if (rc < 0) {
      field = pslog_str("detail", strerror(errno));
      logger->error(logger, "wait for login callback", &field, 1U);
      break;
    }
    client_fd = accept(server_fd, NULL, NULL);
    if (client_fd < 0) {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
        continue;
      field = pslog_str("detail", strerror(errno));
      logger->error(logger, "login callback", &field, 1U);
      break;
    }
    memset(scratch->request_buffer, 0, sizeof(scratch->request_buffer));
    memset(&login_response, 0, sizeof(login_response));
    response_owned = 0;
    rc = read_http_request(client_fd, scratch->request_buffer,
                           sizeof(scratch->request_buffer), stop_fd, stop,
                           context);
    if (rc == 1) {
      close(client_fd);
      exit_code = 0;
      break;
    }
    if (rc != 0 ||
        !parse_request_line(scratch->request_buffer, &method, &target)) {
      login_response.status = 400;
      login_response.content_type = "text/plain; charset=utf-8";
      login_response.body = bad_request_body;
      write_http_response(client_fd, &login_response, logger);
      close(client_fd);
      continue;
    }
    login_request.method = method;
    login_request.target = target;
    if (stored != NULL)
      rc = cai_cli_pouch_agent_login_lock(stored->pouch, stored->name, &lease,
                                          &error);
    if (rc == CAI_OK)
      rc = login->handle_callback(login, &login_request, &login_response,
                                  &error);
    response_owned = login_response.body != NULL;
    rc = cai_cli_pouch_unlock(lease, rc, &error);
    if (rc != CAI_OK) {
      cai_cli_log_error(logger, "OAuth callback", &error);
      if (response_owned)
        cai_chatgpt_login_response_cleanup(&login_response);
      response_owned = 0;
      login_response.status = 500;
      login_response.content_type = "text/plain; charset=utf-8";
      login_response.body = callback_failed_body;
      login_response.completed = 1;
    }
    write_http_response(client_fd, &login_response, logger);
    close(client_fd);
    callback_completed = login_response.completed;
    if (callback_completed && !login->completed(login) && rc == CAI_OK) {
      field = pslog_i64("http_status", login_response.status);
      logger->error(logger, "ChatGPT login was rejected or cancelled", &field,
                    1U);
    }
    if (response_owned)
      cai_chatgpt_login_response_cleanup(&login_response);
    if (rc == CAI_OK && login->completed(login)) {
      char message[128];
      snprintf(message, sizeof(message),
               "Signed in for agent '%s'. Start CAI again.", agent);
      logger->info(logger, message, NULL, 0U);
      if (puts(message) == EOF || fflush(stdout) != 0) {
        logger->error(logger, "write login result", NULL, 0U);
        break;
      }
      exit_code = 0;
      break;
    }
    if (callback_completed)
      break;
  }
done:
  cai_string_destroy(authorize_url);
  if (login != NULL)
    login->close(login);
  cai_error_cleanup(&error);
  close(server_fd);
  return exit_code;
}

static int login_has_credentials(cai_cli_agent_auth *stored,
                                 const char *auth_json, int siwc) {
  cai_chatgpt_auth_config config;
  cai_chatgpt_auth *auth = NULL;
  cai_error error;
  int rc, may_reuse;
  cai_error_init(&error);
  cai_chatgpt_auth_config_init(&config);
  config.auth_json_path = auth_json;
  config.storage = stored != NULL ? &stored->storage : NULL;
  config.logger_disabled = 1;
  rc = siwc ? cai_siwc_auth_open(&config, &auth, &error)
            : cai_chatgpt_auth_open(&config, &auth, &error);
  may_reuse = rc == CAI_OK && cai_chatgpt_auth_may_reuse_offline(auth);
  cai_chatgpt_auth_close(auth);
  cai_error_cleanup(&error);
  return may_reuse;
}

static int login_confirm_replacement(const char *agent, const char *provider,
                                     int stop_fd, cai_cli_login_stop_fn stop,
                                     void *context) {
  char answer[4], ch;
  size_t used = 0U;
  if (!isatty(STDIN_FILENO))
    return 0;
  if (printf("Agent '%s' already has a %s login. Sign in again? [y/N] ", agent,
             provider) < 0 ||
      fflush(stdout) != 0)
    return 0;
  while (wait_readable(STDIN_FILENO, stop_fd, stop, context) == 0 &&
         read(STDIN_FILENO, &ch, 1U) == 1) {
    if (ch == '\n' || ch == '\r') {
      answer[used] = '\0';
      return strcmp(answer, "y") == 0 || strcmp(answer, "yes") == 0;
    }
    if (used == sizeof(answer) - 1U)
      break;
    answer[used++] = ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
  }
  return 0;
}

static int login_host_id(cai_cli_agent_auth *stored,
                         const cai_cli_options *options, char id[46],
                         pslog_logger *logger, cai_error *error) {
  cai_cli_pouch *installation;
  int rc;
  if (strcmp(options->agents_store, "default") == 0)
    return cai_cli_pouch_siwc_host_id(stored->pouch, id, error);
  installation = calloc(1U, sizeof(*installation));
  if (installation == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate installation Pouch");
  rc = cai_cli_pouch_open_options(installation, options, logger, error);
  if (rc == CAI_OK) {
    rc = cai_cli_pouch_siwc_host_id(installation, id, error);
    cai_cli_pouch_close(installation);
  }
  free(installation);
  return rc;
}

int cai_cli_login(cai_cli_agent_auth *stored, const char *auth_json,
                  const cai_cli_options *siwc, const char *agent, int force,
                  pslog_logger *logger, int stop_fd, cai_cli_login_stop_fn stop,
                  void *context, cai_environment *environment,
                  const char *directory) {
  const char *provider =
      siwc != NULL ? "Sign in with ChatGPT" : "Codex-compatible ChatGPT";
  char host_id[46];
  cai_cli_login_scratch *scratch;
  int rc;
  if (!force && login_has_credentials(stored, auth_json, siwc != NULL) &&
      !login_confirm_replacement(agent, provider, stop_fd, stop, context)) {
    if (stop == NULL || !stop(context))
      printf("Keeping the %s login for agent '%s'.\n", provider, agent);
    return 0;
  }
  if (siwc != NULL) {
    cai_error error;
    cai_error_init(&error);
    rc = login_host_id(stored, siwc, host_id, logger, &error);
    if (rc != CAI_OK)
      cai_cli_log_error(logger, "load SIWC host identity", &error);
    cai_error_cleanup(&error);
    if (rc != CAI_OK)
      return 1;
  }
  scratch = calloc(1U, sizeof(*scratch));
  if (scratch == NULL) {
    cai_error failure;
    cai_error_init(&failure);
    failure.code = CAI_ERR_NOMEM;
    failure.message = strdup("allocate login request buffer");
    cai_cli_log_error(logger, "login", &failure);
    cai_error_cleanup(&failure);
    return 1;
  }
  rc = cai_cli_login_with_scratch(stored, auth_json, siwc ? host_id : NULL,
                                  agent, logger, stop_fd, stop, context,
                                  environment, directory, scratch);
  free(scratch);
  return rc;
}
