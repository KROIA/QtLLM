#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QImage>
#include <QPainter>
#include <QJsonObject>
#include <QString>
#include <iostream>


// Provider::OpenAI against the real api.openai.com (QL-28). Needs OPENAI_API_KEY;
// skipped without it. Few, small requests on cheap models.
class TST_OpenAiIntegration : public UnitTest::Test
{
    TEST_CLASS(TST_OpenAiIntegration)
public:
    TST_OpenAiIntegration()
        : Test("TST_OpenAiIntegration")
    {
        ADD_TEST(TST_OpenAiIntegration::testPlainTextWithUsage);
        ADD_TEST(TST_OpenAiIntegration::testStreamingWithUsage);
        ADD_TEST(TST_OpenAiIntegration::testToolRoundTrip);
        ADD_TEST(TST_OpenAiIntegration::testPromptPicture);
        ADD_TEST(TST_OpenAiIntegration::testReasoningModelWithEffort);
    }

private:

    static const char* baseUrl() { return "https://api.openai.com/v1"; }

    // The key goes straight into the Client - never printed.
    static QString apiKeyOrSkip()
    {
        const QString key = QString::fromUtf8(qgetenv("OPENAI_API_KEY"));
        if (key.isEmpty())
            std::cout << "  Skipping: OPENAI_API_KEY not set\n";
        return key;
    }

    struct Result
    {
        QString text;
        QString error;
        int deltas = 0;
    };

    static Result run(QtLLM::Client& client, const QString& prompt, const QList<QImage>& images = {})
    {
        Result r;
        QEventLoop loop;
        QObject::connect(&client, &QtLLM::Client::responseDelta, &loop, [&](const QString&) { ++r.deltas; });
        QObject::connect(&client, &QtLLM::Client::responseReady, &loop, [&](const QString& t) { r.text = t; loop.quit(); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, &loop, [&](const QString& m) { r.error = m; loop.quit(); });
        QTimer::singleShot(90000, &loop, [&]() { r.error = "timeout after 90 s"; loop.quit(); });
        if (images.isEmpty())
            client.sendPrompt(prompt);
        else
            client.sendPrompt(prompt, images);
        loop.exec();
        // The error text holds the API's message, so the rejected field is visible in the log.
        if (!r.error.isEmpty())
            std::cout << "  API error: " << r.error.toStdString() << "\n";
        return r;
    }

    static void printUsage(const QtLLM::Client& client)
    {
        const QtLLM::UsageStats s = client.usageStats();
        std::cout << "  Model: " << client.model().toStdString()
                  << ", in: " << s.inputTokens << ", out: " << s.outputTokens
                  << ", context: " << s.contextTokens << ", tool calls: " << s.toolCalls
                  << ", session cost USD: " << s.sessionCostUsd << "\n";
    }


    // Tests
    TEST_FUNCTION(testPlainTextWithUsage)
    {
        TEST_START;

        const QString key = apiKeyOrSkip();
        if (key.isEmpty())
            return;

        QtLLM::Client client(QtLLM::Provider::OpenAI, baseUrl(), key);
        client.setModel("gpt-4o-mini");
        client.setMaxTokens(32);
        client.setStreamingEnabled(false);

        const Result r = run(client, "Reply with exactly the word: pineapple");
        std::cout << "  Response: " << r.text.toStdString() << "\n";
        printUsage(client);

        TEST_ASSERT_M(r.error.isEmpty(), ("error: " + r.error).toStdString().c_str());
        TEST_ASSERT(r.text.contains("pineapple", Qt::CaseInsensitive));
        TEST_COMPARE(r.deltas, 0);
        const QtLLM::UsageStats s = client.usageStats();
        TEST_ASSERT(s.inputTokens > 0);
        TEST_ASSERT(s.outputTokens > 0);
        TEST_ASSERT(s.contextTokens > 0);
        TEST_COMPARE(s.sessionTurnCount, 1);
        // Cost needs the online pricing table (no built-in OpenAI prices).
        if (QtLLM::PricingRegistry::instance().pricingFor(client.model()).isValid()) {
            TEST_ASSERT(s.sessionCostUsd > 0.0);
        } else
            std::cout << "  No pricing known for " << client.model().toStdString() << " - cost not checked\n";
    }


    // stream_options.include_usage: the usage arrives in the last chunk.
    TEST_FUNCTION(testStreamingWithUsage)
    {
        TEST_START;

        const QString key = apiKeyOrSkip();
        if (key.isEmpty())
            return;

        QtLLM::Client client(QtLLM::Provider::OpenAI, baseUrl(), key);
        client.setModel("gpt-4o-mini");
        client.setMaxTokens(64);
        client.setStreamingEnabled(true);

        QString streamed;
        QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString& d) { streamed += d; });
        const Result r = run(client, "Count from 1 to 10, separated by spaces, nothing else.");
        std::cout << "  Deltas: " << r.deltas << ", response: " << r.text.toStdString() << "\n";
        printUsage(client);

