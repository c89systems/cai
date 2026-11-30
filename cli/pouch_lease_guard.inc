/* CAI owns these metadata keys; other applications may read their public
 * state. Hold a native guard for each SDK lease's complete lifetime. A new
 * guard owner can therefore recover a dead predecessor through fenced SDK
 * operations, including on shared Pouch roots. Never infer death from a PID,
 * a timeout, or the logical owner name alone. */
typedef struct cai_cli_lease_guard {
  struct cai_cli_lease_guard *next;
  const lc_lease *lease;
  lc_pouch_guard *guard;
} cai_cli_lease_guard;
static cai_cli_lease_guard *lease_guards;

static void lease_guard_close(cai_cli_lease_guard *guard) {
  if (guard != NULL) {
    lc_pouch_guard_close(guard->guard);
    free(guard);
  }
}

static int lease_guard_recover(cai_cli_pouch *pouch, const char *ns,
                               const char *key, lc_pouch_guard *guard,
                               lc_error *error) {
  lc_describe_req request;
  lc_describe_res observed;
  lc_release_op release_request;
  lc_release_res result;
  int rc;
  memset(&observed, 0, sizeof(observed));
  memset(&result, 0, sizeof(result));
  lc_describe_req_init(&request);
  lc_release_op_init(&release_request);
  request.ns = ns;
  request.key = key;
  rc = lc_pouch_guard_check(guard, error);
  if (rc == LC_OK)
    rc = pouch->sessions->describe(pouch->sessions, &request, &observed, error);
  if (rc == LC_OK && observed.lease_id != NULL &&
      observed.lease_id[0] != '\0') {
    if (observed.owner == NULL ||
        strcmp(observed.owner, pouch->program_name) != 0)
      rc = lc_error_set(error, LC_ERR_SERVER, 409L,
                        "metadata lease belongs to a different owner", NULL,
                        "lease_held", NULL);
    else {
      release_request.lease.ns = ns;
      release_request.lease.key = key;
      release_request.lease.lease_id = observed.lease_id;
      release_request.lease.fencing_token = observed.fencing_token;
      release_request.lease.txn_id = observed.txn_id;
      release_request.rollback = 1;
      rc = lc_pouch_guard_check(guard, error);
      if (rc == LC_OK)
        rc = pouch->sessions->release(pouch->sessions, &release_request,
                                      &result, error);
    }
  }
  lc_release_res_cleanup(&result);
  lc_describe_res_cleanup(&observed);
  return rc;
}

static cai_cli_lease_guard *lease_guard_take(const lc_lease *lease) {
  cai_cli_lease_guard **link, *found = NULL;
  pthread_mutex_lock(&clients_lock);
  for (link = &lease_guards; *link != NULL; link = &(*link)->next)
    if ((*link)->lease == lease) {
      found = *link;
      *link = found->next;
      break;
    }
  pthread_mutex_unlock(&clients_lock);
  return found;
}
