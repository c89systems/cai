/* CAI builds using liblockdc 0.31 stored private locks inside the multifile
 * Pouch root. Clear them under legacy exclusive admission before SDK import. */
static int remove_private_lock_directory(int parent, const char *name,
                                         cai_error *error) {
  struct stat status;
  if (fstatat(parent, name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
    if (errno == ENOENT)
      return CAI_OK;
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "inspect obsolete CAI lock directory");
  }
  if (!S_ISDIR(status.st_mode) || status.st_uid != geteuid() ||
      (status.st_mode & 077U) != 0U)
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "obsolete CAI lock directory must be private");
  if (cai_cli_remove_at(parent, name) != 0)
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "remove obsolete CAI lock directory");
  return CAI_OK;
}

static int remove_legacy_multifile_locks(const char *root, cai_error *error) {
  struct stat status;
  struct flock lock = {0};
  int source = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  int writer = source < 0
                   ? -1
                   : openat(source, "writer-mode.lock",
                            O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  int rc;
  lock.l_type = F_WRLCK;
  lock.l_whence = SEEK_SET;
  if (writer < 0 || fstat(writer, &status) != 0 || !S_ISREG(status.st_mode) ||
      status.st_nlink != 1 || status.st_uid != geteuid())
    rc = cai_cli_error(error, CAI_ERR_INVALID,
                       "cannot verify legacy Pouch writer lock");
  else if (fcntl(writer, F_SETLK, &lock) != 0)
    rc = cai_cli_error(error, CAI_ERR_INVALID,
                       "close all legacy Pouch clients before upgrading");
  else {
    rc = remove_private_lock_directory(source, ".session-locks", error);
    if (rc == CAI_OK)
      rc = remove_private_lock_directory(source, ".lease-guards", error);
  }
  if (writer >= 0)
    close(writer);
  if (source >= 0)
    close(source);
  return rc;
}

static int legacy_locks_block_migration(const lc_error *error) {
  const char *entry =
      error->detail != NULL ? strrchr(error->detail, '/') : NULL;
  return error->server_code != NULL &&
         strcmp(error->server_code, "pouch_migration_layout") == 0 &&
         entry != NULL &&
         (strcmp(entry + 1, ".session-locks") == 0 ||
          strcmp(entry + 1, ".lease-guards") == 0);
}
