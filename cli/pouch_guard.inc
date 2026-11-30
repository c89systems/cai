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

static int pouch_guard_open(cai_cli_pouch *pouch, const char *ns,
                            const char *key, lc_pouch_guard_kind kind,
                            int exclusive, long wait_seconds,
                            const char *busy_message, lc_pouch_guard **out,
                            int *busy, cai_error *error) {
  lc_pouch_guard_options options;
  struct timespec start, now, pause_time = {0, 10000000L};
  lc_error local = {0};
  int rc, contended;
  options.ns = ns;
  options.key = key;
  options.kind = kind;
  options.exclusive = exclusive;
  *out = NULL;
  if (busy != NULL)
    *busy = 0;
  if (wait_seconds > 0L && clock_gettime(CLOCK_MONOTONIC, &start) != 0)
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "read Pouch guard clock");
  for (;;) {
    rc = lc_client_pouch_guard_open(pouch->sessions, &options, out, &local);
    contended = rc == LC_ERR_PENDING && local.server_code != NULL &&
                strcmp(local.server_code, "pouch_guard_busy") == 0;
    if (!contended || wait_seconds <= 0L)
      break;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
        now.tv_sec - start.tv_sec > wait_seconds ||
        (now.tv_sec - start.tv_sec == wait_seconds &&
         now.tv_nsec >= start.tv_nsec))
      break;
    lc_error_cleanup(&local);
    (void)nanosleep(&pause_time, NULL);
  }
  if (busy != NULL)
    *busy = contended;
  rc = contended     ? cai_cli_error(error, CAI_ERR_INVALID, busy_message)
       : rc == LC_OK ? CAI_OK
                     : cai_cli_lc_error(error, &local);
  lc_error_cleanup(&local);
  return rc;
}

static int pouch_guard_check(lc_pouch_guard *guard, cai_error *error) {
  lc_error local = {0};
  int rc = CAI_OK;
  if (guard != NULL && lc_pouch_guard_check(guard, &local) != LC_OK)
    rc = cai_cli_lc_error(error, &local);
  lc_error_cleanup(&local);
  return rc;
}

static int session_guard_open(cai_cli_pouch *pouch, const char *id,
                              int exclusive, lc_pouch_guard **out, int *busy,
                              cai_error *error) {
  *out = NULL;
  if (busy != NULL)
    *busy = 0;
  if (!session_component(id) || strlen(id) >= CAI_AGENT_SESSION_ID_MAX)
    return cai_cli_error(error, CAI_ERR_INVALID, "unsafe session identity");
  return pouch_guard_open(
      pouch, pouch->sessions_namespace, id, LC_POUCH_GUARD_USE, exclusive, 0L,
      exclusive ? "Session is currently open; close it before deleting"
                : "Session is being deleted; retry after deletion settles",
      out, busy, error);
}

void cai_cli_pouch_begin_use(cai_cli_pouch *pouch) {
  cai_cli_pouch_end_use(pouch);
  pouch->capture_session = 1;
}
void cai_cli_pouch_end_use(cai_cli_pouch *pouch) {
  journal_contexts_close(pouch);
  cai_cli_pouch_prompt_close(pouch);
  collection_owners_close(pouch);
  lc_pouch_guard_close(pouch->use_guard);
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
                             lc_pouch_guard **guard, cai_error *error) {
  return session_guard_open(pouch, id, 0, guard, NULL, error);
}
void cai_cli_pouch_end_read(lc_pouch_guard *guard) {
  lc_pouch_guard_close(guard);
}
int cai_cli_pouch_deletable(cai_cli_pouch *pouch, const char *id, int *eligible,
                            cai_error *error) {
  lc_pouch_guard *guard = NULL;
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
  lc_pouch_guard_close(guard);
  cai_error_cleanup(&local);
  return rc;
}
