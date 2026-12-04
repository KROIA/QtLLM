# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | Reasoning in the chat: `Client::reasoningDelta()` / `ProtocolBase::reasoningDelta()` carry the model's reasoning, `Client::setReasoningSummaries(true)` (off by default) asks Claude for it - with an effort set, requests carry `"thinking":{"type":"adaptive","display":"summarized"}`, dropped per model if rejected. `ChatDockWidget` shows it as a collapsed "Reasoning" card above the answer (`setShowReasoning()`, `appendReasoningDelta()`; German "Überlegungen") (QL-23) |
| ![feature] | Ollama checks the selected model's capabilities (`POST /api/show`, cached per server and model): a prompt with pictures for a model without `vision` fails with an error naming the model instead of going out; pictures from tool results (`toolImage()`) reach `vision` models in the tool message. `Client::setVisionSupported(false)` keeps pictures away from a text-only model on an OpenAI-compatible server (QL-20) |
| ![feature] | Ollama thinking: `setEffort()` `Low` sends `"think":false`, `Medium` and above `"think":true` to models with the `thinking` capability (`gpt-oss`: `"low"` / `"medium"` / `"high"`); the thinking text arrives through `reasoningDelta()`, never in the answer (QL-21) |
| ![feature] | `GuideOverlay` and speech bubbles over native children: while a window has one (`WA_NativeWindow` / `winId()`, a `QWindow` container, a native `QOpenGLWidget`), the overlay and the bubbles are painted from frameless, translucent tool windows laid over the window - input-transparent for the overlay, masked to the bubbles so drag and close keep working. They follow the window's moves, resizes, minimise and hide and stay above it only. Windows without native children keep the in-window layers (QL-24) |
| ![feature] | `ToolCompletion::onCancelled()`: an asynchronous tool learns that its call was dropped - turn cancelled, timed out, client destroyed - and can close its UI; `ChatDockWidget::removeInterviewWidget()` (QL-19) |

## Changed

| Tag | Change |
|---:|---|
| ![improvement] | `ask_user_question` and the dialog built-ins (`file_dialog`, `show_message`, `pick_color`, the filesystem consent dialog of `list_directory` / `read_text_file` / `write_text_file`) are asynchronous tools now: no nested event loop while the model waits, dialogs open window-modal with `open()`. Cancelling the turn, the timeout (24 hours for these tools) or destroying the client closes an open dialog or interview card. Tool names, schemas and results are unchanged (QL-19) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | Strict tool schemas (`Tool::setStrict(true)`) were rejected by the Claude API: every property carried `"items": null`, `maxItems` / `minItems` > 1 went out, and optional enums used a type list next to the enum. They now move into the description or become `anyOf [enum, null]`; checked against the live API (QL-27) |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
