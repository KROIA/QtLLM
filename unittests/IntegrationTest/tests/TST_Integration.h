#pragma once
#include <functional>

#include "UnitTest.h"
#include "QtLLM.h"
#include "ClaudeProtocol.h"
#include <QColor>
#include <QImage>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QString>
#include <iostream>


class TST_Integration : public UnitTest::Test
{
    TEST_CLASS(TST_Integration)
public:
    TST_Integration()
        : Test("TST_Integration")
    {
        ADD_TEST(TST_Integration::testEnvVarsPresent);
        ADD_TEST(TST_Integration::testSimpleTextResponse);
        ADD_TEST(TST_Integration::testToolUse);
        ADD_TEST(TST_Integration::testDeferredToolIsFoundAndCalled);
        ADD_TEST(TST_Integration::testServerCompaction);
#if QTLLM_HAS_SCRIPTING
        ADD_TEST(TST_Integration::testModelWritesAScript);
#endif
        ADD_TEST(TST_Integration::testPromptWithPicture);
        ADD_TEST(TST_Integration::testStrictBuiltinToolsAccepted);
        ADD_TEST(TST_Integration::testStrictAppToolAccepted);
    }

private:

    // Tests
    TEST_FUNCTION(testEnvVarsPresent)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));

        TEST_ASSERT_M(!apiKey.isEmpty(),  "ANTHROPIC_FOUNDRY_API_KEY env var must be set");
        TEST_ASSERT_M(!baseUrl.isEmpty(), "ANTHROPIC_FOUNDRY_BASE_URL env var must be set");
    }


    TEST_FUNCTION(testSimpleTextResponse)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));

        if (apiKey.isEmpty() || baseUrl.isEmpty())
        {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        // ANTHROPIC_FOUNDRY_BASE_URL is a base URL — append the messages endpoint path
        QString endpointUrl = baseUrl + "/v1/messages";

        QtLLM::Client client(apiKey, endpointUrl);
        client.setModel("claude-sonnet-5-5");
        client.setMaxTokens(512);
        client.setSystemPrompt("Reply with exactly one short sentence.");

        QEventLoop loop;
        QString receivedText;
        bool gotError = false;
        QString errorMsg;

        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& text) {
            receivedText = text;
            loop.quit();
        });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& msg) {
            gotError = true;
            errorMsg = msg;
            loop.quit();
        });

        // Timeout after 30 seconds to avoid hanging indefinitely
        QTimer::singleShot(30000, &loop, &QEventLoop::quit);

        client.sendPrompt("Say hello.");
        loop.exec();

        TEST_ASSERT_M(!gotError, ("API error: " + errorMsg).toStdString().c_str());
        TEST_ASSERT_M(!receivedText.isEmpty(), "Expected non-empty response text");
        std::cout << "  Response: " << receivedText.toStdString() << "\n";
    }


    // A deferred tool is not in the request; a real model has to look for it
    // with find_tools and run it through call_tool.
    TEST_FUNCTION(testDeferredToolIsFoundAndCalled)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));
        if (apiKey.isEmpty() || baseUrl.isEmpty()) {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        QtLLM::Client client(apiKey, baseUrl + "/v1/messages");
        client.setModel("claude-sonnet-5-5");
        client.setMaxTokens(512);
        client.setSystemPrompt("You are an assistant inside a desktop application. Answer in one short sentence.");

        QtLLM::Tool report;
        report.setName("warehouse_stock_report")
              .setGroup("Warehouse")
              .setDescription("Returns how many units of an article are in stock.")
              .addParameter("article", "string", "Article name.", true);
        QString asked;
        client.registerTool(report, [&](const QJsonObject& input) {
            asked = input["article"].toString();
            return QtLLM::toolOk({{"article", asked}, {"units", 1234}});
        });
        client.setToolGroupDeferred("Warehouse", true);

        QStringList invoked;
        QObject::connect(&client, &QtLLM::Client::toolInvoked,
                         [&](const QString& name, const QJsonObject&) { invoked.append(name); });
        QEventLoop loop;
        QString text, error;
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& t) { text = t; loop.quit(); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& m) { error = m; loop.quit(); });
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        client.sendPrompt("How many hinges do we have in stock?");
        loop.exec();

        TEST_ASSERT_M(error.isEmpty(), ("error: " + error).toStdString().c_str());
        std::cout << "  Tools used: " << invoked.join(", ").toStdString() << "\n";
        std::cout << "  Response: " << text.toStdString() << "\n";
        TEST_ASSERT(invoked.contains("find_tools"));
        TEST_ASSERT(invoked.contains("call_tool"));
        TEST_ASSERT(asked.contains("hinge", Qt::CaseInsensitive));
        TEST_ASSERT(text.contains("1234") || text.contains("1,234"));
    }

    // Server-side compaction (QL-22): the history becomes one compaction block,
    // and the conversation still knows what was said before it.
    TEST_FUNCTION(testServerCompaction)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));
        if (apiKey.isEmpty() || baseUrl.isEmpty()) {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        QtLLM::Client client(apiKey, baseUrl + "/v1/messages");
        client.setModel("claude-sonnet-5-5");
        client.setMaxTokens(256);   // the compaction request raises its own cap
        client.setSystemPrompt("Answer in one short sentence.");

        QtLLM::UsageStats stats;
        QObject::connect(&client, &QtLLM::Client::statsUpdated,
                         [&](const QtLLM::UsageStats& s) { stats = s; });
        auto ask = [&](const QString& prompt, QString& error) {
            QEventLoop loop;
            QString text;
            auto c1 = QObject::connect(&client, &QtLLM::Client::responseReady,
                                       [&](const QString& t) { text = t; loop.quit(); });
            auto c2 = QObject::connect(&client, &QtLLM::Client::errorOccurred,
                                       [&](const QString& m) { error = m; loop.quit(); });
            QTimer::singleShot(60000, &loop, &QEventLoop::quit);
            client.sendPrompt(prompt);
            loop.exec();
            QObject::disconnect(c1);
            QObject::disconnect(c2);
            return text;
        };

        QString error;
        ask("Remember the code word PELICAN-42 for later. Just confirm.", error);
        TEST_ASSERT_M(error.isEmpty(), ("turn 1: " + error).toStdString().c_str());
        ask("What is the capital of France?", error);
        TEST_ASSERT_M(error.isEmpty(), ("turn 2: " + error).toStdString().c_str());

        QEventLoop loop;
        bool finished = false;
        int before = 0, after = 0;
        QString failure;
        QObject::connect(&client, &QtLLM::Client::compactionFinished, [&](int b, int a) {
            finished = true; before = b; after = a; loop.quit();
        });
        QObject::connect(&client, &QtLLM::Client::compactionFailed,
                         [&](const QString& m) { failure = m; loop.quit(); });
        QTimer::singleShot(120000, &loop, &QEventLoop::quit);
        TEST_ASSERT(client.compactConversation());
        loop.exec();

        TEST_ASSERT_M(failure.isEmpty(), ("compaction failed: " + failure).toStdString().c_str());
        TEST_ASSERT(finished);
        std::cout << "  Compaction: " << before << " -> " << after << " tokens, usage in="
                  << stats.inputTokens << " out=" << stats.outputTokens << "\n";
        // The protocol is the client's child; no public accessor needed.
        auto* claude = client.findChild<QtLLM::ClaudeProtocol*>();
        TEST_ASSERT_NOT_NULL(claude);
        TEST_ASSERT(claude && claude->compactedOnServer());

        const QJsonArray messages = client.exportConversation()["messages"].toArray();
        const QJsonObject block = messages.at(0).toObject().value("content").toArray().at(0).toObject();
        TEST_COMPARE(block.value("type").toString(), QString("compaction"));
        TEST_ASSERT(!block.value("content").toString().trimmed().isEmpty());
        TEST_ASSERT(!block.value("signature").toString().isEmpty());
        std::cout << "  Summary: " << block.value("content").toString().left(200).toStdString() << "\n";

        const QString text = ask("What was the code word I gave you at the start?", error);
        TEST_ASSERT_M(error.isEmpty(), ("after compaction: " + error).toStdString().c_str());
        std::cout << "  Response: " << text.toStdString() << " (in=" << stats.inputTokens
                  << " out=" << stats.outputTokens << ")\n";
        TEST_ASSERT(text.contains("PELICAN-42", Qt::CaseInsensitive));
    }

