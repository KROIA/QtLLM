#pragma once
#include "QtLLM_base.h"
#include <QDockWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QLabel>
#include <QTimer>
#include <QJsonObject>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include "UsageStats.h"
#include <functional>

class QMimeData;

namespace QtLLM
{
    class Client;
    class InterviewWidget;
    class ContextUsageBar;

    class QT_LLM_API ChatDockWidget : public QDockWidget
    {
        Q_OBJECT
    public:
        explicit ChatDockWidget(QWidget* parent = nullptr);
        ~ChatDockWidget();

        void addUserMessage(const QString& message);
        // Adds the assistant's answer. While an answer is being streamed (see
        // appendAssistantDelta) this completes that bubble with the final
        // text instead of adding a second one, so an application that calls
        // it from responseReady() needs no change to get streaming.
        void addAssistantMessage(const QString& message);

        // Streaming: grows the current answer bubble by a piece of text,
        // creating the bubble on the first piece. Wired up automatically to
        // Client::responseDelta() by setClient().
        void appendAssistantDelta(const QString& text);

        // Places a prompt into the conversation exactly as if the user had
        // typed it and pressed Send: the user bubble is rendered and
        // messageSent() is emitted, so apps already connected to that signal
        // need no extra wiring. Returns false and sends nothing when the text
        // is blank or a response is still in flight.
        bool submitPrompt(const QString& text);

        // Prefills the input field without sending, letting the user edit the
        // suggested text and send it themselves.
        void setInputText(const QString& text);
        QString inputText() const;

        // Insert an interactive interview card into the conversation
        // (non-blocking). See InterviewWidget for the request format.
        // Emits interviewFinished() when the user submits or skips. The
        // "Thinking..." line is hidden while the card waits for the user.
        InterviewWidget* addInterviewWidget(const QJsonObject& request);
        // Removes a card that is no longer to be answered (e.g. the turn that
        // asked was cancelled) and shows "Thinking..." again while loading.
        // interviewFinished() is not emitted.
        void removeInterviewWidget(InterviewWidget* card);

        // Blocking convenience for tool handlers: inserts the card and spins
        // a local event loop (like QDialog::exec) until the user submits or
        // skips. Returns the interview result; {"status":"cancelled"} if the
        // widget is destroyed while waiting. GUI thread only.
        QJsonObject execInterview(const QJsonObject& request);

        // Debug aid: render every tool call as a collapsed card in the
        // conversation (tool name, description, parameters, result).
        // Requires setClient(). Off by default.
        void setShowToolCalls(bool show);
        bool showToolCalls() const;

        // The model's reasoning (Client::reasoningDelta) as a collapsed
        // "Reasoning" card above the answer of its turn; it grows while
        // streaming. Wired up by setClient(). On by default; false hides it.
        void setShowReasoning(bool show);
        bool showReasoning() const;
        // Grows the reasoning card of the current turn, creating it first.
        void appendReasoningDelta(const QString& text);

        void setLoading(bool loading);
        void setStatusText(const QString& text);
        void clearStatus();
        void clearMessages();
        void updateTokenUsage(int inputTokens, int outputTokens);
        void setFontSizePercent(int percent);

        // Updates the context usage bar. Call from a slot connected to
        // Client::contextChanged() for live updates, or setClient() below
        // wires this up automatically.
        void setContextBreakdown(const ContextBreakdown& breakdown);

        // Bubble name labels. Set to an empty string to hide the header entirely
        // on that side; otherwise the given text is shown (HTML-escaped).
        void setAssistantName(const QString& name);
        QString assistantName() const;
        void setUserName(const QString& name);
        QString userName() const;

        // Bind the conversation source. When set, the Save button saves the
        // conversation itself (file dialog + JSON export) — no app wiring needed.
        // If no client is set, the button falls back to emitting
        // saveConversationRequested() for custom handling.
        void setClient(Client* client);

        // ---- Optional features, all off by default --------------------------

        // Pictures in prompts: paste or drop one into the input field, or use
        // the attach button. They go out with the next message - through the
        // bound client (Client::attachImages), or, without one, through
        // imagesSubmitted() right before messageSent().
        void setImageInputEnabled(bool enabled);
        bool imageInputEnabled() const { return m_imageInput; }
        // The same from code, e.g. a screenshot the application offers.
        void attachImages(const QList<QImage>& images);
        // Files and folders for the next message (dropping or pasting them
        // into the input field does the same). Only works while the bound
        // client has read_attachment (BuiltinTool::FileAttachments) enabled.
        // Sending grants the model read access to them and appends an
        // <attachment kind="file|folder" path="..."/> line per path.
        void attachFiles(const QStringList& paths);
        // A file the assistant created (BuiltinTool::FileOutput): an
        // assistant-side row with its preview chip and a "Save as..." button
        // that copies it where the user chooses.
        void addOutputFile(const QString& path);

        // "Regenerate" (ask the last prompt again) and "Edit" (take the last
        // prompt back into the input field). Regenerate removes the last
        // exchange from the conversation first (Client::removeLastExchange).
        // Edit only hides it: it is removed when the changed message is sent,
        // and comes back when the button is clicked again or Esc is pressed
        // in the input field. Needs setClient().
        void setRegenerateEnabled(bool enabled);
        bool regenerateEnabled() const { return m_regenerate; }

        // A button next to Save that continues a conversation saved earlier.
        // Needs setClient().
        void setLoadButtonVisible(bool visible);
        // The same from code: Client::importConversation(), then the
        // conversation is shown. False when the file does not fit the current
        // provider.
        bool loadConversation(const QJsonObject& exported);

