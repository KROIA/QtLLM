# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | Reasoning in the chat: `Client::reasoningDelta()` / `ProtocolBase::reasoningDelta()` carry the model's reasoning, `Client::setReasoningSummaries(true)` (off by default) asks Claude for it - with an effort set, requests carry `"thinking":{"type":"adaptive","display":"summarized"}`, dropped per model if rejected. `ChatDockWidget` shows it as a collapsed "Reasoning" card above the answer (`setShowReasoning()`, `appendReasoningDelta()`; German "Überlegungen") (QL-23) |
| ![feature] | Ollama checks the selected model's capabilities (`POST /api/show`, cached per server and model): a prompt with pictures for a model without `vision` fails with an error naming the model instead of going out; pictures from tool results (`toolImage()`) reach `vision` models in the tool message. `Client::setVisionSupported(false)` keeps pictures away from a text-only model on an OpenAI-compatible server (QL-20) |
| ![feature] | Ollama thinking: `setEffort()` `Low` sends `"think":false`, `Medium` and above `"think":true` to models with the `thinking` capability (`gpt-oss`: `"low"` / `"medium"` / `"high"`); the thinking text arrives through `reasoningDelta()`, never in the answer (QL-21) |
| ![feature] | `GuideOverlay` and speech bubbles over native children: while a window has one (`WA_NativeWindow` / `winId()`, a `QWindow` container, a native `QOpenGLWidget`), the overlay and the bubbles are painted from frameless, translucent tool windows laid over the window - input-transparent for the overlay, masked to the bubbles so drag and close keep working. They follow the window's moves, resizes, minimise and hide and stay above it only. Windows without native children keep the in-window layers (QL-24) |
| ![feature] | Server-side compaction on the Claude API and Foundry: `Client::compactConversation()` (`Summarize`) asks the API for a `compaction` block (beta `compact-2026-09-04`), which then is the whole history and travels verbatim with the beta header (also to `count_tokens`); cost comes from `usage.iterations`. Falls back to the client-side summary when the model or endpoint has none, on 529 `compaction_unavailable` or a response without the block. Other providers are unchanged (QL-22) |
| ![feature] | `ToolCompletion::onCancelled()`: an asynchronous tool learns that its call was dropped - turn cancelled, timed out, client destroyed - and can close its UI; `ChatDockWidget::removeInterviewWidget()` (QL-19) |
| ![feature] | CMake preset `x64-Debug-Qt6` builds against Qt 6.11.1 (msvc2022_64) in its own build folders (`build/qt6`, `installation-qt6`), so the Qt 5 build stays as is. QtLLMTest, ExampleTest and IntegrationTest pass on Qt 6.11.1 with 0 compiler warnings; `documentation/Building.md` documents the preset. Tests: `TST_Guidance::testBubbleOnTreeRow` no longer assumes the Qt 5 row height, `TST_OAuth2Session` checks a `file.open()` result (QL-26) |

## Changed

| Tag | Change |
|---:|---|
| ![improvement] | `ask_user_question` and the dialog built-ins (`file_dialog`, `show_message`, `pick_color`, the filesystem consent dialog of `list_directory` / `read_text_file` / `write_text_file`) are asynchronous tools now: no nested event loop while the model waits, dialogs open window-modal with `open()`. Cancelling the turn, the timeout (24 hours for these tools) or destroying the client closes an open dialog or interview card. Tool names, schemas and results are unchanged (QL-19) |
| ![improvement] | `find_tools` and `app_help_search` find paraphrased queries: word forms meet ("removing" / "remove"), filler words are ignored, common synonyms apply (delete/remove, image/picture, chart/graph, ...), and words match by stem instead of any substring (longer stems also match the start of a word; "a" no longer scores every tool). Hit@3 for paraphrased queries measured in `TST_ToolSearch`: find_tools 12/13 (92%) paraphrased, 9/12 (75%) held out (38% before); app_help_search 6/6 (QL-25) |
| ![improvement] | A system prompt changed mid-conversation no longer rewrites `system`: Claude (API, Foundry), Ollama and OpenAI-compatible providers keep the prompt the conversation opened with and put the full new prompt in a `<system-prompt-update>` block at the start of the next user message, so tools, system prompt and earlier messages stay a cached prefix and Claude's thinking blocks stay valid. Sent once per change, again after cancel, compaction or `removeLastExchange()` dropped it; `clearConversation()` folds it back into `system`; `conversationHistory()` hides it. Claude Code is unchanged (QL-18) |
| ![improvement] | Tool calls a model writes as text are run as calls on Ollama and OpenAI-compatible servers: a bare call object or array, the same in one ```` ``` ```` / ```` ```json ```` fence, or `<tool_call>` blocks (Qwen/Hermes), arguments under `arguments` / `parameters` / `input`, also as a JSON string - only if every name is a registered tool and no prose surrounds it. Claude and api.openai.com keep the narrow rule (only a whole answer that is one bare call object). OpenAI-compatible providers had no such fallback before. The call text is kept out of the history and, while streaming, out of the chat (`ProtocolBase::parseTextToolCalls()`, `mayBeTextToolCall()`) (QL-35) |
| ![improvement] | Tests: the OpenAI integration tests run against any OpenAI-compatible server via `QTLLM_OPENAI_BASE_URL`, `QTLLM_OPENAI_MODEL`, `QTLLM_OPENAI_VISION_MODEL`, `QTLLM_OPENAI_REASONING_MODEL`; no API key needed with a custom base URL (e.g. Ollama `http://localhost:11434/v1`) (QL-28) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | Strict tool schemas (`Tool::setStrict(true)`) were rejected by the Claude API: every property carried `"items": null`, `maxItems` / `minItems` > 1 went out, and optional enums used a type list next to the enum. They now move into the description or become `anyOf [enum, null]`; checked against the live API (QL-27) |
| ![bugfix] | OpenAI-compatible providers ignored cached prompt tokens: `usage.prompt_tokens_details.cached_tokens` now counts as cache-read tokens (input = prompt - cached) in stats and cost, and the list of request fields the server rejected is cleared when the model changes (QL-28) |
| ![bugfix] | The save icon looked wrong in dark mode: its enclosed transparent areas (label, shutter window) showed the dark background; they are opaque white now (QL-33) |
| ![bugfix] | `setEffort()` on an OpenAI-compatible server whose model only knows thinking on/off (Ollama's `/v1`, e.g. `qwen3:4b`) failed the turn with `HTTP 400: think value "low" is not supported`; such a 400 now counts as rejection of `reasoning_effort`, which is left out from then on (QL-34) |
| ![bugfix] | OpenAI cached prompt tokens were priced at Claude's 10 % of input when the pricing has no cache-read price; OpenAI-compatible providers now use 50 % (never understated), an explicit cache-read price (e.g. from LiteLLM) still wins. Claude is unchanged (QL-32) |
| ![bugfix] | Usage-history samples of OpenAI-compatible turns had cost 0: each sample now takes the turn cost the protocol computed, new `UsageStats::costUsd` (QL-30) |
| ![bugfix] | Keyword search (`find_tools`, `app_help_search`) missed short singular/plural and verb forms: "boxes" now finds "box", "uses" / "using" find "use" (QL-31) |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
