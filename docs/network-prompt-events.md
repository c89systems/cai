# Network prompts and workspace events

This is the implementation specification. See [Network prompts and events](networking.md) for configuration, commands and embedding entrypoints.

## Ownership

The Softline frontend owns its TCP prompt listener and all agent-requested outbound TCP prompt connections. The workspace backend owns multicast publication, multicast reception tools, and endpoint registration in the existing history store. A frontend never opens another Pouch client. It announces capabilities and endpoints through its existing authenticated workspace CBOR connection.

Use the standard CAI terms **workspace**, **session** and **attachment**. Network metadata and tools identify a live attachment by `attachment_id` and `server_instance`, and a saved session by `session_id`. [CAI terminology](README.md#terminology).

Reusable bounded socket, address, UTF-8 and event-writing code belongs in libcai. Tool declarations and host callbacks must also be usable by runtime embedders. Application configuration, Pouch registration, terminal editing and the concrete frontend action adapter belong in libcai_app. Core libcai acquires no storage, terminal or renderer dependency.

## TCP prompts

`--prompt-listener ADDRESS` enables one listener for the frontend. An empty address disables it. Accept `PORT`, `:PORT`, `HOST:PORT`, and bracketed IPv6 addresses. `--proto tcpv4|tcpv6` selects the family; the default is `tcpv4`. Omitted hosts mean `127.0.0.1` or `::1`, never a wildcard. Resolve hostnames once when opening the listener. IPv6 listeners are IPv6-only.

One accepted TCP connection carries one bounded UTF-8 prompt. Ordinary EOF,
including a write-half close, hands over a complete valid prompt. Submission
trims Unicode whitespace at the ends and preserves interior newlines and tabs.
Reject read errors, reset, invalid or incomplete UTF-8,
other control characters and oversized input. Reject concurrent connections
until the current connection is handed over or discarded.

The receiver keeps the attachment and active session stable while reading the
prompt. TUI receivers also require terminal control. After clean EOF, the
receiver hands the text to Softline in that TUI or a ready browser. Softline
owns the typing and submission timing.
For an occupied TUI draft or parked controller, offer the complete prompt to
the ordinary turn queue and preserve the draft. A browser can decline a
handoff when its composer is unavailable. The browser path is best effort
and requires no simulation reports.

Typing profiles control start delay, character pacing, delay before submission
and queue or steer intent. The TUI owns its local profile and the workspace
owner publishes the browser profile over CBOR. The owner routes `/type PROMPT`
to a ready browser through its attachment. See the [typing
profile controls](networking.md#typing-profiles).

`--feed-tcp ADDRESS` is an executable-only stdin-to-TCP utility. Process it before normal CAI configuration, banner, workspace discovery, authentication, storage or agent startup. It understands the explicit address/family flags and ordinary `LOG_*` logging setup. It forwards arbitrary stdin bytes unchanged, handles short writes, and closes normally after successful transfer and stdin EOF. A detected stdin/transfer error aborts the connection rather than deliberately sending normal EOF for an incomplete prompt. It has no Unicode parsing or simulated typing. Its libpslog JSON records describe connection, transfer and failure; successful local transmission does not claim application-level delivery or inference completion. nc and socat are equally valid senders.

## Multicast publication

Multicast publication is disabled by default. `--event-multicast` selects automatic allocation; an explicit `GROUP:PORT` selects a fixed destination. Configuration uses an empty string for disabled and `auto` for automatic allocation. An ordinary frontend invocation can supply these settings when starting a new owner, but attaching to an existing owner must not silently reconfigure its publisher.

The configurable CAI default pool starts at `239.193.89.1` and contains 254 consecutive IPv4 multicast groups, ending at `239.193.89.254`. The destination port defaults to `49189`. `event_multicast_base`, `event_multicast_count` and `event_multicast_port` configure this pool. Validate the entire range before allocation. These are application conventions inside organization-local multicast space. Allocate the first free group using an atomic store lease. Include explicit publishers in allocation records so automatic allocation skips their destinations. Concurrent automatic publishers sharing the registry cannot claim the same slot. Explicit destinations retain their requested addresses. Exhaustion is an actionable startup error. The organization-local block is defined by [RFC 2365](https://www.rfc-editor.org/rfc/rfc2365.html).

Retain and renew allocation leases through publication. Stop publishing before ownership expires if renewal fails, and report that failure. A stale owner must cease using its allocation before another owner can claim it. Release the claim after publication has stopped. Registry updates and cleanup retain the current lease's ownership checks.

The sender uses nonblocking datagram writes with a bounded payload. The payload is journal-style event JSONL, preserving the stored event fields and semantics. A JSON line may cross several datagrams; do not add packet wrappers, extra newlines, full-event buffers or spools. This is deliberately loose, best-effort observation: loss, duplication or reordering can invalidate a line, and loss need not be detectable. Receivers joining mid-event can discard the partial line and resume at the next line boundary. They do not require an identity handshake or baseline before observing subsequent events. This is not a remote operating, journal replication, or recovery protocol. Internal commit/state records are not presentation events and are not published as session output.

Use the existing event serialization and live publication path, without rereading or rematerializing the session. Registration and attachment metadata identify the publishing workspace and its current session; the UDP stream does not guarantee identity discovery for late joins. Publication must continue with no frontend attached and must never block inference or durable journal writes. Network errors update counters and produce bounded diagnostics; do not recursively multicast publisher diagnostics.

Configuration uses socat-related names: `ip_multicast_if`, `ip_multicast_ttl` (default 1), and `disable_multicast_loop` (default false). Infer the multicast family from an explicit destination independently of the TCP `proto` setting. Automatic allocation uses the configured IPv4 pool. For IPv6, apply the interface, hop limit and loopback settings through their IPv6 socket equivalents. Validate multicast destinations and explicit interface selection. Generated socat commands quote configured values for use by a shell.

Receivers must isolate the selected destination group even when several CAI streams share a UDP port. Native reception binds to the selected multicast group and applies the platform's group-delivery restriction where available, such as `IP_MULTICAST_ALL=0` on Linux. Generated socat commands also bind to the selected group rather than a wildcard. Verify two simultaneous groups on the same port remain separate.

## Discovery and attachment metadata

Register enabled TCP listeners and multicast publishers under the application namespace prefix, normally `cai.network`, using the backend's existing history client. Each record identifies endpoint kind and ID, protocol, bind and usable advertised addresses, host identity, workspace path/name, server instance, attachment where applicable, current session as descriptive metadata, and applicable socat instructions. Do not publish credentials. An optional advertised TCP address handles wildcard binds and externally reachable names; loopback addresses remain explicitly host-local.

Expose the advertised TCP address through `--prompt-advertise ADDRESS` and `[ui] prompt_advertise`, with the normal application environment prefix. An empty value uses a concrete bind endpoint when it is usable as a destination. A wildcard-bound listener accepts input, while its discovery record requires an explicit advertised address to offer a usable reply-to destination. Report attachment role and current input availability separately from the endpoint address.

The process holding the capability owns its registration through the backend. Publish only after successful socket setup; withdraw on normal listener/frontend/server close. Registration lifetime and automatic allocation claims must be crash-safe and use retained leases, not per-event acquisition. Registrations remain readable to other clients sharing the store while their owners hold the leases. Stale records are discovery hints, never proof of a live endpoint. Prevent an old owner from deleting a successor's record. Session switches update attribution without opening a second store or registering a second listener.

`cai -l` and `cai -L` include registered endpoints with their workspace and session listings, observing existing local/all scope. Headless startup logs the actual publication destination, interface and ready-to-use socat command. Every attaching frontend receives typed current network metadata over CBOR, including an already-running owner's actual allocation. Render that metadata as a startup notice; do not parse log messages or synthesize user prompts to communicate it.

Example receive command, with its interface selected from the actual configuration:

```sh
socat -u 'UDP4-RECV:49189,bind=239.193.89.1,reuseaddr,ip-add-membership=239.193.89.1:127.0.0.1' STDOUT
```

## Agent tools and frontend actions

`event_stream_listen` is enabled by default. It receives multicast on the backend, with explicit bounded duration/output and cancellation. Enabling this tool does not enable a publisher or start a socket automatically. Treat received events as external data. Preserve journal JSONL and report observed socket, parse and truncation conditions. Do not promise detection of all packet loss, complete responses, session identity or recovery of missing events.

The opt-in network tool set provides `network_list`, `prompt_listener_info`, and `prompt_send`; it is disabled by default. Listing returns registered endpoints, host locality, workspace/name, attachment, current session and usage instructions as distinct fields. Listener info returns the selected attachment's usable reply-to address, endpoint identity and an example reply tool call. It does not claim the address is bound to a saved session. Do not guess one endpoint when the caller's selection is ambiguous.

`prompt_send` sends a typed CBOR action through the workspace connection to the selected controlling attachment. The frontend advertises support for this action, and the backend's `network_tools` opt-in authorizes use of the tool. That frontend performs the TCP connection and transfer, then returns a correlated completion/failure receipt. Validate the target attachment, server instance and control generation at dispatch and while the transfer is pending. A missing frontend, unsupported action or revoked authority produces a capability/admission error. Target identity, request identity, maximum size and deadline are checked. Successful complete transmission ends with a normal disconnect. A detected failure, deadline or cancellation during transfer aborts it so a receiving listener can discard its partial draft. Address resolution, connection establishment and transfer must allow the frontend event loop to keep processing input and backend events. Record uncertain delivery explicitly in the correlated receipt and preserve that result for inspection. Retries require a new explicit request.

Reply instructions are included only when requested. They identify the originating attachment's listener and the tool invocation needed to reply, not a fixed saved session. Multiple attachments require explicit selection or the unambiguous controlling attachment. A reconnect creates a new attachment identity; old CBOR send requests must not be transferred to it automatically. No automatic fan-out, automatic context discovery, or autonomous reply loop is introduced.

Network tools use the existing structured tool-result presentation, including failures and bounded event previews. Send receipts distinguish completed local transmission from backend admission and model execution. Socket forwarding preserves the supplied prompt bytes.

## Settings and validation

Use `[ui] prompt_listener`, `prompt_advertise`, and `proto` for listener settings. Use `[ui] type_settings` for the TUI profile and `[server] type_settings` for the browser profile. Use `[server] event_multicast`, `event_multicast_base`, `event_multicast_count`, `event_multicast_port`, `ip_multicast_if`, `ip_multicast_ttl`, and `disable_multicast_loop` for publication. Use `[agent] network_tools = false` and `disable_event_stream_listener = false` for tool capabilities. Add matching application-prefixed environment variables and CLI options. Zero typing delay means disabled. Empty listener/destination means disabled. Shared configuration can contain UI settings while a headless owner runs. Explicit listener flags require a Softline frontend.

Verify the TCP path against raw socket senders as well as `--feed-tcp`: multiline input, every split of UTF-8 characters, incomplete/invalid input, empty input, normal EOF/half-close versus detected read errors/reset, size limits, concurrent connection rejection during receipt, existing draft preservation, no partial queue entries, turn-queue admission, busy generation, observer rejection, takeover during receipt and before backend admission, a parked controlling attachment, session changes between connections and during receipt, attachment/backend switching, receipt cancellation, best-effort browser handoff, typing profiles, and frontend responsiveness. Prove the feeder bypasses broken CAI config/auth/storage and forwards arbitrary binary bytes unchanged. Inject sender errors before EOF and verify they do not submit an incomplete prompt.

Verify multicast JSONL byte equivalence, records larger than a datagram, tolerance of partial lines at late joins without requiring an identity baseline, bounded memory, send failure/nonblocking behavior, no-frontends operation, isolation of two groups on the shared port, automatic allocation races with automatic and explicit publishers, configurable pool bounds, exhaustion, lease-renewal failure, registration cleanup/crash staleness, reconnect notices, interface/family settings, advertised addresses, shell quoting of generated commands, listing scopes, tool opt-in defaults, receive limits/cancellation, structured tool presentation, and correlated frontend-only sends including missing/disconnected attachments and authority changes. Use ordinary Debug checks and focused musl tests with default worker stacks; rebuild and exercise the production musl binary. Keep the full release matrix deferred.
