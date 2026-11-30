---
name: cai-agent-authoring
description: Create, revise, or publish a named CAI agent package with the cai CLI. Use for requests about agent instructions, provider settings, tools, skills, or MCP connections that belong to a stored CAI agent.
---

# Author a CAI agent

Run `cai --help` and use the `cai` executable for this workflow. Resolve only choices that affect the requested agent, such as its purpose, provider, or capabilities. For a coding agent that should make changes and run tests, put those duties in its instructions.

1. Generate editable source in a new or empty directory with `cai --build DIR`. To start from a specific stored agent, use `cai --build DIR --use NAME`. To edit just the configuration and instructions of an existing agent in place, use `cai --edit-agent NAME`.
2. Edit the generated `config.ini` in place. Use its comments to find supported settings and replace existing assignments to avoid duplicate keys. Set `[agent] name` for the stored name. For ChatGPT, use `[client] provider = "chatgpt"`. When the user requests no MCP, use `[agent] mcp = false`.
3. Write the base instructions in `SYSTEM_PROMPT.md`. The `{{runtime_default}}` marker selects CAI's model-specific base, so remove it when supplying a literal replacement. Keep optional `AGENTS.md`, `skills/`, `tools/`, or `files/` only when the agent needs them. Put supporting resources inside the package and reference them with relative paths.
4. Publish a requested agent with `cai --make DIR`, which validates the package and stores it. For a draft, leave the source directory for the user. Replacing an existing definition requires authorization before using `--yes`.

Keep credentials out of the source by default. To authenticate a published ChatGPT agent, use `cai --use NAME --login` when requested. Report the source path, stored name, and the verification performed. Select a published agent for a fresh session with `cai --use NAME -N`, or use `/use NAME` within a compatible session.
