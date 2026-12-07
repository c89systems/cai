# Providers and authentication

Run `cai --login`, finish signing in in your browser, then start `cai` again.
CAI selects the agent from the latest session in the working directory,
or uses `default` in a fresh workspace. Use `cai --use NAME --login` to sign
in for a different agent. CAI prints the selected name before opening the
browser. The agent's `[client] provider` controls which flow opens. A fresh
agent uses Sign in with ChatGPT (`siwc`). CAI saves managed login credentials
in the agent's encrypted Pouch store and refreshes them as needed. Sign in
again after upgrading from an earlier file-backed SIWC build.

Use `cai --use default -N` to start a new session with the stored default agent.

To set the provider permanently, run `cai --edit-agent default` and set an
active `provider` line under `[client]`. Use `--provider` to select a
provider for one invocation. The bootstrap `config.ini` seeds the stored
default agent on its first publication.
[SIWC plan usage](https://developers.openai.com/siwc/token-sharing-open-source)

With SIWC, CAI can select an available model from your account when the
default model is unavailable. Local tools and delegated agents work through
the streaming Responses API. OpenAI's SIWC preview limits hosted features,
including image generation and Responses tool search.
[SIWC preview limits](https://developers.openai.com/siwc/token-sharing-open-source/preview-limitations)

| Provider | Authentication |
| --- | --- |
| SIWC (`siwc`) | Sign in with ChatGPT for eligible plans |
| Codex-compatible ChatGPT (`chatgpt`) | `cai --provider chatgpt --login` or an explicitly selected login file |
| OpenAI | `OPENAI_API_KEY` |
| OpenRouter | `OPENROUTER_API_KEY` |
| Berget | `BERGET_API_KEY` |
| Custom | An explicit endpoint and model, with `CAI_API_KEY` or the variable named by `--api-key-env` |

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
Resume existing Codex-backed sessions with `--provider chatgpt`. After
signing into SIWC, use `cai -N` to start a fresh session on the new provider.
[Stored agents](stored-agents.md)

## Transfer a managed login

SIWC signs in through a browser callback. A Pouch transfer can bring that
login to a host where the callback is impractical. The selected agent's
provider or an explicit `--provider siwc` or `--provider chatgpt` picks the
login. Configure a named local Pouch store in the bootstrap configuration.

```ini
[store.transfer]
endpoint = "pouch:///absolute/path/login-transfer/pouch"
key_file = "/absolute/path/login-transfer/pouch.key"
```

```sh
cai --use engineer --export-login transfer
cai --use receiver --import-login transfer
```

Publish the receiving agent first. Its name can differ from the source
agent's name. After export finishes, copy the encrypted Pouch and its key
securely into a user-owned directory with mode `0700` and configure the
named store on the receiving host. Treat the store and key together as a
login credential. Each transfer store holds one
export per provider. Use `--yes` to replace an existing export or destination
login. You control when to retire the source login and which copies refresh
it. [Named stores](configuration.md#paths-and-named-stores)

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
