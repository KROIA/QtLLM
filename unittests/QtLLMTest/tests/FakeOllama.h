#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>

// A canned Ollama server on a loopback port.
//
// Every POST /api/chat is answered with the next queued body (an empty queue
// answers with an error object). POST /api/show answers with `capabilities`;
// `noCapabilities` leaves the field out, as an older Ollama does.
struct FakeOllama
{
    QQueue<QByteArray> replies;
    QList<QByteArray>  bodies;          // /api/chat request bodies, in order
    int                showRequests = 0;
    QStringList        capabilities{"completion", "tools"};
    bool               noCapabilities = false;
    QHash<QTcpSocket*, QByteArray> buffers;
    // Last member on purpose: destroyed first, closing the sockets whose
    // handlers still use the members above.
    QTcpServer         server;

    FakeOllama()
    {
        server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&server, &QTcpServer::newConnection, [this]() {
            while (QTcpSocket* socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::readyRead, [this, socket]() { onData(socket); });
                QObject::connect(socket, &QTcpSocket::disconnected, [this, socket]() {
                    buffers.remove(socket);
                    socket->deleteLater();
                });
            }
        });
    }

    QString url() const
    {
        return QString("http://127.0.0.1:%1").arg(server.serverPort());
    }

    QJsonObject body(int i) const
    {
        return QJsonDocument::fromJson(bodies.value(i)).object();
    }

    // A non-streamed /api/chat answer.
    static QByteArray chat(const QString& text, const QJsonArray& toolCalls = QJsonArray(),
                           const QString& thinking = QString())
    {
        QJsonObject message{{"role", "assistant"}, {"content", text}};
        if (!toolCalls.isEmpty())
            message["tool_calls"] = toolCalls;
        if (!thinking.isEmpty())
            message["thinking"] = thinking;
        return QJsonDocument(QJsonObject{{"message", message}, {"done", true},
                                         {"prompt_eval_count", 5}, {"eval_count", 2}})
            .toJson(QJsonDocument::Compact);
    }

    static QJsonObject toolCall(const QString& name, const QJsonObject& arguments = QJsonObject())
    {
        return QJsonObject{{"function", QJsonObject{{"name", name}, {"arguments", arguments}}}};
    }

    // The streamed form: one JSON object per line, thinking before content.
    static QByteArray stream(const QString& thinking, const QString& text)
    {
        auto line = [](const QJsonObject& message, bool done) {
            QJsonObject obj{{"message", message}, {"done", done}};
            if (done) {
                obj["prompt_eval_count"] = 5;
                obj["eval_count"] = 2;
            }
            return QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
        };
        return line(QJsonObject{{"role", "assistant"}, {"content", ""}, {"thinking", thinking}}, false)
             + line(QJsonObject{{"role", "assistant"}, {"content", text}}, false)
             + line(QJsonObject{{"role", "assistant"}, {"content", ""}}, true);
    }

private:
    void onData(QTcpSocket* socket)
    {
        QByteArray& buffer = buffers[socket];
        buffer += socket->readAll();
        const int headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0)
            return;
        const QByteArray head = buffer.left(headerEnd).toLower();
        int length = 0;
        const int pos = head.indexOf("content-length:");
        if (pos >= 0) {
            int lineEnd = head.indexOf('\r', pos);
            if (lineEnd < 0)
                lineEnd = head.size();
            length = head.mid(pos + 15, lineEnd - pos - 15).trimmed().toInt();
        }
        if (buffer.size() < headerEnd + 4 + length)
            return;

        const QByteArray requestLine = buffer.left(buffer.indexOf('\r'));
        const QByteArray requestBody = buffer.mid(headerEnd + 4, length);
        buffer.clear();

        QByteArray body = "{}";
        if (requestLine.startsWith("POST /api/chat ")) {
            bodies.append(requestBody);
            body = replies.isEmpty() ? QByteArray("{\"error\":\"no reply queued\"}") : replies.dequeue();
        } else if (requestLine.startsWith("POST /api/show ")) {
            ++showRequests;
            QJsonObject show{{"details", QJsonObject()}};
            if (!noCapabilities)
                show["capabilities"] = QJsonArray::fromStringList(capabilities);
            body = QJsonDocument(show).toJson(QJsonDocument::Compact);
        } else if (requestLine.startsWith("GET /api/tags ")) {
            body = "{\"models\":[]}";
        }
        const QByteArray contentType = body.contains("\n") ? "application/x-ndjson" : "application/json";
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + contentType
            + "\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size())
            + "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
};
