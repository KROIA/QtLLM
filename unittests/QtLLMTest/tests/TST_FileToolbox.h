#pragma once

// File toolbox: convert_image, create_pdf, read_zip / create_zip.

#include "UnitTest.h"
#include "QtLLM.h"

#if QTLLM_HAS_FILE_TOOLBOX

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>
#if QTLLM_HAS_PDF_READ
#include <QPainter>
#include <QPdfWriter>
#endif

class TST_FileToolbox : public UnitTest::Test
{
    TEST_CLASS(TST_FileToolbox)
public:
    TST_FileToolbox()
        : Test("TST_FileToolbox")
    {
        ADD_TEST(TST_FileToolbox::testAvailability);
        ADD_TEST(TST_FileToolbox::testUngrantedInputRefused);
        ADD_TEST(TST_FileToolbox::testZipEntryNameWithDotDotRejected);
#ifdef UNITTEST_GUI_ENABLED
        ADD_TEST(TST_FileToolbox::testSvgToPngAtWidth);
        ADD_TEST(TST_FileToolbox::testPngToJpg);
        ADD_TEST(TST_FileToolbox::testCropAndRotate);
        ADD_TEST(TST_FileToolbox::testCreatePdf);
        ADD_TEST(TST_FileToolbox::testCreateAndReadZip);
#if QTLLM_HAS_PDF_READ
        ADD_TEST(TST_FileToolbox::testReadPdf);
#endif
#endif
    }

private:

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

    static QJsonObject call(QtLLM::Client& client, const QString& tool, const QJsonObject& args)
    {
        QJsonObject result;
        client.callTool(tool, args, [&](const QJsonObject& r) { result = r; });
        spinUntil([&]() { return !result.isEmpty(); });
        return result;
    }

    static void writeFile(const QString& path, const QByteArray& content)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))   // a failure shows up as a content mismatch
            file.write(content);
    }

    static QByteArray fileBytes(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    TEST_FUNCTION(testAvailability)
    {
        TEST_START;

        TEST_ASSERT(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::ImageConvert));
        TEST_ASSERT(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::CreatePdf));
        TEST_ASSERT(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::Zip));
        const bool pdf = QTLLM_HAS_PDF_READ != 0;
        TEST_COMPARE(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::ReadPdf), pdf);
        TEST_COMPARE(QtLLM::BuiltinTools::allTools().contains(QtLLM::BuiltinTool::ReadPdf), pdf);

        // An unavailable tool registers nothing.
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ReadPdf);
        TEST_COMPARE(client.toolNames(), pdf ? QStringList{"read_pdf"} : QStringList());
    }

    // read_zip needs no chat, so the grant check is reached without one.
    TEST_FUNCTION(testUngrantedInputRefused)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        writeFile(tmp.path() + "/a.zip", "PK");

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::Zip);
        const QJsonObject result = call(client, "read_zip", {{"path", tmp.path() + "/a.zip"}});
        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_COMPARE(result["message"].toString(), QString("path is not an attachment"));
    }

    TEST_FUNCTION(testZipEntryNameWithDotDotRejected)
    {
        TEST_START;

#ifdef UNITTEST_GUI_ENABLED
        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::Zip, {&chat});

        const QJsonObject result = call(client, "create_zip",
            {{"name", "x"}, {"files", QJsonArray{QJsonObject{{"name", "a/../../evil.txt"}, {"content", "x"}}}}});
        TEST_COMPARE(result["status"].toString(), QString("error"));
        TEST_COMPARE(result["message"].toString(), QString("invalid entry name"));
#else
        // Without a chat create_zip stops before looking at the names.
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::Zip);
        const QJsonObject result = call(client, "create_zip",
            {{"name", "x"}, {"files", QJsonArray{QJsonObject{{"name", "../evil.txt"}, {"content", "x"}}}}});
        TEST_COMPARE(result["status"].toString(), QString("error"));
#endif
    }

