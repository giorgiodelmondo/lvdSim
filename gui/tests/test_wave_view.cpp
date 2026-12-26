// SPDX-License-Identifier: GPL-3.0-or-later
// The view of the wave window: zoom to a range and back, named and locked cursors, short row names, the
// commands and the saved setup for them, select all, copy, paste and find rows.
#include "wave/wave_widget.hpp"

#include <QClipboard>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QtTest>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

std::shared_ptr<WaveStore> makeStore(Time end = 1000, int exponent = -12) {
    auto st = std::make_shared<WaveStore>();
    st->setTimescaleExponent(exponent);
    const ScopeId tb = st->addScope(kRootScope, "tb");
    const ScopeId dut = st->addScope(tb, "dut");
    const ScopeId fifo = st->addScope(dut, "fifo");
    const SignalId clk = st->addSignal(tb, "clk", SignalKind::Logic, 1);
    const SignalId cnt = st->addSignal(fifo, "count", SignalKind::Logic, 8);
    st->addSignal(dut, "full", SignalKind::Logic, 1);
    for (Time t = 0; t <= end; t += 50)
        st->mutableSignal(clk).appendLogic(t, (t / 50) % 2 ? "1" : "0");
    st->mutableSignal(cnt).appendLogic(0, "00000001");
    st->extendTimeRange(0);
    st->extendTimeRange(end);
    return st;
}

std::unique_ptr<WaveWidget> make() {
    auto w = std::make_unique<WaveWidget>();
    w->resize(1000, 400);
    DisplayModel m;
    m.root().children.push_back(DisplayModel::makeSignal("tb.clk"));
    m.root().children.push_back(DisplayModel::makeSignal("tb.dut.fifo.count", Radix::Hex));
    m.root().children.push_back(DisplayModel::makeSignal("tb.dut.full"));
    w->setDisplayModel(std::move(m));
    w->setStore(makeStore());
    return w;
}

QString command(WaveWidget& w, std::vector<std::string> words) {
    const auto c = parseViewCommand(words);
    if (!c.ok())
        return QString::fromStdString(c.error());
    for (const ViewCommand& v : c.value())
        if (const QString error = w.runViewCommand(v); !error.isEmpty())
            return error;
    return {};
}

QPoint at(const WaveWidget& w, int dx, int row = 0) {
    return QPoint(w.waveLeft() + dx, w.rowTop(row) + 5);
}

bool near(double a, double b, double eps) {
    return std::abs(a - b) <= eps;
}

void drag(WaveWidget& w, QPoint from, QPoint to, Qt::KeyboardModifiers mods) {
    QTest::mousePress(&w, Qt::LeftButton, mods, from);
    for (const QPoint p : {(from + to) / 2, to}) {
        QMouseEvent move(QEvent::MouseMove, QPointF(p), w.mapToGlobal(QPointF(p)), Qt::NoButton,
                         Qt::LeftButton, mods);
        QApplication::sendEvent(&w, &move);
    }
}

} // namespace

class TestWaveView : public QObject {
    Q_OBJECT
private slots:
    void aRangeIsShownAndTheHistoryLeadsBack() {
        auto w = make();
        QVERIFY(!w->canZoomPrevious());
        QVERIFY(!w->zoomPrevious());
        w->setViewRange(400, 200);
        QVERIFY(near(w->view().startTime, 200, 1));
        QVERIFY(near(w->view().endTime(), 400, 1));
        w->setViewRange(250, 300);
        QVERIFY(w->zoomPrevious());
        QVERIFY(near(w->view().startTime, 200, 1));
        QVERIFY(w->zoomPrevious());
        QVERIFY(w->autoFit());
        QVERIFY(!w->zoomPrevious());
        QVERIFY(w->zoomNext());
        QVERIFY(w->zoomNext());
        QVERIFY(near(w->view().startTime, 250, 1));
        QVERIFY(near(w->view().endTime(), 300, 1));
        QVERIFY(!w->zoomNext());
        // A new zoom after going back drops the way forth.
        w->zoomPrevious();
        w->setViewRange(0, 100);
        QVERIFY(!w->canZoomNext());
    }

    void quickStepsAreOneEntryOfTheHistory() {
        auto w = make();
        for (int i = 0; i < 5; ++i)
            w->zoomBy(1.5);
        QVERIFY(w->zoomPrevious());
        QVERIFY(w->autoFit());
        QVERIFY(!w->canZoomPrevious());
    }

