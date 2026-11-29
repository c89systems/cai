/* Pouch is currently the only history backend. Native shared/exclusive locks
 * coordinate app runtime use and deletion across processes on that root.
 * The namespace registry serializes lock-file creation/removal, preventing
 * stale-inode races without retaining per-session files after deletion.
 * No lock is inherited by executed commands; process exit releases use. */
typedef struct cai_cli_session_guard {
  int directory, registry, session;
  char id[CAI_AGENT_SESSION_ID_MAX];
} cai_cli_session_guard;

static int session_component(const char *name) {
  const unsigned char *p = (const unsigned char *)name;
  if (p == NULL || *p == '\0' || strcmp(name, ".") == 0 ||
      strcmp(name, "..") == 0)
    return 0;
  for (; *p != '\0'; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
          (*p >= '0' && *p <= '9') || *p == '-' || *p == '_'))
      return 0;
  return 1;
}
static int session_private_fd(int fd, int directory) {
  struct stat st;
  return fd >= 0 && fstat(fd, &st) == 0 && st.st_uid == geteuid() &&
         (st.st_mode & 077U) == 0U &&
         (directory ? S_ISDIR(st.st_mode)
                    : S_ISREG(st.st_mode) && st.st_nlink == 1);
}
static int session_private_directory(int parent, const char *name) {
  int fd;
  if (mkdirat(parent, name, 0700) != 0 && errno != EEXIST)
    return -1;
  fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (!session_private_fd(fd, 1)) {
    if (fd >= 0)
      close(fd);
    return -1;
  }
  return fd;
}

/* Derive the lock directory from the canonical root so store aliases and
 * separate CAI state directories still coordinate with each other. */
static int guard_root_open(const char *root) {
  static const char suffix[] = ".cai-locks";
  size_t length = strlen(root);
  char *path = malloc(length + sizeof(suffix));
  int fd;
  if (path == NULL)
    return -1;
  memcpy(path, root, length);
  memcpy(path + length, suffix, sizeof(suffix));
  fd = session_private_directory(AT_FDCWD, path);
  free(path);
  return fd;
}

/* 0.31 readers and writers hold a POSIX lock on writer-mode.lock for their
 * lifetime. Move only CAI's lock directories under exclusive ownership.
 * The SDK then obtains its own exclusive lock before migrating any data. */
