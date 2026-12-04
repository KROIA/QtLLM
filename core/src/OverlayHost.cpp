#include "OverlayHost.h"
#include "GuideOverlay.h"
#include "SpeechBubble.h"

#include <QChildEvent>
#include <QEvent>
#include <QRegion>

namespace QtLLM
{

namespace
{

const char* const kOverlayHostName = "qtllm_overlayHost";
const char* const kBubbleHostName = "qtllm_bubbleHost";

bool isOwnLayer(QWidget* w, const QWidget* window)
{
    for (; w && w != window; w = w->parentWidget())
    {
        if (qobject_cast<GuideOverlay*>(w) || qobject_cast<SpeechBubble*>(w))
            return true;
    }
    return false;
}

// A layer that went native as a sibling of a native child stays alien in the
// host: a native child window inside a translucent window loses its transparency.
void moveLayer(QWidget* layer, QWidget* parent)
{
    layer->setAttribute(Qt::WA_NativeWindow, false);
    layer->setParent(parent);
    layer->raise();
}

} // namespace

OverlayHost::OverlayHost(QWidget* parent, QWidget* window, Kind kind)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
                      | (kind == Kind::Overlay ? Qt::WindowTransparentForInput : Qt::WindowFlags()))
    , m_window(window)
    , m_kind(kind)
{
    setObjectName(kind == Kind::Overlay ? kOverlayHostName : kBubbleHostName);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    window->installEventFilter(this);
    sync();
}

bool OverlayHost::hasNativeChild(QWidget* window)
{
    // Siblings Qt made native along with a native child (unless AA_DontCreateNativeWidgetSiblings)
    // count too: they keep native windows after it is gone, and a layer back in the window would turn native with them.
    // ponytail: walks the whole widget tree per call; cache with a ChildAdded/WinIdChange watch if windows get huge.
    for (QWidget* w : window->findChildren<QWidget*>())
    {
        if (w->window() != window)
            continue;
        if (!w->testAttribute(Qt::WA_NativeWindow) && !w->inherits("QWindowContainer"))
            continue;
        if (!isOwnLayer(w, window))
            return true;
    }
    return false;
}

QList<QWidget*> OverlayHost::layerParents(QWidget* window)
{
    QList<QWidget*> parents{ window };
    for (Kind kind : { Kind::Overlay, Kind::Bubbles })
    {
        if (OverlayHost* h = existing(window, kind))
            parents.append(h);
    }
    return parents;
}

void OverlayHost::relocate(QWidget* window)
{
    const bool hosted = hasNativeChild(window);
    if (!hosted && !existing(window, Kind::Overlay))
        return;
    QWidget* overlayParent = hosted ? host(window, Kind::Overlay) : window;
    QWidget* bubbleParent = hosted ? host(window, Kind::Bubbles) : window;
    for (QWidget* parent : layerParents(window))
    {
        for (GuideOverlay* overlay : parent->findChildren<GuideOverlay*>(QString(), Qt::FindDirectChildrenOnly))
        {
            if (parent == overlayParent)
                continue;
            moveLayer(overlay, overlayParent);
            overlay->setGeometry(window->rect());
            overlay->show();
        }
        for (SpeechBubble* bubble : parent->findChildren<SpeechBubble*>(QString(), Qt::FindDirectChildrenOnly))
        {
            if (parent == bubbleParent)
                continue;
            moveLayer(bubble, bubbleParent);
            // Shows it again where its target is visible.
            bubble->reposition();
        }
    }
    if (hosted)
    {
        host(window, Kind::Overlay)->sync();
        host(window, Kind::Bubbles)->sync();
        return;
    }
    // Empty now: gone at once for lookups and the screen, deleted later because
    // relocate() may run inside an event a widget of the host was handling.
    OverlayHost* overlayHost = existing(window, Kind::Overlay);
    for (OverlayHost* h : { existing(window, Kind::Bubbles), overlayHost })
    {
        if (!h)
            continue;
        window->removeEventFilter(h);
        h->hide();
        h->setObjectName(QString());
    }
    // The bubble host is its child.
    overlayHost->deleteLater();
}

void OverlayHost::sync()
{
    if (m_syncing)
        return;
    m_syncing = true;
    bool visible = !m_window->isHidden() && !m_window->isMinimized();
    setGeometry(QRect(m_window->mapToGlobal(QPoint()), m_window->size()));
    if (m_kind == Kind::Bubbles)
    {
        // Clicks outside the bubbles reach the window underneath.
        QRegion region;
        for (QWidget* child : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
        {
            if (child->isWindow() || child->isHidden())
                continue;
            region += child->mask().isEmpty() ? QRegion(child->geometry()) : child->mask().translated(child->pos());
        }
        // An empty mask would show the whole window.
        visible = visible && !region.isEmpty();
        if (!region.isEmpty())
            setMask(region);
    }
    setVisible(visible);
    m_syncing = false;
}

bool OverlayHost::event(QEvent* event)
{
    if (m_kind == Kind::Bubbles)
    {
        if (event->type() == QEvent::ChildAdded)
        {
            QObject* child = static_cast<QChildEvent*>(event)->child();
            if (child->isWidgetType())
                child->installEventFilter(this);
        }
        else if (event->type() == QEvent::ChildRemoved)
        {
            sync();
        }
    }
    return QWidget::event(event);
}

bool OverlayHost::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::WindowStateChange:
        if (watched == m_window)
            sync();
        break;
    case QEvent::Show:
    case QEvent::Hide:
        // The window, or a bubble of the bubble host.
        sync();
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

OverlayHost* OverlayHost::existing(QWidget* window, Kind kind)
{
    OverlayHost* overlayHost = window->findChild<OverlayHost*>(kOverlayHostName, Qt::FindDirectChildrenOnly);
    if (kind == Kind::Overlay || !overlayHost)
        return overlayHost;
    return overlayHost->findChild<OverlayHost*>(kBubbleHostName, Qt::FindDirectChildrenOnly);
}

OverlayHost* OverlayHost::host(QWidget* window, Kind kind)
{
    if (OverlayHost* h = existing(window, kind))
        return h;
    // Owned by the overlay host, the bubble host always stacks above it.
    QWidget* parent = kind == Kind::Overlay ? window : host(window, Kind::Overlay);
    return new OverlayHost(parent, window, kind);
}

} // namespace QtLLM
