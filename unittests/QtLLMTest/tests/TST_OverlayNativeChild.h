#pragma once

// GUI tests of the overlay fallback (QL-24): a window with a native child
// gets its GuideOverlay and speech bubbles in frameless tool windows laid
// over it, which follow its moves, resizes and minimise.
#ifdef UNITTEST_GUI_ENABLED

#include "UnitTest.h"
#include "UnitTest_Gui.h"
#include "GuideOverlay.h"
#include "SpeechBubble.h"
#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QToolButton>

class TST_OverlayNativeChild : public UnitTest::Test
{
    TEST_CLASS(TST_OverlayNativeChild)
public:
    TST_OverlayNativeChild()
        : Test("TST_OverlayNativeChild")
    {
        ADD_TEST(TST_OverlayNativeChild::testNormalWindowStaysInWindow);
        ADD_TEST(TST_OverlayNativeChild::testNativeChildUsesHost);
        ADD_TEST(TST_OverlayNativeChild::testHostFollowsMoveAndResize);
        ADD_TEST(TST_OverlayNativeChild::testHostHiddenOnMinimise);
        ADD_TEST(TST_OverlayNativeChild::testHostsRemovedWithoutNativeChild);
        ADD_TEST(TST_OverlayNativeChild::testHostedBubbleTakesInput);
    }

private:
    using GuideOverlay = QtLLM::GuideOverlay;
    using SpeechBubble = QtLLM::SpeechBubble;
    using BubbleManager = QtLLM::BubbleManager;

    // A window with a native child, a highlight and a bubble on it.
    struct Fixture
    {
        QWidget window;
        QWidget* native = nullptr;
        GuideOverlay* overlay = nullptr;
        QString highlight;
        QPointer<SpeechBubble> bubble;

        Fixture()
        {
            window.resize(600, 400);
            native = new QWidget(&window);
            native->setObjectName("nativeChild");
            native->setGeometry(20, 20, 260, 180);
            native->setAttribute(Qt::WA_NativeWindow);
        }

        bool show()
        {
            if (!UnitTest::Gui::showAndWait(&window))
                return false;
            overlay = GuideOverlay::forWindow(&window);
            highlight = overlay->highlight(native);
            BubbleManager* manager = BubbleManager::forWindow(&window);
            bubble = manager->bubble(manager->showBubble(native, "Over the native child."));
            return !highlight.isEmpty() && bubble;
        }

        QWidget* overlayHost() const { return overlay->window(); }
        QWidget* bubbleHost() const { return bubble ? bubble->window() : nullptr; }

        QRect windowOnScreen() const { return QRect(window.mapToGlobal(QPoint()), window.size()); }

        bool hostsOverWindow() const
        {
            return overlayHost()->geometry() == windowOnScreen() && bubbleHost()->geometry() == windowOnScreen()
                && overlay->size() == window.size();
        }
    };