#if QTLLM_HAS_SCRIPTING
    // "Do this for every article": the model looks up the methods, writes one
    // script and gets one result back - instead of a tool call per article.
    TEST_FUNCTION(testModelWritesAScript)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));
        if (apiKey.isEmpty() || baseUrl.isEmpty()) {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        QtLLM::Client client(apiKey, baseUrl + "/v1/messages");
        client.setModel("claude-sonnet-5-5");
        client.setMaxTokens(1024);
        client.setSystemPrompt("You are an assistant inside a warehouse application. Answer in one short sentence.");

        // 40 articles; every third one is low on stock.
        QMap<QString, int> stock;
        int expectedLow = 0;
        for (int i = 1; i <= 40; ++i) {
            const int units = i % 3 == 0 ? 10 + i : 200 + i;
            expectedLow += units < 50 ? 1 : 0;
            stock.insert(QString("article-%1").arg(i, 2, 10, QChar('0')), units);
        }
        const QMap<QString, int> before = stock;

        QtLLM::Scripting scripting(&client);
        QtLLM::ScriptMethod list("stock.list");
        list.setDescription("The names of all articles.").setReadOnly(true)
            .setReturns("array", "Article names", QJsonArray{"article-01"});
        scripting.registerMethod(list, [&](const QJsonObject&) -> QJsonValue {
            return QJsonArray::fromStringList(stock.keys());
        });
        QtLLM::ScriptMethod get("stock.get");
        get.setDescription("One article with its units in stock.").setReadOnly(true)
           .addParameter("name", "string", "Article name")
           .setReturns("object", "The article", QJsonObject{{"name", "article-01"}, {"units", 120}});
        scripting.registerMethod(get, [&](const QJsonObject& args) -> QJsonValue {
            const QString name = args["name"].toString();
            if (!stock.contains(name))
                throw QtLLM::ScriptError("no article '" + name + "'");
            return QJsonObject{{"name", name}, {"units", stock.value(name)}};
        });
        QtLLM::ScriptMethod setUnits("stock.setUnits");
        setUnits.setDescription("Sets the units in stock of an article.")
                .addParameter("name", "string", "Article name")
                .addParameter("units", "integer", "The new number of units");
        scripting.registerMethod(setUnits, [&](const QJsonObject& args) -> QJsonValue {
            const QString name = args["name"].toString();
            if (!stock.contains(name))
                throw QtLLM::ScriptError("no article '" + name + "'");
            stock[name] = args["units"].toInt();
            return QJsonValue();
        });

        QStringList invoked;
        QList<QJsonObject> scriptResults;
        QObject::connect(&client, &QtLLM::Client::toolInvoked,
                         [&](const QString& name, const QJsonObject&) { invoked.append(name); });
        QObject::connect(&client, &QtLLM::Client::toolCompleted,
                         [&](const QString& name, const QJsonObject& result) {
            if (name == "run_script")
                scriptResults.append(result);
        });
        QEventLoop loop;
        QString text, error;
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& t) { text = t; loop.quit(); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& m) { error = m; loop.quit(); });
        QTimer::singleShot(120000, &loop, &QEventLoop::quit);
        client.sendPrompt("Add 100 units to every article that has fewer than 50 units in stock, "
                          "and tell me how many articles you changed.");
        loop.exec();

        TEST_ASSERT_M(error.isEmpty(), ("error: " + error).toStdString().c_str());
        std::cout << "  Tools used: " << invoked.join(", ").toStdString() << "\n";
        for (const QJsonObject& result : scriptResults) {
            std::cout << "  Script result: "
                      << QJsonDocument(result).toJson(QJsonDocument::Compact).left(300).toStdString() << "\n";
        }
        std::cout << "  Response: " << text.toStdString() << "\n";

        TEST_ASSERT(invoked.contains("run_script"));
        // A handful of tool calls for forty articles, not eighty.
        TEST_ASSERT(invoked.size() <= 8);
        int wrong = 0;
        for (auto it = before.constBegin(); it != before.constEnd(); ++it) {
            const int expected = it.value() < 50 ? it.value() + 100 : it.value();
            wrong += stock.value(it.key()) == expected ? 0 : 1;
        }
        TEST_COMPARE(wrong, 0);
        TEST_ASSERT(text.contains(QString::number(expectedLow)));
    }
