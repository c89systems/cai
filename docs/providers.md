# Providers and authentication

The default ChatGPT provider uses OAuth. `cai --login` saves credentials in the
selected stored agent. `--use NAME` selects a named agent for login.
`--auth-json FILE` explicitly selects a file, and `--make DIR --from-auth-json
FILE` imports credentials into an agent. Native refresh updates the selected
agent. [Stored agents](stored-agents.md)

| Provider | Authentication |
| --- | --- |
| ChatGPT | Stored OAuth credential or an explicitly selected auth file |
| OpenAI | `OPENAI_API_KEY` |
| OpenRouter | `OPENROUTER_API_KEY` |
| Berget | `BERGET_API_KEY` |
| Custom | An explicit endpoint and model, with `CAI_API_KEY` or the variable named by `--api-key-env` |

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
use enabled `read_file` and `list_files` tools for up to eight rounds, one call
per round. It uses the agent's existing file access policy. Under YOLO, those
tools can read or list accessible paths outside the workspace. In restricted
mode, the built-in tools use their workspace confinement.

The diagnostic's tool list contains source inspection only. Inference can
receive the data returned by those tools. The report can describe visible
context and possible triggers. The provider's internal decision remains
unknown. The original turn still fails and the user controls the next prompt.
[Execution policy](configuration.md#execution-policy)
