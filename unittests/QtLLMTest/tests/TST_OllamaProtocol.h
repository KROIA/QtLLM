#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "OllamaProtocol.h"
#include "FakeOllama.h"
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>
#include <functional>


// Regression coverage for the Ollama chat-URL / provider-construction fixes.
// No network calls here - constructing a Client only stores the URL and never
// posts anything, so these run instantly. The actual "/api/chat" path
// normalization can only be observed against a live server; see
// IntegrationTest/tests/TST_OllamaIntegration.h for that.
class TST_OllamaProtocol : public UnitTest::Test
{
    TEST_CLASS(TST_OllamaProtocol)
public:
    TST_OllamaProtocol()
        : Test("TST_OllamaProtocol")
    {
        ADD_TEST(TST_OllamaProtocol::testConstructionWithBareBaseUrl);
        ADD_TEST(TST_OllamaProtocol::testConstructionWithTrailingSlashUrl);
        ADD_TEST(TST_OllamaProtocol::testConstructionWithExplicitApiChatUrl);
        ADD_TEST(TST_OllamaProtocol::testSettersDoNotTouchHistory);
        ADD_TEST(TST_OllamaProtocol::testToolEnableDisableSync);
        ADD_TEST(TST_OllamaProtocol::testProviderSwitchPreservesTools);
        ADD_TEST(TST_OllamaProtocol::testOpenAiSchemaMultipleParamsAndEnum);
        ADD_TEST(TST_OllamaProtocol::testRawSchemaToolMissingRequiredParam);
        ADD_TEST(TST_OllamaProtocol::testVisionModelGetsPictures);
        ADD_TEST(TST_OllamaProtocol::testNoVisionModelFailsTurn);
        ADD_TEST(TST_OllamaProtocol::testToolPicturesOnlyForVisionModels);
        ADD_TEST(TST_OllamaProtocol::testThinkPerEffortAndCapability);
        ADD_TEST(TST_OllamaProtocol::testThinkingStaysOutOfAnswer);
        ADD_TEST(TST_OllamaProtocol::testCancelInReasoningOnLastStreamLine);
    }

private:

    struct Outcome
    {
        QString     response;
        QStringList errors;
        QStringList reasoning;
    };

    // Starts a turn and spins until it answers or fails (or 5 s pass).
    static Outcome runTurn(QtLLM::OllamaProtocol& protocol, const std::function<void()>& start)
    {
        Outcome outcome;
        bool ended = false;
        QEventLoop loop;
        QList<QMetaObject::Connection> connections;
        connections << QObject::connect(&protocol, &QtLLM::ProtocolBase::responseReady, [&](const QString& text) {
            outcome.response = text;
            ended = true;
            loop.quit();
        });
        connections << QObject::connect(&protocol, &QtLLM::ProtocolBase::errorOccurred, [&](const QString& message) {
            outcome.errors.append(message);
            ended = true;
            loop.quit();
        });
        connections << QObject::connect(&protocol, &QtLLM::ProtocolBase::reasoningDelta, [&](const QString& text) {
            outcome.reasoning.append(text);
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        start();
        if (!ended)
            loop.exec();
        for (const QMetaObject::Connection& c : connections)
            QObject::disconnect(c);
        return outcome;
    }

    static Outcome ask(QtLLM::OllamaProtocol& protocol, const QString& prompt,
                       const QJsonArray& images = QJsonArray())
    {
        return runTurn(protocol, [&]() { protocol.beginTurn(prompt, images); });
    }

    static QJsonArray picture(const QString& data)
    {
        return QJsonArray{QJsonObject{{"media_type", "image/png"}, {"data", data}}};
    }

    // Tests

    // Bug #1 regression: sendRequest() must normalize m_url to end in
    // /api/chat itself - a bare base URL (the exact shape that used to 405)
    // must still construct cleanly.
    TEST_FUNCTION(testConstructionWithBareBaseUrl)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://localhost:11434", "");

        TEST_ASSERT(client.conversationHistory().isEmpty());
    }


    TEST_FUNCTION(testConstructionWithTrailingSlashUrl)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://localhost:11434/", "");

        TEST_ASSERT(client.conversationHistory().isEmpty());
    }


    TEST_FUNCTION(testConstructionWithExplicitApiChatUrl)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://localhost:11434/api/chat", "");

