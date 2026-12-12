#pragma once

// GUI tests of anchors on view content without scripting: a bubble or a
// highlight on a model item (UiAnchor::fromIndex) or on a rect the
// application computes (UiAnchor::fromProvider).
#ifdef UNITTEST_GUI_ENABLED

#include "UnitTest.h"
#include "UnitTest_Gui.h"
#include "GuideOverlay.h"
#include "SpeechBubble.h"
#include <QCoreApplication>
#include <QEvent>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTreeView>

#include <optional>

class TST_BubbleAnchors : public UnitTest::Test
{
    TEST_CLASS(TST_BubbleAnchors)
public:
    TST_BubbleAnchors()
        : Test("TST_BubbleAnchors")
    {
        ADD_TEST(TST_BubbleAnchors::testIndexBubbleScrolls);
        ADD_TEST(TST_BubbleAnchors::testIndexBubbleDismissedOnRemove);
        ADD_TEST(TST_BubbleAnchors::testIndexBubbleDismissedOnNewModel);
        ADD_TEST(TST_BubbleAnchors::testIndexBubbleDragOffsetKept);
        ADD_TEST(TST_BubbleAnchors::testProviderNulloptHides);
        ADD_TEST(TST_BubbleAnchors::testShortStripBubblesFloat);
    }

private:
    using GuideOverlay = QtLLM::GuideOverlay;
    using SpeechBubble = QtLLM::SpeechBubble;
    using BubbleManager = QtLLM::BubbleManager;

    // 100 rows, two columns, the first narrow so a bubble fits right of it;
    // row 30 scrolled to the middle of the viewport.
    struct Fixture
    {
        QWidget window;
        QTreeView* tree = nullptr;
        QStandardItemModel* model = nullptr;

        Fixture()
        {
            window.resize(700, 440);
            tree = new QTreeView(&window);
            tree->setGeometry(10, 10, 680, 420);
            tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            model = new QStandardItemModel(0, 2, tree);
            for (int i = 0; i < 100; ++i)
                model->appendRow({ new QStandardItem(QString("row %1").arg(i)), new QStandardItem("value") });
            tree->setModel(model);
            tree->header()->resizeSection(0, 100);
        }

        bool show()
        {
            if (!UnitTest::Gui::showAndWait(&window))
                return false;
            tree->scrollTo(model->index(30, 0), QAbstractItemView::PositionAtCenter);
            return UnitTest::Gui::waitFor([&]() { return tree->viewport()->rect().contains(tree->visualRect(model->index(30, 0))); });
        }

        QRect inWindow(const QModelIndex& index)
        {
            const QRect r = tree->visualRect(index);
            return QRect(tree->viewport()->mapTo(&window, r.topLeft()), r.size());
        }
    };

    static QString status(BubbleManager* manager)
    {
        return manager->describe().at(0).toObject().value("status").toString();
    }

    // Row 30: moves by the scroll delta, hidden while scrolled out, back after.
    TEST_FUNCTION(testIndexBubbleScrolls)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        const QModelIndex index = f.model->index(30, 0);
        BubbleManager* manager = BubbleManager::forWindow(&f.window);
        SpeechBubble* bubble = manager->bubble(manager->showBubble(f.tree, index, "Row 30."));
        TEST_ASSERT_NOT_NULL(bubble);
        if (!bubble) return;
        TEST_ASSERT(bubble->isVisible());
        TEST_COMPARE(bubble->targetRect(), f.inWindow(index));
        TEST_ASSERT(f.inWindow(index).contains(bubble->tailTip()));

