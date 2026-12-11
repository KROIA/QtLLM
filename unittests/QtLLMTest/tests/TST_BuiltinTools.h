#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include <QSet>
#include <QEventLoop>
#include <QTimer>
#include <functional>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QImage>
#ifdef UNITTEST_GUI_ENABLED
#include "FakeApi.h"
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QMessageBox>
#include <QPointer>
#include <QThread>
#endif


// Tests for the predefined out-of-the-box tools (BuiltinTools enum +
// registrar): name mapping, registration surface and UI metadata.
class TST_BuiltinTools : public UnitTest::Test
{
    TEST_CLASS(TST_BuiltinTools)
public:
    TST_BuiltinTools()
        : Test("TST_BuiltinTools")
    {
        ADD_TEST(TST_BuiltinTools::testToolNamesUniqueAndNonEmpty);
        ADD_TEST(TST_BuiltinTools::testToolNameMapping);
        ADD_TEST(TST_BuiltinTools::testRegisterAll);
        ADD_TEST(TST_BuiltinTools::testRegisterSingle);
        ADD_TEST(TST_BuiltinTools::testMetadataPresent);
        ADD_TEST(TST_BuiltinTools::testEnableDisableBuiltin);
        ADD_TEST(TST_BuiltinTools::testNullClientSafe);
        ADD_TEST(TST_BuiltinTools::testRepeatingTaskRegistersThree);
        ADD_TEST(TST_BuiltinTools::testCancelHookOnPlainCallTool);
        ADD_TEST(TST_BuiltinTools::testAttachmentGrantedFileReads);
        ADD_TEST(TST_BuiltinTools::testAttachmentPictureReturnsImage);
        ADD_TEST(TST_BuiltinTools::testAttachmentBinaryNotAsText);
        ADD_TEST(TST_BuiltinTools::testAttachmentGrantedFolderListsAndReads);
        ADD_TEST(TST_BuiltinTools::testAttachmentUngrantedFileRefused);
        ADD_TEST(TST_BuiltinTools::testAttachmentPrefixAndDotDotRefused);
        ADD_TEST(TST_BuiltinTools::testAttachmentDisabledTool);
        ADD_TEST(TST_BuiltinTools::testOutputFileWithoutChatFails);
#ifdef UNITTEST_GUI_ENABLED
        ADD_TEST(TST_BuiltinTools::testOutputFileTextWritten);
        ADD_TEST(TST_BuiltinTools::testOutputFileNameStripped);
        ADD_TEST(TST_BuiltinTools::testOutputFileBase64Png);
        ADD_TEST(TST_BuiltinTools::testOutputFileReadableAsAttachment);
        ADD_TEST(TST_BuiltinTools::testMessageBoxAnswersWhenClosed);
        ADD_TEST(TST_BuiltinTools::testConsentDeclineKeepsResult);
        ADD_TEST(TST_BuiltinTools::testCancelClosesDialog);
        ADD_TEST(TST_BuiltinTools::testDialogParentDeletedFinishesCall);
        ADD_TEST(TST_BuiltinTools::testCancelWithQueuedConsentShowsNoSecondBox);
        // Last: allows file writes for the rest of the process.
        ADD_TEST(TST_BuiltinTools::testConsentBoxesQueueBehindOne);
#endif
    }

private:

    TEST_FUNCTION(testToolNamesUniqueAndNonEmpty)
    {
        TEST_START;

        const QList<QtLLM::BuiltinTool> all = QtLLM::BuiltinTools::allTools();
        TEST_ASSERT(all.size() >= 12);

        QSet<QString> names;
        for (QtLLM::BuiltinTool tool : all) {
            const QString name = QtLLM::BuiltinTools::toolName(tool);
            TEST_ASSERT(!name.isEmpty());
            TEST_ASSERT(!names.contains(name));
            names.insert(name);
        }
    }


