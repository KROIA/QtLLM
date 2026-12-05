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

const QLatin1String kFunctionOpen("<function=");
const QLatin1String kFunctionClose("</function>");
const QLatin1String kParameterOpen("<parameter=");
const QLatin1String kParameterClose("</parameter>");

// Drops leading <tool_call> / </tool_call> / </function> tags.
QString skipXmlTags(QString text)
{
    text = text.trimmed();
    for (bool again = true; again;) {
        again = false;
        for (const QLatin1String tag : {kToolCallOpen, kToolCallClose, kFunctionClose}) {
            if (text.startsWith(tag)) {
                text = text.mid(tag.size()).trimmed();
                again = true;
            }
        }
    }
    return text;
}

bool isStringSchema(const QJsonObject& schema)
{
    const QJsonValue type = schema["type"];
    if (type.isString() && type.toString() == QLatin1String("string"))
        return true;
    for (const QJsonValue& entry : type.toArray()) {
        if (entry.toString() == QLatin1String("string"))
            return true;
    }
    for (const char* key : {"anyOf", "oneOf"}) {
        for (const QJsonValue& branch : schema[QLatin1String(key)].toArray()) {
            if (isStringSchema(branch.toObject()))
                return true;
        }
    }
    return false;
}

// One leading and one trailing newline are the tag layout, everything else is
// the value (code, file content). A one-line value is trimmed.
QString xmlValue(const QString& raw)
{
    if (!raw.contains(QLatin1Char('\n')))
        return raw.trimmed();
    QString value = raw;
    if (value.startsWith(QLatin1String("\r\n")))
        value.remove(0, 2);
    else if (value.startsWith(QLatin1Char('\n')))
        value.remove(0, 1);
    if (value.endsWith(QLatin1String("\r\n")))
        value.chop(2);
    else if (value.endsWith(QLatin1Char('\n')))
        value.chop(1);
    return value;
}

// The XML form Qwen3-Coder writes: <function=NAME><parameter=KEY>VALUE</parameter></function>,
// optionally inside <tool_call>, after prose; closing tags may be missing at the end.
QList<ProtocolBase::TextToolCall> parseXmlCalls(const QString& text, const QStringList& knownTools,
                                                const QList<QJsonObject>& schemas)
{
    const int start = text.indexOf(kFunctionOpen);
    if (start < 0 || text.contains(kFence))
        return {};
    QString prose = text.left(start).trimmed();
    if (prose.endsWith(kToolCallOpen))
        prose.chop(kToolCallOpen.size());
    QList<ProtocolBase::TextToolCall> calls;
    QString body = text.mid(start);
    while (body.startsWith(kFunctionOpen)) {
        const int nameEnd = body.indexOf(QLatin1Char('>'));
        if (nameEnd < 0)
            return {};
        const QString name = body.mid(kFunctionOpen.size(), nameEnd - kFunctionOpen.size()).trimmed();
        if (!knownTools.contains(name))
            return {};
        // The call ends at its </function>, else where the next call or the
        // </tool_call> starts, else with the text.
        int end = body.size();
        for (const QLatin1String stop : {kFunctionClose, kToolCallClose, kFunctionOpen}) {
            const int at = body.indexOf(stop, nameEnd + 1);
            if (at >= 0)
                end = qMin(end, at);
        }
        const QString inner = body.mid(nameEnd + 1, end - nameEnd - 1);

        QJsonObject props;
        for (const QJsonObject& schema : schemas) {
            const QJsonObject function = schema["function"].toObject();
            if (function["name"].toString() == name)
                props = function["parameters"].toObject()["properties"].toObject();
        }
        QJsonObject args;
        int tail = 0;   // where the text after the last parameter starts
        for (int pos = inner.indexOf(kParameterOpen); pos >= 0;) {
            const int keyEnd = inner.indexOf(QLatin1Char('>'), pos);
            if (keyEnd < 0)
                return {};
            const QString key = inner.mid(pos + kParameterOpen.size(), keyEnd - pos - kParameterOpen.size()).trimmed();
            const int next = inner.indexOf(kParameterOpen, keyEnd);
            int valueEnd = inner.indexOf(kParameterClose, keyEnd);
            if (valueEnd < 0 || (next >= 0 && next < valueEnd))
                valueEnd = next < 0 ? inner.size() : next;
            const QString value = xmlValue(inner.mid(keyEnd + 1, valueEnd - keyEnd - 1));
            // Scalars are no JSON document of their own: wrap them in an array.
            const QJsonArray parsed = QJsonDocument::fromJson(("[" + value.trimmed() + "]").toUtf8()).array();
            if (!isStringSchema(props[key].toObject()) && parsed.size() == 1)
                args[key] = parsed[0];
            else
                args[key] = value;
            tail = inner.indexOf(kParameterClose, valueEnd) == valueEnd ? valueEnd + int(kParameterClose.size())
                                                                        : valueEnd;
            pos = next;
        }
        // Prose after the last parameter is no call.
        if (!inner.mid(tail).trimmed().isEmpty())
            return {};
        calls.append(ProtocolBase::TextToolCall{name, args, QString()});
        body = skipXmlTags(body.mid(end));
    }
    if (calls.isEmpty() || !body.isEmpty())
        return {};
    calls[0].prose = prose;
    return calls;
}

} // namespace