        TEST_ASSERT(client.conversationHistory().isEmpty());
    }


    TEST_FUNCTION(testSettersDoNotTouchHistory)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://localhost:11434", "");
        client.setModel("qwen2.5-coder:32b");
        client.setMaxTokens(1024);
        client.setSystemPrompt("You are a helpful assistant.");

        TEST_ASSERT(client.conversationHistory().isEmpty());
    }


    TEST_FUNCTION(testToolEnableDisableSync)
    {
        TEST_START;

        QtLLM::Client client(QtLLM::Provider::Ollama, "http://localhost:11434", "");

        QtLLM::Tool toolA;
        toolA.setName("toolA").setDescription("First tool");
        client.registerTool(toolA, [](const QJsonObject&) { return QJsonObject{}; });

        QtLLM::Tool toolB;
        toolB.setName("toolB").setDescription("Second tool");
        client.registerTool(toolB, [](const QJsonObject&) { return QJsonObject{}; });

        TEST_COMPARE(client.toolNames().size(), 2);
        TEST_COMPARE(client.enabledToolNames().size(), 2);

        client.setToolEnabled("toolA", false);

        TEST_ASSERT(!client.isToolEnabled("toolA"));
        TEST_ASSERT(client.isToolEnabled("toolB"));
        TEST_COMPARE(client.toolNames().size(), 2);
        TEST_COMPARE(client.enabledToolNames().size(), 1);
        TEST_COMPARE(client.enabledToolNames().first(), QString("toolB"));
    }


    TEST_FUNCTION(testProviderSwitchPreservesTools)
    {
        TEST_START;

        QtLLM::Client client("fake_key");

        QtLLM::Tool tool;
        tool.setName("shared").setDescription("Survives a provider switch");
        client.registerTool(tool, [](const QJsonObject&) { return QJsonObject{}; });

        client.setProvider(QtLLM::Provider::Ollama, "http://localhost:11434", "");

        TEST_ASSERT(client.toolNames().contains("shared"));
        TEST_ASSERT(client.conversationHistory().isEmpty());

        client.setProvider(QtLLM::Provider::Claude, "https://api.anthropic.com/v1/messages", "fake_key");

        TEST_ASSERT(client.toolNames().contains("shared"));
    }


    // Extends TST_Provider::testToolOpenAiSchemaFormat with multiple
    // parameters, only one of which is required, plus an enum parameter -
    // the shape Ollama's tool-calling models actually receive.
    TEST_FUNCTION(testOpenAiSchemaMultipleParamsAndEnum)
    {
        TEST_START;

        QtLLM::Tool tool;
        tool.setName("book")
            .setDescription("Books a room")
            .addParameter("room", "string", "Room name", true)
            .addEnumParameter("size", {"small", "large"}, "Room size", false);

        QJsonObject obj = tool.toOpenAiApiObject();
        QJsonObject parameters = obj["function"].toObject()["parameters"].toObject();
        QJsonObject properties = parameters["properties"].toObject();

        TEST_ASSERT(properties.contains("room"));
        TEST_ASSERT(properties.contains("size"));

        QJsonArray required = parameters["required"].toArray();
        TEST_COMPARE(required.size(), 1);
        TEST_COMPARE(required[0].toString(), QString("room"));

        QJsonArray enumValues = properties["size"].toObject()["enum"].toArray();
        TEST_COMPARE(enumValues.size(), 2);
    }


    // Error path: a tool call missing a required parameter must be rejected
    // before the handler ever runs - this is the schema Client stores for
    // tools registered via the raw-schema overload (used by Ollama the same
    // as Claude).
    TEST_FUNCTION(testRawSchemaToolMissingRequiredParam)
    {
        TEST_START;

        QJsonObject paramSchema;
        paramSchema["type"] = "object";
        paramSchema["properties"] = QJsonObject{
            {"city", QJsonObject{{"type", "string"}}}
        };
        paramSchema["required"] = QJsonArray{"city"};

        QJsonObject result = QtLLM::Tool::validateAgainstSchema(paramSchema, QJsonObject{});

        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_ASSERT(result.contains("expected"));
    }


    // QL-20: prompt pictures reach a vision model (and one whose server does
    // not report capabilities); /api/show is asked once per model.
    TEST_FUNCTION(testVisionModelGetsPictures)
    {
        TEST_START;

        FakeOllama api;
        api.capabilities = QStringList{"completion", "vision"};
        api.replies << FakeOllama::chat("A cat") << FakeOllama::chat("Still a cat");
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        protocol.setStreamingEnabled(false);

        const Outcome outcome = ask(protocol, "look", picture("AAAA"));
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_COMPARE(outcome.response, QString("A cat"));
        const QJsonObject user = api.body(0)["messages"].toArray()[0].toObject();
        TEST_COMPARE(user["images"].toArray().size(), 1);
        TEST_COMPARE(user["images"].toArray()[0].toString(), QString("AAAA"));

        ask(protocol, "again");
        TEST_COMPARE(api.showRequests, 1);

        FakeOllama old;
        old.noCapabilities = true;
        old.replies << FakeOllama::chat("Seen");
        QtLLM::OllamaProtocol oldProtocol(QUrl(old.url()));
        oldProtocol.setStreamingEnabled(false);
        TEST_COMPARE(ask(oldProtocol, "look", picture("AAAA")).response, QString("Seen"));
        TEST_COMPARE(old.body(0)["messages"].toArray()[0].toObject()["images"].toArray().size(), 1);
    }


    TEST_FUNCTION(testNoVisionModelFailsTurn)
    {
        TEST_START;

        FakeOllama api;
        api.capabilities = QStringList{"completion", "tools"};
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        protocol.setModel("textonly:7b");
        protocol.setStreamingEnabled(false);

        const Outcome outcome = ask(protocol, "look", picture("AAAA"));
        TEST_COMPARE(outcome.errors.size(), 1);
        TEST_ASSERT(outcome.errors.first().contains("textonly:7b"));
        TEST_ASSERT(outcome.errors.first().contains("pictures"));
        TEST_COMPARE(api.bodies.size(), 0);
        TEST_ASSERT(protocol.conversationMessages().isEmpty());
    }


    // Tool pictures go on the tool message for a vision model; a model
    // without vision gets only the "images": N note in the content.
    TEST_FUNCTION(testToolPicturesOnlyForVisionModels)
    {
        TEST_START;

        for (bool vision : {true, false}) {
            FakeOllama api;
            api.capabilities = vision ? QStringList{"completion", "tools", "vision"}
                                      : QStringList{"completion", "tools"};
            api.replies << FakeOllama::chat("", QJsonArray{FakeOllama::toolCall("shot")})
                        << FakeOllama::chat("Seen");
            QtLLM::OllamaProtocol protocol(QUrl(api.url()));
            protocol.setStreamingEnabled(false);
            protocol.setTools({}, {{"shot", [](const QJsonObject&, QtLLM::ToolResultCallback done) {
                QJsonObject result{{"status", "ok"}};
                result[QtLLM::kToolImagesKey] = QJsonArray{QJsonObject{{"media_type", "image/png"}, {"data", "BBBB"}}};
                done(result);
            }}});

            const Outcome outcome = ask(protocol, "shoot");
            TEST_COMPARE(outcome.response, QString("Seen"));
            const QJsonArray messages = api.body(1)["messages"].toArray();
            TEST_COMPARE(messages.size(), 3);
            const QJsonObject tool = messages[2].toObject();
            TEST_COMPARE(tool["role"].toString(), QString("tool"));
            TEST_ASSERT(tool["content"].toString().contains("\"images\":1"));
            TEST_ASSERT(!tool["content"].toString().contains("BBBB"));
            if (vision) {
                TEST_COMPARE(tool["images"].toArray()[0].toString(), QString("BBBB"));
            } else {
                TEST_ASSERT(!tool.contains("images"));
            }
        }
    }


    // QL-21: effort -> "think". Default leaves it out; low turns thinking
    // off; higher levels only for a model with "thinking"; gpt-oss gets levels.
    TEST_FUNCTION(testThinkPerEffortAndCapability)
    {
        TEST_START;

        struct Case
        {
            QString       model;
            bool          thinking;
            QtLLM::Effort effort;
            QJsonValue    expected;   // Undefined = no "think" field
        };
        const QJsonValue none(QJsonValue::Undefined);
        const QList<Case> cases{
            {"qwen3",   true,  QtLLM::Effort::Default, none},
            {"qwen3",   true,  QtLLM::Effort::Low,     false},
            {"qwen3",   true,  QtLLM::Effort::Medium,  true},
            {"qwen3",   true,  QtLLM::Effort::Max,     true},
            {"llama3",  false, QtLLM::Effort::Low,     false},
            {"llama3",  false, QtLLM::Effort::High,    none},
            {"gpt-oss:20b", true, QtLLM::Effort::Low,    QString("low")},
            {"gpt-oss:20b", true, QtLLM::Effort::Medium, QString("medium")},
            {"gpt-oss:20b", true, QtLLM::Effort::XHigh,  QString("high")},
        };
        for (const Case& c : cases) {
            FakeOllama api;
            api.capabilities = c.thinking ? QStringList{"completion", "thinking"}
                                          : QStringList{"completion"};
            api.replies << FakeOllama::chat("ok");
            QtLLM::OllamaProtocol protocol(QUrl(api.url()));
            protocol.setStreamingEnabled(false);
            protocol.setModel(c.model);
            protocol.setEffort(c.effort);

            TEST_COMPARE(ask(protocol, "hi").response, QString("ok"));
            const QJsonObject body = api.body(0);
            if (c.expected.isUndefined()) {
                TEST_ASSERT(!body.contains("think"));
            } else {
                TEST_ASSERT(body["think"] == c.expected);
            }
        }
    }


    // Thinking text that arrives goes out as reasoningDelta (whatever
    // setReasoningSummaries says), never into the answer - streamed and not.
    TEST_FUNCTION(testThinkingStaysOutOfAnswer)
    {
        TEST_START;

        FakeOllama api;
        api.capabilities = QStringList{"completion", "thinking"};
        api.replies << FakeOllama::chat("Four", QJsonArray(), "2 plus 2")
                    << FakeOllama::stream("2 plus 2", "Four");
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        protocol.setEffort(QtLLM::Effort::High);
        protocol.setStreamingEnabled(false);

        Outcome outcome = ask(protocol, "2+2?");
        TEST_ASSERT(api.body(0)["think"].toBool());
        TEST_COMPARE(outcome.response, QString("Four"));
        TEST_ASSERT(outcome.reasoning == QStringList{"2 plus 2"});

        protocol.setStreamingEnabled(true);
        outcome = ask(protocol, "again?");
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_COMPARE(outcome.response, QString("Four"));
        TEST_ASSERT(outcome.reasoning == QStringList{"2 plus 2"});
        TEST_ASSERT(!QJsonDocument(protocol.conversationMessages()).toJson().contains("2 plus 2"));
    }


    // The final stream line (done + thinking, no trailing newline) is handled
    // when the stream ends; cancelling from reasoningDelta there must end the
    // turn once, without an answer or an error.
    TEST_FUNCTION(testCancelInReasoningOnLastStreamLine)
    {
        TEST_START;

        FakeOllama api;
        api.capabilities = QStringList{"completion", "thinking"};
        api.replies << QJsonDocument(QJsonObject{
            {"message", QJsonObject{{"role", "assistant"}, {"content", "Four"}, {"thinking", "2 plus 2"}}},
            {"done", true}, {"prompt_eval_count", 5}, {"eval_count", 2}}).toJson(QJsonDocument::Compact);
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        protocol.setEffort(QtLLM::Effort::High);

        int finished = 0, errors = 0, answers = 0;
        QObject::connect(&protocol, &QtLLM::ProtocolBase::reasoningDelta,
                         [&](const QString&) { protocol.cancelTurn(); });
        QObject::connect(&protocol, &QtLLM::ProtocolBase::requestFinished, [&]() { ++finished; });
        QObject::connect(&protocol, &QtLLM::ProtocolBase::errorOccurred, [&](const QString&) { ++errors; });
        QObject::connect(&protocol, &QtLLM::ProtocolBase::responseReady, [&](const QString&) { ++answers; });

        protocol.beginTurn("2+2?");
        QEventLoop loop;
        QTimer::singleShot(1000, &loop, &QEventLoop::quit);
        loop.exec();

        TEST_COMPARE(api.bodies.size(), 1);
        TEST_COMPARE(finished, 1);
        TEST_COMPARE(errors, 0);
        TEST_COMPARE(answers, 0);
        TEST_ASSERT(protocol.conversationMessages().isEmpty());
    }

};

TEST_INSTANTIATE(TST_OllamaProtocol);
