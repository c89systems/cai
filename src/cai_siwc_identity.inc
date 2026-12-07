/* Validate the identity token independently of the token endpoint exchange. */
static int cai_siwc_json(const lonejson_map *map, void *result,
                         const char *json, cai_error *error) {
  if (CAI_LJ->init(CAI_LJ, map, result, NULL) == LONEJSON_STATUS_OK &&
      CAI_LJ->parse_cstr(CAI_LJ, map, result, json, NULL) == LONEJSON_STATUS_OK)
    return CAI_OK;
  return cai_set_error(error, CAI_ERR_PROTOCOL, "invalid SIWC JSON response");
}

static int cai_siwc_verify_identity(const cai_chatgpt_login_impl *login,
                                    const char *token, char **subject,
                                    cai_error *error) {
  static const char *const algorithms[] = {"RS256"};
  static const char *const required[] = {"sub", "exp"};
  const char *issuers[1], *audiences[1];
  lonejson_jwt_claim_policy policy = {0};
  lonejson_jwt_header header = {0};
  lonejson_jwt_claims claims = {0};
  lonejson_jwt_compact compact;
  lonejson_auth_provider crypto;
  lonejson_error jwt_error;
  lonejson_jwks jwks = {0};
  lonejson_jwk signing_key;
  lonejson *runtime = NULL;
  const lonejson_jwk *keys, *key = NULL;
  unsigned char *modulus = NULL;
  size_t modulus_size = 0U, i, matches = 0U;
  char *url = NULL, *json = NULL;
  long status = 0L;
  int rc;

  *subject = NULL;
  issuers[0] = login->issuer;
  audiences[0] = login->client_id;
  if (token == NULL || strnlen(token, 65537U) > 65536U)
    return cai_set_error(error, CAI_ERR_PROTOCOL, "invalid SIWC ID token");
  policy.accepted_algs = algorithms;
  policy.accepted_alg_count = 1U;
  policy.accepted_issuers = issuers;
  policy.accepted_issuer_count = 1U;
  policy.accepted_audiences = audiences;
  policy.accepted_audience_count = 1U;
  policy.require_all_audiences_accepted = 1;
  policy.require_azp_when_multiple_audiences = 1;
  policy.required_claims = required;
  policy.required_claim_count = 2U;
  policy.expected_nonce = login->nonce;
  policy.now = (lonejson_int64)time(NULL);
  policy.max_token_bytes = 65536U;
  rc = cai_lonejson_runtime_open(NULL, &runtime, error);
  if (rc != CAI_OK)
    goto done;
  if (lonejson_auth_provider_init_openssl(&crypto, NULL, NULL) !=
          LONEJSON_STATUS_OK ||
      lonejson_set_auth_provider(runtime, &crypto, NULL) !=
          LONEJSON_STATUS_OK ||
      lonejson_jwt_parse_compact(token, strlen(token), &compact, NULL) !=
          LONEJSON_STATUS_OK ||
      lonejson_jwt_decode_compact(runtime, token, strlen(token), &policy,
                                  &header, &claims,
                                  NULL) != LONEJSON_STATUS_OK ||
      !cai_auth_secret_equal(header.alg, "RS256") || header.kid == NULL ||
      header.kid[0] == '\0') {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL, "invalid SIWC ID token");
    goto done;
  }
  rc = cai_auth_issuer_url(NULL, login->issuer, "/.well-known/jwks.json", &url,
                           error);
  if (rc == CAI_OK)
    rc = cai_auth_http_post(NULL, url, NULL, NULL, login->http_timeout_ms,
                            login->insecure_skip_verify, login->ca_bundle_path,
                            login->ca_path, &json, &status, error);
  if (rc != CAI_OK)
    goto done;
  if (status != 200L ||
      lonejson_jwks_parse_json(runtime, json, strlen(json), &jwks, NULL) !=
          LONEJSON_STATUS_OK) {
    rc =
        cai_set_error(error, CAI_ERR_PROTOCOL, "cannot load SIWC signing keys");
    goto done;
  }
  keys = (const lonejson_jwk *)jwks.keys.items;
  for (i = 0U; i < jwks.keys.count; i++) {
    if (cai_auth_secret_equal(keys[i].kid, header.kid)) {
      key = &keys[i];
      matches++;
    }
  }
  if (matches != 1U || !cai_auth_secret_equal(key->kty, "RSA") ||
      key->n == NULL ||
      cai_auth_urlsafe_b64_decode(key->n, &modulus, &modulus_size, NULL) !=
          CAI_OK ||
      modulus_size < 256U || (modulus_size == 256U && modulus[0] < 128U)) {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "SIWC ID token has no matching RSA signing key");
    goto done;
  }
  /* Key trust comes from the issuer's JWKS endpoint. Some keys carry a
   * self-signed x5c certificate that wraps the same RSA public key. Verify
   * against the published JWK without applying Web PKI to that certificate. */
  signing_key = *key;
  memset(&signing_key.x5c, 0, sizeof(signing_key.x5c));
  if (lonejson_jwt_validate_signature_with_runtime(runtime, &compact, &header,
                                                   &signing_key, &jwt_error) !=
      LONEJSON_STATUS_OK) {
    rc = cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                              "SIWC ID token signature did not validate",
                              jwt_error.message);
    goto done;
  }
  if (lonejson_jwt_validate_claims(&header, &claims, &policy, &jwt_error) !=
      LONEJSON_STATUS_OK) {
    rc = cai_set_error_detail(error, CAI_ERR_PROTOCOL,
                              "SIWC ID token claims did not validate",
                              jwt_error.message);
    goto done;
  }
  if (claims.sub == NULL || claims.sub[0] == '\0' ||
      (claims.azp != NULL &&
       !cai_auth_secret_equal(claims.azp, login->client_id))) {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "SIWC ID token account or authorized party is invalid");
    goto done;
  }
  if (login->subject != NULL &&
      !cai_auth_secret_equal(claims.sub, login->subject)) {
    rc = cai_set_error(error, CAI_ERR_PROTOCOL,
                       "SIWC sign-in returned a different account");
    goto done;
  }
  *subject = cai_strdup(NULL, claims.sub);
  if (*subject == NULL)
    rc = cai_set_error(error, CAI_ERR_NOMEM, "copy SIWC account identity");
done:
  lonejson_jwt_header_cleanup(&header);
  lonejson_jwt_claims_cleanup(&claims);
  lonejson_jwks_cleanup(&jwks);
  cai_lonejson_runtime_close(&runtime);
  cai_free_mem(NULL, modulus);
  cai_free_mem(NULL, url);
  cai_free_mem(NULL, json);
  return rc;
}
