#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "ClaudeCodeProtocol.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>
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
        const QByteArray result = R"({"type":"result","subtype":"success","is_error":false,"result":"Hello from fake","session_id":"fake-session","usage":{"input_tokens":3,"output_tokens":4}})";
#ifdef Q_OS_WIN
        // A batch file, like the claude.cmd shim an npm install puts on PATH.
        const QString path = dir.filePath(QStringLiteral("claude.cmd"));
        const QByteArray script = "@echo off\r\n"
                                  "if \"%1\"==\"auth\" (\r\n"
                                  "echo " + auth + "\r\n"
                                  "exit /b 0\r\n"
                                  ")\r\n"
                                  "echo " + init + "\r\n"
                                  "echo " + delta + "\r\n"
                                  "echo " + result + "\r\n";
#else
        const QString path = dir.filePath(QStringLiteral("claude"));
        const QByteArray script = "#!/bin/sh\n"
                                  "if [ \"$1\" = \"auth\" ]; then echo '" + auth + "'; exit 0; fi\n"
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

        QString text;
        QString error;
        {
            QtLLM::Client client(QtLLM::Provider::ClaudeCode, QString());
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
    }
};

TEST_INSTANTIATE(TST_ClaudeCodeFakeExe);