    void aRangeAfterTheDataStaysWhileDataArrives() {
        auto w = std::make_unique<WaveWidget>();
        w->resize(1000, 300);
        auto st = makeStore(100);
        w->setStore(st);
        w->setViewRange(500, 900);
        st->extendTimeRange(700);
        w->dataChanged();
        QVERIFY(near(w->view().startTime, 500, 1));
        QVERIFY(near(w->view().endTime(), 900, 1));
    }

    void ctrlDragZoomsAndEscapeCancels() {
        auto w = make();
        w->show();
        const double t0 = w->view().timeAt(100), t1 = w->view().timeAt(300);
        drag(*w, at(*w, 100), at(*w, 300), Qt::ControlModifier);
        QVERIFY(w->zoomBand().has_value());
        QVERIFY(near(w->zoomBand()->first, t0, 1));
        QVERIFY(!w->snapshot().isNull());
        QTest::mouseRelease(w.get(), Qt::LeftButton, Qt::ControlModifier, at(*w, 300));
        QVERIFY(near(w->view().startTime, t0, 2));
        QVERIFY(near(w->view().endTime(), t1, 2));
        QCOMPARE(w->cursorCount(), 0); // no cursor was moved by it

        const double before = w->view().startTime;
        drag(*w, at(*w, 300), at(*w, 100), Qt::ControlModifier); // to the left
        QTest::keyClick(w.get(), Qt::Key_Escape);
        QVERIFY(!w->zoomBand().has_value());
        QTest::mouseRelease(w.get(), Qt::LeftButton, Qt::ControlModifier, at(*w, 100));
        QCOMPARE(w->view().startTime, before);
    }

    void ctrlClickStillSelectsAndPlainDragStillMovesTheCursor() {
        auto w = make();
        w->show();
        QTest::mouseClick(w.get(), Qt::LeftButton, {}, at(*w, 100, 0));
        QTest::mouseClick(w.get(), Qt::LeftButton, Qt::ControlModifier, at(*w, 100, 1));
        QVERIFY(w->isRowSelected(0));
        QVERIFY(w->isRowSelected(1));
        const double start = w->view().startTime;
        drag(*w, at(*w, 100), at(*w, 420), {});
        QTest::mouseRelease(w.get(), Qt::LeftButton, {}, at(*w, 420));
        QCOMPARE(w->view().startTime, start);
        QVERIFY(near(*w->cursorTime(0), w->view().timeAt(420), 10 * w->view().timePerPixel));
    }

    void zoomBetweenCursors() {
        auto w = make();
        QVERIFY(!w->zoomToCursors());
        w->addCursor(300.0);
        QVERIFY(!w->zoomToCursors());
        w->addCursor(300.0);
        QVERIFY(!w->zoomToCursors()); // the same time
        w->addCursor(500.0);
        w->addCursor(900.0);
        w->setActiveCursor(0);
        QVERIFY(w->zoomToCursors());
        QVERIFY(near(w->view().startTime, 296, 1));
        QVERIFY(near(w->view().endTime(), 504, 1));
        w->setActiveCursor(3);
        QTest::keyClick(w.get(), Qt::Key_C);
        QVERIFY(near(w->view().startTime, 492, 1));
        QTest::keyClick(w.get(), Qt::Key_Backspace);
        QVERIFY(near(w->view().startTime, 296, 1));
        QTest::keyClick(w.get(), Qt::Key_Backspace, Qt::ShiftModifier);
        QVERIFY(near(w->view().startTime, 492, 1));
    }

    void aLockedCursorStays() {
        auto w = make();
        w->addCursor(300.0);
        w->setCursorName(0, " reset  end ");
        QCOMPARE(w->cursorName(0), QString("reset end"));
        w->setCursorLocked(0, true);
        w->show();
        QTest::mouseClick(w.get(), Qt::LeftButton, {}, at(*w, 500, 0));
        QCOMPARE(*w->cursorTime(0), 300.0);
        QCOMPARE(w->cursorCount(), 2);
        QCOMPARE(w->activeCursor(), 1);
        // Dragging the locked one does nothing.
        const int x = static_cast<int>(w->view().xAt(300));
        drag(*w, at(*w, x), at(*w, x + 60), {});
        QTest::mouseRelease(w.get(), Qt::LeftButton, {}, at(*w, x + 60));
        QCOMPARE(*w->cursorTime(0), 300.0);
        QVERIFY(!w->snapshot().isNull());
        w->setCursorLocked(0, false);
        w->removeCursor(0);
        QCOMPARE(w->cursorCount(), 1);
        QVERIFY(w->cursorName(0).isEmpty()); // names go with their cursor
    }

