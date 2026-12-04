#pragma once
#include <QList>
#include <QWidget>

namespace QtLLM
{

// Internal: a frameless, translucent tool window laid exactly over a window's
// client area, so its coordinates are the window's. A window's GuideOverlay
// and SpeechBubbles move into these while the window has a native child
// (WA_NativeWindow, winId(), a QWindow container, a native QOpenGLWidget):
// child widgets cannot paint over a native child's surface. Two per window:
// the overlay host (input-transparent) and, owned by it so it always stacks
// above it, the bubble host (masked to the bubbles, takes input). Tool windows
// of the window: above it only, not above other applications. Owner thread
// only. Not part of the public API.
//
// ponytail: decided per window, not per target area - any native child moves
// every layer out; per-area detection would have to re-run on every scroll
// and move layers mid-animation. Re-checked when an item or bubble is added,
// so a native child created later is only covered from the next one on.
// ponytail: Wayland does not let a client position top-level windows; there
// the hosts open wherever the compositor puts them. Upgrade path: a
// layer-shell or subsurface based host.
class OverlayHost : public QWidget
{
    Q_OBJECT
public:
    enum class Kind { Overlay, Bubbles };

    // True when the window has a native child other than our own layers.
    static bool hasNativeChild(QWidget* window);
    // The window and its existing hosts: where its layers may live.
    static QList<QWidget*> layerParents(QWidget* window);
    // Moves the window's overlay and bubbles into the hosts while it has a native child, back otherwise.
    static void relocate(QWidget* window);

    // Follows the window's geometry, minimise and visibility; the bubble host also its bubbles' shapes.
    void sync();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    OverlayHost(QWidget* parent, QWidget* window, Kind kind);
    static OverlayHost* existing(QWidget* window, Kind kind);
    static OverlayHost* host(QWidget* window, Kind kind);

    QWidget* m_window;
    Kind m_kind;
    bool m_syncing = false;
};

} // namespace QtLLM
