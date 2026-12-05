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
        ADD_TEST(TST_TextToolCalls::testXmlCalls);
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

    TEST_FUNCTION(testXmlCalls)
    {
        TEST_START;

        // Prose, no opening <tool_call>, tail tag only.
        Calls calls = parse("Let me look that up.\n<function=place> <parameter=x> motor self-holding circuit </parameter> </function> </tool_call>");
        TEST_COMPARE(calls.size(), 1);
        TEST_COMPARE(calls[0].name, QString("place"));
        TEST_COMPARE(calls[0].arguments["x"].toString(), QString("motor self-holding circuit"));
        TEST_COMPARE(calls[0].prose, QString("Let me look that up."));

        // Typed values, two calls, tags around, closing tags missing at the end.
        calls = parse("<tool_call>\n<function=place>\n<parameter=n>\n3\n</parameter>\n<parameter=b>true</parameter>\n"
                      "<parameter=o>{\"a\":1}</parameter>\n</function>\n</tool_call>\n"
                      "<tool_call><function=wire><parameter=y>7");
        TEST_COMPARE(calls.size(), 2);
        TEST_COMPARE(calls[0].arguments["n"].toInt(), 3);
        TEST_ASSERT(calls[0].arguments["b"].toBool());
        TEST_COMPARE(calls[0].arguments["o"].toObject()["a"].toInt(), 1);
        TEST_COMPARE(calls[1].arguments["y"].toInt(), 7);

        // A string-typed parameter stays a string.
        const QJsonObject schema{{"function", QJsonObject{{"name", "place"}, {"parameters", QJsonObject{
            {"properties", QJsonObject{{"n", QJsonObject{{"type", "string"}}}}}}}}}};
        calls = QtLLM::ProtocolBase::parseTextToolCalls("<function=place><parameter=n>3</parameter></function>",
                                                        known(), false, {schema});
        TEST_COMPARE(calls.size(), 1);
        TEST_ASSERT(calls[0].arguments["n"].isString());

        // 1: multi-line values keep their content, only one newline each side goes.
        calls = parse("<function=place>\n<parameter=code>\n  int x;\n\n  return x;\n\n</parameter>\n</function>");
        TEST_COMPARE(calls.size(), 1);
        TEST_COMPARE(calls[0].arguments["code"].toString(), QString("  int x;\n\n  return x;\n"));

        // 2: prose after the call is no call, with or without closing tags.
        TEST_ASSERT(parse("<function=place><parameter=x>1</parameter></function> Done, hope that helps.").isEmpty());
        TEST_ASSERT(parse("<function=place><parameter=x>1</parameter> Done, hope that helps.").isEmpty());
        TEST_ASSERT(parse("<function=place><parameter=x>1</parameter></function></tool_call> Done.").isEmpty());

        // 4: a missing </function> ends at the next call.
        calls = parse("<function=place><parameter=x>1</parameter>\n<function=wire><parameter=y>2</parameter></function>");
        TEST_COMPARE(calls.size(), 2);
        TEST_COMPARE(calls[0].arguments["x"].toInt(), 1);
        TEST_ASSERT(!calls[0].arguments.contains("y"));
        TEST_COMPARE(calls[1].arguments["y"].toInt(), 2);

        // 5: string types given as an array or anyOf/oneOf stay strings.
        for (const QJsonObject& type : {QJsonObject{{"type", QJsonArray{"string", "null"}}},
                                        QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "string"}}}}},
                                        QJsonObject{{"oneOf", QJsonArray{QJsonObject{{"type", "null"}},
                                                                         QJsonObject{{"type", "string"}}}}}}) {
            const QJsonObject typed{{"function", QJsonObject{{"name", "place"}, {"parameters", QJsonObject{
                {"properties", QJsonObject{{"n", type}}}}}}}};
            calls = QtLLM::ProtocolBase::parseTextToolCalls("<function=place><parameter=n>3</parameter></function>",
                                                            known(), false, {typed});
            TEST_COMPARE(calls.size(), 1);
            TEST_ASSERT(calls[0].arguments["n"].isString());
        }

        TEST_ASSERT(parse("<function=unknown><parameter=x>1</parameter></function>").isEmpty());
        TEST_ASSERT(parse("Example:\n```xml\n<function=place><parameter=x>1</parameter></function>\n```").isEmpty());
        TEST_ASSERT(QtLLM::ProtocolBase::parseTextToolCalls(
            "<function=place><parameter=x>1</parameter></function>", known(), true).isEmpty());

        for (const char* text : {"<function", "<function=pl", "<tool_call>\n<function="})
            TEST_ASSERT(QtLLM::ProtocolBase::mayBeTextToolCall(QString::fromLatin1(text)));

        using QtLLM::ProtocolBase;
        const auto stream = [](const QString& text, int from = 0) {
            return ProtocolBase::streamableLength(text, false, known(), from);
        };
        TEST_COMPARE(stream("Sure.\n<function=place>"), 6);
        TEST_COMPARE(stream("Sure.\n<function=pl"), 6);
        TEST_COMPARE(stream("Sure.\n<func"), 6);
        TEST_COMPARE(stream("Sure.\n<tool_call>"), 6);
        TEST_COMPARE(stream("Sure."), 5);
        TEST_COMPARE(stream("<function=place>"), 0);
        // 3: a mention that cannot become a call releases the text.
        const QString mention = "Use <function=nope> or <tool_call>{ in text, then more.";
        TEST_COMPARE(stream(mention), int(mention.size()));
        TEST_COMPARE(stream("a <tool_call> and <function=place><parameter=x>1"), 18);
        TEST_COMPARE(stream("a <function=place><parameter=x>1</parameter></function> real prose after"),
                     int(QString("a <function=place><parameter=x>1</parameter></function> real prose after").size()));
        TEST_COMPARE(stream("Sure.\n<function=place>", 6), 6);
        TEST_COMPARE(stream("Sure.\nand more", 6), 14);
        TEST_COMPARE(ProtocolBase::streamableLength("Sure <function=x>", true), 17);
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
