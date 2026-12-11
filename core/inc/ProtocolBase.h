#pragma once
#include "QtLLM_base.h"
#include "UsageStats.h"
#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QMap>
#include <functional>

namespace QtLLM {

// Callable invoked synchronously on the Qt thread; return value is sent back to the LLM as the tool result.
using ToolHandler = std::function<QJsonObject(const QJsonObject&)>;

// Supplies the bearer token for a gateway that authenticates users instead of
// API keys (an OAuth2 proxy in front of the API, see OAuth2Session). Called
// right before every request; the token goes out as "Authorization: Bearer
// <token>" in place of the API key. An empty result means "not signed in" and
// fails the request without sending it.
using AccessTokenProvider = std::function<QString()>;

// How much the model should think before answering - the main cost lever on
// current models. Default leaves it to the model.
enum class Effort { Default, Low, Medium, High, XHigh, Max };

// Wire name ("low" ... "max"); empty for Default.
QT_LLM_API QString effortName(Effort effort);

// How the protocol layer runs a tool: the result may arrive later. `done` is
// called on the GUI thread; only its first call counts.
using ToolResultCallback = std::function<void(const QJsonObject& result)>;
using ToolCallHandler = std::function<void(const QJsonObject& input, ToolResultCallback done)>;

// Abstract base for LLM provider protocol implementations.
class QT_LLM_API ProtocolBase : public QObject
{
    Q_OBJECT
public:
    explicit ProtocolBase(QObject* parent = nullptr);
    ~ProtocolBase() override;

    virtual void setModel(const QString& model) = 0;
    virtual void setMaxTokens(int maxTokens) = 0;
    virtual void setSystemPrompt(const QString& systemPrompt) = 0;
    // Providers map this to what they have; one without such a control ignores it.
    virtual void setEffort(Effort effort) { m_effort = effort; }
    Effort effort() const { return m_effort; }
    // Deliver the answer while it is generated (responseDelta) instead of
    // only when complete. On by default; responseReady() is unaffected.
    virtual void setStreamingEnabled(bool enabled) { m_streamingEnabled = enabled; }
    bool streamingEnabled() const { return m_streamingEnabled; }
    // Ask for a readable summary of the model's reasoning (reasoningDelta).
    // Off by default (it can cost tokens); providers without one ignore it.
    virtual void setReasoningSummaries(bool enabled) { m_reasoningSummaries = enabled; }
    bool reasoningSummaries() const { return m_reasoningSummaries; }
    // Schemas must be in the format expected by the active provider (Claude or OpenAI); Client::syncToolsToProtocol picks the correct format.
    virtual void setTools(const QList<QJsonObject>& toolSchemas,
                          const QMap<QString, ToolCallHandler>& handlers) = 0;

    // Append userMessage to internal history and send the request to the API.
    virtual void beginTurn(const QString& userMessage) = 0;
    // Same, with pictures attached to the user message. `images` has the
    // format of toolTakeImages(): [{"media_type":"image/png","data":"<base64>",
    // "width":W,"height":H}, ...]. The default drops the pictures; a provider
    // that can show them to the model overrides this and supportsImageInput().
    virtual void beginTurn(const QString& userMessage, const QJsonArray& images)
    {
        Q_UNUSED(images);
        beginTurn(userMessage);
    }
    virtual bool supportsImageInput() const { return false; }

    // false: the model is told to call at most one tool per response, for
    // applications whose tools must not run side by side. Providers without
    // such a control ignore it. Default true.
    virtual void setParallelToolCalls(bool enabled) { m_parallelToolCalls = enabled; }
    bool parallelToolCalls() const { return m_parallelToolCalls; }

    // Tool rounds one turn may run; then the turn ends with a note in the
    // text and toolIterationLimitReached(). At least 1. Providers that do not
    // run the tool loop themselves (Claude Code) ignore it.
    static constexpr int kDefaultMaxToolIterations = 100;
    void setMaxToolIterations(int iterations) { m_maxToolIterations = iterations < 1 ? 1 : iterations; }
    int maxToolIterations() const { return m_maxToolIterations; }

