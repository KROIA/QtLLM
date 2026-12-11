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
        file.open(QIODevice::WriteOnly);
        file.write(content);
    }

    static QByteArray fileBytes(const QString& path)
    {
        QFile file(path);
        file.open(QIODevice::ReadOnly);
        return file.readAll();
    }

    TEST_FUNCTION(testAvailability)
    {
        TEST_START;

        TEST_ASSERT(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::ImageConvert));
        TEST_ASSERT(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::CreatePdf));
        TEST_ASSERT(QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::Zip));
        TEST_ASSERT(!QtLLM::BuiltinTools::isAvailable(QtLLM::BuiltinTool::ReadPdf));
        TEST_ASSERT(!QtLLM::BuiltinTools::allTools().contains(QtLLM::BuiltinTool::ReadPdf));

        // An unavailable tool registers nothing.
        QtLLM::Client client("fake_key");
        QtLLM::BuiltinTools::registerTool(&client, QtLLM::BuiltinTool::ReadPdf);
        TEST_ASSERT(client.toolNames().isEmpty());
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

#endif
};

TEST_INSTANTIATE(TST_FileToolbox);

#endif
