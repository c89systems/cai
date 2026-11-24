# Startup identity requirements

Workspace transports accept application-defined named fingerprints through
`workspace_claims.h`. The server copies its inventory at open. Clients copy
only their requested subset. Core transport assigns no configuration
meaning to those names. Native hosts can reuse this admission boundary for a
different application, and the typed application client forwards it unchanged.

HELLO is a definite
`[workspace, schema, expected_instance, requirements, attachment_mode]`.
Mode `0` is an ordinary attachment. Mode `1` participates in control but
does not extend the lifetime of a server that opts into passive attachments.
Mode `2` is a private PTY channel. It can relay shell records and detach
without acquiring control or extending the owner's lifetime.
Mode `3` is a shared session attachment on servers that explicitly enable it.
It can send application requests with the current generation independently of
the terminal controller. It follows the server's passive lifetime policy.
PROBE is a definite `[workspace, schema, requirements]`. Requirements are a
definite array of definite `[name, digest]` pairs, strictly increasing by name.
Names are ASCII letters/digits, dots, hyphens and underscores, 1–80 bytes;
digests are exactly 32 bytes. At most 512 pairs are accepted. Empty requirements
are the default. This is one current schema, with no legacy greeting parser or
protocol-version negotiation.

The producer derives the frame length directly from known field lengths and
emits tokens through the normal bounded writer. The receiver retains only its
current and previous names, the first mismatch, one digest, and a bit per
matched field. It compares each completed digest against the copied inventory
without collecting the encoded greeting. A host can update a declared field
between pump calls. A pending greeting that matched a superseded value is
rejected before it acquires attachment authority.

A missing or unequal requested fingerprint is provisional until protocol
COMPLETE. The server then emits REJECT with a byte-string payload containing
only the first mismatched name, zero envelope metadata, and closes after its
bounded pending output drains. The ordinary greeting deadline bounds an
unresponsive rejected peer. No attachment, generation, controller, producer,
first-attachment grace or last-detach transition is acquired or changed.
Malformed/truncated greetings are never admitted. STARTING owners can reject
incompatibility before their runtime becomes ready.

Clients publish the rejection only after the complete record validates. The
diagnostic identifies the canonical workspace and setting and advises using
matching settings or stopping that server. It does not reveal the configured
value. Discovery neither publishes nor gathers the inventory. Existing owner
instance pinning remains independent and is checked before attachment.

## Application projection

`cli/workspace_fields.h` is the shared startup inventory used by the primary
parser, INI/environment/host configuration and fingerprint producer. It covers
the configured server name/persistence, config-file identity, private roots,
namespaces, selected stores and keys, clipboard/export roots, shell-context
limits, messaging acknowledgement timeout, provider/endpoint/auth sources,
instructions, integrations, plugins and tool policy. Explicit values equal to
defaults are still requirements. Another option's value cannot become one:
the primary parser records the actual consumed member instead of rescanning
argv. Derived automatic paths do not become explicit requirements.

The application hashes the field name and resolved startup value with SHA-256,
separating absent and present values. The selected config filename is canonical;
`--no-config` requests absence. Store selections also hash their configured
endpoint/key/certificate definition, including resolved default-store paths.
Config identity uses `cai_config_origin`, the actual successfully loaded source,
so changing configured workspace/instruction roots never invents another loaded
filename. Failed loads and later scalar/path/default updates preserve that
origin; the config API exposes it without another allocation or file read.
Named-store key/certificate paths resolve once in the shared configuration
constructor, before either receiver computes identity. Relative paths use the
loaded source's directory, including when configuration redirects the workspace.
Thus the same store label or INI filename cannot conceal a different selected
store definition. Digests are not an authorization mechanism: Unix peer UID,
private endpoints and controller generations still supply authority. Never use
this inventory to publish credentials or grant access based on a hash.

Only explicitly selected identity requirements constrain a running owner.
Frontend theme/layout preferences remain local. Mutable invocation settings
use the [acknowledged startup command path](terminal-attachment.md), including
model, effort, summary, tier, terminal yield and runtime policies. The optional
reasoning tool and its effort mappings are mutable, not owner fingerprints.
Explicit board selection and Kanban layout also use acknowledged commands.
The explicit-field inventory uses one byte per field, without a machine-word
limit; numeric fingerprints preserve the complete long/size_t value.
Incompatible identity settings
fail before prompt history, replay, startup instructions or producer binding.
Both the executable and `cai_app_terminal_run` use the same projection, merging
explicit requirements supplied by an embedding host. No configuration file or
running server configuration is rewritten.
Requirements are scoped to that initial target. A later explicit `/workspace`
selection verifies its own directory/instance and does not inherit the first
workspace's store/tool configuration or startup instructions.

`--web` requires `server.web` to advertise a running Web UI. A nonzero
`--web-port` requires `server.web_port` to match the bound port. The
owner updates these two claims when its listener starts or stops. On initial
startup with a requested Web UI, the owner waits for the listener before READY.

Supplemental schema fields also supply per-field requirements: client TLS and
transport settings, usage limits, named MCP/store definitions, review allowlists
and other accepted backend settings. The owner publishes declared defaults for
ordinary fields and each configured named section. Clients constrain only their
explicit subset, so a matching partial native profile can attach without copying
the owner's full configuration. Integer and real spellings are normalized;
list order remains meaningful. Empty optional strings match absent values.
All declared paths resolve before fingerprinting. Names/arrays are heap-owned,
bounded to the wire limit, and released after the transport copies them.

`cai_config_visit` exposes explicit scalar/list entries and named sections
without constructing a configuration document. For `[env]`, requirements use
the captured effective value, respecting config precedence; owners publish the
corresponding inherited/configured identifier names. Only names and opaque
digests cross this boundary, including for secret fields. Changing configuration
after an owner starts cannot silently select different TLS trust or MCP endpoints
when attaching to it. Frontend preferences and acknowledged mutable controls
remain outside this immutable inventory.

Verification covers fragmented names/digests, duplicate/invalid names, inventory
limits and owned copies; STARTING/READY mismatch, probes, unknown settings,
nonpersistent grace and existing-controller invariants; actual CLI/native
terminal attachment; explicit-default flags; instruction values resembling
flags; matching config/theme settings; and changed named-store definitions.
The CLI/native compatibility fixtures also check partial profiles, TLS paths,
changed secrets without diagnostic disclosure, named MCP defaults/mismatches,
list order and effective environment values. The maximum-size greeting exercises
the three-byte CBOR array-length header; limit failures discard the partial
owned inventory.