    void distanceAndFrequency() {
        QCOMPARE(WaveWidget::deltaText(20000, -12), QString("20 ns, 50 MHz"));
        QCOMPARE(WaveWidget::deltaText(-20000, -12), QString("-20 ns, 50 MHz"));
        QVERIFY(!WaveWidget::deltaText(0, -12).contains("Hz"));
        QVERIFY(WaveWidget::deltaText(3, -9).endsWith("333.3 MHz"));
        QVERIFY(WaveWidget::deltaText(2, 0).endsWith("500 mHz"));
    }

    void rowNamesByLevels() {
        auto w = make();
        QSignalSpy spy(w.get(), &WaveWidget::nameLevelsChanged);
        QCOMPARE(w->shownRowName(1), QString::fromStdString(w->rowName(1)));
        w->setNameLevels(1);
        QCOMPARE(w->shownRowName(1), QString("count"));
        w->setNameLevels(2);
        QCOMPARE(w->shownRowName(1), QString("fifo.count"));
        QCOMPARE(w->shownRowName(0), QString("tb.clk"));
        w->setNameLevels(9);
        QCOMPARE(w->shownRowName(1), QString("tb.dut.fifo.count"));
        QCOMPARE(spy.count(), 3);
        QCOMPARE(w->rowToolTip(1), QString("tb.dut.fifo.count"));

        QVERIFY(w->addDataset("ref", makeStore()).isEmpty());
        AddWaveRequest req;
        req.patterns = {"ref:/tb/dut/fifo/count"};
        QCOMPARE(w->addWaveSignals(req), std::size_t(1));
        w->setNameLevels(1);
        QCOMPARE(w->shownRowName(3), QString("ref:count")); // the dataset stays visible
    }

    void commands() {
        auto w = make();
        QCOMPARE(command(*w, {"wave", "zoom", "range", "0.2ns", "400ps"}), QString());
        QVERIFY(near(w->view().startTime, 200, 1));
        QVERIFY(near(w->view().endTime(), 400, 1));
        QVERIFY(!command(*w, {"wave", "zoom", "range", "abc", "400ps"}).isEmpty());
        QVERIFY(!command(*w, {"wave", "zoom", "range", "1ps", "1ps"}).isEmpty());
        QCOMPARE(command(*w, {"wave", "zoom", "full"}), QString());
        QVERIFY(w->autoFit());
        QVERIFY(!command(*w, {"wave", "cursor", "active"}).isEmpty());
        QCOMPARE(command(*w, {"wave", "cursor", "add", "-time", "300ps", "-name", "A", "-lock", "1"}),
                 QString());
        QCOMPARE(*w->cursorTime(0), 300.0);
        QCOMPARE(w->cursorName(0), QString("A"));
        QVERIFY(w->cursorLocked(0));
        QCOMPARE(command(*w, {"wave", "cursor", "configure", "a", "-time", "350ps"}), QString());
        QCOMPARE(*w->cursorTime(0), 350.0);
        QVERIFY(w->cursorLocked(0));
        QVERIFY(!command(*w, {"wave", "cursor", "delete", "nobody"}).isEmpty());
        QCOMPARE(w->cursorCount(), 1);
        QCOMPARE(command(*w, {"wave", "cursor", "delete", "-all"}), QString());
        QCOMPARE(w->cursorCount(), 0);
        QCOMPARE(command(*w, {"configure", "wave", "-namecolwidth", "210", "-signalnamewidth", "1"}),
                 QString());
        QCOMPARE(w->viewSetup().nameWidth, 210);
        QCOMPARE(w->nameLevels(), 1);

        WaveWidget empty;
        QVERIFY(!command(empty, {"wave", "zoom", "full"}).isEmpty());
    }