    // Abort the in-flight turn (and drop queued ones): the pending request is
    // cancelled and requestFinished() is emitted. No responseReady()/errorOccurred()
    // follows. Returns false (and does nothing) when no turn is in flight.
    // keepTurn false: everything the turn appended to the history is rolled back.
    // keepTurn true (an interrupt): the turn stays - the prompt, the text that
    // was streamed, completed tool calls with their results, an error result
    // (cancelledToolResult()) for those still running - followed by a user-side
    // interruptedMarker(), so the next prompt continues with the full context.
    virtual bool cancelTurn(bool keepTurn = false) = 0;

    // The user-side text a kept (interrupted) turn ends with, and the result
    // given to a tool call that was still running when the turn was interrupted.
    static QString interruptedMarker() { return QStringLiteral("[Request interrupted by the user]"); }
    static QString cancelledToolResult() { return QStringLiteral("Cancelled by the user"); }

    virtual void clearHistory() = 0;

    // Replace the whole conversation - used by compaction, the one place where
    // history is rewritten. Messages are in the provider's own format (what
    // conversationMessages() returns). Only between turns.
    virtual void replaceHistory(const QJsonArray& messages) = 0;

    // Upper bound for the context the provider should work with, in tokens;
    // 0 = the model's own window. Only providers that size their context
    // themselves (Ollama) act on it.
    virtual void setContextLimit(int tokens) { Q_UNUSED(tokens); }

    // Reset accumulated session statistics (called by Client::clearConversation).
    virtual void clearStats() = 0;

    // Return the raw internal message history (including tool_use / tool_result blocks).
    virtual QJsonArray conversationMessages() const = 0;

    // Fetch the list of available models from the provider asynchronously.
    virtual void fetchModels() = 0;

    // A system prompt changed mid-conversation is not written into `system`
    // (that would invalidate the cached prefix and, on Claude, thinking
    // blocks); the next user message carries it in this form instead.
    static QString systemPromptUpdateText(const QString& prompt);
    static bool    startsWithSystemPromptUpdate(const QString& text);
    // `text` without a leading update and the blank line after it, and
    // without the space escapeSystemPromptUpdateTag() added.
    static QString withoutSystemPromptUpdate(const QString& text);
    // User text that itself starts like an update gets a leading space, so
    // only updates the protocol inserted start with the tag.
    static QString escapeSystemPromptUpdateTag(const QString& text);
    // The prompt actually sent as `system` - the one the conversation opened
    // with, not a later setSystemPrompt() that travels as an update.
    QString wireSystemPrompt() const { return m_systemPrompt; }
    // The user message a compacted conversation starts with: the summary in
    // <conversation-summary> tags and a note to continue from it.
    static QJsonObject summaryMessage(const QString& summary);

