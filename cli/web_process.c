/** @file Executable-owned lifecycle for the loopback gateway child. */
#define _GNU_SOURCE
#include "error.h"
#include "web.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define WEB_FD 3
#define WEB_START_MS 5000U
#define WEB_STOP_MS 3000U

static uint64_t now_ms(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
    return 0U;
  return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

static int launch(cai_cli_web_child *child, const cai_cli_web_target *target,
                  cai_error *error) {
  posix_spawn_file_actions_t actions;
  posix_spawnattr_t attrs;
  sigset_t empty;
  pid_t pid;
  int pair[2], rc, have_actions, have_attrs = 0;
  char port[8], replay[32], image_limit[24], detail[192];
  char features[3] = {0};
  char program[] = "cai", entry[] = "--internal-web-gateway";
  char *argv[11];
  ssize_t sent;
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "create Web UI control socket");
  if (pair[1] == WEB_FD) {
    int copy = fcntl(pair[1], F_DUPFD_CLOEXEC, WEB_FD + 1);
    close(pair[1]);
    pair[1] = copy;
  }
  rc = pair[1] < 0 ? errno : posix_spawn_file_actions_init(&actions);
  have_actions = rc == 0;
  if (rc == 0)
    rc = posix_spawn_file_actions_adddup2(&actions, pair[1], WEB_FD);
  if (rc == 0) {
    rc = posix_spawnattr_init(&attrs);
    have_attrs = rc == 0;
  }
  if (rc == 0 && sigemptyset(&empty) != 0)
    rc = errno;
  if (rc == 0)
    rc = posix_spawnattr_setsigmask(&attrs, &empty);
  if (rc == 0)
    rc = posix_spawnattr_setpgroup(&attrs, 0);
  if (rc == 0)
    rc = posix_spawnattr_setflags(&attrs, POSIX_SPAWN_SETSIGMASK |
                                              POSIX_SPAWN_SETPGROUP);
  snprintf(port, sizeof(port), "%u", (unsigned int)target->port);
  snprintf(replay, sizeof(replay), "%ld", target->replay_turns);
  argv[0] = program;
  argv[1] = entry;
  argv[2] = strdup(target->runtime);
  argv[3] = strdup(target->workspace);
  argv[4] = port;
  argv[5] = replay;
  argv[6] = strdup(target->prompt_listener ? target->prompt_listener : "");
  argv[7] = strdup(target->prompt_advertise ? target->prompt_advertise : "");
  features[0] = target->prompt_ipv6 ? '6' : '4';
  features[1] = target->browser_shell ? '1' : '0';
  argv[8] = features;
  snprintf(image_limit, sizeof(image_limit), "%lu",
           (unsigned long)target->image_limit);
  argv[9] = image_limit;
  argv[10] = NULL;
  if (rc == 0)
    rc =
        argv[2] != NULL && argv[3] != NULL && argv[6] != NULL && argv[7] != NULL
            ? posix_spawn(&pid, "/proc/self/exe", &actions, &attrs, argv,
                          environ)
            : ENOMEM;
  free(argv[2]);
  free(argv[3]);
  free(argv[6]);
  free(argv[7]);
  if (have_attrs)
    posix_spawnattr_destroy(&attrs);
  if (have_actions)
    posix_spawn_file_actions_destroy(&actions);
  if (pair[1] >= 0)
    close(pair[1]);
  if (rc != 0) {
    close(pair[0]);
    snprintf(detail, sizeof(detail), "start Web UI: %s", strerror(rc));
    return cai_cli_error(
        error, rc == ENOMEM ? CAI_ERR_NOMEM : CAI_ERR_TRANSPORT, detail);
  }
  child->pid = pid;
  child->fd = pair[0];
  child->status.phase = CAI_CLI_WEB_STARTING;
  child->deadline = now_ms() + WEB_START_MS;
  do {
    sent = send(child->fd, target->instance, CAI_WORKSPACE_INSTANCE_BYTES,
                MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);
  if (sent != CAI_WORKSPACE_INSTANCE_BYTES) {
    snprintf(child->status.failure, sizeof(child->status.failure),
             "Web UI child closed during startup");
    (void)shutdown(child->fd, SHUT_WR);
  }
  return CAI_OK;
}

static void receive_observations(cai_cli_web_child *child) {
  cai_cli_web_observation message;
  ssize_t count;
  while (child->fd >= 0) {
    do {
      count =
          recv(child->fd, &message, sizeof(message), MSG_DONTWAIT | MSG_TRUNC);
    } while (count < 0 && errno == EINTR);
    if (count == (ssize_t)sizeof(message)) {
      if (message.port != 0U && child->status.phase == CAI_CLI_WEB_STARTING) {
        child->status.phase = CAI_CLI_WEB_RUNNING;
        child->status.port = message.port;
        message.prompt_address[sizeof(message.prompt_address) - 1U] = '\0';
        memcpy(child->status.prompt_address, message.prompt_address,
               sizeof(child->status.prompt_address));
        child->deadline = 0U;
      } else if (message.port == 0U) {
        message.failure[sizeof(message.failure) - 1U] = '\0';
        snprintf(child->status.failure, sizeof(child->status.failure), "%s",
                 message.failure);
      }
    } else {
      if (count >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
        close(child->fd);
        child->fd = -1;
      }
      return;
    }
  }
}

static void refresh(cai_cli_web_child *child) {
  pid_t reaped;
  if (child->pid <= 0)
    return;
  receive_observations(child);
  do {
    reaped = waitpid(child->pid, NULL, WNOHANG);
  } while (reaped < 0 && errno == EINTR);
  /* A child can exit between sending its observation and our first read.
   * Keep the channel until its final packet has been consumed. */
  if (reaped == child->pid || (reaped < 0 && errno == ECHILD))
    child->pid = 0;
  if (child->pid == 0) {
    receive_observations(child);
    if (child->fd >= 0) {
      close(child->fd);
      child->fd = -1;
    }
    if (child->status.phase != CAI_CLI_WEB_STOPPING &&
        !child->status.failure[0])
      strcpy(child->status.failure, "Web UI child exited");
    child->status.phase = CAI_CLI_WEB_STOPPED;
    child->status.port = 0U;
    child->deadline = 0U;
  } else if (child->deadline != 0U && now_ms() >= child->deadline) {
    if (!child->status.failure[0])
      strcpy(child->status.failure, child->status.phase == CAI_CLI_WEB_STARTING
                                        ? "Web UI startup timed out"
                                        : "Web UI shutdown timed out");
    (void)kill(-child->pid, SIGKILL);
    child->deadline = 0U;
  }
}

static int update(void *context, cai_cli_web_action action,
                  const cai_cli_web_target *target, cai_cli_web_status *out,
                  cai_error *error) {
  cai_cli_web_child *child = context;
  int rc = CAI_OK;
  refresh(child);
  if (action == CAI_CLI_WEB_ON && child->status.phase == CAI_CLI_WEB_STOPPED) {
    memset(&child->status, 0, sizeof(child->status));
    rc = launch(child, target, error);
  } else if (action == CAI_CLI_WEB_OFF &&
             child->status.phase == CAI_CLI_WEB_RUNNING) {
    child->status.phase = CAI_CLI_WEB_STOPPING;
    child->deadline = now_ms() + WEB_STOP_MS;
    if (child->fd >= 0)
      (void)shutdown(child->fd, SHUT_WR);
  }
  *out = child->status;
  return rc;
}

static int browser_shell(void *context, int enabled, cai_error *error) {
  cai_cli_web_child *child = context;
  char policy = enabled ? '1' : '0';
  ssize_t sent;
  refresh(child);
  if (child->status.phase == CAI_CLI_WEB_STOPPED ||
      child->status.phase == CAI_CLI_WEB_STOPPING)
    return CAI_OK;
  do {
    sent =
        send(child->fd, &policy, sizeof(policy), MSG_DONTWAIT | MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);
  return sent == sizeof(policy)
             ? CAI_OK
             : cai_cli_error(error, CAI_ERR_TRANSPORT,
                             "Send browser shell policy to the Web UI");
}

static void prepare(void *context, struct pollfd *fd, long *timeout) {
  cai_cli_web_child *child = context;
  long wake = -1L;
  fd->fd = child->fd;
  fd->events = POLLIN;
  if (child->pid > 0 && child->fd < 0)
    wake = 10L;
  else if (child->deadline != 0U) {
    uint64_t now = now_ms();
    wake = child->deadline > now ? (long)(child->deadline - now) : 0L;
  }
  if (wake >= 0L && (*timeout < 0L || *timeout > wake))
    *timeout = wake;
}

void cai_cli_web_child_init(cai_cli_web_child *child) {
  memset(child, 0, sizeof(*child));
  child->fd = -1;
  child->control.context = child;
  child->control.update = update;
  child->control.browser_shell = browser_shell;
  child->control.prepare = prepare;
}

void cai_cli_web_child_close(cai_cli_web_child *child) {
  uint64_t until = now_ms() + WEB_STOP_MS;
  child->status.phase = CAI_CLI_WEB_STOPPING;
  child->deadline = until;
  if (child->fd >= 0)
    (void)shutdown(child->fd, SHUT_WR);
  while (child->pid > 0) {
    struct pollfd fd;
    long timeout = -1L;
    refresh(child);
    if (child->pid <= 0)
      break;
    prepare(child, &fd, &timeout);
    (void)poll(&fd, 1U, (int)timeout);
  }
}

int cai_cli_web_entry(int argc, char **argv) {
  char *end;
  long port, replay, limit, fd, images;
  int type;
  socklen_t length = sizeof(type);
  if (argc != 10 ||
      getsockopt(WEB_FD, SOL_SOCKET, SO_TYPE, &type, &length) != 0 ||
      type != SOCK_SEQPACKET)
    return 2;
  errno = 0;
  port = strtol(argv[4], &end, 10);
  if (errno != 0 || end == argv[4] || *end != '\0' || port < 0 || port > 65535L)
    return 2;
  replay = strtol(argv[5], &end, 10);
  if (errno != 0 || end == argv[5] || *end != '\0' || replay < -1L)
    return 2;
  if (strlen(argv[8]) != 2U || (argv[8][0] != '4' && argv[8][0] != '6') ||
      (argv[8][1] != '0' && argv[8][1] != '1'))
    return 2;
  images = strtol(argv[9], &end, 10);
  if (errno != 0 || end == argv[9] || *end != '\0' || images < 0 ||
      images > INT_MAX)
    return 2;
  /* The gateway needs only stdio and the authenticated owner channel. */
#ifdef SYS_close_range
  if (syscall(SYS_close_range, (unsigned int)WEB_FD + 1U, ~0U, 0U) == 0)
    limit = WEB_FD + 1L;
  else
#endif
    limit = sysconf(_SC_OPEN_MAX);
  if (limit < WEB_FD + 1L || limit > INT_MAX)
    return 2;
  for (fd = WEB_FD + 1L; fd < limit; ++fd)
    close((int)fd);
  return cai_cli_web_run(WEB_FD, argv[2], argv[3], (unsigned short)port, replay,
                         argv[6], argv[7], argv[8][0] == '6', argv[8][1] == '1',
                         (size_t)images);
}
