#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "ClaudeCodeProtocol.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHostAddress>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrl>
#include <QTimer>

// The Claude Code provider driven by a scripted stand-in for the `claude`
// CLI, selected through setExecutablePath() / QTLLM_CLAUDE_EXECUTABLE.
class TST_ClaudeCodeFakeExe : public UnitTest::Test
{
    TEST_CLASS(TST_ClaudeCodeFakeExe)
public:
    TST_ClaudeCodeFakeExe()
        : Test("TST_ClaudeCodeFakeExe")
    {
        ADD_TEST(TST_ClaudeCodeFakeExe::testResolutionOrder);
        ADD_TEST(TST_ClaudeCodeFakeExe::testAuthStatus);
        ADD_TEST(TST_ClaudeCodeFakeExe::testTurn);
        ADD_TEST(TST_ClaudeCodeFakeExe::testToolCallSocketClosedWhileRunning);
        ADD_TEST(TST_ClaudeCodeFakeExe::testConsentLearnsCallAbandoned);
    }

private:

    // Process-wide state the tests change, restored even when a TEST_ASSERT
    // leaves the function early.
    struct StateGuard
    {
        QByteArray env = qgetenv("QTLLM_CLAUDE_EXECUTABLE");
        ~StateGuard()
        {
            QtLLM::ClaudeCodeProtocol::setExecutablePath(QString());
            QtLLM::ClaudeCodeProtocol::setMcpToolTimeout(0);
            QtLLM::setDataDirectory(QString());
            if (env.isNull())
                qunsetenv("QTLLM_CLAUDE_EXECUTABLE");
            else
                qputenv("QTLLM_CLAUDE_EXECUTABLE", env);
        }
    };