#endif

    // A picture attached to a prompt reaches the model as a picture.
    TEST_FUNCTION(testPromptWithPicture)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));
        if (apiKey.isEmpty() || baseUrl.isEmpty()) {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        QtLLM::Client client(apiKey, baseUrl + "/v1/messages");
        client.setModel("claude-sonnet-5-5");
        client.setMaxTokens(256);

        QImage picture(96, 96, QImage::Format_RGB32);
        picture.fill(QColor(0, 160, 0));

        QEventLoop loop;
        QString text, error;
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& t) { text = t; loop.quit(); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& m) { error = m; loop.quit(); });
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        client.sendPrompt("Which single colour fills this picture? Answer with one word.", {picture});
        loop.exec();

        TEST_ASSERT_M(error.isEmpty(), ("error: " + error).toStdString().c_str());
        std::cout << "  Response: " << text.toStdString() << "\n";
        TEST_ASSERT(text.contains("green", Qt::CaseInsensitive));
    }

    TEST_FUNCTION(testToolUse)
    {
        TEST_START;

        QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));

        if (apiKey.isEmpty() || baseUrl.isEmpty())
        {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        // ANTHROPIC_FOUNDRY_BASE_URL is a base URL — append the messages endpoint path
        QString endpointUrl = baseUrl + "/v1/messages";

        QtLLM::Client client(apiKey, endpointUrl);
        client.setModel("claude-sonnet-5-5");
        client.setMaxTokens(512);

        QJsonObject paramSchema;
        paramSchema["type"] = "object";
        paramSchema["properties"] = QJsonObject{
            {"a", QJsonObject{{"type", "number"}}},
            {"b", QJsonObject{{"type", "number"}}}
        };
        paramSchema["required"] = QJsonArray{"a", "b"};

        bool toolWasCalled = false;

        client.registerTool(
            "add",
            "Adds two numbers.",
            paramSchema,
            [](const QJsonObject& args) {
                return QJsonObject{{"result", args["a"].toDouble() + args["b"].toDouble()}};
            }
        );

        QObject::connect(&client, &QtLLM::Client::toolInvoked, [&](const QString&, const QJsonObject&) {
            toolWasCalled = true;
        });

        QEventLoop loop;
        QString receivedText;
        bool gotError = false;
        QString errorMsg;

        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& text) {
            receivedText = text;
            loop.quit();
        });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& msg) {
            gotError = true;
            errorMsg = msg;
            loop.quit();
        });

        // Timeout after 30 seconds to avoid hanging indefinitely
        QTimer::singleShot(30000, &loop, &QEventLoop::quit);

        client.sendPrompt("What is 7 plus 8? Use the add tool.");
        loop.exec();

        TEST_ASSERT_M(!gotError, ("API error: " + errorMsg).toStdString().c_str());
        TEST_ASSERT_M(toolWasCalled, "Expected the add tool to be called");
        TEST_ASSERT_M(!receivedText.isEmpty(), "Expected non-empty final response");
        std::cout << "  Tool was invoked: " << (toolWasCalled ? "yes" : "no") << "\n";
        std::cout << "  Response: " << receivedText.toStdString() << "\n";
    }

    // Sends tools with "strict": true in one cheap request. Returns the API
    // error message, empty when the request was accepted.
    static QString sendWithStrictTools(const QList<QtLLM::Tool>& tools)
    {
        const QString apiKey  = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY"));
        const QString baseUrl = QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL"));

        QtLLM::Client client(apiKey, baseUrl + "/v1/messages");
        client.setMaxTokens(64);
        client.setSystemPrompt("Reply with the single word OK. Do not use any tool.");
        for (QtLLM::Tool tool : tools) {
            tool.setStrict(true);
            client.registerTool(tool, [](const QJsonObject&) { return QtLLM::toolOk(); });
        }

        QEventLoop loop;
        QString text, error;
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& t) { text = t; loop.quit(); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& m) { error = m; loop.quit(); });
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        client.sendPrompt("Say OK.");
        loop.exec();

        if (!error.isEmpty()) {
            std::cout << "  Strict request rejected: " << error.toStdString() << "\n";
            for (const QtLLM::Tool& tool : tools) {
                QtLLM::Tool strict = tool;
                std::cout << "  Sent " << tool.name().toStdString() << ": "
                          << QJsonDocument(strict.setStrict(true).toApiObject()["input_schema"].toObject())
                                 .toJson(QJsonDocument::Compact).toStdString() << "\n";
            }
        } else {
            std::cout << "  Response: " << text.toStdString() << "\n";
        }
        return error;
    }

    // QL-27: every built-in tool, sent with strict mode, must be accepted.
    TEST_FUNCTION(testStrictBuiltinToolsAccepted)
    {
        TEST_START;

        if (qgetenv("ANTHROPIC_FOUNDRY_API_KEY").isEmpty() || qgetenv("ANTHROPIC_FOUNDRY_BASE_URL").isEmpty()) {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        QtLLM::Client source(QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_API_KEY")),
                             QString::fromUtf8(qgetenv("ANTHROPIC_FOUNDRY_BASE_URL")) + "/v1/messages");
        QtLLM::BuiltinTools::registerTools(&source, QtLLM::BuiltinTools::allTools());

        QList<QtLLM::Tool> tools;
        for (const QtLLM::Tool& tool : source.registeredTools()) {
            if (tool.name() != QtLLM::InterviewTool::name()) {
                tools.append(tool);
                continue;
            }
            // Registered through the raw-schema overload, so its Tool carries
            // no parameters; rebuild it from the schema to send it strict.
            QtLLM::Tool interview;
            interview.setName(tool.name()).setDescription(tool.description());
            const QJsonObject schema = QtLLM::InterviewTool::parameterSchema();
            const QJsonObject props = schema["properties"].toObject();
            for (auto it = props.begin(); it != props.end(); ++it)
                interview.addRawParameter(it.key(), it.value().toObject(),
                                          schema["required"].toArray().contains(it.key()));
            tools.append(interview);
        }
        std::cout << "  Built-in tools: " << tools.size() << "\n";

        // The API allows at most 16 union-typed (nullable) parameters per
        // request across all strict tools, so send them in batches under it.
        std::function<int(const QJsonValue&)> unions = [&](const QJsonValue& v) {
            int n = 0;
            const QJsonObject o = v.toObject();
            if (o.value("type").isArray() || o.contains("anyOf"))
                ++n;
            for (auto it = o.begin(); it != o.end(); ++it) {
                if (it.value().isObject())
                    n += unions(it.value());
                for (const QJsonValue& e : it.value().toArray())
                    n += unions(e);
            }
            return n;
        };
        QList<QList<QtLLM::Tool>> batches{{}};
        int inBatch = 0;
        for (const QtLLM::Tool& tool : tools) {
            QtLLM::Tool strict = tool;
            const int n = unions(strict.setStrict(true).toApiObject()["input_schema"]);
            TEST_ASSERT_M(n <= 16, (tool.name() + " alone has more than 16 nullable parameters").toStdString().c_str());
            if (inBatch + n > 16) {
                batches.append(QList<QtLLM::Tool>());
                inBatch = 0;
            }
            batches.last().append(tool);
            inBatch += n;
        }
        std::cout << "  Batches: " << batches.size() << "\n";

        for (const QList<QtLLM::Tool>& batch : batches) {
            const QString error = sendWithStrictTools(batch);
            TEST_ASSERT_M(error.isEmpty(), ("strict built-in tools rejected: " + error).toStdString().c_str());
        }
    }

    // QL-27: one app tool using every schema feature Tool offers.
    TEST_FUNCTION(testStrictAppToolAccepted)
    {
        TEST_START;

        if (qgetenv("ANTHROPIC_FOUNDRY_API_KEY").isEmpty() || qgetenv("ANTHROPIC_FOUNDRY_BASE_URL").isEmpty()) {
            std::cout << "  Skipping: env var not set\n";
            return;
        }

        QtLLM::Tool address;
        address.addParameter("street", "string", "Street and number.", true)
               .addParameter("zip", "string", "Postal code.")
               .addEnumParameter("country", {"CH", "DE", "AT"}, "Country code.", true);

        QtLLM::Tool line;
        line.addParameter("article", "string", "Article name.", true)
            .addParameter("units", "integer", "Units.", true);

        QtLLM::Tool order;
        order.setName("create_order")
             .setDescription("Creates a customer order.")
             .addParameter("customer", "string", "Customer name.", true)
             .addParameter("channel", "string", "Sales channel.", false, {"web", "phone"})
             .addEnumParameter("priority", {"low", "normal", "high"}, "Priority.", true)
             .addEnumParameter("carrier", {"post", "dhl"}, "Carrier.")
             .addParameter("discount", "number", "Discount in percent.", true)
             .setRange("discount", 0, 50)
             .addParameter("copies", "integer", "Printed copies.")
             .setRange("copies", 1, 5)
             .setDefault("copies", 1)
             .addParameter("gift", "boolean", "Gift wrapping.")
             .addArrayParameter("tags", "string", "Free tags.")
             .addArrayParameter("lines", line.parameterSchema(), "Order lines.", true)
             .addObjectParameter("shipTo", address, "Delivery address.", true)
             .addObjectParameter("billTo", address, "Billing address, when it differs.")
             .addRawParameter("deliveryDate",
                              QJsonObject{{"type", "string"}, {"format", "date"},
                                          {"description", "Requested delivery date."}})
             .addExample(QJsonObject{{"customer", "ACME"}, {"priority", "normal"}});

        const QString error = sendWithStrictTools({order});
        TEST_ASSERT_M(error.isEmpty(), ("strict app tool rejected: " + error).toStdString().c_str());
    }

};

TEST_INSTANTIATE(TST_Integration);