    // A tool call a model wrote as text instead of a structured call (local
    // models do: Qwen, Hermes). parseTextToolCalls() accepts the whole text
    // being one call object or an array of them - bare, or inside one ``` or
    // ```json fence - or only <tool_call>...</tool_call> blocks. Arguments
    // come from "arguments", "parameters" or "input", as an object or a JSON
    // string. Empty unless every call names one of `knownTools`; prose around
    // the JSON means no call. `bareOnly` accepts only the whole text being
    // one call object - for hosted APIs, which return structured calls, so
    // that a fenced example the user asked for is not run.
    // Also accepted (not with `bareOnly`): the XML form of Qwen3-Coder,
    // <function=NAME><parameter=KEY>VALUE</parameter></function>, with or
    // without <tool_call> and with prose before it (returned as the first
    // call's `prose`, to stay the answer text). Values are JSON when they
    // parse, else strings; a parameter typed "string" in `toolSchemas`
    // (OpenAI format) always stays a string.
    struct TextToolCall
    {
        QString     name;
        QJsonObject arguments;
        QString     prose;
    };
    static QList<TextToolCall> parseTextToolCalls(const QString& text, const QStringList& knownTools,
                                                  bool bareOnly = false,
                                                  const QList<QJsonObject>& toolSchemas = {});
    // false once streamed answer text `text` can no longer become such a call.
    static bool mayBeTextToolCall(const QString& text, bool bareOnly = false);
    // How many leading characters of the streamed answer `text` may be shown
    // now: 0 while the whole text may be a call, else everything before the
    // first <function= / <tool_call> that may still become a call of one of
    // `knownTools` (or a trailing partial prefix of them). `from`: the text
    // before it was already shown, so only the end needs a scan.
    static int streamableLength(const QString& text, bool bareOnly = false,
                                const QStringList& knownTools = {}, int from = 0);

signals:
    // Emitted when fetchModels() completes. An empty list is either a failed
    // fetch (modelsFetchFailed() came just before) or a reachable server that
    // offers no models.
    void modelsFetched(const QStringList& models);
    // fetchModels() failed: no connection, or an answer that is no model list.
    // Always followed by modelsFetched({}).
    void modelsFetchFailed();
    // The turn ran maxToolIterations() tool rounds and is ended; emitted just
    // before responseReady() of that turn.
    void toolIterationLimitReached(int limit);
    void responseReady(const QString& assembledText);
    // A piece of answer text as it arrives. Text written before a tool call is
    // streamed too; responseReady() still carries the final answer in full.
    void responseDelta(const QString& text);
    // A piece of the model's reasoning, before the answer it leads to. A
    // provider that does not stream sends each response's reasoning at once.
    void reasoningDelta(const QString& text);
    void toolInvoked(const QString& toolName, const QJsonObject& input);
    void toolCompleted(const QString& toolName, const QJsonObject& result);
    // The caller of a still unanswered tool call went away (Claude Code CLI
    // closed the connection, e.g. after its own tool timeout). `callId` is the
    // ClaudeCodeProtocol::currentToolCallId() the call was started with;
    // Client drops that one asynchronous call (ToolCompletion::onCancelled).
    void toolCallAbandoned(quint64 callId);
    void errorOccurred(const QString& message);
    // A turn failed at the network level (no connection, no or a broken
    // answer from the transport) - emitted just before errorOccurred(). Not
    // emitted for an HTTP error answer such as 400/401/404.
    void transportFailed();
    void requestStarted();
    void requestFinished();
    // Emitted once per completed turn (after requestFinished) with full token and cost data.
    void statsReady(const QtLLM::UsageStats& stats);

protected:
    // For startNewTurn(), before the user message is appended. An empty
    // history makes `wire` (the prompt sent as `system`) `desired` and nothing
    // is due. Otherwise returns the update the new message must carry, or an
    // empty string when the last update in the history (none: `wire`) already
    // is `desired`. Computed from the history, so cancel, rollback and
    // compaction need no bookkeeping.
    static QString dueSystemPromptUpdate(const QJsonArray& history, const QString& desired,
                                         QString& wire);
    // Prefixes the message's text (string content, or its first text part)
    // with `prefix` and a blank line - the Ollama / OpenAI form of an update.
    static void prefixUserText(QJsonObject& message, const QString& prefix);

    QString m_systemPrompt;   // see wireSystemPrompt()
    Effort m_effort = Effort::Default;
    bool   m_streamingEnabled = true;
    bool   m_reasoningSummaries = false;
    bool   m_parallelToolCalls = true;
    int    m_maxToolIterations = kDefaultMaxToolIterations;
    // Incremented by every cancelTurn(). A loop that works through data it has
    // already received (stream parsing) remembers it and stops when it changes:
    // a handler of one of its own signals may have cancelled - and started - a turn.
    quint64 m_cancelCount = 0;
};

} // namespace QtLLM
