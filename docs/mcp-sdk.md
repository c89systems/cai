# MCP SDK

`libcai` provides protocol handling for an MCP host and a client that can
connect to a remote server. The server API accepts request bodies and returns
responses through caller-provided transport boundaries. The client exposes
server capabilities and can register selected tools with a CAI agent.

Use `cai/mcp.h` for transport, ownership and callback contracts. The source
examples include an MCP server. For a managed application connection, see
[MCP configuration](mcp.md). [Examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md)

## Elicitation

A Streamable HTTP client can set `elicitation_modes` and an `elicitation`
callback to receive `elicitation/create` requests. The callback receives a
validated form schema or a URL and its destination host. Return an explicit
action and, for an accepted form, write a JSON object into the supplied
spool. Serialize operations on the same client and keep the client alive
until its callbacks return.

For a server, set `review_tool` on `cai_mcp_handler_config`. It runs before
tool execution and can reject a call or ask for an operator response.
For example, a policy that receives a prepared empty object schema can
request confirmation before the registered tool runs.

```c
static int confirm_tool(void *context, cai_mcp_tool_review *review,
                        cai_error *error)
{
    const struct lonejson_spooled *confirmation_schema = context;

    if (review->has_response)
        return CAI_OK;
    return cai_mcp_tool_review_ask(review, CAI_MCP_ELICITATION_FORM,
                                   "Run this tool?", confirmation_schema,
                                   NULL, error);
}
```

For `2025-11-25` elicitation, enable sessions and provide a
`review_identity` callback that returns the authenticated client and
user identity. The HTTP host must send SSE bytes as the handler writes them
and process the response POST concurrently. Use the same handler for both
requests and wait for active HTTP requests before destroying it.

Use form mode for ordinary typed values and URL mode for credentials or
other out-of-band interaction. The review callback receives the validated
accepted values. It can write a replacement arguments object for the
registered tool after its final review step.

For `2026-07-28`, set the client's `protocol_version` to
`CAI_MCP_PROTOCOL_VERSION_MR`. The handler serves that revision on the
same route. It returns an `input_required` result and collects answers
on a subsequent POST. Provide `review_identity` for both requests.
Continuation state is short-lived, tied to the caller and tool arguments,
and consumed once. Route both POSTs to the same handler instance.
Send `resultType` early in large results so clients can stream the rest
as it arrives. CAI bounds continuation metadata to 1 MiB.
