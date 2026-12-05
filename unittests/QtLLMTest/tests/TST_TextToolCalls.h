#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "OllamaProtocol.h"
#include "OpenAiProtocol.h"
#include "FakeOllama.h"
#include "FakeOpenAi.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <functional>

// QL-35: tool calls a model writes as text (bare JSON, ``` fence,
// <tool_call> tags) run as real calls on Ollama and OpenAI.
class TST_TextToolCalls : public UnitTest::Test
{
    TEST_CLASS(TST_TextToolCalls)
public:
    TST_TextToolCalls()
        : Test("TST_TextToolCalls")
    {
        ADD_TEST(TST_TextToolCalls::testParserAccepts);
        ADD_TEST(TST_TextToolCalls::testParserRejects);
        ADD_TEST(TST_TextToolCalls::testMayBeTextToolCall);
        ADD_TEST(TST_TextToolCalls::testOllamaFencedCallRuns);
        ADD_TEST(TST_TextToolCalls::testOpenAiFencedCallRuns);
        ADD_TEST(TST_TextToolCalls::testOllamaStreamHidesCall);
        ADD_TEST(TST_TextToolCalls::testOpenAiStreamHidesCall);
        ADD_TEST(TST_TextToolCalls::testCodeAnswerStreams);
        ADD_TEST(TST_TextToolCalls::testBareOnlyMode);
        ADD_TEST(TST_TextToolCalls::testHostedOpenAiIsBareOnly);
    }

private:
    using Calls = QList<QtLLM::ProtocolBase::TextToolCall>;

    struct Outcome
    {
        QString     response;
        QStringList errors;
        QStringList deltas;
        QStringList tools;
    };

    static QStringList known() { return QStringList{"place", "wire"}; }

    static Calls parse(const QString& text)
    {
        return QtLLM::ProtocolBase::parseTextToolCalls(text, known());
    }