    TEST_FUNCTION(testToolNameMapping)
    {
        TEST_START;

        TEST_COMPARE(QtLLM::BuiltinTools::toolName(QtLLM::BuiltinTool::AskUserQuestion),
                     QString("ask_user_question"));
        TEST_COMPARE(QtLLM::BuiltinTools::toolName(QtLLM::BuiltinTool::FileDialog),
                     QString("file_dialog"));
        TEST_COMPARE(QtLLM::BuiltinTools::toolName(QtLLM::BuiltinTool::CurrentDateTime),
                     QString("current_datetime"));
        TEST_COMPARE(QtLLM::BuiltinTools::toolName(QtLLM::BuiltinTool::WriteTextFile),
                     QString("write_text_file"));

        // Must match the name the InterviewTool registers under
        TEST_COMPARE(QtLLM::BuiltinTools::toolName(QtLLM::BuiltinTool::AskUserQuestion),
                     QtLLM::InterviewTool::name());
    }


    TEST_FUNCTION(testRegisterAll)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTools(&client, QtLLM::BuiltinTools::allTools());

        // RepeatingTask registers 3 tools (start/cancel/list) -> +2,
        // Zip two (read/create) -> +1 when the file toolbox is built.
        const QStringList names = client.toolNames();
        const int extra = 2 + (QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::Zip) ? 1 : 0);
        TEST_COMPARE(names.size(), QtLLM::BuiltinTools::allTools().size() + extra);
        for (QtLLM::BuiltinTool tool : QtLLM::BuiltinTools::allTools())
            TEST_ASSERT(names.contains(QtLLM::BuiltinTools::toolName(tool)));
        TEST_ASSERT(names.contains("cancel_repeating_task"));
        TEST_ASSERT(names.contains("list_repeating_tasks"));

        // All enabled by default
        TEST_COMPARE(client.enabledToolNames().size(), names.size());
    }


    TEST_FUNCTION(testRegisterSingle)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileDialog);

        TEST_COMPARE(client.toolNames().size(), 1);
        TEST_COMPARE(client.toolNames()[0], QString("file_dialog"));
    }


    TEST_FUNCTION(testMetadataPresent)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileDialog);
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ListDirectory);

        for (const QtLLM::Tool& tool : client.registeredTools()) {
            if (tool.name() == "file_dialog") {
                TEST_COMPARE(tool.title(), QString("File dialog"));
                TEST_COMPARE(tool.group(), QString("Dialogs"));
                TEST_ASSERT(!tool.statusText().isEmpty());
            } else {
                TEST_COMPARE(tool.name(), QString("list_directory"));
                TEST_COMPARE(tool.group(), QString("Filesystem"));
            }
            TEST_ASSERT(!tool.description().isEmpty());
        }
    }


    TEST_FUNCTION(testEnableDisableBuiltin)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTools(&client,
            { QtLLM::BuiltinTool::ReadTextFile, QtLLM::BuiltinTool::WriteTextFile });

        client.setToolEnabled("write_text_file", false);
        TEST_ASSERT(!client.isToolEnabled("write_text_file"));
        TEST_ASSERT(client.isToolEnabled("read_text_file"));
        TEST_COMPARE(client.enabledToolNames().size(), 1);
    }


    TEST_FUNCTION(testNullClientSafe)
    {
        TEST_START;

        // Must not crash
        QtLLM::BuiltinTools::registerTool(nullptr, QtLLM::BuiltinTool::FileDialog);
        QtLLM::BuiltinTools::registerTools(nullptr, QtLLM::BuiltinTools::allTools());
        TEST_ASSERT(true);
    }


    TEST_FUNCTION(testRepeatingTaskRegistersThree)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::RepeatingTask);

        const QStringList names = client.toolNames();
        TEST_COMPARE(names.size(), 3);
        TEST_ASSERT(names.contains("start_repeating_task"));
        TEST_ASSERT(names.contains("cancel_repeating_task"));
        TEST_ASSERT(names.contains("list_repeating_tasks"));
    }

    static bool spinUntil(const std::function<bool()>& condition, int timeoutMs = 5000)
    {
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&]() {
            if (condition())
                loop.quit();
        });
        poll.start(10);
        QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
        if (!condition())
            loop.exec();
        return condition();
    }

    // ToolCompletion::onCancelled() for a call made with callTool(), outside
    // any turn: cancelRequest() leaves it alone, the timeout and the client's
    // destruction drop it.
    TEST_FUNCTION(testCancelHookOnPlainCallTool)
    {
        TEST_START;

        QtLLM::ToolCompletion timedOut, orphaned;
        int timedOutCalls = 0;
        int orphanedCalls = 0;
        {
            QtLLM::Client client("fake_key");
            QtLLM::Tool shortTool;
            shortTool.setName("short_wait").setDescription("never answers").setTimeoutMs(100);
            client.registerAsyncTool(shortTool, [&](const QJsonObject&, QtLLM::ToolCompletion done) {
                timedOut = done;
                done.onCancelled([&timedOutCalls]() { ++timedOutCalls; });
            });
            QtLLM::Tool longTool;
            longTool.setName("long_wait").setDescription("never answers").setTimeoutMs(60000);
            client.registerAsyncTool(longTool, [&](const QJsonObject&, QtLLM::ToolCompletion done) {
                orphaned = done;
                done.onCancelled([&orphanedCalls]() { ++orphanedCalls; });
            });

            QJsonObject result;
            client.callTool("short_wait", QJsonObject(), [&](const QJsonObject& r) { result = r; });
            client.callTool("long_wait", QJsonObject(), [](const QJsonObject&) {});
            client.cancelRequest();                    // no turn: the calls are not part of one
            TEST_COMPARE(timedOutCalls, 0);
            TEST_ASSERT(!timedOut.isFinished());

            TEST_ASSERT(spinUntil([&]() { return !result.isEmpty(); }));
            TEST_COMPARE(timedOutCalls, 1);
            TEST_ASSERT(result["message"].toString().contains("did not answer"));
            timedOut.finish(QtLLM::toolOk());          // too late: no second callback
            TEST_COMPARE(timedOutCalls, 1);

            int late = 0;
            timedOut.onCancelled([&late]() { ++late; });   // registered after the drop: at once
            TEST_COMPARE(late, 1);
            TEST_COMPARE(orphanedCalls, 0);
        }
        TEST_COMPARE(orphanedCalls, 1);                // the client's destruction dropped it
        TEST_ASSERT(orphaned.isFinished());
        orphaned.finish(QtLLM::toolOk());              // harmless after the client is gone
    }

    static void writeFile(const QString& path, const QByteArray& content)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))   // a failure shows up as a content mismatch
            file.write(content);
    }

    static QJsonObject readAttachment(QtLLM::Client& client, const QJsonObject& args)
    {
        QJsonObject result;
        client.callTool("read_attachment", args, [&](const QJsonObject& r) { result = r; });
        spinUntil([&]() { return !result.isEmpty(); });
        return result;
    }

    TEST_FUNCTION(testAttachmentGrantedFileReads)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString path = tmp.path() + "/note.txt";
        writeFile(path, "hello attachment");

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, path);

        const QJsonObject result = readAttachment(client, {{"path", path}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(result["content"].toString(), QString("hello attachment"));
        TEST_ASSERT(!result["truncated"].toBool());
    }

    TEST_FUNCTION(testAttachmentBinaryNotAsText)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString binary = tmp.path() + "/data.bin";
        writeFile(binary, QByteArray("ab\0\1\2cd", 7));

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, tmp.path());

        const QJsonObject result = readAttachment(client, {{"path", binary}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_ASSERT(result["binary"].toBool());
        TEST_ASSERT(!result.contains("content"));
#if !QTLLM_HAS_PDF_READ
        // Without Qt Pdf a PDF is reported, not shown as scrambled bytes.
        const QString pdf = tmp.path() + "/doc.pdf";
        writeFile(pdf, "%PDF-1.4\nstream compressed");
        const QJsonObject pdfResult = readAttachment(client, {{"path", pdf}});
        TEST_ASSERT(pdfResult["binary"].toBool());
        TEST_ASSERT(pdfResult["note"].toString().contains("PDF"));
#endif
    }

    TEST_FUNCTION(testAttachmentPictureReturnsImage)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString path = tmp.path() + "/pic.png";
        QImage picture(8, 4, QImage::Format_RGB32);
        picture.fill(Qt::red);
        TEST_ASSERT(picture.save(path));

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, path);

        const QJsonObject result = readAttachment(client, {{"path", path}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(result["width"].toInt(), 8);
        TEST_ASSERT(!result.contains("content"));   // not read as text
        TEST_ASSERT(result.contains(QtLLM::kToolImagesKey) || result.contains("images"));
    }

    TEST_FUNCTION(testAttachmentGrantedFolderListsAndReads)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString folder = tmp.path() + "/docs";
        writeFile(folder + "/a.txt", "alpha");
        writeFile(folder + "/b.txt", "beta");

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, folder);

        const QJsonObject listing = readAttachment(client, {{"path", folder}});
        TEST_COMPARE(listing["status"].toString(), QString("ok"));
        TEST_COMPARE(listing["total"].toInt(), 2);
        const QJsonArray entries = listing["entries"].toArray();
        TEST_COMPARE(entries.size(), 2);
        TEST_COMPARE(entries[0].toObject()["name"].toString(), QString("a.txt"));

        const QJsonObject file = readAttachment(client, {{"path", folder + "/b.txt"}});
        TEST_COMPARE(file["status"].toString(), QString("ok"));
        TEST_COMPARE(file["content"].toString(), QString("beta"));
    }

    TEST_FUNCTION(testAttachmentUngrantedFileRefused)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString granted = tmp.path() + "/granted.txt";
        const QString other = tmp.path() + "/other.txt";
        writeFile(granted, "ok");
        writeFile(other, "secret");

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, granted);

        const QJsonObject result = readAttachment(client, {{"path", other}});
        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_COMPARE(result["message"].toString(), QString("path is not an attachment"));
        TEST_ASSERT(!result.contains("content"));
    }

    // A plain string prefix check would let "<tmp>/ab" pass as inside "<tmp>/a",
    // and an uncanonicalized path would let ".." climb out of the grant.
    TEST_FUNCTION(testAttachmentPrefixAndDotDotRefused)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        writeFile(tmp.path() + "/a/inside.txt", "in");
        writeFile(tmp.path() + "/ab/x.txt", "sibling");
        writeFile(tmp.path() + "/secret.txt", "secret");

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, tmp.path() + "/a");

        const QJsonObject sibling = readAttachment(client, {{"path", tmp.path() + "/ab/x.txt"}});
        TEST_COMPARE(sibling["status"].toString(), QString("error"));
        TEST_COMPARE(sibling["message"].toString(), QString("path is not an attachment"));

        const QJsonObject escaped = readAttachment(client, {{"path", tmp.path() + "/a/../secret.txt"}});
        TEST_COMPARE(escaped["status"].toString(), QString("error"));
        TEST_COMPARE(escaped["message"].toString(), QString("path is not an attachment"));
        TEST_ASSERT(!escaped.contains("content"));
    }

    TEST_FUNCTION(testAttachmentDisabledTool)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString path = tmp.path() + "/note.txt";
        writeFile(path, "hello");

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        QtLLM::BuiltinTools::allowAttachedPath(&client, path);
        client.setToolEnabled("read_attachment", false);

        const QJsonObject result = readAttachment(client, {{"path", path}});
        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_COMPARE(result["message"].toString(), QString("tool is disabled"));
        TEST_ASSERT(!result.contains("content"));
    }

    static QJsonObject createOutputFile(QtLLM::Client& client, const QJsonObject& args)
    {
        QJsonObject result;
        client.callTool("create_output_file", args, [&](const QJsonObject& r) { result = r; });
        spinUntil([&]() { return !result.isEmpty(); });
        return result;
    }

    TEST_FUNCTION(testOutputFileWithoutChatFails)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileOutput);

        const QJsonObject result = createOutputFile(client, {{"name", "a.txt"}, {"content", "x"}});
        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_ASSERT(!result.contains("path"));
    }

