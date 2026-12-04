# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | `QtLLM::setDataDirectory()` / `dataDirectory()`: one folder for the pricing cache, the default usage history and the Claude Code working directory; `ClaudeCodeProtocol::workingDirectory()` (#11) |
| ![feature] | `QtLLM::CredentialStore`: API keys per provider in one file, sealed with DPAPI on Windows (owner-only file elsewhere), optional environment lookup (`OPENAI_API_KEY`, `ANTHROPIC_API_KEY`, ...); `SettingsDialog::setCredentialStore()` fills and saves the key fields through it (#12) |
| ![feature] | Bubbles and highlights on view content without scripting: `BubbleManager::showBubble(QAbstractItemView*, QModelIndex, ...)` follows a model item through scrolling, expanding, inserts and sorting and closes when it is removed; `showBubble(QWidget* viewport, std::function<std::optional<QRect>()>, ...)` for any computed rect, re-placed when a scroll area around it scrolls (`std::nullopt` hides); `BubbleManager::updateAnchors()`; `UiAnchor::fromIndex()` / `fromProvider()` / `provider` work for `GuideOverlay` too (#10) |
| ![feature] | `Client::setToolResultFilter()`: one hook that sees every tool result before the model does - `run_script` / `script_status` and results handed to scripts included - for redaction (#8) |
| ![feature] | `Client::registerBackgroundTool()` with an `isCancelled()` handler, a thread pool of the client's own, and a bounded wait in the destructor (`setBackgroundToolShutdownTimeout()`, default 3 s) (#8) |
| ![feature] | Scripting (ScriptHost): `ScriptCompletion::isCancelled()`; `ScriptCompletion::fail(message, details)` - a failing exposed tool's `reason` / `code` are on the Error the script catches; `__log()` for scripts that shadow `log`; `abandon()` and `setShutdownTimeout()` (default 3 s) instead of an unbounded wait at exit; `Limits::maxMemoryMb`, a best-effort per-run memory limit (default off) (#8) |
| ![feature] | `ClaudeCodeProtocol::setExecutablePath()` / `executablePath()` and the environment variable `QTLLM_CLAUDE_EXECUTABLE`: the `claude` CLI no longer has to be on `PATH` or in `~/.local/bin` (#13) |
| ![improvement] | `SettingsDialog` and `ChatDockWidget` are fully translatable: field labels, provider names, tabs, tooltips, status and context-marker texts go through `tr()`, with German in `QtLLM_de.ts`. The few texts that were hard-coded in German ("Modelle laden", "Statistik", "Tool-Calls im Chat anzeigen", the save tooltip and messages) are English by default now and German with the German translation (#14) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | `PricingRegistry::setAutoFetch(false)` stops `Client` from fetching the LiteLLM pricing JSON from raw.githubusercontent.com on its own, e.g. for local Ollama setups; `fetchRequestCount()` added (#11) |
| ![bugfix] | `Scripting`: an exposed tool that fails with `"reason":"consent_denied"` counts as declined for the rest of the scripts' run, like the text "user declined" (#8) |
| ![bugfix] | `Scripting::callingRun()` (ScriptHost): code run by a nested event loop inside a method handler sees 0 instead of the handler's run, a handler called from that loop sees its own run, the outer handler gets its run back afterwards (#8) |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