    void aRestoredViewSurvivesTheLateSizeOfTheWindow() {
        auto w = make();
        w->show();           // a hidden widget gets no resize events
        w->resize(330, 400); // too narrow for the columns
        w->runViewScript("configure wave -namecolwidth 260\nconfigure wave -valuecolwidth 150\n"
                         "wave zoom range 200ps 600ps\n");
        QCOMPARE(w->viewSetup().nameWidth, 260); // what is stored again is not the narrow one
        QCOMPARE(w->viewSetup().valueWidth, 150);
        w->resize(1200, 500);
        QCoreApplication::processEvents();
        QCOMPARE(w->viewSetup().nameWidth, 260);
        QVERIFY(std::abs(w->view().startTime - 200) < 1.5);
        QVERIFY(std::abs(w->view().endTime() - 600) < 1.5);
        QVERIFY(w->view().widthPx > 700);
        // Once the user moved the view, a resize keeps the scale as ever.
        w->zoomBy(2.0);
        const double scale = w->view().timePerPixel;
        w->resize(900, 500);
        QCOMPARE(w->view().timePerPixel, scale);
    }

    void aSavedFormatBringsTheViewBack() {
        auto w = make();
        w->addCursor(300.0);
        w->addCursor(500.0);
        w->setCursorName(1, "it's {odd} $x [y]");
        w->setCursorLocked(1, true);
        w->setViewRange(200, 600);
        const std::string script = w->doScript();

        WaveWidget other;
        other.resize(1000, 400);
        other.setStore(makeStore());
        const ImportResult r = other.loadDoScript(script);
        QCOMPARE(r.rowsAdded, std::size_t(3));
        QCOMPARE(other.cursorCount(), 2);
        QCOMPARE(*other.cursorTime(1), 500.0);
        QCOMPARE(other.cursorName(1), QString("it's {odd} $x [y]"));
        QVERIFY(other.cursorLocked(1));
        QCOMPARE(other.activeCursor(), 1);
        QVERIFY(near(other.view().startTime, 200, 1));
        QVERIFY(near(other.view().endTime(), 600, 1));

        w->setCursorName(1, "half } open {");
        QVERIFY(other.loadDoScript(w->doScript()).errors.empty());
        QCOMPARE(other.cursorCount(), 2); // not doubled
        QCOMPARE(other.cursorName(1), QString("half open"));
    }

    void setupRoundTrip() {
        auto w = make();
        w->addCursor(100.0);
        w->addCursor(700.0);
        w->setActiveCursor(0);
        w->setCursorName(0, "go");
        w->setViewRange(50, 800);
        const ViewSetup s = w->viewSetup();
        auto o = make();
        o->applyViewSetup(s);
        QCOMPARE(o->cursorCount(), 2);
        QCOMPARE(o->activeCursor(), 0);
        QCOMPARE(o->cursorName(0), QString("go"));
        QVERIFY(near(o->view().startTime, 50, 1));
        QVERIFY(!make()->viewSetup().range.has_value());
    }

    void theSameFileReadAgainKeepsEverything() {
        auto w = make();
        w->selectRow(1);
        w->addCursor(300.0);
        w->setCursorName(0, "A");
        w->setViewRange(200, 400);
        w->replaceStore(makeStore(2000));
        QCOMPARE(w->rowCount(), 3);
        QVERIFY(w->isRowSelected(1));
        QCOMPARE(*w->cursorTime(0), 300.0);
        QCOMPARE(w->cursorName(0), QString("A"));
        QVERIFY(near(w->view().startTime, 200, 1));
        QVERIFY(w->canZoomPrevious());
        // Another time unit in the new file: the same moment.
        w->replaceStore(makeStore(2000, -15));
        QCOMPARE(*w->cursorTime(0), 300000.0);
        QVERIFY(near(w->view().endTime(), 400000, 1000));
        // A view that shows the whole run goes on doing so.
        w->zoomFull();
        w->replaceStore(makeStore(5000, -15));
        QVERIFY(w->autoFit());
        QVERIFY(w->view().endTime() >= 5000);
        // A signal that is gone keeps its row.
        auto small = std::make_shared<WaveStore>();
        small->extendTimeRange(10);
        w->replaceStore(small);
        QCOMPARE(w->rowCount(), 3);
    }

