// SPDX-License-Identifier: GPL-3.0-or-later
// The wave window with the mouse and single keys: tooltips, the arrows of the reports, the column borders,
// double clicks, the wheel and the keys that are not covered by the tests of a feature.
#include "wave/wave_widget.hpp"

#include <QHelpEvent>
#include <QLineEdit>
#include <QSignalSpy>
#include <QToolTip>
#include <QWheelEvent>
#include <QtTest>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

std::shared_ptr<WaveStore> makeStore() {
    auto st = std::make_shared<WaveStore>();
    const ScopeId top = st->addScope(kRootScope, "top");
    const SignalId clk = st->addSignal(top, "clk", SignalKind::Logic, 1);
    const SignalId cnt = st->addSignal(top, "cnt", SignalKind::Logic, 8);
    for (Time t = 0; t <= 1000; t += 50)
        st->mutableSignal(clk).appendLogic(t, (t / 50) % 2 ? "1" : "0");
    st->mutableSignal(cnt).appendLogic(0, "00000000");
    st->mutableSignal(cnt).appendLogic(300, "10100101");
    st->extendTimeRange(0);
    st->extendTimeRange(1000);
    return st;
}

std::unique_ptr<WaveWidget> make() {
    auto w = std::make_unique<WaveWidget>();
    w->resize(900, 320);
    DisplayModel m;
    m.root().children.push_back(DisplayModel::makeSignal("top.clk"));
    m.root().children.push_back(DisplayModel::makeSignal("top.cnt", Radix::Hex));
    w->setDisplayModel(m);
    w->setStore(makeStore());
    w->show();
    return w;
}

QString toolTipAt(WaveWidget& w, const QPoint& at) {
    QHelpEvent e(QEvent::ToolTip, at, w.mapToGlobal(at));
    QCoreApplication::sendEvent(&w, &e);
    return e.isAccepted() ? QToolTip::text() : QString(); // an old one takes a moment to disappear
}

QPoint nameOf(const WaveWidget& w, int row) {
    return {60, w.rowTop(row) + w.rowHeightAt(row) / 2};
}

} // namespace

class TestWaveMouse : public QObject {
    Q_OBJECT
private slots:
    void toolTipsOfNamesAndArrows() {
        auto w = make();
        w->setView(0.0, 1000.0 / w->waveWidth());
        QCOMPARE(toolTipAt(*w, nameOf(*w, 0)), QString("top.clk"));
        QCOMPARE(toolTipAt(*w, nameOf(*w, 1)), QString("top.cnt"));
        QVERIFY(toolTipAt(*w, {60, 300}).isEmpty()); // below the rows
        QVERIFY(toolTipAt(*w, {w->waveLeft() + 50, w->rowTop(0) + 5}).isEmpty());

        w->setEventMarkers({{500, EventSeverity::Warning, "late <data>"}});
        const auto groups = w->visibleEventGroups();
        QCOMPARE(groups.size(), 1u);
        const QPoint arrow(groups[0].x, w->eventBandTop() + 3);
        QVERIFY(w->eventGroupAt(arrow).has_value());
        QVERIFY(!w->eventGroupAt(arrow + QPoint(40, 0)).has_value());
        const QString one = toolTipAt(*w, arrow);
        QVERIFY2(one.contains("Warning at") && one.contains("late &lt;data&gt;"), qPrintable(one));

        // Many at the same time: the worst decides, the first six are listed.
        std::vector<EventMarker> many;
        for (int i = 0; i < 9; ++i)
            many.push_back({500, i == 7 ? EventSeverity::Failure : EventSeverity::Note,
                            QStringLiteral("message %1").arg(i)});
        many.push_back({900, EventSeverity::Error, "alone"});
        w->setEventMarkers(many);
        const QString text = toolTipAt(*w, arrow);
        QVERIFY2(text.contains("9 events from") && text.contains("highest: Failure"), qPrintable(text));
        QVERIFY(text.contains("message 5") && !text.contains("message 6") && text.contains("and 3 more"));
        QVERIFY(!w->grab().isNull());
    }

