# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | `Client::systemPrompt()` returns the prompt last set; tests cover the system prompt on a new client and after `clearConversation()` for Claude, Ollama and OpenAI (#24) |
| ![feature] | `ChatDockWidget::setClearGuard()` can keep the conversation when the clear button is clicked; `requestClear()` clears from code the same way (#20) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | Claude Code: the `claude` child processes start with CREATE_NO_WINDOW on Windows, so no console window appears even when the application has a hidden console (#21) |

[feature]:     https://img.shields.io/badge/feature-16a34a?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