        const QRect startTarget = bubble->targetRect();
        const QPoint startTip = bubble->tailTip();
        const int start = f.tree->verticalScrollBar()->value();
        f.tree->verticalScrollBar()->setValue(start + 40);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return bubble->targetRect() == startTarget.translated(0, -40); }));
        TEST_COMPARE(bubble->tailTip(), startTip - QPoint(0, 40));

        f.tree->verticalScrollBar()->setValue(0);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return bubble->isHidden(); }));
        TEST_COMPARE(status(manager), QString("hidden"));
        TEST_COMPARE(manager->bubbleIds().size(), 1);

        f.tree->verticalScrollBar()->setValue(start);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return bubble->isVisible(); }));
        TEST_COMPARE(bubble->targetRect(), startTarget);
        TEST_COMPARE(bubble->tailTip(), startTip);
        TEST_COMPARE(status(manager), QString("shown"));
    }

    // The row removed: the bubble is closed; a row inserted above: it follows its row.
    TEST_FUNCTION(testIndexBubbleDismissedOnRemove)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        BubbleManager* manager = BubbleManager::forWindow(&f.window);
        TEST_ASSERT(manager->showBubble(f.tree, QModelIndex(), "Nothing.").isEmpty());
        QPointer<SpeechBubble> bubble = manager->bubble(manager->showBubble(f.tree, f.model->index(30, 0), "Row 30."));
        TEST_ASSERT_NOT_NULL(bubble.data());
        if (!bubble) return;

        f.model->insertRow(29, { new QStandardItem("new"), new QStandardItem("value") });
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return bubble && bubble->targetRect() == f.inWindow(f.model->index(31, 0)); }));

        f.model->removeRow(31);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return bubble.isNull();
        }));
        TEST_ASSERT(manager->bubbleIds().isEmpty());
    }

    // The view gets another model: bubble and highlight on the old one's item are closed.
    TEST_FUNCTION(testIndexBubbleDismissedOnNewModel)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        BubbleManager* manager = BubbleManager::forWindow(&f.window);
        GuideOverlay* overlay = GuideOverlay::forWindow(&f.window);
        QPointer<SpeechBubble> bubble = manager->bubble(manager->showBubble(f.tree, f.model->index(30, 0), "Row 30."));
        const QString highlight = overlay->highlight(QtLLM::UiAnchor::fromIndex(f.tree, f.model->index(30, 0)));
        TEST_ASSERT_NOT_NULL(bubble.data());
        TEST_ASSERT(!highlight.isEmpty());
        if (!bubble) return;

        // The old model lives on: only the model switch can close them.
        QStandardItemModel* other = new QStandardItemModel(0, 2, f.tree);
        for (int i = 0; i < 100; ++i)
            other->appendRow({ new QStandardItem(QString("other %1").arg(i)), new QStandardItem("value") });
        f.tree->setModel(other);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return bubble.isNull();
        }));
        TEST_ASSERT(manager->bubbleIds().isEmpty());
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return !overlay->itemIds().contains(highlight); }));
    }

    // Dragged, then scrolled: the offset from the row stays.
    TEST_FUNCTION(testIndexBubbleDragOffsetKept)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        const QModelIndex index = f.model->index(30, 0);
        BubbleManager* manager = BubbleManager::forWindow(&f.window);
        SpeechBubble* bubble = manager->bubble(manager->showBubble(f.tree, index, "Drag me."));
        TEST_ASSERT_NOT_NULL(bubble);
        if (!bubble) return;

        const QPoint from = bubble->bubbleRect().center() - bubble->pos();
        TEST_ASSERT(UnitTest::Gui::drag(bubble, from, from + QPoint(30, 40)));
        TEST_ASSERT(bubble->isUserMoved());
        const QPoint offset = bubble->bubbleRect().topLeft() - f.inWindow(index).topLeft();
        const QRect dropped = bubble->bubbleRect();

        f.tree->verticalScrollBar()->setValue(f.tree->verticalScrollBar()->value() + 20);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return bubble->bubbleRect() == dropped.translated(0, -20); }));
        TEST_COMPARE(bubble->bubbleRect().topLeft() - f.inWindow(index).topLeft(), offset);
    }

    // std::nullopt hides the bubble but keeps it; updateAnchors() places it again.
    TEST_FUNCTION(testProviderNulloptHides)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        QWidget window;
        window.resize(600, 400);
        QWidget* canvas = new QWidget(&window);
        canvas->setGeometry(20, 30, 400, 300);
        TEST_ASSERT(UnitTest::Gui::showAndWait(&window));

        bool present = true;
        QRect spot(40, 50, 60, 30);
        BubbleManager* manager = BubbleManager::forWindow(&window);
        const QString id = manager->showBubble(canvas, [&]() -> std::optional<QRect> {
            if (!present)
                return std::nullopt;
            return spot;
        }, "Here.");
        SpeechBubble* bubble = manager->bubble(id);
        TEST_ASSERT_NOT_NULL(bubble);
        if (!bubble) return;
        TEST_ASSERT(bubble->isVisible());
        TEST_COMPARE(bubble->targetRect(), spot.translated(20, 30));
        TEST_ASSERT(spot.translated(20, 30).contains(bubble->tailTip()));
        TEST_ASSERT(!manager->describe().at(0).toObject().contains("item"));

        present = false;
        manager->updateAnchors();
        TEST_ASSERT(bubble->isHidden());
        TEST_COMPARE(manager->bubbleIds(), QStringList{ id });

        present = true;
        spot.translate(100, 0);
        manager->updateAnchors();
        TEST_ASSERT(bubble->isVisible());
        TEST_COMPARE(bubble->targetRect(), spot.translated(20, 30));
        TEST_ASSERT(spot.translated(20, 30).contains(bubble->tailTip()));
    }

    // GuideOverlay takes the same anchors: follows the row, removed with it.
    TEST_FUNCTION(testIndexHighlight)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        Fixture f;
        TEST_ASSERT(f.show());
        GuideOverlay* overlay = GuideOverlay::forWindow(&f.window);
        const QString id = overlay->highlight(QtLLM::UiAnchor::fromIndex(f.tree, f.model->index(30, 0)));
        TEST_ASSERT(!id.isEmpty());
        const QRect start = overlay->itemRect(id);
        TEST_ASSERT(start.contains(f.inWindow(f.model->index(30, 0))));

        f.tree->verticalScrollBar()->setValue(f.tree->verticalScrollBar()->value() + 40);
        TEST_COMPARE(overlay->itemRect(id), start.translated(0, -40));
        f.tree->verticalScrollBar()->setValue(0);
        TEST_ASSERT(overlay->itemRect(id).isEmpty());

        f.model->removeRow(30);
        TEST_ASSERT(UnitTest::Gui::waitFor([&]() { return !overlay->itemIds().contains(id); }));
    }
    // #32: three neighbouring buttons in a 90 px scroll strip. Inside the
    // strip only Right fits, over the next button; the bubbles float instead,
    // clear of each other and of every button.
    TEST_FUNCTION(testShortStripBubblesFloat)
    {
        TEST_START;
        if (!UnitTest::Gui::isAvailable()) { TEST_MESSAGE("Skipping: no GUI session"); return; }

        QWidget window;
        window.resize(700, 440);
        auto* scroll = new QScrollArea(&window);
        scroll->setGeometry(10, 10, 680, 90);
        auto* strip = new QWidget();
        strip->resize(660, 70);
        QList<QPushButton*> buttons;
        for (int i = 0; i < 3; ++i)
        {
            auto* button = new QPushButton(QString("Button %1").arg(i + 1), strip);
            button->setGeometry(10 + i * 90, 10, 80, 50);
            buttons << button;
        }
        scroll->setWidget(strip);
        TEST_ASSERT(UnitTest::Gui::showAndWait(&window));

        BubbleManager* manager = BubbleManager::forWindow(&window);
        QList<SpeechBubble*> bubbles;
        for (int i = 0; i < 3; ++i)
            bubbles << manager->bubble(manager->showBubble(QtLLM::UiAnchor(buttons[i]),
                                                           QString("This is button %1.").arg(i + 1)));
        for (SpeechBubble* b : bubbles)
        {
            TEST_ASSERT_NOT_NULL(b);
            if (!b) return;
        }
        auto inWindow = [&](QWidget* w) { return QRect(w->mapTo(&window, QPoint()), w->size()); };
        for (int i = 0; i < 3; ++i)
        {
            for (int j = 0; j < 3; ++j)
            {
                if (i != j)
                    TEST_ASSERT(!bubbles[i]->bubbleRect().intersects(bubbles[j]->bubbleRect()));
                TEST_ASSERT(!bubbles[i]->bubbleRect().intersects(inWindow(buttons[j])));
            }
        }
    }
};

TEST_INSTANTIATE(TST_BubbleAnchors);

#endif // UNITTEST_GUI_ENABLED
