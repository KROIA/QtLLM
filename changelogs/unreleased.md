# 1.4.0 — unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | Qwen3-Coder's XML text tool calls (`<function=NAME><parameter=KEY>VALUE</parameter>`, with or without `<tool_call>`) run as calls on Ollama and OpenAI-compatible endpoints: prose before the call stays the answer, closing tags are optional, only registered tools count; fenced examples, unknown names and prose after the call are rejected. Values are parsed as JSON when possible, schema string types stay strings, multi-line values are kept verbatim. While streaming, text is held back only from a live `<function=` / `<tool_call>` tag on and released if it can no longer be a call (`ProtocolBase::streamableLength()`) (QL-37, #15) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | Claude Code: crash when the CLI closed the connection while a tool handler ran a modal dialog. MCP tool calls now run queued, outside the socket's `readyRead`, with the socket held in a `QPointer`. A call whose socket disconnects is cancelled by its call id (`ProtocolBase::toolCallAbandoned(quint64)`, `ClaudeCodeProtocol::currentToolCallId()`): `ToolCompletion::onCancelled()` runs, `toolCompleted` carries the error "caller closed the connection", a queued call is skipped after a cancelled or ended turn, nothing is written to a dying socket (QL-36, #16) |
| ![bugfix] | `ChatDockWidget` repaints the Compact icon on palette change and paints the disabled mode from the disabled button text colour (QL-38, #17) |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
