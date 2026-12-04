#pragma once
#include "QtLLM_base.h"
#include "ProtocolBase.h"
#include "HttpTransport.h"
#include <QUrl>
#include <QQueue>
#include <QSharedPointer>
#include <QVector>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QMap>
#include <QHash>
#include <QElapsedTimer>

namespace QtLLM {

class QT_LLM_API OllamaProtocol : public ProtocolBase
{
    Q_OBJECT
public:
    explicit OllamaProtocol(const QUrl& url, QObject* parent = nullptr);
    ~OllamaProtocol() override;

    void setModel(const QString& model) override;
    void setMaxTokens(int maxTokens) override;
    void setSystemPrompt(const QString& systemPrompt) override;
    void setUrl(const QUrl& url);
    void setTools(const QList<QJsonObject>& toolSchemas,
                  const QMap<QString, ToolCallHandler>& handlers) override;

    void beginTurn(const QString& userMessage) override;
    void beginTurn(const QString& userMessage, const QJsonArray& images) override;
    bool supportsImageInput() const override { return true; }
    bool cancelTurn() override;
    void clearHistory() override;
    void replaceHistory(const QJsonArray& messages) override;
    // Sent as options.num_ctx, so the server really works with the window the
    // application shows and compacts against. 0 = Ollama's own default.
    void setContextLimit(int tokens) override;
    void clearStats() override;
    void fetchModels() override;
    QJsonArray conversationMessages() const override;

private slots:
    void onReplyReceived(const QByteArray& data);
    void onTransportError(const QString& message);
    void onModelsReplyReceived(const QByteArray& data);
    void onModelsTransportError(const QString& message);
    void onCapabilityReplyReceived(const QByteArray& data);
    void onCapabilityTransportError(const QString& message);
    void onShowReplyReceived(const QByteArray& data);
    void onShowTransportError(const QString& message);
    void onStreamChunk(const QByteArray& data);
    void onStreamFinished();

private:
    void        startNewTurn(const QJsonObject& userMessage);
    // Second half of startNewTurn(), once the model's capabilities are known.
    void        continueTurnStart();
    void        drainQueue();
    QJsonObject buildRequestBody() const;
    void        processResponse(const QJsonObject& responseJson);
    void        finishTurn(const QString& text);
    void        failTurn(const QString& message);
    // One round of tool calls; handlers may answer later. See ClaudeProtocol.
    struct ToolRound
    {
        QVector<QJsonObject> results;     // "tool" messages, by call index
        QVector<bool>        done;
        int                  pending = 0;
        int                  generation = 0;
        QString              text;        // what the assistant wrote alongside the calls
    };
    void        executeToolCalls(const QJsonArray& toolCalls, const QString& text);
    void        finishToolRound(const QSharedPointer<ToolRound>& round);
    void        sendRequest();
    // Some local models aren't trained on Ollama's native tool_calls response
    // format and instead emit the call as plain-text JSON in the message
    // content (e.g. {"name":"setWindowTitle","parameters":{"title":"..."}}).
    // Recognizes that shape - only when "name" matches an actually registered
    // tool, to avoid misinterpreting ordinary JSON-shaped prose - and returns
    // it reshaped as a standard tool_calls array; empty if it doesn't match.
    QJsonArray  extractFallbackToolCall(const QString& text) const;
    // Discards any history entries appended since the current turn started.
    // Called on every hard failure so a dangling, never-answered user/tool
    // entry doesn't linger in - and corrupt the shape of - the next request.
    void        rollbackFailedTurn();
    // fetchModels() only reports models Ollama itself says support tool
    // calling. /api/tags doesn't carry that info, so after listing model
    // names this queries /api/show for each one in turn (its "capabilities"
    // array includes "tools" when supported) and filters as it goes.
    void        checkNextModelCapability();

    // /api/show "capabilities" ("completion", "tools", "vision", "thinking",
    // ...) per server + model, filled by fetchModels() and before the first
    // turn with a model. An empty list means the server did not say (older
    // Ollama): pictures are sent as before and thinking stays unconfigured.
    QString     capabilityKey(const QString& model) const;
    QStringList modelCapabilities() const;
    bool        visionAllowed() const;
    // The "think" value for the current effort and model; Undefined = leave it out.
    QJsonValue  thinkValue() const;

    QUrl                       m_url;
    QString                    m_model;
    int                        m_maxTokens;
    QString                    m_desiredSystemPrompt;   // the latest setSystemPrompt()
    QList<QJsonObject>         m_toolSchemas;
    QMap<QString, ToolCallHandler> m_toolHandlers;
    QJsonArray                 m_history;
    HttpTransport*             m_transport;
    HttpTransport*             m_modelsTransport;      // separate transport for model listing
    HttpTransport*             m_capabilityTransport;  // sequential per-model /api/show capability check
    HttpTransport*             m_showTransport;        // /api/show for the model a turn starts with
    QHash<QString, QStringList> m_capabilities;        // see capabilityKey()
    QString                    m_showKey;              // capabilityKey() the in-flight m_showTransport call is for

    QStringList                m_modelsPendingCapabilityCheck;
    QStringList                m_toolCapableModels;
    QString                    m_capabilityCheckModel;  // model the in-flight /api/show call is for
    // Guards against a second fetchModels() call (e.g. Client's automatic
    // startup validation racing an app-triggered fetch) interleaving with -
    // and corrupting - an in-progress multi-step capability check.
    bool                       m_modelsFetchInProgress = false;

    // Turn serialization queue
    bool            m_turnInProgress{false};
    QQueue<QJsonObject> m_pendingTurns;   // complete user messages
    int             m_historyLenBeforeTurn = 0;

    // Tool-use loop guard. Local models loop on a failing tool far more
    // readily than hosted ones, and nothing else ends such a turn.
    static constexpr int kMaxToolIterations = 25;
    int             m_turnToolIterations = 0;
    int             m_turnGeneration = 0;   // bumped whenever a turn ends

    // Streaming: Ollama sends one JSON object per line; the lines are folded
    // back into the single response object processResponse() expects.
    void            handleStreamLine(const QByteArray& line);
    QByteArray      m_streamBuffer;
    QString         m_streamContent;
    QJsonArray      m_streamToolCalls;
    QJsonObject     m_streamFinal;          // the "done": true line (token counts)
    QString         m_streamError;

    // Stats tracking
    QElapsedTimer m_turnTimer;
    int  m_turnInputTokens  = 0;
    int  m_turnOutputTokens = 0;
    int  m_turnToolCalls    = 0;
    int  m_lastContextTokens = 0;
    int  m_contextLimit     = 0;
    bool m_turnTimerStarted = false;
    int  m_sessionInputTokens  = 0;
    int  m_sessionOutputTokens = 0;
    int  m_sessionToolCalls    = 0;
    int  m_sessionTurnCount    = 0;
};

} // namespace QtLLM
