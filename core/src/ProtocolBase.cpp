#include "ProtocolBase.h"
#include <QJsonDocument>

namespace QtLLM {

QString effortName(Effort effort)
{
    switch (effort) {
    case Effort::Low:     return QStringLiteral("low");
    case Effort::Medium:  return QStringLiteral("medium");
    case Effort::High:    return QStringLiteral("high");
    case Effort::XHigh:   return QStringLiteral("xhigh");
    case Effort::Max:     return QStringLiteral("max");
    case Effort::Default: break;
    }
    return QString();
}

} // namespace QtLLM
namespace QtLLM {
ProtocolBase::ProtocolBase(QObject* parent) : QObject(parent) {}
ProtocolBase::~ProtocolBase() = default;

namespace {

const QLatin1String kUpdateOpen("<system-prompt-update>\n");
const QLatin1String kUpdateClose("\n</system-prompt-update>");

// The text a user message starts with: string content, or its first text part.
QString leadingText(const QJsonObject& message)
{
    const QJsonValue content = message["content"];
    if (content.isString())
        return content.toString();
    for (const QJsonValue& part : content.toArray()) {
        if (part.toObject()["type"].toString() == QLatin1String("text"))
            return part.toObject()["text"].toString();
    }
    return QString();
}

} // namespace

QString ProtocolBase::systemPromptUpdateText(const QString& prompt)
{
    return QString(kUpdateOpen)
         + QStringLiteral("The system prompt has changed; the following replaces it in full:\n\n")
         + (prompt.isEmpty() ? QStringLiteral("(no system prompt)") : prompt)
         + kUpdateClose;
}

bool ProtocolBase::startsWithSystemPromptUpdate(const QString& text)
{
    return text.startsWith(kUpdateOpen);
}

QString ProtocolBase::withoutSystemPromptUpdate(const QString& text)
{
    QString rest = text;
    // ponytail: first closing tag ends the update; a prompt containing the
    // closing tag itself would cut early.
    const int end = text.indexOf(kUpdateClose);
    if (startsWithSystemPromptUpdate(text) && end >= 0) {
        rest = text.mid(end + kUpdateClose.size());
        if (rest.startsWith(QLatin1String("\n\n")))
            rest.remove(0, 2);
    }
    // Undoes escapeSystemPromptUpdateTag(): the user's text as typed.
    if (rest.startsWith(QLatin1Char(' ')) && startsWithSystemPromptUpdate(rest.mid(1)))
        rest.remove(0, 1);
    return rest;
}

QString ProtocolBase::escapeSystemPromptUpdateTag(const QString& text)
{
    return startsWithSystemPromptUpdate(text) ? QStringLiteral(" ") + text : text;
}

QJsonObject ProtocolBase::summaryMessage(const QString& summary)
{
    return QJsonObject{
        {"role", "user"},
        {"content", QStringLiteral("<conversation-summary>\n%1\n</conversation-summary>\n\n"
                                   "(The earlier conversation was compacted into the summary above. "
                                   "Continue from it.)").arg(summary.trimmed())}};
}

QString ProtocolBase::dueSystemPromptUpdate(const QJsonArray& history, const QString& desired,
                                            QString& wire)
{
    if (history.isEmpty()) {
        wire = desired;
        return QString();
    }
    QString seen;
    for (int i = history.size() - 1; i >= 0 && seen.isEmpty(); --i) {
        const QJsonObject message = history[i].toObject();
        if (message["role"].toString() != QLatin1String("user"))
            continue;
        const QString text = leadingText(message);
        if (startsWithSystemPromptUpdate(text))
            seen = text;
    }
    if (seen.isEmpty())
        seen = systemPromptUpdateText(wire);
    const QString update = systemPromptUpdateText(desired);
    if (seen == update || seen.startsWith(update + QLatin1String("\n\n")))
        return QString();
    return update;
}

void ProtocolBase::prefixUserText(QJsonObject& message, const QString& prefix)
{
    const QJsonValue content = message["content"];
    if (!content.isArray()) {
        const QString text = content.toString();
        message["content"] = text.isEmpty() ? prefix : prefix + QLatin1String("\n\n") + text;
        return;
    }
    QJsonArray parts = content.toArray();
    for (int i = 0; i < parts.size(); ++i) {
        QJsonObject part = parts[i].toObject();
        if (part["type"].toString() != QLatin1String("text"))
            continue;
        const QString text = part["text"].toString();
        part["text"] = text.isEmpty() ? prefix : prefix + QLatin1String("\n\n") + text;
        parts[i] = part;
        message["content"] = parts;
        return;
    }
    parts.prepend(QJsonObject{{"type", "text"}, {"text", prefix}});
    message["content"] = parts;
}

namespace {

const QLatin1String kToolCallOpen("<tool_call>");
const QLatin1String kToolCallClose("</tool_call>");
const QLatin1String kFence("```");

// The JSON inside a ``` fence that is the whole text; other text unchanged.
// Empty when the fence is not the whole text.
QString unfenced(const QString& text)
{
    if (!text.startsWith(kFence))
        return text;
    const int bodyStart = text.indexOf(QLatin1Char('\n'));
    if (bodyStart < 0 || !text.endsWith(kFence) || text.count(QString(kFence)) != 2)
        return QString();
    // Same rule as mayBeTextToolCall(): a call shown while streaming must not run.
    const QString info = text.mid(kFence.size(), bodyStart - kFence.size()).trimmed();
    if (!info.isEmpty() && info.compare(QLatin1String("json"), Qt::CaseInsensitive) != 0)
        return QString();
    return text.mid(bodyStart + 1, text.size() - kFence.size() - bodyStart - 1);
}

bool appendCall(const QJsonValue& value, const QStringList& knownTools,
                QList<ProtocolBase::TextToolCall>& calls)
{
    const QJsonObject obj = value.toObject();
    const QString name = obj["name"].toString();
    if (!value.isObject() || !knownTools.contains(name))
        return false;
    QJsonValue args;
    for (const char* key : {"arguments", "parameters", "input"}) {
        if (obj.contains(QLatin1String(key))) {
            args = obj[QLatin1String(key)];
            break;
        }
    }
    if (args.isString()) {
        const QJsonDocument doc = QJsonDocument::fromJson(args.toString().toUtf8());
        if (!doc.isObject() && !args.toString().trimmed().isEmpty())
            return false;
        args = doc.object();
    }
    if (!args.isObject() && !args.isNull() && !args.isUndefined())
        return false;
    calls.append(ProtocolBase::TextToolCall{name, args.toObject()});
    return true;
}

} // namespace

QList<ProtocolBase::TextToolCall> ProtocolBase::parseTextToolCalls(const QString& text,
                                                                   const QStringList& knownTools,
                                                                   bool bareOnly)
{
    QList<TextToolCall> calls;
    QString rest = text.trimmed();
    if (bareOnly) {
        if (!appendCall(QJsonDocument::fromJson(rest.toUtf8()).object(), knownTools, calls))
            return {};
        return calls;
    }
    if (rest.startsWith(kToolCallOpen)) {
        while (!rest.isEmpty()) {
            const int end = rest.indexOf(kToolCallClose);
            if (!rest.startsWith(kToolCallOpen) || end < 0)
                return {};
            const QString inner = unfenced(rest.mid(kToolCallOpen.size(), end - kToolCallOpen.size()).trimmed());
            const QJsonDocument doc = QJsonDocument::fromJson(inner.toUtf8());
            if (!appendCall(doc.object(), knownTools, calls))
                return {};
            rest = rest.mid(end + kToolCallClose.size()).trimmed();
        }
        return calls;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(unfenced(rest).trimmed().toUtf8());
    const QJsonArray values = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
    if (doc.isNull() || values.isEmpty())
        return {};
    for (const QJsonValue& value : values) {
        if (!appendCall(value, knownTools, calls))
            return {};
    }
    return calls;
}

bool ProtocolBase::mayBeTextToolCall(const QString& text, bool bareOnly)
{
    int start = 0;
    while (start < text.size() && text.at(start).isSpace())
        ++start;
    const QString head = text.mid(start);
    if (bareOnly)
        return head.isEmpty() || head.startsWith(QLatin1Char('{'));
    if (head.isEmpty() || head.startsWith(QLatin1Char('{')) || head.startsWith(QLatin1Char('[')))
        return true;

    if (head.startsWith(kFence)) {
        const QString rest = head.mid(kFence.size());
        const int newline = rest.indexOf(QLatin1Char('\n'));
        // The info string decides first: only none or "json" can hold a call;
        // "js" may still become "json".
        const QString info = (newline < 0 ? rest : rest.left(newline)).trimmed().toLower();
        if (newline < 0)
            return QStringLiteral("json").startsWith(info);
        if (!info.isEmpty() && info != QLatin1String("json"))
            return false;
        const QString body = rest.mid(newline + 1);
        return mayBeTextToolCall(body) && !body.trimmed().startsWith(QLatin1Char('`'));
    }

    if (head.startsWith(kToolCallOpen)) {
        const QString after = head.mid(kToolCallOpen.size()).trimmed();
        return after.isEmpty() || after.startsWith(QLatin1Char('{'))
            || (after.startsWith(QLatin1Char('`')) && mayBeTextToolCall(after));
    }

    return QString(kFence).startsWith(head) || QString(kToolCallOpen).startsWith(head);
}

} // namespace QtLLM
