# Workspace input queues

The frontend owns drafts and editing. The workspace owner owns admitted
input, its order, approvals and reliable delivery. Accepted entries have
stable identities and can be edited or cancelled while pending.
Frontend commands and model input enter through the same admission path.

Work becomes eligible at its execution boundary. Ordinary prompts start work
in queue order. Steering can join an active turn when the runtime reaches
an input boundary. The owner reports receipts independently of rendered
transcript text. [Command policies](interactive-command-audit.md) ·
[Queue protocol](workspace-wire-queue.md) · [Producer settlement](workspace-producer-delivery.md)
