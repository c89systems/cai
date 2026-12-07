#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
export CAI_TEST_REQUIRE_APPROVAL=1
peer_start
base+=(--yes)

plan '{"plan":["Anonymous HTTP","Authorized HTTP"]}'
CAI_API_KEY=fixture run -Nni 'Reject credentials over HTTP'; bad
contains "$root/stderr" 'sending credentials over HTTP or WS requires -k/--insecure'
CAI_API_KEY=fixture run -k --no-insecure -Nni 'Explicit opt-out'; bad
contains "$root/stderr" 'sending credentials over HTTP or WS requires -k/--insecure'
[[ $(requests) == 0 ]]
run -Nni 'Send anonymously over HTTP'; ok
contains "$root/stdout" 'Anonymous HTTP'
CAI_API_KEY=fixture run -k -Nni 'Allow credentials explicitly'; ok
contains "$root/stdout" 'Authorized HTTP'
jq -se 'length == 2 and .[0].Authorization == null
  and .[1].Authorization == "Bearer fixture"' "$root/peer/headers.jsonl" >/dev/null

# Stored workspace bypass and API-key settings are independent of CLI consent.
"$cli" --build "$root/with-key"
cat >>"$root/with-key/config.ini" <<INI
[agent]
insecure = true
model = "fixture"
[client]
provider = custom
base_url = "$endpoint"
api_key = "stored-fixture-key"
INI
"$cli" --make "$root/with-key"
base=("$cli" -C "$work" --use with-key --no-terminal --no-mcp)
run -Nni 'Reject a stored key over HTTP'; bad
contains "$root/stderr" 'sending credentials over HTTP or WS requires -k/--insecure'
[[ $(requests) == 2 ]]

base=("$cli" -C "$work" -p custom --endpoint "${endpoint/http:/ws:}" -m fixture
      --yes --no-terminal --no-mcp --no-image-generation)
CAI_API_KEY=fixture run -Nni 'Reject credentials over WS'; bad
contains "$root/stderr" 'sending credentials over HTTP or WS requires -k/--insecure'
[[ ! -e "$root/peer/websocket.jsonl" ]]
run -Nni 'Send anonymously over WS'; ok
contains "$root/stdout" 'WS fixture reply'
CAI_API_KEY=fixture run -k -Nni 'Allow credentials over WS explicitly'; ok
contains "$root/stdout" 'WS fixture reply'
jq -se 'length == 2 and .[0].authorization == null
  and .[1].authorization == "Bearer fixture"
  and all(.[]; .path == "/v1/responses" and .request.type == "response.create")' \
  "$root/peer/websocket.jsonl" >/dev/null

kill "$peer_pid"
wait "$peer_pid" || :
peer_pid=
mkdir "$root/tls"
printf '%s\n' '{"plan":["Trusted HTTPS","Explicitly allowed HTTPS"]}' >"$root/tls/config.json"
cat >"$root/tls/openssl.cnf" <<'INI'
[req]
distinguished_name = subject
prompt = no
x509_extensions = extensions
[subject]
CN = fixture
[extensions]
basicConstraints = critical,CA:TRUE
subjectAltName = IP:127.0.0.1
INI
openssl req -x509 -newkey rsa:2048 -nodes -days 1 \
  -config "$root/tls/openssl.cnf" -keyout "$root/tls/server.key" \
  -out "$root/tls/server.crt" >"$root/cert.log" 2>&1
"${CAI_TEST_PYTHON:-python3}" "$support/fixtures/http_peer.py" "$root/tls" \
  >"$root/tls/stdout" 2>"$root/tls/stderr" & peer_pid=$!
wait_for test -s "$root/tls/port"
endpoint="https://127.0.0.1:$(cat "$root/tls/port")/v1"
base=("$cli" -C "$work" -p custom -m fixture --yes --no-terminal --no-mcp
      --no-image-generation)
sealed_base=("${base[@]}")
base+=(--endpoint "$endpoint")
run -Nni 'Reject an untrusted HTTPS certificate'; bad
contains "$root/stderr" 'certificate'
[[ ! -e "$root/tls/requests.jsonl" ]]

"$cli" --build "$root/tls-config"
cat >>"$root/tls-config/config.ini" <<INI
[client]
ca_bundle_path = "$root/tls/server.crt"
INI
"$cli" --make "$root/tls-config"
CAI_API_KEY=fixture run --use tls-config --endpoint "${endpoint/127.0.0.1/localhost}" \
  -Nni 'Reject a mismatched HTTPS hostname'; bad
contains "$root/stderr" 'certificate'
[[ ! -e "$root/tls/requests.jsonl" ]]
CAI_API_KEY=fixture run --use tls-config -Nni 'Send over verified HTTPS'; ok
contains "$root/stdout" 'Trusted HTTPS'
CAI_API_KEY=fixture run -k -Nni 'Allow an untrusted HTTPS certificate'; ok
contains "$root/stdout" 'Explicitly allowed HTTPS'
jq -se 'length == 2 and all(.[]; .Authorization == "Bearer fixture")' \
  "$root/tls/headers.jsonl" >/dev/null

base=("${sealed_base[@]}" --endpoint "${endpoint/https:/wss:}")
run -Nni 'Reject an untrusted WSS certificate'; bad
contains "$root/stderr" 'certificate'
[[ ! -e "$root/tls/websocket.jsonl" ]]
CAI_API_KEY=fixture run --use tls-config -Nni 'Send over verified WSS'; ok
contains "$root/stdout" 'WS fixture reply'
run -k -Nni 'Allow an untrusted WSS certificate'; ok
contains "$root/stdout" 'WS fixture reply'
jq -se 'length == 2 and .[0].authorization == "Bearer fixture"
  and .[1].authorization == null' "$root/tls/websocket.jsonl" >/dev/null
