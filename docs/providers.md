# Providers and authentication

Run `cai --login`, finish signing in in your browser, then start `cai` again.
CAI selects the agent from the latest session in the working directory,
or uses `default` in a fresh workspace. Use `cai --use NAME --login` to sign
in for a different agent. CAI prints the selected name before opening the
browser. The session's selected provider or the agent's `[client] provider`
controls which flow opens. A fresh
agent uses Sign in with ChatGPT (`siwc`). CAI saves managed login credentials
in the agent's encrypted Pouch store and refreshes them as needed. Sign in
again after upgrading from an earlier file-backed SIWC build.

The first SIWC sign-in creates a random installation UUID in the default
local Pouch. Agents share that ID even when `agents_store` selects a
separate repository. Login exports omit it. Importing a login leaves
the destination installation's ID unchanged.

When a saved login has an unexpired or opaque refresh token, CAI asks
whether to sign in again on a terminal. The default is to keep the login.
With non-terminal stdin CAI keeps it automatically. Use `--login --yes`
or `--login --force` to replace it. The expiry check is local.
CAI reads the expiry claim in a saved JWT. Opaque refresh tokens have no
expiry claim CAI can inspect.

Use `cai --use default -N` to start a new session with the stored default agent.

To set the provider permanently, run `cai --edit-agent default` and set an
active `provider` line under `[client]`. Use `--provider` to select a provider
at startup. On resume, CAI shows the normal startup screen and pauses before
replay. Open the provider confirmation with Alt+A. The default is No and
exits with the saved session intact. Use `--yes` for a provider change
without a terminal. An approved change carries
portable history and saves the new selection for the session. Use `-N` to
start a fresh session. In an already running workspace, change providers
with `/provider`. The bootstrap `config.ini` seeds the stored default agent
on its first publication.
[SIWC plan usage](https://developers.openai.com/siwc/token-sharing-open-source)

Use `/provider` or `/p` to see the current provider and `/provider NAME`
to change it for this session. Open the Softline confirmation with Alt+A
or select the approval in the Web UI. The confirmation defaults to No. On
confirmation, CAI keeps the session and transcript and sends portable
messages and tool exchanges to the new provider. Provider continuation
IDs, encrypted reasoning and provider-owned compaction do not carry over.
Custom uses the endpoint and model configured in the agent definition.
If the new provider needs an OAuth login, CAI shows the command to run.
The next request can use the new login from Pouch in the same session.

With SIWC, CAI can select an available model from your account when the
default model is unavailable. Local tools and delegated agents work through
the streaming Responses API. OpenAI's SIWC preview limits hosted features,
including image generation and Responses tool search.
[SIWC preview limits](https://developers.openai.com/siwc/token-sharing-open-source/preview-limitations)

SIWC uses your ChatGPT plan or credits. `/status` shows the API-equivalent
cost estimate when available. OpenAI directs SIWC users to ChatGPT settings
for plan usage and app limits. [ChatGPT Usage](https://chatgpt.com/settings/usage)

| Provider | Authentication |
| --- | --- |
| SIWC (`siwc`) | Sign in with ChatGPT for eligible plans |
| Codex-compatible ChatGPT (`chatgpt`) | `cai --provider chatgpt --login` or an explicitly selected login file |
| OpenAI | `OPENAI_API_KEY` |
| OpenRouter | `OPENROUTER_API_KEY` |
| Berget | `BERGET_API_KEY` |
| Custom | An explicit endpoint and model, with an optional `CAI_API_KEY` or a key named by `--api-key-env` |

Custom inference can run anonymously when the default API key is unset.
HTTP and WS accept anonymous requests. Use HTTPS or WSS when sending
credentials. WebSocket endpoints use the Responses protocol.

`-k` or `--insecure` allows credentials over HTTP or WS and turns off
certificate verification for HTTPS and WSS inference. It also bypasses
workspace approval for that invocation. The `[agent] insecure` setting
controls workspace approval only. For a private CA, set
`[client] ca_bundle_path` or `ca_path` to keep verification enabled.

## Persistent reasoning

Use `/reasoning` to check the selected model’s advertised levels. Select
`/reasoning persistent` or start with `-r persistent`. Switch back with
`/reasoning low` or another supported level.

Smith adds follow-through and verification guidance while persistent mode
is active. With `chatgpt` and `siwc`, Smith provides a local `curr_time` function
that returns UTC. GPT-6.3 Astra receives a 24-hour deadline that refreshes on
the next step after 12 hours. API-key OpenAI Responses requests use the
[provider’s hosted clock and deadline](https://developers.openai.com/api/docs/guides/persistent-reasoning).
Provider availability varies. This setting does not create a `/goal`,
schedule work, or change tool permissions.

## Streaming requirement

Every provider used by CAI must support incremental model output. Use streaming
requests for Responses and Chat Completions, including tool continuations.
Deliver each available delta through the runtime while the response is still
in progress. The terminal must show a complete plain-text word as soon as its
separator arrives. Markdown rendering may retain input while a formatting or
layout decision is pending. A transport fallback must also stream. Providers
that only offer completed responses do not meet this requirement. Splitting a
completed response into chunks does not count as streaming.

When the backend reports safety buffering, CAI shows `buffering(safety)` in
the default statusline. `/status` reports whether the latest inference request
explicitly enabled or disabled safety buffering, or left it unreported.
This reflects the backend’s `x-codex-safety-buffering-enabled` signal. It
doesn’t measure delay or imply that the entire response was held back.
Deltas can still arrive word by word.

## Credential storage

Managed SIWC and Codex-compatible ChatGPT sign-ins use private credential
records in the selected agent's local encrypted Pouch store. Starting a
session reads the login into process memory. Refresh saves the new tokens back
to Pouch. The runtime creates no credential files during either operation.
Session and agent exports, configuration, and the temporary files used by
`--edit-agent` omit login tokens.

`--include-credentials` exposes editable configuration values for provider
API keys, MCP bearer keys, and machine-to-machine OAuth client IDs and
secrets. It excludes login access, ID and refresh tokens. MCP client
credentials obtain access tokens that live in the MCP connection's memory.
A login, its provider registration and its renewal remain managed by CAI.
[Stored agent editing](stored-agents.md#editing-lifecycle)

## Codex authentication

CAI's `chatgpt` provider uses the Codex authentication flow. Reusing Codex
authentication, including its `auth.json`, in an independent client falls
outside OpenAI's official support. Continued availability is uncertain,
and users who choose this provider assume that risk.
`cai --provider chatgpt --auth-json FILE` uses an external Codex login file
directly. Set `[paths] auth_json` for a stored agent to use the file across
runs. A direct Codex login or refresh can update the selected file.
`--make DIR --from-auth-json FILE` reads an existing Codex login into a local
Pouch agent for managed use.
To change an existing Codex-backed session to SIWC, open it and use
`/provider siwc`.
[Stored agents](stored-agents.md)

## Transfer a managed login

Export writes a ChatGPT or SIWC login bundle as PEM to stdout. This lets
you move a login between machines or agents. The PEM is base64 encoded
and contains live credentials, so handle it like a password.

```sh
umask 077
cai --use engineer --export-login > login.pem
cai --use receiver --import-login login.pem
```

For a paste or pipe, run `cai --use receiver --import-login -`. CAI
finishes reading at the PEM's closing line. The PEM label selects the
provider. The workspace's selected agent or the default receives the login
when `--use` is omitted. CAI saves it in the configured agents store.
Use `--yes` or `--force` to replace an existing login for that provider.

On export, `--provider` can select a different login for the agent.
For ChatGPT, a configured `[paths] auth_json` or `--auth-json FILE`
can supply the login. The source login remains usable.
[Named stores](configuration.md#paths-and-named-stores)

## MCP configuration credentials

For a named `[mcp.NAME]` server, use `api_key` or point `api_key_env` at the
environment variable carrying the bearer key. For OAuth client credentials,
set `oauth2_client_id` and `oauth2_client_secret` along with `oidc_issuer` or
`oauth2_token_endpoint`. CAI obtains and refreshes the access token through
the configured flow. [Stored agent editing](stored-agents.md#editing-lifecycle)

## Chat Completions providers

CAI can use Responses or compatible Chat Completions endpoints. Sessions using
Chat Completions carry conversation history in their requests. Available
features depend on the provider, protocol and model. [Model metadata](model-metadata.md)

## Retry behavior

The runtime can retry provider capacity failures. Chat Completions also has
transport retries before model activity. Cancellation interrupts retry waits.
[Runtime](runtime.md)

## Provider policy diagnostics

After `cyber_policy` or `cyber_notice`, the runtime can make a follow-up model
request in the same session to explain the interruption. The diagnostic can
use enabled `read_file` and `list_files` tools over multiple responses.
Call counts are unrestricted by default. In the `[agent]` section,
`diagnostic_max_tool_calls_per_round` limits calls in an individual response.
If a response exceeds that limit, CAI records skipped results and ends the
diagnostic. The tools use the agent's existing file access policy. Under YOLO,
they can read or list accessible paths outside the workspace. In restricted
mode, the built-in tools use workspace confinement.

The diagnostic's tool list contains source inspection only. Inference can
receive the data returned by those tools. The report can describe visible
context and possible triggers. The provider's internal decision remains
unknown. The original turn still fails and the user controls the next prompt.
[Execution policy](configuration.md#execution-policy)