#ifdef UNITTEST_GUI_ENABLED

    TEST_FUNCTION(testSvgToPngAtWidth)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString svg = tmp.path() + "/shape.svg";
        writeFile(svg, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"10\">"
                       "<rect width=\"20\" height=\"10\" fill=\"red\"/></svg>");

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ImageConvert, {&chat});
        QtLLM::BuiltinTools::allowAttachedPath(&client, svg);

        const QJsonObject result = call(client, "convert_image", {{"path", svg}, {"format", "png"}, {"width", 64}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(result["width"].toInt(), 64);
        TEST_COMPARE(result["height"].toInt(), 32);
        TEST_COMPARE(QFileInfo(result["path"].toString()).fileName(), QString("shape.png"));
        TEST_COMPARE(QImage(result["path"].toString()).width(), 64);
    }

    TEST_FUNCTION(testPngToJpg)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString png = tmp.path() + "/pic.png";
        QImage picture(10, 8, QImage::Format_ARGB32);
        picture.fill(Qt::green);
        TEST_ASSERT(picture.save(png));

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ImageConvert, {&chat});
        QtLLM::BuiltinTools::allowAttachedPath(&client, png);

        const QJsonObject result = call(client, "convert_image", {{"path", png}, {"format", "jpg"}, {"quality", 80}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        const QString path = result["path"].toString();
        TEST_COMPARE(QFileInfo(path).fileName(), QString("pic.jpg"));
        TEST_ASSERT(fileBytes(path).startsWith("\xFF\xD8"));
        TEST_COMPARE(QImage(path).size(), QSize(10, 8));

        const QJsonObject bad = call(client, "convert_image", {{"path", png}, {"format", "nope"}});
        TEST_COMPARE(bad["status"].toString(), QString("error"));
        TEST_ASSERT(bad["supported_formats"].toArray().contains("png"));
    }

    TEST_FUNCTION(testCropAndRotate)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString png = tmp.path() + "/big.png";
        QImage picture(100, 50, QImage::Format_RGB32);
        picture.fill(Qt::blue);
        TEST_ASSERT(picture.save(png));

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ImageConvert, {&chat});
        QtLLM::BuiltinTools::allowAttachedPath(&client, png);

        // Crop 40x20 (clamped from 40x30 at y=30), rotate 90 -> 20x40.
        const QJsonObject result = call(client, "convert_image",
            {{"path", png}, {"format", "png"}, {"rotate", 90},
             {"crop", QJsonObject{{"x", 10}, {"y", 30}, {"width", 40}, {"height", 30}}}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(result["width"].toInt(), 20);
        TEST_COMPARE(result["height"].toInt(), 40);
        TEST_COMPARE(QImage(result["path"].toString()).size(), QSize(20, 40));
    }

    TEST_FUNCTION(testCreatePdf)
    {
        TEST_START;

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::CreatePdf, {&chat});

        const QJsonObject result = call(client, "create_pdf",
            {{"name", "../report"}, {"content", "# Title\n\nSome **bold** text."}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        const QString path = result["path"].toString();
        TEST_COMPARE(QFileInfo(path).fileName(), QString("report.pdf"));
        TEST_ASSERT(fileBytes(path).startsWith("%PDF"));
        TEST_COMPARE(result["pages"].toInt(), 1);
    }

    TEST_FUNCTION(testCreateAndReadZip)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        writeFile(tmp.path() + "/docs/a.txt", "alpha");
        writeFile(tmp.path() + "/docs/sub/b.txt", "beta");

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::Zip, {&chat});
        QtLLM::BuiltinTools::allowAttachedPath(&client, tmp.path() + "/docs");

        const QJsonObject created = call(client, "create_zip",
            {{"name", "bundle"},
             {"paths", QJsonArray{tmp.path() + "/docs"}},
             {"files", QJsonArray{QJsonObject{{"name", "notes/readme.txt"}, {"content", "inline text"}}}}});
        TEST_COMPARE(created["status"].toString(), QString("ok"));
        TEST_COMPARE(created["entries"].toInt(), 3);
        const QString zip = created["path"].toString();
        TEST_COMPARE(QFileInfo(zip).fileName(), QString("bundle.zip"));

        // The output is granted, so read_zip can open it.
        const QJsonObject listing = call(client, "read_zip", {{"path", zip}});
        TEST_COMPARE(listing["status"].toString(), QString("ok"));
        TEST_COMPARE(listing["total"].toInt(), 3);
        QStringList names;
        for (const QJsonValue& entry : listing["entries"].toArray())
            names << entry.toObject()["name"].toString();
        TEST_ASSERT(names.contains("docs/a.txt"));
        TEST_ASSERT(names.contains("docs/sub/b.txt"));
        TEST_ASSERT(names.contains("notes/readme.txt"));

        const QJsonObject inlineFile = call(client, "read_zip", {{"path", zip}, {"entry", "notes/readme.txt"}});
        TEST_COMPARE(inlineFile["status"].toString(), QString("ok"));
        TEST_COMPARE(inlineFile["content"].toString(), QString("inline text"));

        const QJsonObject duplicate = call(client, "create_zip",
            {{"name", "dup"},
             {"files", QJsonArray{QJsonObject{{"name", "x.txt"}, {"content", "1"}},
                                  QJsonObject{{"name", "/x.txt"}, {"content", "2"}}}}});
        TEST_COMPARE(duplicate["message"].toString(), QString("duplicate entry name"));
    }

