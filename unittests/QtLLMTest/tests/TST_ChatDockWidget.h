#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include <QObject>
#include <QString>
#include <QApplication>
#include <QPushButton>
#include <QImage>
#include <QPalette>
#include <QJsonArray>

// Prompt injection: application code placing a prompt into the conversation
// so it reads exactly as if the user had typed it.
class TST_ChatDockWidget : public UnitTest::Test
{
    TEST_CLASS(TST_ChatDockWidget)
public:
    TST_ChatDockWidget()
        : Test("TST_ChatDockWidget")
    {
        ADD_TEST(TST_ChatDockWidget::testSubmitPromptEmitsMessageSent);
        ADD_TEST(TST_ChatDockWidget::testSubmitPromptRejectsEmptyText);
        ADD_TEST(TST_ChatDockWidget::testSubmitPromptRefusedWhileLoading);
        ADD_TEST(TST_ChatDockWidget::testSetInputTextDoesNotSend);
        ADD_TEST(TST_ChatDockWidget::testCompactIconFollowsPalette);
        ADD_TEST(TST_ChatDockWidget::testClearGuard);
    }

private:

    // GH #20: a guard returning false keeps the conversation.
    TEST_FUNCTION(testClearGuard)
    {
        TEST_START;

        QtLLM::Client client("key", "http://127.0.0.1:1/v1/messages");
        QJsonObject saved = client.exportConversation();
        saved["messages"] = QJsonArray{QJsonObject{{"role", "user"}, {"content", "hi"}},
                                       QJsonObject{{"role", "assistant"}, {"content", "hello"}}};
        TEST_ASSERT(client.importConversation(saved));
        const int before = client.conversationHistory().size();
        TEST_ASSERT(before > 0);

        QtLLM::ChatDockWidget dock;
        dock.setClient(&client);
        int cleared = 0;
        QObject::connect(&dock, &QtLLM::ChatDockWidget::clearContextRequested, [&cleared]() { ++cleared; });

        bool asked = false;
        dock.setClearGuard([&asked]() { asked = true; return false; });
        TEST_ASSERT_FALSE(dock.requestClear());
        TEST_ASSERT_TRUE(asked);
        TEST_ASSERT_EQUAL(cleared, 0);
        TEST_ASSERT_EQUAL(client.conversationHistory().size(), before);

        dock.setClearGuard([]() { return true; });
        TEST_ASSERT_TRUE(dock.requestClear());
        TEST_ASSERT_EQUAL(cleared, 1);
        TEST_ASSERT_EQUAL(client.conversationHistory().size(), 0);

        dock.setClearGuard(nullptr);
        TEST_ASSERT_TRUE(dock.requestClear());
        TEST_ASSERT_EQUAL(cleared, 2);
    }

    TEST_FUNCTION(testSubmitPromptEmitsMessageSent)
    {
        TEST_START;

        QtLLM::ChatDockWidget dock;
        QString sentText;
        QObject::connect(&dock, &QtLLM::ChatDockWidget::messageSent,
                         [&sentText](const QString& text) { sentText = text; });

        const bool accepted = dock.submitPrompt(QStringLiteral("summarise the log"));

        TEST_ASSERT_TRUE(accepted);
        TEST_ASSERT_EQUAL(sentText, QString("summarise the log"));
    }


    TEST_FUNCTION(testSubmitPromptRejectsEmptyText)
    {
        TEST_START;

        QtLLM::ChatDockWidget dock;
        int emissions = 0;
        QObject::connect(&dock, &QtLLM::ChatDockWidget::messageSent,
                         [&emissions](const QString&) { ++emissions; });

        const bool accepted = dock.submitPrompt(QStringLiteral("   "));

        TEST_ASSERT_FALSE(accepted);
        TEST_ASSERT_EQUAL(emissions, 0);
    }


    TEST_FUNCTION(testSubmitPromptRefusedWhileLoading)
    {
        TEST_START;

        QtLLM::ChatDockWidget dock;
        int emissions = 0;
        QObject::connect(&dock, &QtLLM::ChatDockWidget::messageSent,
                         [&emissions](const QString&) { ++emissions; });

        dock.setLoading(true);
        const bool accepted = dock.submitPrompt(QStringLiteral("too soon"));

        TEST_ASSERT_FALSE(accepted);
        TEST_ASSERT_EQUAL(emissions, 0);
    }


    TEST_FUNCTION(testSetInputTextDoesNotSend)
    {
        TEST_START;

        QtLLM::ChatDockWidget dock;
        int emissions = 0;
        QObject::connect(&dock, &QtLLM::ChatDockWidget::messageSent,
                         [&emissions](const QString&) { ++emissions; });

        dock.setInputText(QStringLiteral("a suggested draft"));

        TEST_ASSERT_EQUAL(emissions, 0);
        TEST_ASSERT_EQUAL(dock.inputText(), QString("a suggested draft"));
    }


    // Colour of the glyph's centre pixel (on the bar) for an icon mode.
    static QColor glyphColor(QPushButton* button, QIcon::Mode mode)
    {
        const QImage img = button->icon().pixmap(QSize(64, 64), mode).toImage();
        const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
        return QColor(c.red(), c.green(), c.blue());
    }

    TEST_FUNCTION(testCompactIconFollowsPalette)
    {
        TEST_START;

        const QPalette saved = QApplication::palette();
        QtLLM::ChatDockWidget dock;
        auto* button = dock.findChild<QPushButton*>("qtllm_compactButton");
        TEST_ASSERT_TRUE(button != nullptr);

        const QColor light(240, 240, 240), dark(20, 20, 20);
        const QColor lightDis(200, 200, 200), darkDis(60, 60, 60);
        auto apply = [](const QColor& on, const QColor& off) {
            QPalette p = QApplication::palette();
            p.setColor(QPalette::ButtonText, on);
            p.setColor(QPalette::Disabled, QPalette::ButtonText, off);
            QApplication::setPalette(p);
            // Qt 6 posts ApplicationPaletteChange to top-level widgets without a
            // native window (this unshown dock); Qt 5 sent it synchronously.
            QCoreApplication::sendPostedEvents();
        };

        apply(light, lightDis);
        TEST_ASSERT_TRUE(glyphColor(button, QIcon::Normal) == light);
        apply(dark, darkDis);
        TEST_ASSERT_TRUE(glyphColor(button, QIcon::Normal) == dark);
        TEST_ASSERT_TRUE(glyphColor(button, QIcon::Disabled) == darkDis);
        apply(light, lightDis);
        TEST_ASSERT_TRUE(glyphColor(button, QIcon::Normal) == light);
        TEST_ASSERT_TRUE(glyphColor(button, QIcon::Disabled) == lightDis);

        QApplication::setPalette(saved);
    }

};

TEST_INSTANTIATE(TST_ChatDockWidget);