QList<ProtocolBase::TextToolCall> ProtocolBase::parseTextToolCalls(const QString& text,
                                                                   const QStringList& knownTools,
                                                                   bool bareOnly,
                                                                   const QList<QJsonObject>& toolSchemas)
{
    QList<TextToolCall> calls;
    QString rest = text.trimmed();
    if (bareOnly) {
        if (!appendCall(QJsonDocument::fromJson(rest.toUtf8()).object(), knownTools, calls))
            return {};
        return calls;
    }
    calls = parseXmlCalls(rest, knownTools, toolSchemas);
    if (!calls.isEmpty())
        return calls;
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
            || after.startsWith(kFunctionOpen) || QString(kFunctionOpen).startsWith(after)
            || (after.startsWith(QLatin1Char('`')) && mayBeTextToolCall(after));
    }

    return head.startsWith(kFunctionOpen) || QString(kFunctionOpen).startsWith(head)
        || QString(kFence).startsWith(head) || QString(kToolCallOpen).startsWith(head);
}

namespace {

// Whether the XML tag at `at` (a <function= or <tool_call>) may still become a
// call parseXmlCalls() accepts; false releases the text as an answer.
bool xmlTagAlive(const QString& text, int at, const QStringList& knownTools)
{
    if (text.mid(at, kToolCallOpen.size()) == kToolCallOpen) {
        const QString after = text.mid(at + kToolCallOpen.size()).trimmed();
        if (after.startsWith(kFunctionOpen))
            return xmlTagAlive(text, text.indexOf(kFunctionOpen, at), knownTools);
        return after.isEmpty() || QString(kFunctionOpen).startsWith(after);
    }
    const int nameEnd = text.indexOf(QLatin1Char('>'), at);
    const QString name = text.mid(at + kFunctionOpen.size(),
                                  (nameEnd < 0 ? int(text.size()) : nameEnd) - at - int(kFunctionOpen.size())).trimmed();
    if (nameEnd < 0) {
        for (const QString& known : knownTools) {
            if (known.startsWith(name))
                return true;
        }
        return false;
    }
    if (!knownTools.contains(name))
        return false;
    const int close = text.indexOf(kFunctionClose, nameEnd);
    if (close < 0)
        return true;
    const QString after = skipXmlTags(text.mid(close));
    return after.isEmpty() || after.startsWith(kFunctionOpen) || QString(kFunctionOpen).startsWith(after)
        || QString(kToolCallOpen).startsWith(after);
}

} // namespace

int ProtocolBase::streamableLength(const QString& text, bool bareOnly, const QStringList& knownTools, int from)
{
    // Once something was emitted the head cannot hold the whole text any more.
    if (from == 0 && mayBeTextToolCall(text, bareOnly))
        return 0;
    if (bareOnly)
        return int(text.size());
    // The XML form may follow prose: hold from its first live tag on. Only
    // the text from just before `from` on needs a scan.
    const int scanFrom = qMax(0, from - int(kToolCallOpen.size()));
    int hold = text.size();
    for (const QLatin1String tag : {kFunctionOpen, kToolCallOpen}) {
        for (int at = text.indexOf(tag, scanFrom); at >= 0; at = text.indexOf(tag, at + 1)) {
            if (xmlTagAlive(text, at, knownTools)) {
                hold = qMin(hold, at);
                break;
            }
        }
        for (int k = qMin(int(text.size()), int(tag.size()) - 1); k > 0; --k) {
            if (text.endsWith(QString(tag).left(k))) {
                hold = qMin(hold, int(text.size()) - k);
                break;
            }
        }
    }
    return hold;
}

} // namespace QtLLM