#if QTLLM_HAS_PDF_READ
    TEST_FUNCTION(testReadPdf)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        const QString pdf = tmp.path() + "/two.pdf";
        {
            QPdfWriter writer(pdf);
            writer.setResolution(72);
            QPainter painter(&writer);
            QFont font = painter.font();
            font.setPointSize(24);
            painter.setFont(font);
            painter.drawText(QPointF(50, 100), "MarkerPageOne");
            writer.newPage();
            painter.drawText(QPointF(50, 100), "MarkerPageTwo");
        }

        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ReadPdf);

        const QJsonObject refused = call(client, "read_pdf", {{"path", pdf}});
        TEST_COMPARE(refused["message"].toString(), QString("path is not an attachment"));

        QtLLM::BuiltinTools::allowAttachedPath(&client, tmp.path());

        // read_attachment on a PDF gives its page text too, not raw bytes.
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::FileAttachments);
        const QJsonObject viaAttachment = call(client, "read_attachment", {{"path", pdf}});
        TEST_COMPARE(viaAttachment["pageCount"].toInt(), 2);
        TEST_ASSERT(!viaAttachment.contains("content"));

        const QJsonObject result = call(client, "read_pdf", {{"path", pdf}});
        TEST_COMPARE(result["status"].toString(), QString("ok"));
        TEST_COMPARE(result["pageCount"].toInt(), 2);
        const QJsonArray pages = result["pages"].toArray();
        TEST_COMPARE(pages.size(), 2);
        TEST_ASSERT(pages[0].toObject()["text"].toString().contains("MarkerPageOne"));
        TEST_ASSERT(pages[1].toObject()["text"].toString().contains("MarkerPageTwo"));
        TEST_ASSERT(!result["truncated"].toBool());

        const QJsonObject second = call(client, "read_pdf", {{"path", pdf}, {"fromPage", 2}, {"render", true}});
        TEST_COMPARE(second["pages"].toArray().size(), 1);
        TEST_COMPARE(second["pages"].toArray()[0].toObject()["page"].toInt(), 2);
        TEST_ASSERT(second[QtLLM::kToolImagesKey].toArray().size() == 1 || second["images"].toInt() == 1);

        writeFile(tmp.path() + "/broken.pdf", "not a pdf");
        const QJsonObject broken = call(client, "read_pdf", {{"path", tmp.path() + "/broken.pdf"}});
        TEST_COMPARE(broken["status"].toString(), QString("error"));
    }
#endif

#endif
};

TEST_INSTANTIATE(TST_FileToolbox);

#endif