#ifdef UNITTEST_GUI_ENABLED

    static QByteArray fileBytes(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    TEST_FUNCTION(testOutputFileTextWritten)
    {
        TEST_START;

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileOutput, {&chat});

        const QJsonObject result = createOutputFile(client, {{"name", "notes.txt"}, {"content", "line one\nline two"}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        const QString path = result["path"].toString();
        TEST_COMPARE(QFileInfo(path).fileName(), QString("notes.txt"));
        TEST_COMPARE(fileBytes(path), QByteArray("line one\nline two"));
        TEST_COMPARE(result["size"].toInt(), 17);
        // The chat shows it with a Save button.
        TEST_ASSERT(chat.findChild<QWidget*>("qtllm_outputSave") != nullptr);
    }

    TEST_FUNCTION(testOutputFileNameStripped)
    {
        TEST_START;

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileOutput, {&chat});

        const QJsonObject first = createOutputFile(client, {{"name", "notes.txt"}, {"content", "a"}});
        const QJsonObject evil = createOutputFile(client, {{"name", "../../evil.txt"}, {"content", "b"}});
        TEST_COMPARE(evil["status"].toString(), QString("ok"));
        const QFileInfo info(evil["path"].toString());
        TEST_COMPARE(info.fileName(), QString("evil.txt"));
        TEST_ASSERT(info.exists());
        // Inside the output folder: a numbered sibling of the first file's folder.
        const QDir root = QFileInfo(QFileInfo(first["path"].toString()).absolutePath()).absoluteDir();
        TEST_COMPARE(QFileInfo(info.absolutePath()).absoluteDir().canonicalPath(), root.canonicalPath());

        const QJsonObject dots = createOutputFile(client, {{"name", ".."}, {"content", "c"}});
        TEST_COMPARE(QFileInfo(dots["path"].toString()).fileName(), QString("output.txt"));
    }

    TEST_FUNCTION(testOutputFileBase64Png)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QImage picture(6, 3, QImage::Format_RGB32);
        picture.fill(Qt::blue);
        TEST_ASSERT(picture.save(tmp.path() + "/p.png"));
        const QByteArray png = fileBytes(tmp.path() + "/p.png");

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileOutput, {&chat});

        const QJsonObject result = createOutputFile(client,
            {{"name", "pic.png"}, {"content", QString::fromLatin1(png.toBase64())}, {"encoding", "base64"}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(fileBytes(result["path"].toString()), png);

        const QJsonObject bad = createOutputFile(client,
            {{"name", "x.bin"}, {"content", "a"}, {"encoding", "rot13"}});
        TEST_COMPARE(bad["status"].toString(), QString("error"));
    }

    TEST_FUNCTION(testOutputFileReadableAsAttachment)
    {
        TEST_START;

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTools(&client,
            {QtLLM::BuiltinTool::FileOutput, QtLLM::BuiltinTool::FileAttachments}, {&chat});

        const QJsonObject created = createOutputFile(client, {{"name", "data.csv"}, {"content", "a,b\n1,2"}});
        TEST_COMPARE(created["status"].toString(), QString("ok"));

        const QJsonObject read = readAttachment(client, {{"path", created["path"].toString()}});
        TEST_COMPARE(read["status"].toString(), QString("ok"));
        TEST_COMPARE(read["content"].toString(), QString("a,b\n1,2"));
    }

    // Deepest event-loop level seen while spinning for a moment. spinUntil()
    // checks its condition outside its loop as well, hence the maximum.
    static int deepestLoopLevel()
    {
        int deepest = 0;
        spinUntil([&deepest]() {
            deepest = qMax(deepest, QThread::currentThread()->loopLevel());
            return false;
        }, 100);
        return deepest;
    }

    template <typename T>
    static T* visibleTopLevel()
    {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            T* typed = qobject_cast<T*>(widget);
            if (typed && typed->isVisible())
                return typed;
        }
        return nullptr;
    }

    // A regression back to exec() would hold callTool() until the box closes;
    // this closes it after a while so the test fails instead of hanging.
    static void rejectMessageBoxLater(QObject* context)
    {
        QTimer::singleShot(5000, context, []() {
            if (QMessageBox* box = visibleTopLevel<QMessageBox>())
                box->reject();
        });
    }

    // The tool returns at once with the box open, no nested event loop runs
    // while it waits, and the answer arrives when the box is closed.
    TEST_FUNCTION(testMessageBoxAnswersWhenClosed)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::MessageBox);
        rejectMessageBoxLater(&client);

        const int spinLevel = deepestLoopLevel();   // no dialog open yet
        QJsonObject result;
        bool answered = false;
        client.callTool("show_message", QJsonObject{{"type", "question"}, {"message", "Proceed?"}},
                        [&](const QJsonObject& r) { result = r; answered = true; });

        QMessageBox* box = visibleTopLevel<QMessageBox>();
        TEST_ASSERT(box != nullptr);
        TEST_ASSERT(!answered);
        TEST_ASSERT(deepestLoopLevel() <= spinLevel);  // no loop nested for the open dialog
        TEST_ASSERT(!answered);

        box->button(QMessageBox::Yes)->click();
        TEST_ASSERT(spinUntil([&]() { return answered; }));
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(result["answer"].toString(), QString("yes"));
    }

    TEST_FUNCTION(testConsentDeclineKeepsResult)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ListDirectory);
        rejectMessageBoxLater(&client);

        QJsonObject result;
        bool answered = false;
        client.callTool("list_directory", QJsonObject{{"path", QDir::tempPath()}},
                        [&](const QJsonObject& r) { result = r; answered = true; });

        QMessageBox* box = visibleTopLevel<QMessageBox>();
        TEST_ASSERT(box != nullptr);
        TEST_ASSERT(!answered);
        box->button(QMessageBox::No)->click();
        TEST_ASSERT(spinUntil([&]() { return answered; }));
        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_COMPARE(result["message"].toString(), QString("user declined"));
        TEST_COMPARE(result["reason"].toString(), QString("consent_denied"));
        TEST_ASSERT(!result.contains("entries"));
    }

    // Client::cancelRequest() while the model waits on a dialog closes it.
    TEST_FUNCTION(testCancelClosesDialog)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::toolUseReply(
            "show_message", QJsonObject{{"type", "question"}, {"message", "Proceed?"}}));
        api.replies.enqueue(FakeApi::textReply("unused"));

        QtLLM::Client client("key", api.url());
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::MessageBox);
        rejectMessageBoxLater(&client);

        client.sendPrompt("go");
        QPointer<QMessageBox> box;
        TEST_ASSERT(spinUntil([&]() { box = visibleTopLevel<QMessageBox>(); return !box.isNull(); }));
        TEST_ASSERT(client.isBusy());

        client.cancelRequest();
        TEST_ASSERT(box.isNull() || !box->isVisible());
        TEST_ASSERT(spinUntil([&]() { return box.isNull(); }));
        TEST_ASSERT(!client.isBusy());
        spinUntil([]() { return false; }, 100);
        TEST_COMPARE(api.messageRequests, 1);          // nothing was sent for the closed box
    }

    // The dialog parent deleted while a dialog is open: the dialog dies
    // without finished(), the call still ends - cancelled, or declined for a
    // consent box.
    TEST_FUNCTION(testDialogParentDeletedFinishesCall)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QWidget* window = new QWidget;
        QtLLM::BuiltinTools::Context context;
        context.dialogParent = window;
        QtLLM::BuiltinTools::registerTools(&client,
            {QtLLM::BuiltinTool::MessageBox, QtLLM::BuiltinTool::ListDirectory}, context);

        QJsonObject question, listing;
        client.callTool("show_message", QJsonObject{{"type", "question"}, {"message", "Proceed?"}},
                        [&](const QJsonObject& r) { question = r; });
        client.callTool("list_directory", QJsonObject{{"path", QDir::tempPath()}},
                        [&](const QJsonObject& r) { listing = r; });
        TEST_COMPARE(window->findChildren<QMessageBox*>().size(), 2);
        TEST_ASSERT(question.isEmpty() && listing.isEmpty());

        delete window;
        TEST_ASSERT(spinUntil([&]() { return !question.isEmpty() && !listing.isEmpty(); }));
        TEST_COMPARE(question["status"].toString(), QString("cancelled"));
        TEST_COMPARE(listing["status"].toString(), QString("error"));
        TEST_COMPARE(listing["reason"].toString(), QString("consent_denied"));
    }

    // Cancelling a turn with one consent box open and two calls queued behind
    // it closes the box; no box is shown for the queued calls.
    TEST_FUNCTION(testCancelWithQueuedConsentShowsNoSecondBox)
    {
        TEST_START;

        struct ShowCounter : QObject
        {
            int shown = 0;
            bool eventFilter(QObject* watched, QEvent* event) override
            {
                if (event->type() == QEvent::Show && qobject_cast<QMessageBox*>(watched))
                    ++shown;
                return false;
            }
        } counter;
        qApp->installEventFilter(&counter);

        FakeApi api;
        QJsonArray calls;
        for (int i = 0; i < 3; ++i)
            calls.append(QJsonObject{{"type", "tool_use"}, {"id", QString("c%1").arg(i)},
                                     {"name", "list_directory"},
                                     {"input", QJsonObject{{"path", QDir::tempPath()}}}});
        api.replies.enqueue(FakeApi::reply("tool_use", calls));
        api.replies.enqueue(FakeApi::textReply("unused"));

        QtLLM::Client client("key", api.url());
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ListDirectory);
        rejectMessageBoxLater(&client);

        client.sendPrompt("go");
        const bool opened = spinUntil([]() { return visibleTopLevel<QMessageBox>() != nullptr; });
        spinUntil([]() { return false; }, 100);        // room for a wrong second box
        const int shownBeforeCancel = counter.shown;
        client.cancelRequest();
        spinUntil([]() { return false; }, 200);        // the queue moves on from the event loop
        qApp->removeEventFilter(&counter);

        TEST_ASSERT(opened);
        TEST_COMPARE(shownBeforeCancel, 1);            // one box, two calls waiting
        TEST_COMPARE(counter.shown, 1);                // none for the dropped calls
        TEST_ASSERT(visibleTopLevel<QMessageBox>() == nullptr);
        TEST_COMPARE(api.messageRequests, 1);
    }

    // Parallel filesystem calls ask one after another: one box at a time, and
    // "allow for the session" in it answers the calls waiting behind it.
    TEST_FUNCTION(testConsentBoxesQueueBehindOne)
    {
        TEST_START;

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::WriteTextFile);
        rejectMessageBoxLater(&client);

        const QString pathA = QDir::tempPath() + "/qtllm_consent_queue_a.txt";
        const QString pathB = QDir::tempPath() + "/qtllm_consent_queue_b.txt";
        QJsonObject resultA, resultB;
        client.callTool("write_text_file", QJsonObject{{"path", pathA}, {"content", "a"}},
                        [&](const QJsonObject& r) { resultA = r; });
        client.callTool("write_text_file", QJsonObject{{"path", pathB}, {"content", "b"}},
                        [&](const QJsonObject& r) { resultB = r; });

        int open = 0;
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (qobject_cast<QMessageBox*>(widget) && widget->isVisible())
                ++open;
        }
        TEST_COMPARE(open, 1);                         // the second call waits behind the first box

        QMessageBox* box = visibleTopLevel<QMessageBox>();
        TEST_ASSERT(box != nullptr);
        TEST_ASSERT(box->checkBox() != nullptr);
        box->checkBox()->setChecked(true);
        box->button(QMessageBox::Yes)->click();

        TEST_ASSERT(spinUntil([&]() { return !resultA.isEmpty() && !resultB.isEmpty(); }));
        TEST_COMPARE(resultA["status"].toString(), QString("ok"));
        TEST_COMPARE(resultB["status"].toString(), QString("ok"));   // answered by the session choice
        TEST_ASSERT(visibleTopLevel<QMessageBox>() == nullptr);      // no second box
        QFile::remove(pathA);
        QFile::remove(pathB);
    }
#endif
};

TEST_INSTANTIATE(TST_BuiltinTools);
