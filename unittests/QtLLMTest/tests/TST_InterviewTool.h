#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include <QJsonObject>
#include <QJsonArray>
#ifdef UNITTEST_GUI_ENABLED
#include "FakeApi.h"
#include <QEventLoop>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <functional>
#endif


class TST_InterviewTool : public UnitTest::Test
{
    TEST_CLASS(TST_InterviewTool)
public:
    TST_InterviewTool()
        : Test("TST_InterviewTool")
    {
        ADD_TEST(TST_InterviewTool::testNameAndDescription);
        ADD_TEST(TST_InterviewTool::testSchemaTopLevel);
        ADD_TEST(TST_InterviewTool::testSchemaQuestionItem);
        ADD_TEST(TST_InterviewTool::testSchemaOptionItem);
        ADD_TEST(TST_InterviewTool::testRegisterOnClient);
#ifdef UNITTEST_GUI_ENABLED
        ADD_TEST(TST_InterviewTool::testAnswerArrivesWhenCardFinishes);
        ADD_TEST(TST_InterviewTool::testCancelRemovesCard);
#endif
    }

private:

    TEST_FUNCTION(testNameAndDescription)
    {
        TEST_START;

        TEST_COMPARE(QtLLM::InterviewTool::name(), QString("ask_user_question"));
        TEST_ASSERT(!QtLLM::InterviewTool::description().isEmpty());
    }


    TEST_FUNCTION(testSchemaTopLevel)
    {
        TEST_START;

        QJsonObject schema = QtLLM::InterviewTool::parameterSchema();
        TEST_COMPARE(schema["type"].toString(), QString("object"));

        QJsonArray required = schema["required"].toArray();
        TEST_COMPARE(required.size(), 1);
        TEST_COMPARE(required[0].toString(), QString("questions"));

        QJsonObject questions = schema["properties"].toObject()["questions"].toObject();
        TEST_COMPARE(questions["type"].toString(), QString("array"));
        TEST_COMPARE(questions["minItems"].toInt(), 1);
        TEST_COMPARE(questions["maxItems"].toInt(), 4);
    }


    TEST_FUNCTION(testSchemaQuestionItem)
    {
        TEST_START;

        QJsonObject schema = QtLLM::InterviewTool::parameterSchema();
        QJsonObject item = schema["properties"].toObject()["questions"].toObject()
                                 ["items"].toObject();
        TEST_COMPARE(item["type"].toString(), QString("object"));

        QJsonObject props = item["properties"].toObject();
        TEST_ASSERT(props.contains("question"));
        TEST_ASSERT(props.contains("header"));
        TEST_ASSERT(props.contains("multiSelect"));
        TEST_ASSERT(props.contains("allowCustom"));
        TEST_ASSERT(props.contains("options"));
        TEST_COMPARE(props["multiSelect"].toObject()["type"].toString(), QString("boolean"));

        QJsonArray required = item["required"].toArray();
        TEST_ASSERT(required.contains(QJsonValue("question")));
        TEST_ASSERT(required.contains(QJsonValue("options")));
    }


    TEST_FUNCTION(testSchemaOptionItem)
    {
        TEST_START;

        QJsonObject schema = QtLLM::InterviewTool::parameterSchema();
        QJsonObject options = schema["properties"].toObject()["questions"].toObject()
                                    ["items"].toObject()["properties"].toObject()
                                    ["options"].toObject();
        TEST_COMPARE(options["type"].toString(), QString("array"));
        TEST_COMPARE(options["minItems"].toInt(), 2);
        TEST_COMPARE(options["maxItems"].toInt(), 4);

        QJsonObject optionItem = options["items"].toObject();
        QJsonObject optionProps = optionItem["properties"].toObject();
        TEST_ASSERT(optionProps.contains("label"));
        TEST_ASSERT(optionProps.contains("description"));

        QJsonArray required = optionItem["required"].toArray();
        TEST_ASSERT(required.contains(QJsonValue("label")));
        TEST_ASSERT(!required.contains(QJsonValue("description")));
    }


