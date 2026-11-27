# Producer-settled delivery

A managed producer can submit an item and receive receipts while the frontend
settles dependent operations such as opening the item for editing. Delivery
waits for the producer to confirm that its pending processing is settled.
The owner can then claim the item when its approval and execution boundary
permit it.

A reconnect uses authoritative queue identity and the producer's observed
outcomes. [Input queues](remote-input-queue.md) · [Queue protocol](workspace-wire-queue.md)
