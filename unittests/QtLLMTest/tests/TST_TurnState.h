#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "FakeOpenAi.h"
#include <QEventLoop>
#include <QTimer>
#include <functional>

// Client::isBusy(), cancelRequest() guarantees, responseFailed(), isAvailable()
// against the canned OpenAI endpoint.
class TST_TurnState : public UnitTest::Test
{
    TEST_CLASS(TST_TurnState)
public:
    TST_TurnState()
        : Test("TST_TurnState")
    {
        ADD_TEST(TST_TurnState::testBusyFollowsTheTurn);
        ADD_TEST(TST_TurnState::testCancelInsideDeltaStopsDelivery);
        ADD_TEST(TST_TurnState::testResponseFailed);
        ADD_TEST(TST_TurnState::testAvailability);
        ADD_TEST(TST_TurnState::testEmptyModelListIsAvailable);
        ADD_TEST(TST_TurnState::testStaleModelFetchIsDropped);
        ADD_TEST(TST_TurnState::testCancelAndResendInsideDelta);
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

    TEST_FUNCTION(testBusyFollowsTheTurn)
    {
        TEST_START;

        FakeOpenAi server;
        server.enqueue(FakeOpenAi::completion("hi"));
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());
        client.setModel("m1");
        client.setStreamingEnabled(false);

        QList<bool> changes;
        bool busyInReady = true;
        bool ready = false;
        QObject::connect(&client, &QtLLM::Client::busyChanged, [&](bool b) { changes.append(b); });
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString&) {
            busyInReady = client.isBusy();
            ready = true;
        });

        TEST_ASSERT(!client.isBusy());
        client.sendPrompt("one");
        TEST_ASSERT(client.isBusy());
        TEST_ASSERT(spinUntil([&]() { return ready; }));
        TEST_ASSERT(!busyInReady);
        TEST_ASSERT(!client.isBusy());
        TEST_COMPARE(changes.size(), 2);

        // cancelRequest() ends it, once; a second cancel changes nothing.
        server.silent = true;
        client.sendPrompt("two");
        TEST_ASSERT(client.isBusy());
        client.cancelRequest();
        client.cancelRequest();
        TEST_ASSERT(!client.isBusy());
        TEST_COMPARE(changes.size(), 4);
        TEST_ASSERT(changes[2] && !changes[3]);
    }

    // Three deltas arrive in one network read; cancelling in the first one
    // must stop the other two, and no answer or error follows.
    TEST_FUNCTION(testCancelInsideDeltaStopsDelivery)
    {
        TEST_START;

        FakeOpenAi server;
        server.enqueue(FakeOpenAi::sse({
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "one "}}),
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "two "}}),
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "three"}}, "stop")}));
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());
        client.setModel("m1");

        QStringList deltas;
        int ready = 0, errors = 0;
        QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString& text) {
            deltas.append(text);
            client.cancelRequest();
        });
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString&) { ++ready; });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString&) { ++errors; });

        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return !deltas.isEmpty(); }));
        // Give a late (wrongly delivered) delta or the end of the reply time to show up.
        spinUntil([]() { return false; }, 300);
        TEST_COMPARE(deltas.size(), 1);
        TEST_COMPARE(deltas[0], QString("one "));
        TEST_COMPARE(ready, 0);
        TEST_COMPARE(errors, 0);
        TEST_ASSERT(!client.isBusy());
    }

    TEST_FUNCTION(testResponseFailed)
    {
        TEST_START;

        FakeOpenAi server;
        server.enqueue(QByteArray("{\"error\":{\"message\":\"bad model\"}}"), 404);
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());
        client.setModel("m1");
        client.setStreamingEnabled(false);

        QStringList failed, errors;
        int ready = 0;
        QObject::connect(&client, &QtLLM::Client::responseFailed, [&](const QString& m) { failed.append(m); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& m) { errors.append(m); });
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString&) { ++ready; });

        client.sendPrompt("x");
        TEST_ASSERT(spinUntil([&]() { return !failed.isEmpty(); }));
        TEST_COMPARE(failed.size(), 1);
        TEST_COMPARE(errors, failed);
        TEST_COMPARE(ready, 0);
        TEST_ASSERT(!client.isBusy());

        // A models fetch is not a turn.
        failed.clear();
        client.fetchAvailableModels();
        spinUntil([]() { return false; }, 200);
        TEST_ASSERT(failed.isEmpty());
    }

    TEST_FUNCTION(testAvailability)
    {
        TEST_START;

        FakeOpenAi server;
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());
        QList<bool> changes;
        QObject::connect(&client, &QtLLM::Client::availabilityChanged, [&](bool a) { changes.append(a); });

        // The constructor probes the model list.
        TEST_ASSERT(spinUntil([&]() { return client.isAvailable(); }));
        TEST_COMPARE(changes.size(), 1);

        // An HTTP error answer does not flip it.
        server.enqueue(QByteArray("{\"error\":{\"message\":\"nope\"}}"), 400);
        client.setStreamingEnabled(false);
        client.sendPrompt("x");
        spinUntil([&]() { return !client.isBusy(); });
        TEST_ASSERT(client.isAvailable());

        // A new endpoint is unknown until probed, and nothing listens there.
        client.setEndpointUrl("http://127.0.0.1:1/v1");
        TEST_ASSERT(!client.isAvailable());
        bool fetched = false;
        QObject::connect(&client, &QtLLM::Client::modelsAvailable, [&](const QStringList&) { fetched = true; });
        client.fetchAvailableModels();
        TEST_ASSERT(spinUntil([&]() { return fetched; }));
        TEST_ASSERT(!client.isAvailable());

        // Pointing back and probing again makes it available.
        client.setEndpointUrl(server.baseUrl());
        client.fetchAvailableModels();
        TEST_ASSERT(spinUntil([&]() { return client.isAvailable(); }));

        // A turn failing at the network level marks it unavailable.
        client.setEndpointUrl("http://127.0.0.1:1/v1");
        client.sendPrompt("y");
        TEST_ASSERT(spinUntil([&]() { return !client.isBusy(); }));
        TEST_ASSERT(!client.isAvailable());
    }

    // A reachable server without models is available; it has no models.
    TEST_FUNCTION(testEmptyModelListIsAvailable)
    {
        TEST_START;

        FakeOpenAi server;
        server.noModels = true;
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());
        int fetched = 0;
        QStringList models{"unset"};
        QObject::connect(&client, &QtLLM::Client::modelsAvailable, [&](const QStringList& m) {
            ++fetched;
            models = m;
        });
        TEST_ASSERT(spinUntil([&]() { return fetched > 0; }));
        TEST_ASSERT(models.isEmpty());
        TEST_ASSERT(client.isAvailable());

        // A server that answers with something else than a model list is not.
        QtLLM::Client other(QtLLM::Provider::OpenAI, server.baseUrl());
        other.setEndpointUrl("http://127.0.0.1:1/v1");
        int otherFetched = 0;
        QObject::connect(&other, &QtLLM::Client::modelsAvailable, [&](const QStringList&) { ++otherFetched; });
        other.fetchAvailableModels();
        // A refused connection takes ~2 s on Windows, much longer on a loaded machine (QL-76).
        TEST_ASSERT(spinUntil([&]() { return otherFetched > 0; }, 30000));
        TEST_ASSERT(!other.isAvailable());
    }

    // A model list still on its way from the old endpoint must not answer for the new one.
    TEST_FUNCTION(testStaleModelFetchIsDropped)
    {
        TEST_START;

        FakeOpenAi server;
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());   // fetches from the server
        int fetched = 0;
        QObject::connect(&client, &QtLLM::Client::modelsAvailable, [&](const QStringList&) { ++fetched; });

        client.setEndpointUrl("http://127.0.0.1:1/v1");
        client.fetchAvailableModels();
        TEST_ASSERT(spinUntil([&]() { return fetched > 0; }));
        spinUntil([]() { return false; }, 300);
        TEST_COMPARE(fetched, 1);
        TEST_ASSERT(!client.isAvailable());
    }

    // cancelRequest() and a new sendPrompt() in a delta handler: the rest of
    // the old read must not reach the new turn.
    TEST_FUNCTION(testCancelAndResendInsideDelta)
    {
        TEST_START;

        FakeOpenAi server;
        server.enqueue(FakeOpenAi::sse({
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "one "}}),
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "two "}}),
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "three"}}, "stop")}));
        server.enqueue(FakeOpenAi::sse({
            FakeOpenAi::deltaChunk(QJsonObject{{"content", "new"}}, "stop")}));
        QtLLM::Client client(QtLLM::Provider::OpenAI, server.baseUrl());
        client.setModel("m1");

        QStringList deltas, answers;
        int errors = 0;
        QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString& text) {
            deltas.append(text);
            if (deltas.size() == 1) {
                client.cancelRequest();
                client.sendPrompt("again");
            }
        });
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& t) { answers.append(t); });
        QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString&) { ++errors; });

        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return !answers.isEmpty(); }));
        spinUntil([]() { return false; }, 300);
        TEST_COMPARE(deltas, QStringList({"one ", "new"}));
        TEST_COMPARE(answers, QStringList({"new"}));
        TEST_COMPARE(errors, 0);
        TEST_ASSERT(!client.isBusy());
    }
};

TEST_INSTANTIATE(TST_TurnState);
