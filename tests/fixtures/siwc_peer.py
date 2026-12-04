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
private_key = root / "test-rsa.pem"
subprocess.run(
    ["openssl", "genpkey", "-quiet", "-algorithm", "RSA", "-out", private_key],
    check=True,
)
modulus = subprocess.check_output(
    ["openssl", "rsa", "-in", private_key, "-noout", "-modulus"], text=True
).strip().split("=", 1)[1]


def b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def jwt(nonce, subject="fixture-subject", array_audience=False):
    header = {"alg": "RS256", "kid": "fixture-key"}
    claims = {
        "iss": issuer, "aud": ["oaiapp_fixture"] if array_audience else "oaiapp_fixture",
        "sub": subject,
        "exp": int(time.time()) + 600, "nonce": nonce,
    }
    signed = ".".join(b64(json.dumps(part).encode()) for part in (header, claims))
    signature = subprocess.check_output(
        ["openssl", "dgst", "-sha256", "-sign", private_key], input=signed.encode()
    )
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
            self.reply({"keys": [{
                "kid": "fixture-key", "kty": "RSA", "alg": "RS256", "use": "sig",
                "key_ops": ["verify"], "n": b64(bytes.fromhex(modulus)), "e": "AQAB",
            }]})
        elif self.path == "/v1/models":
            self.reply({"models": [
                {"slug": "fixture-model", "display_name": "Fixture", "visibility": "list"},
                {"slug": "hidden-model", "display_name": "Hidden", "visibility": "hide"},
            ]})
        else:
            self.reply({}, 404)

    def do_POST(self):
        raw = self.rfile.read(int(self.headers["Content-Length"]))
        if self.path == "/api/accounts/oauth/token":
            self.token(raw)
        elif self.path == "/v1/responses":
            with (root / "responses.jsonl").open("a") as out:
                print(json.dumps({"body": json.loads(raw),
                                  "authorization": self.headers.get("Authorization"),
                                  "originator": self.headers.get("originator")}), file=out)
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            self.wfile.write(b'data: {"type":"response.output_text.delta","delta":"SIWC OK"}\n\n')
            self.wfile.write(b'data: {"type":"response.completed","response":{"id":"resp_siwc","status":"completed","output":[]}}\n\n')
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
            token["id_token"] = jwt("wrong" if kind == "nonce" else nonce,
                                    "other-subject" if kind == "account" else "fixture-subject",
                                    array_audience=kind == "array")
            if kind == "scope":
                token["scope"] = "openid chatgpt.tokens.use.direct.example"
            if kind == "signature":
                token["id_token"] += "a"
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