    void aClickOnAnArrowMovesTheCursor() {
        auto w = make();
        w->setView(0.0, 1000.0 / w->waveWidth());
        w->setEventMarkers({{500, EventSeverity::Error, "here"}});
        const QPoint arrow(w->visibleEventGroups().at(0).x + 2, w->eventBandTop() + 3);
        // Sent directly: QTest::mouseMove stops at the border of the screen, which is small when scaled.
        QMouseEvent move(QEvent::MouseMove, QPointF(arrow), w->mapToGlobal(QPointF(arrow)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w.get(), &move);
        QCOMPARE(w->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(w.get(), Qt::LeftButton, {}, arrow);
        QCOMPARE(w->cursorCount(), 1);
        QCOMPARE(*w->cursorTime(0), 500.0); // exactly there, not where the pointer is
    }

    void theColumnBordersAreDragged() {
        auto w = make();
        const int left = w->waveLeft();
        const int waves = w->waveWidth();
        const int y = w->rowTop(1) + 4;
        QTest::mouseMove(w.get(), {left, y});
        QCOMPARE(w->cursor().shape(), Qt::SplitHCursor);
        QTest::mousePress(w.get(), Qt::LeftButton, {}, {left, y});
        QTest::mouseMove(w.get(), {left + 60, y});
        QTest::mouseRelease(w.get(), Qt::LeftButton, {}, {left + 60, y});
        QCOMPARE(w->waveLeft(), left + 60);
        QCOMPARE(w->waveWidth(), waves - 60);
        // Not smaller than readable, not over the traces.
        QTest::mousePress(w.get(), Qt::LeftButton, {}, {w->waveLeft(), y});
        QTest::mouseMove(w.get(), {5, y});
        const int least = w->waveLeft();
        QTest::mouseMove(w.get(), {890, y});
        const int most = w->waveLeft();
        QTest::mouseRelease(w.get(), Qt::LeftButton, {}, {890, y});
        QVERIFY(least >= 40 && least < left);
        QVERIFY(most <= 220 + 300);
        QVERIFY(w->waveWidth() > 100);
    }

    void aDoubleClickOnAName() {
        auto w = make();
        const auto twice = [&w](int row) {
            QTest::mouseDClick(w.get(), Qt::LeftButton, {}, nameOf(*w, row));
        };
        QCOMPARE(w->rowCount(), 2);
        twice(1); // a bus: its bits
        QCOMPARE(w->rowCount(), 10);
        twice(1);
        QCOMPARE(w->rowCount(), 2);

        w->selectRow(0);
        w->selectRow(1, true);
        QVERIFY(w->groupSelected("g"));
        QCOMPARE(w->rowCount(), 3);
        twice(0); // a group
        QCOMPARE(w->rowCount(), 1);
        twice(0);
        QCOMPARE(w->rowCount(), 3);

        w->clearSelection();
        w->insertDivider("part");
        twice(3); // a divider: its name
        QVERIFY(w->renaming());
        w->renameEditor()->setText("other");
        QTest::keyClick(w->renameEditor(), Qt::Key_Return);
        QVERIFY(!w->renaming());
        QCOMPARE(QString::fromStdString(w->rowName(3)), QString("other"));

        // In the wave area and below the rows nothing happens.
        const int rows = w->rowCount();
        QTest::mouseDClick(w.get(), Qt::LeftButton, {}, {w->waveLeft() + 50, w->rowTop(1) + 4});
        QTest::mouseDClick(w.get(), Qt::LeftButton, {}, {60, 310});
        QCOMPARE(w->rowCount(), rows);
    }

    void singleKeys() {
        auto w = make();
        w->setView(0.0, 1000.0 / w->waveWidth());
        const double whole = w->view().endTime() - w->view().startTime;
        QTest::keyClick(w.get(), Qt::Key_Plus);
        const double closer = w->view().endTime() - w->view().startTime;
        QVERIFY(qAbs(closer * 1.5 - whole) < 1.0);
        QTest::keyClick(w.get(), Qt::Key_Minus);
        QVERIFY(qAbs(w->view().endTime() - w->view().startTime - whole) < 1.0);

        QSignalSpy said(w.get(), &WaveWidget::navigationMessage);
        QTest::keyClick(w.get(), Qt::Key_C); // no cursors
        QCOMPARE(said.count(), 1);
        w->addCursor(200.0);
        w->addCursor(400.0);
        QTest::keyClick(w.get(), Qt::Key_C);
        QCOMPARE(said.count(), 1);
        QVERIFY(w->view().startTime <= 200.0 && w->view().startTime > 100.0);
        QVERIFY(w->view().endTime() >= 400.0 && w->view().endTime() < 500.0);
        for (int i = 0; i < 50 && said.count() == 1; ++i)
            QTest::keyClick(w.get(), Qt::Key_Backspace);
        QCOMPARE(said.last().at(0).toString(), QString("No earlier zoom"));
        for (int i = 0; i < 50 && said.count() == 2; ++i)
            QTest::keyClick(w.get(), Qt::Key_Backspace, Qt::ShiftModifier);
        QCOMPARE(said.last().at(0).toString(), QString("No later zoom"));

        w->selectRow(0);
        w->selectRow(1, true);
        QTest::keyClick(w.get(), Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(w->rowCount(), 3); // a virtual bus of both
        w->clearSelection();
        w->selectRow(2);
        QTest::keyClick(w.get(), Qt::Key_Delete);
        QCOMPARE(w->rowCount(), 2);
        QTest::keyClick(w.get(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(w->rowCount(), 3);
        QTest::keyClick(w.get(), Qt::Key_Delete);
        QTest::keyClick(w.get(), Qt::Key_Q); // means nothing
    }

    void escapeEndsTheZoomBand() {
        auto w = make();
        w->setView(0.0, 1000.0 / w->waveWidth());
        const double start = w->view().startTime, end = w->view().endTime();
        const int y = w->rowTop(0) + 5;
        const QPoint a(w->waveLeft() + 100, y), b(w->waveLeft() + 300, y);
        QTest::mousePress(w.get(), Qt::LeftButton, Qt::ControlModifier, a);
        QTest::mouseMove(w.get(), b);
        QVERIFY(!w->grab().isNull());
        QTest::keyClick(w.get(), Qt::Key_Escape);
        QTest::mouseRelease(w.get(), Qt::LeftButton, Qt::ControlModifier, b);
        QCOMPARE(w->view().startTime, start);
        QCOMPARE(w->view().endTime(), end);

        QTest::mousePress(w.get(), Qt::LeftButton, Qt::ControlModifier, a);
        QTest::mouseMove(w.get(), b);
        QTest::mouseRelease(w.get(), Qt::LeftButton, Qt::ControlModifier, b);
        QVERIFY(w->view().startTime > 100.0);
        QVERIFY(w->view().endTime() < 700.0);
    }

    void aWindowWithoutData() {
        WaveWidget w;
        w.resize(600, 300);
        w.show();
        for (int x : {60, 250, 400})
            for (int y : {5, 45, 100}) {
                QTest::mouseMove(&w, {x, y});
                QTest::mouseClick(&w, Qt::LeftButton, {}, {x, y});
                QTest::mouseDClick(&w, Qt::LeftButton, {}, {x, y});
                QVERIFY(toolTipAt(w, {x, y}).isEmpty());
                QWheelEvent e(QPointF(x, y), w.mapToGlobal(QPointF(x, y)), {}, {0, 120}, Qt::NoButton,
                              Qt::ControlModifier, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(&w, &e);
            }
        for (int key = Qt::Key_A; key <= Qt::Key_Z; ++key)
            for (const auto mods : {Qt::KeyboardModifiers(), Qt::KeyboardModifiers(Qt::ShiftModifier)})
                QTest::keyClick(&w, static_cast<Qt::Key>(key), mods);
        for (Qt::Key key : {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down, Qt::Key_Home, Qt::Key_End,
                            Qt::Key_Tab, Qt::Key_Backtab, Qt::Key_Delete, Qt::Key_F2, Qt::Key_Plus,
                            Qt::Key_Minus, Qt::Key_Escape, Qt::Key_Backspace})
            QTest::keyClick(&w, key);
        QCOMPARE(w.rowCount(), 0);
        QVERIFY(!w.grab().isNull());
    }
};

QTEST_MAIN(TestWaveMouse)
#include "test_wave_mouse.moc"
