# Providers and authentication

`cai --login` uses Sign in with ChatGPT (SIWC) by default. CAI registers
its own client, saves credentials locally for the selected agent, and
refreshes them as needed. Use `--use NAME --login` to sign in for a named
agent. SIWC uses the Responses API and keeps conversation history in CAI.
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

## Codex authentication

CAI's `chatgpt` provider uses the Codex authentication flow. Reusing Codex
authentication, including its `auth.json`, in an independent client falls
outside OpenAI's official support. Continued availability is uncertain,
and users who choose this provider assume that risk.
`--auth-json FILE` selects a login file for this provider, and
`--make DIR --from-auth-json FILE` imports a login into a stored agent.
Resume existing Codex-backed sessions with `--provider chatgpt`. After
signing into SIWC, use `cai -N` to start a fresh session on the new provider.
[Stored agents](stored-agents.md)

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
