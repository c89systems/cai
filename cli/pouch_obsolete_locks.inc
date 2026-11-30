/* Upgrade only. Existing CAI binaries can still use their old lock files, so
 * remove them under the corresponding store's exclusive admission lock. */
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

static int remove_legacy_sidecar(const lc_client_config *config,
                                 const char *root, cai_error *error) {
  static const char suffix[] = ".cai-locks";
  lc_client_config exclusive = *config;
  lc_pouch_settings settings = *config->pouch_settings;
  lc_client *client = NULL;
  lc_error local = {0};
  struct stat status;
  char *path = realpath(root, NULL), *leaf, *name;
  int parent, opened, rc = CAI_OK;
  if (path == NULL)
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "resolve Pouch path for lock directory upgrade");
  leaf = strrchr(path, '/');
  name = malloc(strlen(leaf + 1) + sizeof(suffix));
  if (name == NULL) {
    free(path);
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "allocate obsolete CAI lock directory name");
  }
  strcpy(name, leaf + 1);
  strcat(name, suffix);
  *leaf = '\0';
  parent =
      open(path[0] == '\0' ? "/" : path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (parent < 0)
    rc = cai_cli_error(error, CAI_ERR_TRANSPORT,
                       "inspect obsolete CAI lock directory");
  else if (fstatat(parent, name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
    if (errno != ENOENT)
      rc = cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "inspect obsolete CAI lock directory");
  } else {
    settings.single_writer = 1;
    settings.crypto_generate_key_file = 0;
    exclusive.pouch_settings = &settings;
    opened = lc_client_open(&exclusive, &client, &local);
    /* A previous migration can have left both the legacy directory and an
     * obsolete sidecar. Finish the SDK migration under exclusive admission. */
    if (opened != LC_OK && legacy_locks_block_migration(&local)) {
      rc = remove_legacy_multifile_locks(root, error);
      if (rc != CAI_OK)
        goto done;
      lc_error_cleanup(&local);
      opened = lc_client_open(&exclusive, &client, &local);
    }
    if (opened == LC_OK)
      rc = remove_private_lock_directory(parent, name, error);
    else if (local.server_code != NULL &&
             strcmp(local.server_code, "pouch_root_busy") == 0) {
      /* A competing upgraded opener may already have finished the cleanup. */
      rc = fstatat(parent, name, &status, AT_SYMLINK_NOFOLLOW) != 0 &&
                   errno == ENOENT
               ? CAI_OK
               : cai_cli_error(
                     error, CAI_ERR_INVALID,
                     "close all Pouch clients before upgrading CAI locks");
    } else
      rc = cai_cli_lc_error(error, &local);
  }
done:
  if (client != NULL)
    client->close(client);
  lc_error_cleanup(&local);
  if (parent >= 0)
    close(parent);
  free(name);
  free(path);
  return rc;
}
