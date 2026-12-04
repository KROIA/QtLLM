#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "ClaudeCodeProtocol.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>


// Tests for setDataDirectory(): every default path QtLLM writes to follows it.
class TST_DataDirectory : public UnitTest::Test
{
    TEST_CLASS(TST_DataDirectory)
public:
    TST_DataDirectory()
        : Test("TST_DataDirectory")
    {
        ADD_TEST(TST_DataDirectory::testDefault);
        ADD_TEST(TST_DataDirectory::testCustomDirectory);
    }

private:

    TEST_FUNCTION(testDefault)
    {
        TEST_START;

        QtLLM::setDataDirectory(QString());
        TEST_COMPARE(QtLLM::dataDirectory(),
                     QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                         + QStringLiteral("/QtLLM"));
    }


    TEST_FUNCTION(testCustomDirectory)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        // A not yet existing subfolder: writers must create it.
        const QString root = QDir::cleanPath(tmp.filePath(QStringLiteral("data")));
        QtLLM::setDataDirectory(root);
        TEST_COMPARE(QtLLM::dataDirectory(), root);

        TEST_COMPARE(QtLLM::PricingRegistry::instance().cacheFilePath(),
                     root + QStringLiteral("/litellm_pricing.json"));

        const QString workDir = QtLLM::ClaudeCodeProtocol::workingDirectory();
        TEST_COMPARE(workDir, root + QStringLiteral("/claude-code"));
        TEST_ASSERT(QDir(workDir).exists());

        {
            QtLLM::UsageHistory history;
            QtLLM::UsageSample sample;
            sample.timestampMsEpoch = QDateTime::currentMSecsSinceEpoch();
            sample.model = QStringLiteral("test-model");
            history.append(sample);
        }
        TEST_ASSERT(QFile::exists(root + QStringLiteral("/usage_history.jsonl")));

        QtLLM::setDataDirectory(QString());
        TEST_ASSERT(QtLLM::dataDirectory() != root);
    }
};

TEST_INSTANTIATE(TST_DataDirectory);
