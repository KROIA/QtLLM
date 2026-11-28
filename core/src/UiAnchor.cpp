#include "UiAnchor.h"

#include <QEvent>
#include <QJsonValue>
#include <QMetaObject>

#include <initializer_list>
#include <utility>

#if SH_LIBRARY_AVAILABLE == 1
#include "Anchor.h"
#include "AnchorWatcher.h"
#endif

namespace QtLLM
{

namespace
{

bool isPlain(const QJsonObject& ref)
{
    return ref.isEmpty() || (ref.size() == 1 && (ref.contains("at") || ref.contains("rect")));
}

// The whole widget, a point or a rect: the same with and without scripting.
UiAnchorPlace placePlain(QWidget* w, const QJsonObject& ref, const QWidget* root)
{
    UiAnchorPlace place;
    if (!w)
    {
        place.state = UiAnchorPlace::State::Gone;
        return place;
    }
    if (!root || (w != root && !root->isAncestorOf(w)) || !w->isVisibleTo(root))
        return place;
    QRect local = w->rect();
    const QJsonObject at = ref.value("at").toObject(), rect = ref.value("rect").toObject();
    if (ref.contains("at"))
        local = QRect(at.value("x").toInt(), at.value("y").toInt(), 1, 1);
    else if (ref.contains("rect"))
        local = QRect(rect.value("x").toInt(), rect.value("y").toInt(), rect.value("width").toInt(), rect.value("height").toInt());
    // A whole widget is cut by its parents only, a point or a rect by the widget too.
    QRect clip = root->rect();
    for (const QWidget* p = ref.isEmpty() ? w->parentWidget() : w; p && p != root; p = p->parentWidget())
        clip &= QRect(p->mapTo(root, QPoint()), p->size());
    place.rect = QRect(w->mapTo(root, local.topLeft()), local.size());
    if ((place.rect & clip).isEmpty())
        return place;
    place.state = UiAnchorPlace::State::Shown;
    place.clip = clip;
    return place;
}

#if SH_LIBRARY_AVAILABLE == 1
ScriptHost::Anchor toScriptHost(const UiAnchor& a)
{
    ScriptHost::Anchor s(a.widget, a.ref);
    s.clip = a.clip;
    s.follow = a.follow == UiAnchor::Follow::Item ? ScriptHost::Anchor::Follow::Item : ScriptHost::Anchor::Follow::Position;
    s.pinned = a.pinned;
    s.isPinned = a.isPinned;
    return s;
}
#else
bool fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return false;
}

bool numbers(const QJsonValue& value, std::initializer_list<const char*> keys)
{
    for (const char* key : keys)
    {
        if (!value.toObject().value(QLatin1String(key)).isDouble())
            return false;
    }
    return value.isObject();
}
#endif

} // namespace

UiAnchor::UiAnchor(QWidget* widget, const QJsonObject& ref)
    : widget(widget)
    , ref(ref)
{
}

bool UiAnchor::setFromJson(const QJsonObject& json, QString* error)
{
#if SH_LIBRARY_AVAILABLE == 1
    ScriptHost::Anchor s;
    if (!s.setFromJson(json, error))
        return false;
    ref = s.ref;
    clip = s.clip;
    follow = s.follow == ScriptHost::Anchor::Follow::Item ? Follow::Item : Follow::Position;
#else
    QJsonObject r = json;
    r.remove("widget");
    const QJsonValue c = r.take("clip"), f = r.take("follow");
    if (!c.isUndefined() && !c.isBool())
        return fail(error, "clip: expected true or false");
    if (!f.isUndefined() && f != QJsonValue("position") && f != QJsonValue("item"))
        return fail(error, "follow: expected \"position\" or \"item\"");
    if (!isPlain(r))
        return fail(error, "item anchors (row, column, path, section, index, part, text) need QtLLM built with "
                           "scripting (QTLLM_SCRIPTING); without it only the whole widget, at and rect work");
    if (r.contains("at") && !numbers(r.value("at"), { "x", "y" }))
        return fail(error, "at: expected {x, y} numbers");
    if (r.contains("rect") && (!numbers(r.value("rect"), { "x", "y", "width", "height" })
                               || r.value("rect")["width"].toDouble() <= 0 || r.value("rect")["height"].toDouble() <= 0))
        return fail(error, "rect: expected {x, y, width, height} numbers, width and height above 0");
    ref = r;
    clip = c.toBool(true);
    follow = f == QJsonValue("item") ? Follow::Item : Follow::Position;
#endif
    pinned = QPersistentModelIndex();
    isPinned = false;
    return true;
}

QJsonObject UiAnchor::toJson() const
{
    QJsonObject json = ref;
    if (!clip)
        json["clip"] = false;
    if (follow == Follow::Item)
        json["follow"] = "item";
    return json;
}

UiAnchorPlace UiAnchor::place(const QWidget* root) const
{
    if (isPlain(ref))
        return placePlain(widget, ref, root);
#if SH_LIBRARY_AVAILABLE == 1
    ScriptHost::Anchor s = toScriptHost(*this);
    const ScriptHost::AnchorPlace p = s.place(root);
    pinned = s.pinned;
    isPinned = s.isPinned;
    UiAnchorPlace place;
    place.state = p.state == ScriptHost::AnchorPlace::State::Shown ? UiAnchorPlace::State::Shown
                : p.state == ScriptHost::AnchorPlace::State::Gone  ? UiAnchorPlace::State::Gone
                                                                    : UiAnchorPlace::State::Hidden;
    place.rect = p.rect;
    place.clip = p.clip;
    return place;
#else
    UiAnchorPlace place;
    if (!widget)
        place.state = UiAnchorPlace::State::Gone;
    return place;
#endif
}

UiAnchorWatcher::UiAnchorWatcher(QWidget* root, QObject* parent)
    : QObject(parent)
    , m_root(root)
{
#if SH_LIBRARY_AVAILABLE == 1
    auto* impl = new ScriptHost::AnchorWatcher(root, this);
    connect(impl, &ScriptHost::AnchorWatcher::changed, this, [this]() { emit changed(); });
    m_impl = impl;
#endif
}

UiAnchorWatcher::~UiAnchorWatcher()
{
    clear();
}

void UiAnchorWatcher::watch(const UiAnchor& anchor)
{
    if (!anchor.widget)
        return;
#if SH_LIBRARY_AVAILABLE == 1
    static_cast<ScriptHost::AnchorWatcher*>(m_impl)->watch(toScriptHost(anchor));
#else
    for (QWidget* w = anchor.widget; w && w != m_root; w = w->parentWidget())
    {
        if (m_watched.contains(w))
            break;
        m_watched.insert(w);
        w->installEventFilter(this);
        connect(w, &QObject::destroyed, this, [this, w]() {
            m_watched.remove(w);
            // Later: its parent may be going too.
            QMetaObject::invokeMethod(this, [this]() { emit changed(); }, Qt::QueuedConnection);
        });
    }
#endif
}

void UiAnchorWatcher::clear()
{
#if SH_LIBRARY_AVAILABLE == 1
    static_cast<ScriptHost::AnchorWatcher*>(m_impl)->clear();
#else
    for (QWidget* w : std::as_const(m_watched))
    {
        w->removeEventFilter(this);
        disconnect(w, &QObject::destroyed, this, nullptr);
    }
    m_watched.clear();
#endif
}

bool UiAnchorWatcher::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
        if (m_watched.contains(static_cast<QWidget*>(watched)))
            emit changed();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace QtLLM