    static QString writeFakeCli(const QTemporaryDir& dir)
    {
        const QByteArray auth   = R"({"loggedIn":true,"subscriptionType":"max"})";
        const QByteArray init   = R"({"type":"system","subtype":"init","session_id":"fake-session"})";
        const QByteArray delta  = R"({"type":"stream_event","parent_tool_use_id":null,"event":{"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Hello from fake"}}})";
        const QByteArray result = R"({"type":"result","subtype":"success","is_error":false,"result":"Hello from fake","session_id":"fake-session","usage":{"input_tokens":3,"output_tokens":4},"modelUsage":{"claude-haiku-4-5-20251001":{"inputTokens":1,"outputTokens":1},"claude-sonnet-4-5-20250929":{"inputTokens":2,"outputTokens":3}}})";
#ifdef Q_OS_WIN
        // A batch file, like the claude.cmd shim an npm install puts on PATH.
        const QString path = dir.filePath(QStringLiteral("claude.cmd"));
        const QByteArray script = "@echo off\r\n"
                                  "if \"%1\"==\"auth\" (\r\n"
                                  "echo " + auth + "\r\n"
                                  "exit /b 0\r\n"
                                  ")\r\n"
                                  ">\"%~dp0mcp_timeout.txt\" echo %MCP_TOOL_TIMEOUT%\r\n"
                                  "echo " + init + "\r\n"
                                  "echo " + delta + "\r\n"
                                  "echo " + result + "\r\n";
#else
        const QString path = dir.filePath(QStringLiteral("claude"));
        const QByteArray script = "#!/bin/sh\n"
                                  "if [ \"$1\" = \"auth\" ]; then echo '" + auth + "'; exit 0; fi\n"
                                  "echo \"$MCP_TOOL_TIMEOUT\" > \"$(dirname \"$0\")/mcp_timeout.txt\"\n"
                                  "echo '" + init + "'\n"
                                  "echo '" + delta + "'\n"
                                  "echo '" + result + "'\n";
#endif
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(script) != script.size())
            return QString();
        file.close();
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        return path;
    }

    TEST_FUNCTION(testResolutionOrder)
    {
        TEST_START;

        StateGuard guard;
        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString fake = writeFakeCli(tmp);
        TEST_ASSERT(!fake.isEmpty());
        const QString other = tmp.filePath(QStringLiteral("other.cmd"));
        TEST_ASSERT(QFile(fake).copy(other));

        qputenv("QTLLM_CLAUDE_EXECUTABLE", QFile::encodeName(other));
        QtLLM::ClaudeCodeProtocol::setExecutablePath(QString());
        TEST_COMPARE(QDir::cleanPath(QtLLM::ClaudeCodeProtocol::findExecutable()), QDir::cleanPath(other));

        QtLLM::ClaudeCodeProtocol::setExecutablePath(fake);
        TEST_COMPARE(QtLLM::ClaudeCodeProtocol::executablePath(), fake);
        TEST_COMPARE(QDir::cleanPath(QtLLM::ClaudeCodeProtocol::findExecutable()), QDir::cleanPath(fake));

        // An explicit path that is wrong must not silently fall back to PATH.
        QtLLM::ClaudeCodeProtocol::setExecutablePath(tmp.filePath(QStringLiteral("missing")));
        TEST_ASSERT(QtLLM::ClaudeCodeProtocol::findExecutable().isEmpty());

        // Without an extension: on Windows PATHEXT finds claude.cmd.
        QtLLM::ClaudeCodeProtocol::setExecutablePath(tmp.filePath(QStringLiteral("claude")));
        TEST_COMPARE(QDir::cleanPath(QtLLM::ClaudeCodeProtocol::findExecutable()), QDir::cleanPath(fake));

#ifndef Q_OS_WIN
        // A file without the exec bit is not an executable.
        const QString plain = tmp.filePath(QStringLiteral("plain"));
        QFile plainFile(plain);
        TEST_ASSERT(plainFile.open(QIODevice::WriteOnly));
        plainFile.close();
        plainFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QtLLM::ClaudeCodeProtocol::setExecutablePath(plain);
        TEST_ASSERT(QtLLM::ClaudeCodeProtocol::findExecutable().isEmpty());
#endif
    }

    TEST_FUNCTION(testAuthStatus)
    {
        TEST_START;

        StateGuard guard;
        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::ClaudeCodeProtocol::setExecutablePath(writeFakeCli(tmp));

        QJsonObject status;
        bool called = false;
        QEventLoop loop;
        QObject context;
        QtLLM::ClaudeCodeProtocol::queryAuthStatus(&context, [&](const QJsonObject& s) {
            status = s;
            called = true;
            loop.quit();
        });
        QTimer::singleShot(15000, &loop, &QEventLoop::quit);
        loop.exec();

        TEST_ASSERT(called);
        TEST_ASSERT(status["loggedIn"].toBool());
        TEST_COMPARE(status["subscriptionType"].toString(), QString("max"));
    }

    TEST_FUNCTION(testTurn)
    {
        TEST_START;

        StateGuard guard;
        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::setDataDirectory(tmp.filePath(QStringLiteral("data")));
        QtLLM::ClaudeCodeProtocol::setExecutablePath(writeFakeCli(tmp));
        QtLLM::ClaudeCodeProtocol::setMcpToolTimeout(600000);

        QString text;
        QString error;
        QtLLM::UsageStats stats;
        {
            QtLLM::Client client(QtLLM::Provider::ClaudeCode, QString());
            QObject::connect(&client, &QtLLM::Client::statsUpdated,
                             [&](const QtLLM::UsageStats& s) { stats = s; });
            QEventLoop loop;
            QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& t) {
                text = t;
                loop.quit();
            });
            QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& m) {
                error = m;
                loop.quit();
            });
            QTimer::singleShot(15000, &loop, &QEventLoop::quit);
            client.sendPrompt(QStringLiteral("Say hello"));
            loop.exec();
        }

        TEST_ASSERT_M(error.isEmpty(), ("error: " + error).toStdString().c_str());
        TEST_COMPARE(text, QString("Hello from fake"));

        // Cost is estimated at API prices for the busiest model in modelUsage
        // (Sonnet 4.5: $3 in / $15 out per MTok), not reported as 0.
        TEST_ASSERT(qAbs(stats.costUsd - 69e-6) < 1e-9);
        TEST_ASSERT(qAbs(stats.sessionCostUsd - 69e-6) < 1e-9);

        // setMcpToolTimeout() reaches the CLI as MCP_TOOL_TIMEOUT.
        QFile timeoutFile(tmp.filePath(QStringLiteral("mcp_timeout.txt")));
        TEST_ASSERT(timeoutFile.open(QIODevice::ReadOnly));
        TEST_COMPARE(QString::fromLocal8Bit(timeoutFile.readAll()).trimmed(), QString("600000"));
    }

    // A tool handler running a modal loop while the CLI closes its connection:
    // the socket is deleted inside that loop, the handler's return must not
    // crash, and the app is told the call was abandoned.
    TEST_FUNCTION(testToolCallSocketClosedWhileRunning)
    {
        TEST_START;

        StateGuard guard;
        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::setDataDirectory(tmp.filePath(QStringLiteral("data")));
        // A CLI that stays running: tool calls only run while the turn is.
#ifdef Q_OS_WIN
        const QString cli = tmp.filePath(QStringLiteral("claude.cmd"));
        const QByteArray script = "@echo off\r\nping -n 6 127.0.0.1 >nul\r\n";
#else
        const QString cli = tmp.filePath(QStringLiteral("claude"));
        const QByteArray script = "#!/bin/sh\nsleep 5\n";
#endif
        QFile cliFile(cli);
        TEST_ASSERT(cliFile.open(QIODevice::WriteOnly) && cliFile.write(script) == script.size());
        cliFile.close();
        cliFile.setPermissions(cliFile.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        QtLLM::ClaudeCodeProtocol::setExecutablePath(cli);

        QtLLM::ClaudeCodeProtocol protocol;
        QList<quint64> abandoned;
        QObject::connect(&protocol, &QtLLM::ProtocolBase::toolCallAbandoned,
                         [&](quint64 callId) { abandoned << callId; });
        int handlersReturned = 0;
        protocol.setTools(
            {QJsonObject{{"name", "slow"}, {"description", "d"},
                         {"input_schema", QJsonObject{{"type", "object"}}}}},
            {{"slow", [&](const QJsonObject&, QtLLM::ToolResultCallback done) {
                 QEventLoop nested;
                 QTimer::singleShot(400, &nested, &QEventLoop::quit);
                 nested.exec();
                 done(QJsonObject{{"status", "ok"}});
                 ++handlersReturned;
             }}});
        protocol.beginTurn(QStringLiteral("hi"));   // starts the MCP endpoint, writes its config

        const QStringList configs = QDir(QtLLM::ClaudeCodeProtocol::workingDirectory())
                                        .entryList({QStringLiteral("*-mcp.json")}, QDir::Files);
        TEST_ASSERT(!configs.isEmpty());
        QFile configFile(QDir(QtLLM::ClaudeCodeProtocol::workingDirectory()).filePath(configs.first()));
        TEST_ASSERT(configFile.open(QIODevice::ReadOnly));
        const QJsonObject server = QJsonDocument::fromJson(configFile.readAll())
                                       .object()["mcpServers"].toObject()["qtllm"].toObject();
        const quint16 port = QUrl(server["url"].toString()).port();
        const QByteArray auth = server["headers"].toObject()["Authorization"].toString().toLatin1();

        // Two parallel calls of the same tool on two connections; only the
        // first connection is closed.
        QTcpSocket socket;
        QTcpSocket other;
        const QByteArray body =
            R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"slow","arguments":{}}})";
        for (QTcpSocket* s : {&socket, &other}) {
            s->connectToHost(QHostAddress::LocalHost, port);
            TEST_ASSERT(s->waitForConnected(3000));
            s->write("POST /mcp HTTP/1.1\r\nAuthorization: " + auth + "\r\nContent-Length: "
                     + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        }

        QEventLoop loop;
        QTimer::singleShot(100, &loop, [&]() { socket.disconnectFromHost(); });   // handlers are in their loops
        QTimer::singleShot(900, &loop, &QEventLoop::quit);
        loop.exec();

        TEST_COMPARE(handlersReturned, 2);
        TEST_COMPARE(abandoned.size(), 1);   // not the call of the connection that stayed open
    }

    // GH #18: the consent handler sees its call's id, the client forwards
    // toolCallAbandoned, and a call abandoned while its consent box was open
    // is not run after the user allows it.
    TEST_FUNCTION(testConsentLearnsCallAbandoned)
    {
        TEST_START;

        StateGuard guard;
        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::setDataDirectory(tmp.filePath(QStringLiteral("data")));
#ifdef Q_OS_WIN
        const QString cli = tmp.filePath(QStringLiteral("claude.cmd"));
        const QByteArray script = "@echo off\r\nping -n 6 127.0.0.1 >nul\r\n";
#else
        const QString cli = tmp.filePath(QStringLiteral("claude"));
        const QByteArray script = "#!/bin/sh\nsleep 5\n";
#endif
        QFile cliFile(cli);
        TEST_ASSERT(cliFile.open(QIODevice::WriteOnly) && cliFile.write(script) == script.size());
        cliFile.close();
        cliFile.setPermissions(cliFile.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        QtLLM::ClaudeCodeProtocol::setExecutablePath(cli);

        QtLLM::Client client(QtLLM::Provider::ClaudeCode, QString());
        int handlerRuns = 0;
        QtLLM::Tool tool;
        tool.setName("slow").setDescription("d");
        client.registerTool(tool, [&](const QJsonObject&) {
            ++handlerRuns;
            return QJsonObject{{"status", "ok"}};
        });
        QList<quint64> consentIds;
        client.setToolConsentHandler([&](const QString&, const QJsonObject&) {
            consentIds << client.currentToolCallId();   // before the loop
            QEventLoop box;                              // a modal consent box
            QTimer::singleShot(400, &box, &QEventLoop::quit);
            box.exec();
            return true;
        });
        QList<quint64> abandoned;
        QObject::connect(&client, &QtLLM::Client::toolCallAbandoned,
                         [&](quint64 callId) { abandoned << callId; });
        client.sendPrompt(QStringLiteral("hi"));   // starts the MCP endpoint

        const QStringList configs = QDir(QtLLM::ClaudeCodeProtocol::workingDirectory())
                                        .entryList({QStringLiteral("*-mcp.json")}, QDir::Files, QDir::Time);
        TEST_ASSERT(!configs.isEmpty());
        QFile configFile(QDir(QtLLM::ClaudeCodeProtocol::workingDirectory()).filePath(configs.first()));
        TEST_ASSERT(configFile.open(QIODevice::ReadOnly));
        const QJsonObject server = QJsonDocument::fromJson(configFile.readAll())
                                       .object()["mcpServers"].toObject()["qtllm"].toObject();
        const quint16 port = QUrl(server["url"].toString()).port();
        const QByteArray auth = server["headers"].toObject()["Authorization"].toString().toLatin1();

        QTcpSocket socket;
        QTcpSocket other;
        const QByteArray body =
            R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"slow","arguments":{}}})";
        for (QTcpSocket* s : {&socket, &other}) {
            s->connectToHost(QHostAddress::LocalHost, port);
            TEST_ASSERT(s->waitForConnected(3000));
            s->write("POST /mcp HTTP/1.1\r\nAuthorization: " + auth + "\r\nContent-Length: "
                     + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        }

        QEventLoop loop;
        QTimer::singleShot(100, &loop, [&]() { socket.disconnectFromHost(); });   // consent boxes are open
        QTimer::singleShot(900, &loop, &QEventLoop::quit);
        loop.exec();

        TEST_COMPARE(consentIds.size(), 2);
        TEST_ASSERT(consentIds[0] != 0 && consentIds[1] != 0 && consentIds[0] != consentIds[1]);
        TEST_COMPARE(abandoned.size(), 1);
        TEST_ASSERT(consentIds.contains(abandoned.first()));
        TEST_COMPARE(handlerRuns, 1);   // only the call whose connection stayed open
        TEST_COMPARE(client.currentToolCallId(), quint64(0));
        client.cancelRequest();
    }
};

TEST_INSTANTIATE(TST_ClaudeCodeFakeExe);
