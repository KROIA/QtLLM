#pragma once
#include "QtLLM_base.h"
#include <QJsonObject>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>

class QAbstractItemView;
class QModelIndex;

namespace QtLLM
{

// Where an anchor is now, in the root widget's coordinates.
struct QT_LLM_API UiAnchorPlace
{
    enum class State
    {
        Shown,      // rect and clip are set
        Hidden,     // not to be seen now: scrolled away, collapsed, filtered out, hidden
        Gone        // for good: the widget was deleted, or the followed item removed
    };

    State state = State::Hidden;
    QRect rect;     // the anchor, not cut
    QRect clip;     // what the views around it leave: draw inside it to be cut like the content

    bool isShown() const { return state == State::Shown; }
};

// Something visible to attach an overlay element to: a whole widget, a point
// or a rect in it, or (with scripting, QTLLM_HAS_SCRIPTING) an item inside it,
// as ScriptHost's item anchors take them (ScriptHost Guide, "Item anchors"):
//
//   {}                                  the whole widget
//   {at: {x, y}}                        a point in the widget's coordinates
//   {rect: {x, y, width, height}}       a rect in the widget's coordinates
//   {row, column}, {path, column}, {row}, {section}, {index}, {part},
//   {text: {from, to}}                  cells, tree items, header sections, tabs,
//                                       actions, style parts, text ranges
//
// Items scroll with their view and are cut at its viewport. A point or rect
// on a scroll area's content widget scrolls with the content. A whole widget's
// clip is what its parents leave, so a frame drawn around it is not cut by the
// widget itself. A QWidget* converts implicitly: anchor = button.
//
// Without scripting, content of a view can be followed with fromIndex() (a
// model item) or fromProvider() (any rect the application computes).
struct QT_LLM_API UiAnchor
{
    enum class Follow { Position, Item };

    QPointer<QWidget> widget;
    QJsonObject ref;                        // empty: the whole widget
    bool clip = true;                       // cut the drawing at place().clip
    // Item: an item view's ref stays on the item first found there, through sorting and filtering.
    Follow follow = Follow::Position;

    // Replaces ref when set: the anchor in widget's coordinates, asked on every
    // place(); std::nullopt while there is nothing to point at (hidden, kept).
    std::function<std::optional<QRect>()> provider;

    UiAnchor() = default;
    UiAnchor(QWidget* widget, const QJsonObject& ref = QJsonObject());

    // A rect the application computes, in viewport's coordinates. Watched for
    // scrolling of every scroll area around viewport; call place() again
    // (BubbleManager::updateAnchors) when it changes for other reasons.
    static UiAnchor fromProvider(QWidget* viewport, std::function<std::optional<QRect>()> rect);
    // A model item of view: follows it through scrolling, expanding, inserts
    // and sorting; Gone once the item is removed, the model reset or view
    // given another model.
    static UiAnchor fromIndex(QAbstractItemView* view, const QModelIndex& index);

    bool isNull() const { return widget.isNull(); }

    // Reads the ref keys above plus "clip" (bool) and "follow" ("position" |
    // "item"); "widget" is ignored, finding it is the caller's job. Item refs
    // are refused without scripting. On error *this is unchanged.
    bool setFromJson(const QJsonObject& json, QString* error = nullptr);
    // The ref plus clip / follow when not the defaults.
    QJsonObject toJson() const;

    UiAnchorPlace place(const QWidget* root) const;

    // Follow::Item: the item, pinned by the first place() (by fromIndex() at once).
    mutable QPersistentModelIndex pinned;
    mutable bool isPinned = false;
};

// Says when to call place() again, without polling: changed() when a watched
// anchor's widget or one of its parents up to the root moves, is resized,
// shown or hidden, or the widget is deleted; with scripting also after an item
// anchor's view painted (a scroll, a sort, a new value).
class QT_LLM_API UiAnchorWatcher : public QObject
{
    Q_OBJECT
public:
    UiAnchorWatcher(QWidget* root, QObject* parent = nullptr);
    ~UiAnchorWatcher() override;

    void watch(const UiAnchor& anchor);
    void clear();

signals:
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QPointer<QWidget> m_root;
    QObject* m_impl = nullptr;          // ScriptHost::AnchorWatcher with scripting
    QSet<QWidget*> m_watched;           // without scripting, and for provider anchors
    QList<QMetaObject::Connection> m_connections;
    QSet<const QObject*> m_sources;     // scroll bars, trees and models already connected

    void watchWidgets(QWidget* widget);
    void watchContent(const UiAnchor& anchor);
    bool firstSource(const QObject* source);
    void changedLater();
};

} // namespace QtLLM
