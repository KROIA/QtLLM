#pragma once
#include "QtLLM_base.h"
#include <QString>
#include <QJsonObject>

namespace QtLLM
{

class Client;
class ChatDockWidget;

// LLM tool that lets the model interview the user: it opens an interactive
// card inside the chat (single-select, multi-select, or free-text answers)
// and the tool call waits until the user submits or skips — the same
// interaction pattern as Claude Code's AskUserQuestion tool in its CLI.
//
// Usage:
//   QtLLM::InterviewTool::registerOn(&client, chatDock);
//
// Registered as an asynchronous tool (Client::registerAsyncTool): no nested
// event loop while waiting. A dropped call removes the open card: the turn
// was cancelled (no result goes to the model), the 24 h timeout passed (the
// usual timeout error) or the client was destroyed. A card destroyed with the
// chat before an answer ends the call as {"status":"cancelled"}.
class QT_LLM_API InterviewTool
{
public:
    // Tool name sent to the API: "ask_user_question"
    static QString name();
    static QString description();
    // Raw JSON Schema for the tool input (nested questions/options structure).
    static QJsonObject parameterSchema();

    // Register the tool on client, wired to show interview cards in chat.
    // chat must outlive the client's use of the tool; if chat is destroyed
    // while a question is pending, the tool returns an error result.
    static void registerOn(Client* client, ChatDockWidget* chat);

private:
    InterviewTool() = delete;
};

} // namespace QtLLM