        TEST_ASSERT_M(r.error.isEmpty(), ("error: " + r.error).toStdString().c_str());
        TEST_ASSERT(r.deltas > 1);
        TEST_COMPARE(streamed, r.text);
        TEST_ASSERT(r.text.contains("10"));
        TEST_ASSERT(client.usageStats().inputTokens > 0);
        TEST_ASSERT(client.usageStats().outputTokens > 0);
    }


    TEST_FUNCTION(testToolRoundTrip)
    {
        TEST_START;

        const QString key = apiKeyOrSkip();
        if (key.isEmpty())
            return;

        QtLLM::Client client(QtLLM::Provider::OpenAI, baseUrl(), key);
        client.setModel("gpt-4o-mini");
        client.setMaxTokens(128);
        // parallel_tool_calls=false goes into the request with tools.
        client.setParallelToolCalls(false);
        client.setSystemPrompt("Use the tools you are given. Answer in one short sentence.");

        QtLLM::Tool tool;
        tool.setName("get_secret_code")
            .setDescription("Returns the secret code of a vault.")
            .addParameter("vault", "string", "Name of the vault", true);
        QString vaultArg;
        int calls = 0;
        client.registerTool(tool, [&](const QJsonObject& input) {
            ++calls;
            vaultArg = input["vault"].toString();
            return QtLLM::toolOk({{"code", "KIWI-42"}});
        });

        const Result r = run(client, "Get the secret code of the vault named \"blue\" and tell me what it is.");
        std::cout << "  Tool calls: " << calls << ", vault: " << vaultArg.toStdString()
                  << ", deltas: " << r.deltas << "\n";
        std::cout << "  Response: " << r.text.toStdString() << "\n";
        printUsage(client);

        TEST_ASSERT_M(r.error.isEmpty(), ("error: " + r.error).toStdString().c_str());
        TEST_COMPARE(calls, 1);
        TEST_ASSERT(vaultArg.contains("blue", Qt::CaseInsensitive));
        TEST_ASSERT(r.text.contains("KIWI-42"));
        TEST_COMPARE(client.usageStats().toolCalls, 1);
    }


    TEST_FUNCTION(testPromptPicture)
    {
        TEST_START;

        const QString key = apiKeyOrSkip();
        if (key.isEmpty())
            return;

        QtLLM::Client client(QtLLM::Provider::OpenAI, baseUrl(), key);
        client.setModel("gpt-4o-mini");
        client.setMaxTokens(16);
        TEST_ASSERT(client.supportsImageInput());

        QImage picture(64, 64, QImage::Format_RGB32);
        picture.fill(Qt::white);
        QPainter painter(&picture);
        painter.fillRect(8, 8, 48, 48, QColor(220, 0, 0));
        painter.end();

        const Result r = run(client, "What colour is the square in this picture? Answer with one word.", {picture});
        std::cout << "  Response: " << r.text.toStdString() << "\n";
        printUsage(client);

        TEST_ASSERT_M(r.error.isEmpty(), ("error: " + r.error).toStdString().c_str());
        TEST_ASSERT(r.text.contains("red", Qt::CaseInsensitive));
    }


    // A reasoning model: rejects max_tokens (the protocol must switch to
    // max_completion_tokens) and takes reasoning_effort. Non-streaming because
    // some reasoning models stream only for verified organizations.
    TEST_FUNCTION(testReasoningModelWithEffort)
    {
        TEST_START;

        const QString key = apiKeyOrSkip();
        if (key.isEmpty())
            return;

        QtLLM::Client client(QtLLM::Provider::OpenAI, baseUrl(), key);
        client.setModel("gpt-5-nano");
        // Reasoning tokens count against this limit too.
        client.setMaxTokens(2000);
        client.setStreamingEnabled(false);
        client.setEffort(QtLLM::Effort::Low);

        const Result r = run(client, "What is 6 times 7? Answer with the number only.");
        std::cout << "  Response: " << r.text.toStdString() << "\n";
        printUsage(client);

        TEST_ASSERT_M(r.error.isEmpty(), ("error: " + r.error).toStdString().c_str());
        TEST_ASSERT(r.text.contains("42"));
        TEST_ASSERT(client.usageStats().outputTokens > 0);
    }
};

TEST_INSTANTIATE(TST_OpenAiIntegration);
