#include "ProtocolBase.h"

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

} // namespace QtLLM
