# Workspace transcript subscriptions

Controllers and observers can subscribe to saved and live transcript events.
The owner reads a replay boundary from the journal and follows with live
events. The client can reconnect using a cursor to recover durable output.
Subscriptions carry typed activity such as tool receipts and turn outcomes.

Consumers choose how to display the events. A client can match the
completion of its own admitted work using the recorded work identity.
See `cai/transcript.h` and `cai/app_client.h`. [Session journals](journal.md) ·
[Batch attachments](workspace-batch.md)
