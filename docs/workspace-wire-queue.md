# Workspace queue channel

The typed client binds an input producer to a session. The owner publishes
the accepted queue and returns outcomes for offers, edits, approval changes
and cancellation. Clients use receipts and the session binding to interpret
uncertain outcomes and reconnect.

The queue uses framed CBOR on the workspace connection. The public
`cai/app_client.h`, `cai/input_controller.h` and `cai/input_queue.h`
interfaces describe application use. [Input queues](remote-input-queue.md)