        // Asked before the clear button (or requestClear()) clears the
        // conversation; false keeps it - no clear, no "Context cleared"
        // marker, no clearContextRequested(). Empty = always clear.
        void setClearGuard(std::function<bool()> guard) { m_clearGuard = std::move(guard); }

        void setSendButtonText(const QString& text);
        void setCancelButtonText(const QString& text);
        void setSettingsButtonTooltip(const QString& text);
        void setInputPlaceholderText(const QString& text);
        void setLoadingText(const QString& text);
        void setCancelledText(const QString& text);
        void setBusyWarningText(const QString& text);

    public slots:
        // What the clear button does: the guard, then Client::clearConversation()
        // (with a client bound), the marker and clearContextRequested().
        // False when the guard kept the conversation.
        bool requestClear();

    signals:
        void messageSent(const QString& message);
        // Pictures belonging to the messageSent() that follows; only emitted
        // when no client is bound.
        void imagesSubmitted(const QList<QImage>& images);
        void cancelRequested();
        void settingsRequested();
        // Compact button clicked while no client is bound (with a client,
        // Client::compactConversation() is called directly).
        void compactRequested();
        void saveConversationRequested();
        // Result of an interview card added via addInterviewWidget()/execInterview().
        void interviewFinished(const QJsonObject& result);
        // Emitted when the clear button is clicked and no client is bound
        // (with a client bound, clearConversation() is called directly).
        void clearContextRequested();

    private slots:
        void onSendClicked();
        void onCancelClicked();
        void onCancelTimerTimeout();
        void onSaveClicked();
        void onClearClicked();
        void onCompactClicked();
        void onAttachClicked();
        void onRegenerateClicked();
        void onEditLastClicked();
        void onLoadClicked();

    protected:
        void resizeEvent(QResizeEvent* event) override;
        void changeEvent(QEvent* event) override;

    private:
        std::function<bool()> m_clearGuard;
        void setupUI();
        void scrollToBottom();
        void updateBubbleWidths();
        QWidget* createMessageBubble(const QString& text, bool isUser);
        void addToolCallCard(const QString& toolName, const QJsonObject& input);
        void completeToolCallCard(const QString& toolName, const QJsonObject& result);
        void addContextClearedMarker();
        void addContextMarker(const QString& text);
        QString assistantHtml(const QString& text) const;
        void renderStreamingBubble();
        void finishStreamingBubble();
        // Pictures and files out of pasted / dropped data; false if none.
        bool takeAttachments(const QMimeData* data);
        void updateAttachRow();
        // Removes the bubbles of the last exchange; false when there is none.
        bool removeLastExchangeBubbles();
        QString takeLastExchange();
        // Ends an edit of the last message without sending: its bubbles are
        // shown again. False when no edit was going on.
        bool cancelEditLast();

        QWidget*     m_attachRow = nullptr;
        QPushButton* m_attachButton = nullptr;
        QPushButton* m_regenerateButton = nullptr;
        QPushButton* m_editLastButton = nullptr;
        QPushButton* m_loadButton = nullptr;
        QList<QImage> m_pendingImages;
        QStringList m_pendingFiles;   // absolute, '/' separators
        QList<QPointer<QWidget>> m_userBubbles;   // in order; for regenerate / edit
        bool m_imageInput = false;
        bool m_regenerate = false;
        bool m_editingLast = false;
        QList<QPointer<QWidget>> m_editHidden;    // bubbles hidden while editing

        QWidget* m_centralWidget = nullptr;
        QVBoxLayout* m_messagesLayout = nullptr;
        QScrollArea* m_scrollArea = nullptr;
        QTextEdit* m_inputField = nullptr;
        QPushButton* m_sendButton = nullptr;
        QPushButton* m_cancelButton = nullptr;
        QPushButton* m_saveButton = nullptr;
        QPushButton* m_settingsButton = nullptr;
        ContextUsageBar* m_contextBar = nullptr;
        QPushButton* m_clearButton = nullptr;
        QPushButton* m_compactButton = nullptr;
        QPointer<Client> m_client;   // optional conversation source for built-in Save; may be destroyed first
        QMetaObject::Connection m_toolStatusConn;  // auto statusText on toolInvoked
        QMetaObject::Connection m_toolDebugInvokedConn;
        QMetaObject::Connection m_toolDebugCompletedConn;
        bool m_showToolCalls = false;
        // Cards still waiting for their result, keyed by tool name. Parallel
        // calls to the same tool resolve oldest-first.
        QHash<QString, QList<QPointer<QLabel>>> m_pendingToolCards;
        QLabel* m_loadingLabel = nullptr;
        QLabel* m_statusLabel = nullptr;
        QLabel* m_tokenLabel = nullptr;
        QTimer m_cancelTimer;

        // The bubble an answer is currently streaming into.
        QPointer<QLabel> m_streamLabel;
        QString          m_streamText;
        QTimer           m_streamRenderTimer;   // coalesces deltas into ~20 repaints a second
        // The reasoning card of the current turn.
        QPointer<QLabel> m_reasoningLabel;
        QString          m_reasoningText;
        bool             m_showReasoning = true;
        QTimer m_tooltipTimer;
        bool m_autoScroll = true;
        bool m_programmaticScroll = false;
        bool m_isLoading = false;
        int m_fontSizePercent = 100;

        // Defaults are set (translated) in the constructor.
        QString m_assistantName;
        QString m_userName;
        QString m_cancelledText;
        QString m_busyWarningText;
    };
}