static int relocate_legacy_guards(const char *root, cai_error *error) {
  static const char *const names[] = {".session-locks", ".lease-guards"};
  char staging[sizeof("legacy-") + LC_XID_STRING_SIZE], xid[LC_XID_STRING_SIZE];
  char *canonical = realpath(root, NULL);
  struct stat status;
  struct flock lock = {0};
  lc_error local;
  int source = -1, writer = -1, sidecar = -1, destination = -1;
  int present[2] = {0}, collision = 0, rc = CAI_OK;
  size_t i;
  if (canonical != NULL)
    source = open(canonical, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (source >= 0)
    writer = openat(source, "writer-mode.lock",
                    O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (writer < 0 || fstat(writer, &status) != 0 || !S_ISREG(status.st_mode) ||
      status.st_nlink != 1 || status.st_uid != geteuid()) {
    rc = cai_cli_error(error, CAI_ERR_INVALID,
                       "cannot verify legacy Pouch writer lock");
    goto done;
  }
  lock.l_type = F_WRLCK;
  lock.l_whence = SEEK_SET;
  if (fcntl(writer, F_SETLK, &lock) != 0) {
    rc = cai_cli_error(error, CAI_ERR_INVALID,
                       "close all legacy Pouch clients before upgrading");
    goto done;
  }
  for (i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
    if (fstatat(source, names[i], &status, AT_SYMLINK_NOFOLLOW) != 0) {
      if (errno == ENOENT)
        continue;
      rc = cai_cli_error(error, CAI_ERR_TRANSPORT, "inspect legacy CAI locks");
      goto done;
    }
    if (!S_ISDIR(status.st_mode) || status.st_uid != geteuid() ||
        (status.st_mode & 077U) != 0U) {
      rc = cai_cli_error(error, CAI_ERR_INVALID,
                         "legacy CAI locks must be in private directories");
      goto done;
    }
    present[i] = 1;
  }
  if (!present[0] && !present[1])
    goto done;
  sidecar = guard_root_open(canonical);
  if (sidecar < 0) {
    rc = cai_cli_error(error, CAI_ERR_TRANSPORT,
                       "open private CAI lock directory beside Pouch");
    goto done;
  }
  destination = sidecar;
  for (i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
    if (!present[i])
      continue;
    if (fstatat(sidecar, names[i], &status, AT_SYMLINK_NOFOLLOW) == 0)
      collision = 1;
    else if (errno != ENOENT) {
      rc = cai_cli_error(error, CAI_ERR_TRANSPORT, "inspect moved CAI locks");
      goto done;
    }
  }
  if (collision) {
    /* A legacy client can recreate its locks after an interrupted upgrade.
     * Keep both sets without overwriting anything from a prior attempt. */
    lc_error_init(&local);
    if (lc_xid_new(xid, &local) != LC_OK)
      rc = cai_cli_lc_error(error, &local);
    lc_error_cleanup(&local);
    if (rc != CAI_OK)
      goto done;
    snprintf(staging, sizeof(staging), "legacy-%s", xid);
    if (mkdirat(sidecar, staging, 0700) != 0 ||
        (destination = session_private_directory(sidecar, staging)) < 0) {
      rc = cai_cli_error(error, CAI_ERR_TRANSPORT, "stage legacy CAI locks");
      goto done;
    }
  }
  for (i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
    if (present[i] && renameat(source, names[i], destination, names[i]) != 0) {
      rc = cai_cli_error(error, CAI_ERR_TRANSPORT, "move legacy CAI locks");
      break;
    }
  }
done:
  if (destination >= 0 && destination != sidecar)
    close(destination);
  if (sidecar >= 0)
    close(sidecar);
  if (writer >= 0)
    close(writer);
  if (source >= 0)
    close(source);
  free(canonical);
  return rc;
}
static void session_guard_close(cai_cli_session_guard *guard) {
  if (guard == NULL)
    return;
  if (guard->session >= 0)
    close(guard->session);
  if (guard->registry >= 0)
    close(guard->registry);
  if (guard->directory >= 0)
    close(guard->directory);
  free(guard);
}
static int session_guard_open(cai_cli_pouch *pouch, const char *id,
                              int exclusive, cai_cli_session_guard **out,
                              int *busy, cai_error *error) {
  cai_cli_session_guard *guard;
  char namespace_key[65];
  int root, directory, rc = CAI_OK;
  *out = NULL;
  if (busy != NULL)
    *busy = 0;
  if (!session_component(id) || strlen(id) >= CAI_AGENT_SESSION_ID_MAX)
    return cai_cli_error(error, CAI_ERR_INVALID, "unsafe session identity");
  if (pouch->root_path[0] == '\0')
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Session use and deletion require Pouch");
  rc = latest_key(pouch->sessions_namespace, namespace_key, error);
  if (rc != CAI_OK)
    return rc;
  guard = calloc(1U, sizeof(*guard));
  if (guard == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate session lock");
  guard->directory = guard->registry = guard->session = -1;
  strcpy(guard->id, id);
  root = guard_root_open(pouch->root_path);
  directory = root < 0 ? -1 : session_private_directory(root, ".session-locks");
  if (root >= 0)
    close(root);
  if (directory >= 0) {
    guard->directory = session_private_directory(directory, namespace_key);
    close(directory);
  }
  if (guard->directory >= 0)
    guard->registry = openat(guard->directory, ".registry",
                             O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (!session_private_fd(guard->registry, 0) ||
      flock(guard->registry, LOCK_EX) != 0)
    rc = cai_cli_error(error, CAI_ERR_TRANSPORT, "lock session registry");
  if (rc == CAI_OK) {
    guard->session = openat(guard->directory, id,
                            O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (!session_private_fd(guard->session, 0))
      rc = cai_cli_error(error, CAI_ERR_INVALID,
                         "session lock must be a private regular file");
    else if (flock(guard->session, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB) !=
             0) {
      int unavailable = errno == EWOULDBLOCK || errno == EAGAIN;
      if (busy != NULL)
        *busy = unavailable;
      rc = cai_cli_error(error,
                         unavailable ? CAI_ERR_INVALID : CAI_ERR_TRANSPORT,
                         "Session is currently open; close it before deleting");
    }
  }
  if (rc == CAI_OK) {
    if (!exclusive) {
      close(guard->registry);
      guard->registry = -1;
    }
    *out = guard;
  } else
    session_guard_close(guard);
  return rc;
}
void cai_cli_pouch_begin_use(cai_cli_pouch *pouch) {
  cai_cli_pouch_end_use(pouch);
  pouch->capture_session = 1;
}
void cai_cli_pouch_end_use(cai_cli_pouch *pouch) {
  journal_contexts_close(pouch);
  cai_cli_pouch_prompt_close(pouch);
  collection_owners_close(pouch);
  session_guard_close(pouch->use_guard);
  pouch->use_guard = NULL;
  pouch->capture_session = 0;
}
static int session_claim(cai_cli_pouch *pouch, const char *id,
                         cai_error *error) {
  return pouch->capture_session && pouch->use_guard == NULL
             ? session_guard_open(pouch, id, 0, &pouch->use_guard, NULL, error)
             : CAI_OK;
}
int cai_cli_pouch_begin_read(cai_cli_pouch *pouch, const char *id,
                             struct cai_cli_session_guard **guard,
                             cai_error *error) {
  return session_guard_open(pouch, id, 0, guard, NULL, error);
}
void cai_cli_pouch_end_read(struct cai_cli_session_guard *guard) {
  session_guard_close(guard);
}
int cai_cli_pouch_deletable(cai_cli_pouch *pouch, const char *id, int *eligible,
                            cai_error *error) {
  cai_cli_session_guard *guard = NULL;
  cai_error local;
  int rc, busy;
  *eligible = 0;
  cai_error_init(&local);
  rc = session_guard_open(pouch, id, 1, &guard, &busy, &local);
  if (rc == CAI_OK)
    *eligible = 1;
  else if (busy)
    rc = CAI_OK;
  else
    rc = cai_cli_error(error, rc,
                       local.message != NULL ? local.message
                                             : "inspect session use");
  session_guard_close(guard);
  cai_error_cleanup(&local);
  return rc;
}
