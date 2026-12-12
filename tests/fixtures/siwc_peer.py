#!/usr/bin/env python3
"""Loopback OAuth, JWKS and Responses service for the SIWC checks."""
import base64
import http.server
import json
import pathlib
import subprocess
import sys
import time
import urllib.parse

root = pathlib.Path(sys.argv[1])
model = sys.argv[2] if len(sys.argv) > 2 else "fixture-model"
private_key = root / "test-rsa.pem"
subprocess.run(
    ["openssl", "genpkey", "-algorithm", "RSA", "-out", private_key],
    check=True,
)
modulus = subprocess.check_output(
    ["openssl", "rsa", "-in", private_key, "-noout", "-modulus"], text=True
).strip().split("=", 1)[1]
certificate = subprocess.check_output([
    "openssl", "req", "-new", "-x509", "-key", private_key, "-days", "1",
    "-subj", "/CN=Signer Service verification key", "-outform", "DER",
])


def b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def jwt(nonce, kind):
    kid = {"plain-key": "plain-fixture-key", "unknown-key": "unknown"}.get(
        kind, "fixture-key"
    )
    header = {"alg": "RS256", "kid": kid}
    claims = {
        "iss": issuer, "aud": ["oaiapp_fixture"] if kind == "array" else "oaiapp_fixture",
        "sub": "other-subject" if kind == "account" else "fixture-subject",
        "exp": int(time.time()) + 600, "nonce": nonce,
    }
    if kind == "issuer":
        claims["iss"] += "/other"
    if kind == "audience":
        claims["aud"] = "oaiapp_other"
    if kind == "expired":
        claims["exp"] -= 1200
    if kind == "nonce":
        claims["nonce"] = "wrong"
    if kind == "azp":
        claims["azp"] = "oaiapp_other"
    signed = ".".join(b64(json.dumps(part).encode()) for part in (header, claims))
    signature = subprocess.check_output(
        ["openssl", "dgst", "-sha256", "-sign", private_key], input=signed.encode()
    )
    if kind == "signature":
        signature = bytes([signature[0] ^ 1]) + signature[1:]
    return signed + "." + b64(signature)


class Fixture(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def reply(self, body, status=200):
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/.well-known/jwks.json":
            rsa = {"kty": "RSA", "alg": "RS256", "use": "sig",
                   "n": b64(bytes.fromhex(modulus)), "e": "AQAB"}
            self.reply({"keys": [
                dict(rsa, kid="fixture-key", x5c=[base64.b64encode(certificate).decode()]),
                dict(rsa, kid="plain-fixture-key"),
            ]})
        elif self.path == "/v1/models":
            self.reply({"models": [
                {"slug": model, "display_name": "Fixture", "visibility": "list"},
                {"slug": "hidden-model", "display_name": "Hidden", "visibility": "hide"},
            ]})
        else:
            self.reply({}, 404)

    def do_POST(self):
        raw = self.rfile.read(int(self.headers["Content-Length"]))
        if self.path == "/api/accounts/oauth/token":
            self.token(raw)
        elif self.path == "/v1/responses":
            body = json.loads(raw)
            bearer = self.headers.get("Authorization")
            with (root / "responses.jsonl").open("a") as out:
                print(json.dumps({"body": body, "authorization": bearer,
                                  "originator": self.headers.get("originator")}), file=out)
            if (root / "reject-bearer").exists() and bearer == (root / "reject-bearer").read_text():
                self.reply({"error": {"message": "expired session bearer"}}, 401)
                return
            output = []
            if any(tool["type"] == "clock" for tool in body.get("tools", [])):
                self.reply({"detail": "Unsupported tool type: clock"}, 400)
                return
            if (root / "ask-clock").exists():
                calls = [item for item in body.get("input", [])
                         if item.get("type") == "function_call_output"
                         and item.get("call_id") == "call_clock"]
                if not calls:
                    output.append(dict(type="function_call", id="fc_clock",
                                       call_id="call_clock", namespace="cai",
                                       name="curr_time", arguments="{}"))
            if bearer == "Bearer fixture-switch-key":
                items = body.get("input", [])
                if not any(item.get("type") == "function_call_output" for item in items):
                    output.append(dict(type="function_call", id="fc_switch_fixture",
                                       call_id="call_switch_fixture", name="read_file",
                                       arguments='{"path":"retained.txt"}'))
                else:
                    output.append(dict(type="reasoning", id="rs_switch_fixture",
                                       encrypted_content="private-reasoning-marker" * 8192,
                                       summary=[]))
                    output.append(dict(type="message", role="assistant", id="msg_switch_fixture",
                                       content=[dict(type="output_text", text="Original backend reply")],
                                       provider_state={"nested": ["opaque-attachment" * 8192,
                                                                  {"flag": True, "count": 42, "none": None}]}))
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            for index, item in enumerate(output):
                if item["type"] == "message":
                    event = dict(type="response.output_text.delta",
                                 output_index=index, delta=item["content"][0]["text"])
                    self.wfile.write(("data: " + json.dumps(event) + "\n\n").encode())
                event = dict(type="response.output_item.done", output_index=index, item=item)
                self.wfile.write(("data: " + json.dumps(event) + "\n\n").encode())
            if bearer != "Bearer fixture-switch-key" and not output:
                self.wfile.write(b'data: {"type":"response.output_text.delta","delta":"SIWC OK"}\n\n')
            event = dict(type="response.completed", response=dict(
                id="resp_siwc", status="completed", output=[],
                usage=dict(input_tokens=1000, output_tokens=1000, total_tokens=2000),
            ))
            self.wfile.write(("data: " + json.dumps(event) + "\n\n").encode())
        elif self.path == "/v1/chat/completions":
            with (root / "chat.jsonl").open("a") as out:
                print(json.dumps({"body": json.loads(raw),
                                  "authorization": self.headers.get("Authorization")}), file=out)
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            self.wfile.write(b'data: {"id":"chat_switch","choices":[{"index":0,"delta":{"role":"assistant","content":"Berget OK"},"finish_reason":"stop"}]}\n\ndata: [DONE]\n\n')
        else:
            self.reply({}, 404)

    def token(self, raw):
        form = {key: values[0] for key, values in urllib.parse.parse_qs(raw.decode()).items()}
        with (root / "grants.jsonl").open("a") as out:
            print(json.dumps(form), file=out)
        if form.get("client_id") != "oaiapp_fixture" or form.get("resource") != "https://api.openai.com/v1":
            self.reply({"error": "invalid_request"}, 400)
            return
        token = {"token_type": "Bearer", "expires_in": 3600,
                 "access_token": "fixture-access", "refresh_token": "fixture-refresh"}
        if form.get("grant_type") == "authorization_code":
            kind, nonce = form.get("code", ":").split(":", 1)
            token["scope"] = "openid chatgpt.tokens.use.direct"
            token["id_token"] = jwt(nonce, kind)
            if kind == "short-lived":
                token["expires_in"] = 1
            if kind == "replaced":
                token.update(access_token="replacement-access",
                             refresh_token="replacement-refresh")
            if kind == "scope":
                token["scope"] = "openid chatgpt.tokens.use.direct.example"
        elif form.get("grant_type") == "refresh_token" and form.get("refresh_token") == "fixture-refresh":
            token.update(access_token="renewed-access", refresh_token="rotated-refresh")
        else:
            self.reply({"error": "invalid_grant"}, 400)
            return
        self.reply(token)


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Fixture)
issuer = f"http://127.0.0.1:{server.server_port}"
(root / "issuer").write_text(issuer)
server.serve_forever()