    void selectAllCopyPaste() {
        auto w = make();
        w->show();
        QVERIFY(!w->copyRows());
        QTest::keyClick(w.get(), Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(w->selectedItemIds().size(), std::size_t(3));
        w->selectRow(0);
        w->selectRow(1, true);
        QTest::keyClick(w.get(), Qt::Key_C, Qt::ControlModifier);
        QVERIFY(QGuiApplication::clipboard()->text().contains("add wave"));
        QTest::keyClick(w.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(w->rowCount(), 5);
        QCOMPARE(QString::fromStdString(w->rowName(2)), QString("tb.clk"));
        QCOMPARE(QString::fromStdString(w->rowName(3)), QString("tb.dut.fifo.count"));
        QVERIFY(w->isRowSelected(2) && w->isRowSelected(3) && !w->isRowSelected(0));
        QCOMPARE(w->displayModel().root().children[3].radix, Radix::Hex);
        QCOMPARE(w->pasteRows(), std::size_t(2)); // again: rows of their own
        QCOMPARE(w->rowCount(), 7);
        w->undo();
        w->undo();
        QCOMPARE(w->rowCount(), 3);

        // Commands from an editor, and a text that has none.
        QGuiApplication::clipboard()->setText("add wave /tb/dut/full\n");
        QCOMPARE(w->pasteRows(), std::size_t(1));
        QGuiApplication::clipboard()->setText("something else");
        QVERIFY(!w->clipboardHasRows());
        QCOMPARE(w->pasteRows(), std::size_t(0));
        QVERIFY(!w->lastEditError().isEmpty());
        auto* junk = new QMimeData;
        junk->setData("application/x-lvdsim-wave-rows", "\x01\x02 not rows");
        QGuiApplication::clipboard()->setMimeData(junk);
        QCOMPARE(w->pasteRows(), std::size_t(0));
    }

    void findARow() {
        auto w = make();
        w->show();
        QVERIFY(w->findRowByName("DUT", +1));
        QVERIFY(w->isRowSelected(1));
        QVERIFY(w->findRowByName("dut", +1));
        QVERIFY(w->isRowSelected(2));
        QVERIFY(w->findRowByName("dut", +1)); // starts over
        QVERIFY(w->isRowSelected(1));
        QVERIFY(w->findRowByName("dut", -1));
        QVERIFY(w->isRowSelected(2));
        QVERIFY(w->findRowByName("*.clk", +1));
        QVERIFY(w->isRowSelected(0));
        QVERIFY(!w->findRowByName("clk?", +1));
        QVERIFY(!w->findRowByName("[", +1));

        QTest::keyClicks(w.get(), "/");
        auto* edit = w->findChild<QLineEdit*>("rowSearch");
        QVERIFY(edit != nullptr && edit->isVisible());
        QTest::keyClicks(edit, "dut");
        QVERIFY(w->isRowSelected(1));
        QTest::keyClick(edit, Qt::Key_Return);
        QVERIFY(w->isRowSelected(2));
        QTest::keyClick(edit, Qt::Key_Return, Qt::ShiftModifier);
        QVERIFY(w->isRowSelected(1));
        QTest::keyClick(edit, Qt::Key_Escape);
        QVERIFY(!edit->isVisible());
        QVERIFY(w->isRowSelected(1));
    }

    void fixedPointRadix() {
        auto w = make();
        w->addCursor(300.0);
        w->selectRow(1);
        std::optional<QString> answer = QString("4");
        w->setTextPrompt([&](const QString&, const QString&, const QString&) { return answer; });
        const auto choose = [&](const char* name) {
            std::unique_ptr<QMenu> menu(w->createContextMenu(1));
            menu->findChild<QAction*>(name)->trigger();
        };
        choose("radixSfixed");
        QCOMPARE(w->displayModel().root().children[1].radix, fixedRadix(true, 4));
        QCOMPARE(QString::fromStdString(w->rowValueText(1)), QString("0.06"));
        answer = QString("99");
        choose("radixUfixed");
        QCOMPARE(w->displayModel().root().children[1].radix, fixedRadix(true, 4));
        answer = QString("8");
        choose("radixUfixed");
        QCOMPARE(QString::fromStdString(w->rowValueText(1)), QString("0.004"));
    }

    void menuActions() {
        auto w = make();
        w->addCursor(300.0);
        QMenu menu;
        w->populateViewMenu(&menu);
        const auto action = [&](const char* name) { return menu.findChild<QAction*>(name); };
        QVERIFY(action("names_1") != nullptr);
        action("names_1")->trigger();
        QCOMPARE(w->nameLevels(), 1);
        action("lockCursor")->trigger();
        QVERIFY(w->cursorLocked(0));
        QVERIFY(!action("zoomCursors")->isEnabled());
        QVERIFY(!action("copyRows")->isEnabled());
        action("selectAll")->trigger();
        QCOMPARE(w->selectedItemIds().size(), std::size_t(3));
    }
};

QTEST_MAIN(TestWaveView)
#include "test_wave_view.moc"
