# Shared context

Context stores let agents share searchable documents, metadata and binary
attachments. Context is configured separately from session journals.
Deployment options include local Pouch and remote stores.

The runtime exposes search, update, upload and download through context
tools when configured. File access for uploads and downloads follows the
runtime's execution policy. The context SDK and provider can be used from a
host independently of the terminal. [Configuration](configuration.md) ·
[Execution policy](configuration.md#execution-policy) · [C SDK](c-sdk.md)
