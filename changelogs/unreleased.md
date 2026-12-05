# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | `ClaudeCodeProtocol::setMcpToolTimeout(int ms)` / `mcpToolTimeout()` (process-wide) sets `MCP_TOOL_TIMEOUT` for the Claude Code CLI so a user reading a consent dialog isn't cut off. 0 (default) keeps the CLI's default or `MCP_TOOL_TIMEOUT` from the environment (QL-39, #16) |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
