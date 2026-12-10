# Unreleased

## Added

| Tag | Change |
|---:|---|
| ![feature] | Background tools: `Client::setBackgroundToolThreadCount()` sets the pool size; calls made with `callTool()` (scripts, the application) run in their own pool, so they no longer hold up the model's tool calls; a third `registerBackgroundTool()` form hands the handler a `BackgroundToolContext` with `isCancelled()` and `runOnClientThread()`, which runs a short step on the client's thread and gives up (nullopt) when the call is cancelled or the client is destroyed (#28) |
| ![feature] | `Scripting::setStopRunOnConsentDenied()`: a declined consent of an exposed tool ends the model's script run; its result and `script_status` carry `reason: "consent_denied"` (#27) |
| ![feature] | `ToolCallOptions::isCancelled`: a `callTool()` caller can drop an asynchronous or background tool call it no longer waits for (#26) |
| ![feature] | Tool display titles are translatable: `Tool::displayTitle()` returns the title in the loaded language, the tool list in the settings shows it; German texts for all built-in tools and the colour dialog's default title (#25) |

## Fixed

| Tag | Change |
|---:|---|
| ![bugfix] | Scripting: a stopped script drops the tool call it waits on - `ToolCompletion::onCancelled()` runs and a background tool's `isCancelled()` turns true, instead of the tool running on until its timeout (#26) |

[feature]:     https://img.shields.io/badge/feature-16a34a?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