    // Without a native child both stay child widgets of the window.
    TEST_FUNCTION(testNormalWindowStaysInWindow)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        QWidget window;
        window.resize(500, 300);
        QWidget* child = new QWidget(&window);
        child->setGeometry(20, 20, 100, 60);
        TEST_ASSERT(UnitTest::Gui::showAndWait(&window));
        GuideOverlay* overlay = GuideOverlay::forWindow(&window);
        TEST_ASSERT(!overlay->highlight(child).isEmpty());
        BubbleManager* manager = BubbleManager::forWindow(&window);
        SpeechBubble* bubble = manager->bubble(manager->showBubble(child, "Plain."));
        TEST_ASSERT_NOT_NULL(bubble);
        if (!bubble) return;
        TEST_ASSERT(overlay->parentWidget() == &window);
        TEST_ASSERT(bubble->parentWidget() == &window);
    }

    // Highlight and bubble move into tool windows laid exactly over the window.
    TEST_FUNCTION(testNativeChildUsesHost)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        if (!f.bubble) return;

        QWidget* overlayHost = f.overlayHost();
        QWidget* bubbleHost = f.bubbleHost();
        TEST_ASSERT(overlayHost != &f.window);
        TEST_ASSERT(bubbleHost != &f.window && bubbleHost != overlayHost);
        // Owned by the window (above it only), the bubble host above the overlay host.
        TEST_ASSERT(overlayHost->parentWidget() == &f.window);
        TEST_ASSERT(bubbleHost->parentWidget() == overlayHost);
        for (QWidget* host : { overlayHost, bubbleHost })
        {
            TEST_ASSERT(host->windowFlags().testFlag(Qt::Tool));
            TEST_ASSERT(host->windowFlags().testFlag(Qt::FramelessWindowHint));
            TEST_ASSERT(host->testAttribute(Qt::WA_TranslucentBackground));
            TEST_ASSERT(host->testAttribute(Qt::WA_ShowWithoutActivating));
        }
        TEST_ASSERT(overlayHost->windowFlags().testFlag(Qt::WindowTransparentForInput));
        TEST_ASSERT(!bubbleHost->windowFlags().testFlag(Qt::WindowTransparentForInput));

        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return overlayHost->isVisible() && bubbleHost->isVisible(); }));
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return f.hostsOverWindow(); }));

        const QRect nativeOnScreen(f.native->mapToGlobal(QPoint()), f.native->size());
        const QRect item = f.overlay->itemRect(f.highlight);
        TEST_ASSERT(QRect(f.overlay->mapToGlobal(item.topLeft()), item.size()).contains(nativeOnScreen));
        TEST_ASSERT(nativeOnScreen.contains(f.bubble->parentWidget()->mapToGlobal(f.bubble->tailTip())));
    }

    TEST_FUNCTION(testHostFollowsMoveAndResize)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        if (!f.bubble) return;
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return f.hostsOverWindow(); }));

        const QRect before = f.windowOnScreen();
        f.window.move(f.window.pos() + QPoint(40, 30));
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return f.windowOnScreen() != before; }));
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return f.hostsOverWindow(); }));

        f.window.resize(680, 460);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return f.window.size() == QSize(680, 460); }));
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return f.hostsOverWindow(); }));
    }

    // Minimised or hidden: both hosts hidden; restored: shown again.
    TEST_FUNCTION(testHostHiddenOnMinimise)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        if (!f.bubble) return;
        QWidget* overlayHost = f.overlayHost();
        QWidget* bubbleHost = f.bubbleHost();
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return overlayHost->isVisible() && bubbleHost->isVisible(); }));

        f.window.showMinimized();
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return !overlayHost->isVisible() && !bubbleHost->isVisible(); }));
        f.window.showNormal();
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return overlayHost->isVisible() && bubbleHost->isVisible(); }));

        f.window.hide();
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return !overlayHost->isVisible() && !bubbleHost->isVisible(); }));
    }

    // The native child deleted: the next item moves the layers back and the host windows are deleted.
    TEST_FUNCTION(testHostsRemovedWithoutNativeChild)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        // By default Qt makes every sibling of a native child native for good
        // (WA_NativeWindow, also after the native child is gone), so the window
        // keeps native children and the hosts stay. Only without that do they go.
        struct NoNativeSiblings
        {
            const bool before = QCoreApplication::testAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
            NoNativeSiblings() { QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings, true); }
            ~NoNativeSiblings() { QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings, before); }
        } noNativeSiblings;

        Fixture f;
        QWidget* plain = new QWidget(&f.window);
        plain->setGeometry(320, 40, 120, 60);
        TEST_ASSERT(f.show());
        BubbleManager* manager = BubbleManager::forWindow(&f.window);
        QPointer<SpeechBubble> plainBubble = manager->bubble(manager->showBubble(plain, "Stays."));
        TEST_ASSERT_NOT_NULL(plainBubble.data());
        if (!plainBubble) return;
        TEST_ASSERT(f.overlay->window() != &f.window);
        TEST_ASSERT(plainBubble->window() != &f.window);
        TEST_ASSERT(!plain->testAttribute(Qt::WA_NativeWindow));

        delete f.native;
        f.native = nullptr;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        TEST_ASSERT(!f.overlay->highlight(plain).isEmpty());

        TEST_ASSERT(f.overlay->parentWidget() == &f.window);
        TEST_ASSERT(plainBubble && plainBubble->parentWidget() == &f.window);
        auto hostLeft = [&]() {
            for (QWidget* w : f.window.findChildren<QWidget*>())
            {
                if (w->isWindow())
                    return true;
            }
            return false;
        };
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return !hostLeft();
        }));
    }

    // Drag and the close button still work on a hosted bubble; the empty host hides.
    TEST_FUNCTION(testHostedBubbleTakesInput)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        if (!f.bubble) return;
        QWidget* bubbleHost = f.bubbleHost();
        TEST_ASSERT(bubbleHost != &f.window);

        const QPoint from = f.bubble->bubbleRect().center() - f.bubble->pos();
        TEST_ASSERT(UnitTest::Gui::drag(f.bubble, from, from + QPoint(30, 40)));
        TEST_ASSERT(f.bubble->isUserMoved());

        QToolButton* close = f.bubble->findChild<QToolButton*>("qtllm_bubbleClose");
        TEST_ASSERT_NOT_NULL(close);
        if (!close) return;
        TEST_ASSERT(UnitTest::Gui::click(close));
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return f.bubble.isNull();
        }));
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return !bubbleHost->isVisible(); }));
        TEST_ASSERT(BubbleManager::forWindow(&f.window)->bubbleIds().isEmpty());
    }
};

TEST_INSTANTIATE(TST_OverlayNativeChild);

#endif // UNITTEST_GUI_ENABLED