    TEST_FUNCTION(testRegisterOnClient)
    {
        TEST_START;

        // Registering with a null chat widget must not crash; the handler
        // guards with QPointer and returns an error result if invoked.
        QtLLM::Client client("dummy-key");
        QtLLM::InterviewTool::registerOn(&client, nullptr);
    }

#ifdef UNITTEST_GUI_ENABLED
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

    static QJsonObject oneQuestion()
    {
        return QJsonObject{{"questions", QJsonArray{QJsonObject{
            {"question", "Which one?"},
            {"options", QJsonArray{QJsonObject{{"label", "A"}}, QJsonObject{{"label", "B"}}}}}}}};
    }

    // Skip is the first push button of the card (Submit follows it).
    static void skipCard(QtLLM::InterviewWidget* card)
    {
        card->findChildren<QPushButton*>().first()->click();
    }

    // The tool returns at once with the card shown, no nested event loop runs
    // while it waits, and the result arrives when the user skips.
    TEST_FUNCTION(testAnswerArrivesWhenCardFinishes)
    {
        TEST_START;

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("fake_key");
        QtLLM::InterviewTool::registerOn(&client, &chat);
        // A regression back to a blocking loop would hold callTool() forever.
        QTimer::singleShot(5000, &chat, [&chat]() {
            if (auto* card = chat.findChild<QtLLM::InterviewWidget*>())
                skipCard(card);
        });

        const int spinLevel = deepestLoopLevel();   // no dialog open yet
        QJsonObject result;
        bool answered = false;
        client.callTool("ask_user_question", oneQuestion(),
                        [&](const QJsonObject& r) { result = r; answered = true; });

        QtLLM::InterviewWidget* card = chat.findChild<QtLLM::InterviewWidget*>();
        TEST_ASSERT(card != nullptr);
        TEST_ASSERT(!answered);
        QLabel* thinking = chat.findChild<QLabel*>("qtllm_loadingLabel");
        TEST_ASSERT(thinking != nullptr);
        TEST_ASSERT(deepestLoopLevel() <= spinLevel);  // no loop nested for the open dialog
        TEST_ASSERT(!answered);

        skipCard(card);
        TEST_ASSERT(spinUntil([&]() { return answered; }));
        TEST_COMPARE(result["status"].toString(), QString("skipped"));
        TEST_ASSERT(thinking->isHidden());             // not loading: stays hidden
    }

    // Client::cancelRequest() while the model waits on the card removes it.
    TEST_FUNCTION(testCancelRemovesCard)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::toolUseReply("ask_user_question", oneQuestion()));
        api.replies.enqueue(FakeApi::textReply("unused"));

        QtLLM::ChatDockWidget chat;
        QtLLM::Client client("key", api.url());
        QtLLM::InterviewTool::registerOn(&client, &chat);
        QLabel* thinking = chat.findChild<QLabel*>("qtllm_loadingLabel");
        TEST_ASSERT(thinking != nullptr);

        chat.setLoading(true);
        TEST_ASSERT(!thinking->isHidden());
        client.sendPrompt("go");
        QPointer<QtLLM::InterviewWidget> card;
        TEST_ASSERT(spinUntil([&]() { card = chat.findChild<QtLLM::InterviewWidget*>(); return !card.isNull(); }));
        TEST_ASSERT(client.isBusy());
        TEST_ASSERT(thinking->isHidden());             // "Thinking..." is off while the card waits

        client.cancelRequest();
        TEST_ASSERT(!thinking->isHidden());            // still loading: back on
        TEST_ASSERT(spinUntil([&]() { return card.isNull(); }));
        TEST_ASSERT(!client.isBusy());
        spinUntil([]() { return false; }, 100);
        TEST_COMPARE(api.messageRequests, 1);          // nothing was sent for the removed card
    }
#endif
};

TEST_INSTANTIATE(TST_InterviewTool);
