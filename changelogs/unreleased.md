# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | `Scripting::setReadOnly()`: every run the model asks for is held to reading - a changing method fails the script, no approval is asked (#22). Needs ScriptHost with `ScriptEngine::Request::readOnlyOnly`. |
| ![feature] | `Client::systemPrompt()` returns the prompt last set; tests cover the system prompt on a new client and after `clearConversation()` for Claude, Ollama and OpenAI (#24) |
| ![feature] | `ChatDockWidget::setClearGuard()` can keep the conversation when the clear button is clicked; `requestClear()` clears from code the same way (#20) |
| ![feature] | `Client::toolCallAbandoned()` and `Client::currentToolCallId()`: a consent handler or synchronous tool handler learns when the Claude Code CLI abandoned its call; a call abandoned while its consent box was open is no longer run after the user allows it (#18) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | Claude Code: the `claude` child processes start with CREATE_NO_WINDOW on Windows, so no console window appears even when the application has a hidden console (#21) |
| ![bugfix] | Start-up translations: the library loads the translation for the system language as a plain locale, so constructing the QCoreApplication no longer queries Windows for its UI languages (WinRT); new `QtLLM::startupLocale()`; set `QTLLM_NO_AUTO_TRANSLATIONS` to skip the load at start-up (#23) |
| ![bugfix] | Scripting: a `run_script` call that is dropped (tool timeout, abandoned by the Claude Code CLI) stops the script it waits for, so the script no longer goes on changing the application (#19) |

[feature]:     https://img.shields.io/badge/feature-16a34a?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