    static Outcome ask(QtLLM::ProtocolBase& protocol, const QString& prompt)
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
        connections << QObject::connect(&protocol, &QtLLM::ProtocolBase::responseDelta, [&](const QString& text) {
            outcome.deltas.append(text);
        });
        connections << QObject::connect(&protocol, &QtLLM::ProtocolBase::toolInvoked, [&](const QString& name, const QJsonObject&) {
            outcome.tools.append(name);
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        protocol.beginTurn(prompt);
        if (!ended)
            loop.exec();
        for (const QMetaObject::Connection& c : connections)
            QObject::disconnect(c);
        return outcome;
    }

    static QMap<QString, QtLLM::ToolCallHandler> placeHandler(QJsonObject* seen)
    {
        return {{"place", [seen](const QJsonObject& input, QtLLM::ToolResultCallback done) {
            *seen = input;
            done(QJsonObject{{"status", "ok"}});
        }}};
    }

    static QByteArray ollamaLine(const QString& content, bool done)
    {
        QJsonObject obj{{"message", QJsonObject{{"role", "assistant"}, {"content", content}}}, {"done", done}};
        if (done) {
            obj["prompt_eval_count"] = 5;
            obj["eval_count"] = 2;
        }
        return QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
    }

    static QByteArray ollamaStream(const QStringList& pieces)
    {
        QByteArray out;
        for (const QString& piece : pieces)
            out += ollamaLine(piece, false);
        return out + ollamaLine("", true);
    }

    static QByteArray openAiStream(const QStringList& pieces)
    {
        QList<QJsonObject> chunks;
        for (const QString& piece : pieces)
            chunks << FakeOpenAi::deltaChunk({{"content", piece}});
        chunks << FakeOpenAi::deltaChunk({}, "stop");
        return FakeOpenAi::sse(chunks);
    }

    TEST_FUNCTION(testParserAccepts)
    {
        TEST_START;

        Calls calls = parse("  {\"name\":\"place\",\"arguments\":{\"x\":1}}\n");
        TEST_COMPARE(calls.size(), 1);
        TEST_COMPARE(calls[0].name, QString("place"));
        TEST_COMPARE(calls[0].arguments["x"].toInt(), 1);

        calls = parse("[{\"name\":\"place\",\"parameters\":{\"x\":1}},{\"name\":\"wire\",\"input\":{\"y\":2}}]");
        TEST_COMPARE(calls.size(), 2);
        TEST_COMPARE(calls[1].name, QString("wire"));
        TEST_COMPARE(calls[1].arguments["y"].toInt(), 2);

        calls = parse("\n```json\n{\"name\":\"place\",\"arguments\":{\"x\":3}}\n```\n");
        TEST_COMPARE(calls.size(), 1);
        TEST_COMPARE(calls[0].arguments["x"].toInt(), 3);

        calls = parse("<tool_call>\n{\"name\":\"place\",\"arguments\":{}}\n</tool_call>\n"
                      "<tool_call>{\"name\":\"wire\",\"arguments\":{\"y\":4}}</tool_call>");
        TEST_COMPARE(calls.size(), 2);
        TEST_COMPARE(calls[0].name, QString("place"));
        TEST_COMPARE(calls[1].arguments["y"].toInt(), 4);

        calls = parse("{\"name\":\"place\",\"arguments\":\"{\\\"x\\\":5}\"}");
        TEST_COMPARE(calls.size(), 1);
        TEST_COMPARE(calls[0].arguments["x"].toInt(), 5);

        calls = parse("{\"name\":\"place\"}");
        TEST_COMPARE(calls.size(), 1);
        TEST_ASSERT(calls[0].arguments.isEmpty());
    }

    TEST_FUNCTION(testParserRejects)
    {
        TEST_START;

        TEST_ASSERT(parse("{\"name\":\"unknown\",\"arguments\":{}}").isEmpty());
        TEST_ASSERT(parse("[{\"name\":\"place\"},{\"name\":\"unknown\"}]").isEmpty());
        TEST_ASSERT(parse("Sure: {\"name\":\"place\",\"arguments\":{}}").isEmpty());
        TEST_ASSERT(parse("```json\n{\"name\":\"place\"}\n```\nDone.").isEmpty());
        TEST_ASSERT(parse("<tool_call>{\"name\":\"place\"}</tool_call> and more").isEmpty());
        TEST_ASSERT(parse("{\"name\":\"place\",\"arguments\":\"not json\"}").isEmpty());
        TEST_ASSERT(parse("```jsonc\n{\"name\":\"place\"}\n```").isEmpty());
        TEST_ASSERT(parse("```python\n{\"name\":\"place\"}\n```").isEmpty());
        TEST_ASSERT(parse("<tool_call>```python\n{\"name\":\"place\"}\n```</tool_call>").isEmpty());
        TEST_ASSERT(parse("{\"answer\":42}").isEmpty());
        TEST_ASSERT(parse("[]").isEmpty());
        TEST_ASSERT(parse("").isEmpty());
        TEST_ASSERT(QtLLM::ProtocolBase::parseTextToolCalls("{\"name\":\"place\"}", QStringList()).isEmpty());
    }

    TEST_FUNCTION(testMayBeTextToolCall)
    {
        TEST_START;

        for (const char* text : {"", "  ", "{", " [", "`", "``", "```json", "<", "<tool", "<tool_call>{",
                                 "```json\n{", "```\n{", "```JSON\n[", "```js", "```\n", "<tool_call>\n{",
                                 "<tool_call>\n```json\n{"}) {
            TEST_ASSERT(QtLLM::ProtocolBase::mayBeTextToolCall(QString::fromLatin1(text)));
        }
        for (const char* text : {"Hello", " a", "`x`", "<b>", "<tool_x", "```cpp\n", "```cpp",
                                 "```\nint", "```json\nSure", "<tool_call>x", "<tool_call>["}) {
            TEST_ASSERT(!QtLLM::ProtocolBase::mayBeTextToolCall(QString::fromLatin1(text)));
        }
    }

    TEST_FUNCTION(testOllamaFencedCallRuns)
    {
        TEST_START;

        FakeOllama api;
        api.replies << FakeOllama::chat("```json\n{\"name\":\"place\",\"arguments\":{\"x\":7}}\n```")
                    << FakeOllama::chat("Placed.");
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        protocol.setStreamingEnabled(false);
        QJsonObject seen;
        protocol.setTools({}, placeHandler(&seen));

        const Outcome outcome = ask(protocol, "place it");
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_COMPARE(outcome.response, QString("Placed."));
        TEST_ASSERT(outcome.tools == QStringList{"place"});
        TEST_COMPARE(seen["x"].toInt(), 7);

        const QJsonArray messages = api.body(1)["messages"].toArray();
        TEST_COMPARE(messages.size(), 3);
        const QJsonObject assistant = messages[1].toObject();
        TEST_COMPARE(assistant["content"].toString(), QString());
        TEST_COMPARE(assistant["tool_calls"].toArray().size(), 1);
        TEST_COMPARE(messages[2].toObject()["role"].toString(), QString("tool"));
        TEST_COMPARE(messages[2].toObject()["tool_name"].toString(), QString("place"));
    }

    TEST_FUNCTION(testOpenAiFencedCallRuns)
    {
        TEST_START;

        FakeOpenAi api;
        api.enqueue(FakeOpenAi::completion("```json\n{\"name\":\"place\",\"arguments\":{\"x\":7}}\n```"));
        api.enqueue(FakeOpenAi::completion("Placed."));
        QtLLM::OpenAiProtocol protocol(api.baseUrl(), "");
        protocol.setStreamingEnabled(false);
        QJsonObject seen;
        protocol.setTools({}, placeHandler(&seen));

        const Outcome outcome = ask(protocol, "place it");
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_COMPARE(outcome.response, QString("Placed."));
        TEST_ASSERT(outcome.tools == QStringList{"place"});
        TEST_COMPARE(seen["x"].toInt(), 7);

        QJsonArray messages = api.body(1)["messages"].toArray();
        if (messages.first().toObject()["role"].toString() == QLatin1String("system"))
            messages.removeFirst();
        TEST_COMPARE(messages.size(), 3);
        const QJsonObject assistant = messages[1].toObject();
        TEST_ASSERT(assistant["content"].isNull());
        const QJsonObject call = assistant["tool_calls"].toArray()[0].toObject();
        TEST_ASSERT(call["id"].toString().startsWith("call_fallback_"));
        TEST_COMPARE(call["type"].toString(), QString("function"));
        TEST_ASSERT(call["function"].toObject()["arguments"].isString());
        TEST_COMPARE(QJsonDocument::fromJson(call["function"].toObject()["arguments"].toString().toUtf8())
                         .object()["x"].toInt(), 7);
        const QJsonObject tool = messages[2].toObject();
        TEST_COMPARE(tool["role"].toString(), QString("tool"));
        TEST_COMPARE(tool["tool_call_id"].toString(), call["id"].toString());
    }

    TEST_FUNCTION(testOllamaStreamHidesCall)
    {
        TEST_START;

        FakeOllama api;
        api.replies << ollamaStream({"<tool", "_call>{\"name\":\"pla", "ce\",\"arguments\":{}}</tool_call>"})
                    << ollamaStream({"{curly", " but no call}"})
                    << ollamaStream({"{\"name\":\"place\"}"})
                    << ollamaStream({"Plain ", "text"});
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        QJsonObject seen;
        protocol.setTools({}, placeHandler(&seen));

        // The call, then "{curly but no call}" as the answer to it.
        Outcome outcome = ask(protocol, "place it");
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_ASSERT(outcome.tools == QStringList{"place"});
        TEST_COMPARE(outcome.response, QString("{curly but no call}"));
        TEST_COMPARE(outcome.deltas.join(QString()), QString("{curly but no call}"));

        // A bare call, then a plain answer streamed piece by piece.
        outcome = ask(protocol, "again");
        TEST_ASSERT(outcome.tools == QStringList{"place"});
        TEST_COMPARE(outcome.response, QString("Plain text"));
        TEST_ASSERT(outcome.deltas == (QStringList{"Plain ", "text"}));
    }

    TEST_FUNCTION(testOpenAiStreamHidesCall)
    {
        TEST_START;

        FakeOpenAi api;
        api.enqueue(openAiStream({"```", "json\n{\"name\":\"place\",", "\"arguments\":{\"x\":1}}\n```"}));
        api.enqueue(openAiStream({"{curly", " but no call}"}));
        api.enqueue(openAiStream({"[not", " a call]"}));
        QtLLM::OpenAiProtocol protocol(api.baseUrl(), "");
        QJsonObject seen;
        protocol.setTools({}, placeHandler(&seen));

        Outcome outcome = ask(protocol, "place it");
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_ASSERT(outcome.tools == QStringList{"place"});
        TEST_COMPARE(seen["x"].toInt(), 1);
        TEST_COMPARE(outcome.response, QString("{curly but no call}"));
        TEST_COMPARE(outcome.deltas.join(QString()), QString("{curly but no call}"));

        outcome = ask(protocol, "again");
        TEST_COMPARE(outcome.response, QString("[not a call]"));
        TEST_COMPARE(outcome.deltas.join(QString()), QString("[not a call]"));
    }

    // A code answer is no call: with tools registered it still streams
    // piece by piece once the fence's language is known.
    TEST_FUNCTION(testCodeAnswerStreams)
    {
        TEST_START;

        FakeOpenAi api;
        api.enqueue(openAiStream({"```", "cpp\n", "int x;", "\n```"}));
        QtLLM::OpenAiProtocol protocol(api.baseUrl(), "");
        QJsonObject seen;
        protocol.setTools({}, placeHandler(&seen));

        const Outcome outcome = ask(protocol, "code please");
        TEST_ASSERT(outcome.errors.isEmpty());
        TEST_ASSERT(outcome.tools.isEmpty());
        TEST_COMPARE(outcome.response, QString("```cpp\nint x;\n```"));
        TEST_ASSERT(outcome.deltas == (QStringList{"```cpp\n", "int x;", "\n```"}));
    }

    // The pre-QL-35 rule hosted APIs keep: one bare call object, nothing else.
    TEST_FUNCTION(testBareOnlyMode)
    {
        TEST_START;

        const auto bare = [](const QString& text) {
            return QtLLM::ProtocolBase::parseTextToolCalls(text, known(), true);
        };
        const Calls calls = bare(" {\"name\":\"place\",\"parameters\":{\"x\":1}}\n");
        TEST_COMPARE(calls.size(), 1);
        TEST_COMPARE(calls[0].arguments["x"].toInt(), 1);
        TEST_COMPARE(bare("{\"name\":\"wire\",\"arguments\":\"{\\\"y\\\":2}\"}").size(), 1);

        TEST_ASSERT(bare("```json\n{\"name\":\"place\"}\n```").isEmpty());
        TEST_ASSERT(bare("```\n{\"name\":\"place\"}\n```").isEmpty());
        TEST_ASSERT(bare("[{\"name\":\"place\"}]").isEmpty());
        TEST_ASSERT(bare("<tool_call>{\"name\":\"place\"}</tool_call>").isEmpty());
        TEST_ASSERT(bare("{\"name\":\"unknown\"}").isEmpty());
        TEST_ASSERT(bare("Here: {\"name\":\"place\"}").isEmpty());

        for (const char* text : {"", " ", "{", " {\"na"}) {
            TEST_ASSERT(QtLLM::ProtocolBase::mayBeTextToolCall(QString::fromLatin1(text), true));
        }
        for (const char* text : {"`", "```", "```json\n{", "[", "<", "<tool_call>{", "Hello"}) {
            TEST_ASSERT(!QtLLM::ProtocolBase::mayBeTextToolCall(QString::fromLatin1(text), true));
        }
    }

    // The fake server cannot answer for api.openai.com, so the mode switch is
    // checked through the URL test that decides it; testBareOnlyMode covers
    // what the mode does.
    TEST_FUNCTION(testHostedOpenAiIsBareOnly)
    {
        TEST_START;

        TEST_ASSERT(QtLLM::OpenAiProtocol::bareTextToolCallsOnly("https://api.openai.com/v1"));
        TEST_ASSERT(QtLLM::OpenAiProtocol::bareTextToolCallsOnly("https://API.OpenAI.com/v1/"));
        TEST_ASSERT(!QtLLM::OpenAiProtocol::bareTextToolCallsOnly("http://localhost:1234/v1"));
        TEST_ASSERT(!QtLLM::OpenAiProtocol::bareTextToolCallsOnly("http://127.0.0.1:11434/v1"));
        TEST_ASSERT(!QtLLM::OpenAiProtocol::bareTextToolCallsOnly("https://api.openai.com.example.org/v1"));

        // The protocol stores what it was given (normalized) and decides from that.
        QtLLM::OpenAiProtocol hosted("https://api.openai.com/v1", "");
        TEST_ASSERT(QtLLM::OpenAiProtocol::bareTextToolCallsOnly(hosted.baseUrl()));
    }

};

TEST_INSTANTIATE(TST_TextToolCalls);
