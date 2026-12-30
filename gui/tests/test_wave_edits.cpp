// SPDX-License-Identifier: GPL-3.0-or-later
// The wave window at its limits: rows dropped where they already are, edits that are refused, commands for
// the view, datasets that miss signals, follow mode, event arrows, and the menus and questions as the user
// gets them.
#include "wave/compare_dialog.hpp"
#include "wave/expression_dialog.hpp"
#include "wave/find_value_dialog.hpp"
#include "wave/painter_renderer.hpp"
#include "wave/signal_mime.hpp"
#include "wave/tile_cache.hpp"
#include "wave/tile_geometry.hpp"
#include "wave/wave_widget.hpp"

#include <QAction>
#include <QColorDialog>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QHelpEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolTip>
#include <QtTest>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

// top.clk toggles every 50 up to 1000, top.cnt (8 bit) gets A5 at 300, top.lo (4 bit) stays 1, top.volt rises
// from 0 to 10, top.never was not recorded.
std::shared_ptr<WaveStore> makeStore(int exponent = -12, Time unit = 1) {
    auto st = std::make_shared<WaveStore>();
    st->setTimescaleExponent(exponent);
    const ScopeId top = st->addScope(kRootScope, "top");
    const SignalId clk = st->addSignal(top, "clk", SignalKind::Logic, 1);
    const SignalId cnt = st->addSignal(top, "cnt", SignalKind::Logic, 8);
    const SignalId lo = st->addSignal(top, "lo", SignalKind::Logic, 4);
    const SignalId volt = st->addSignal(top, "volt", SignalKind::Real, 64);
    st->mutableSignal(st->addSignal(top, "never", SignalKind::Logic, 1)).stopRecording(0);
    for (Time t = 0; t <= 1000; t += 50) {
        st->mutableSignal(clk).appendLogic(t * unit, (t / 50) % 2 ? "1" : "0");
        st->mutableSignal(volt).appendReal(t * unit, static_cast<double>(t) / 100.0);
    }
    st->mutableSignal(cnt).appendLogic(0, "00000000");
    st->mutableSignal(cnt).appendLogic(300 * unit, "10100101");
    st->mutableSignal(lo).appendLogic(0, "0001");
    st->extendTimeRange(0);
    st->extendTimeRange(1000 * unit);
    return st;
}

DisplayItem sig(const char* label, const char* path = "top.clk") {
    DisplayItem s = DisplayModel::makeSignal(path);
    s.label = label;
    return s;
}

// Clocks[ a b ]  c  --div--  d
DisplayModel makeModel() {
    DisplayModel m;
    DisplayItem clocks = DisplayModel::makeGroup("Clocks");
    clocks.children.push_back(sig("a"));
    clocks.children.push_back(sig("b", "top.cnt"));
    m.root().children.push_back(std::move(clocks));
    m.root().children.push_back(sig("c", "top.lo"));
    m.root().children.push_back(DisplayModel::makeDivider("div"));
    m.root().children.push_back(sig("d"));
    return m;
}

std::unique_ptr<WaveWidget> make(DisplayModel model = makeModel(), int height = 360) {
    auto w = std::make_unique<WaveWidget>();
    w->resize(900, height);
    w->setDisplayModel(std::move(model));
    w->setStore(makeStore());
    return w;
}

QString nameAt(const WaveWidget& w, int row) {
    return QString::fromStdString(w.rowName(row));
}

QStringList names(const WaveWidget& w) {
    QStringList l;
    for (int i = 0; i < w.rowCount(); ++i)
        l << nameAt(w, i);
    return l;
}

int rowOf(const WaveWidget& w, const QString& name) {
    return static_cast<int>(names(w).indexOf(name));
}

QPoint pointIn(const WaveWidget& w, int row, double part) {
    return {60, w.rowTop(row) + static_cast<int>(part * w.rowHeightAt(row))};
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

bool near(double a, double b, double eps = 2.0) {
    return std::abs(a - b) <= eps;
}

/// An action of a menu or of the menus in it, by its object name or by its text without the shortcut.
QAction* actionOf(QMenu* menu, const QString& name) {
    for (QAction* a : menu->findChildren<QAction*>())
        if (a->objectName() == name || a->text().section('\t', 0, 0) == name)
            return a;
    return nullptr;
}

/// Answers the question that is asked next: `answer` gets the dialog and closes it.
template <typename Dialog, typename Fn>
void onNextDialog(Fn answer) {
    QTimer::singleShot(0, qApp, [answer] {
        if (auto* d = qobject_cast<Dialog*>(QApplication::activeModalWidget()))
            answer(d);
    });
}

/// Sent directly: QTest::mouseMove stops at the border of the screen, which is small when scaled.
void moveTo(WaveWidget& w, const QPoint& at, Qt::MouseButtons held = Qt::NoButton) {
    QMouseEvent e(QEvent::MouseMove, QPointF(at), QPointF(w.mapToGlobal(at)), Qt::NoButton, held,
                  Qt::NoModifier);
    QCoreApplication::sendEvent(&w, &e);
}

} // namespace

class TestWaveEdits : public QObject {
    Q_OBJECT
private slots:
    // ---- arranging ------------------------------------------------------------------------------
    void aRowDroppedWhereItIsStaysUsable() {
        // The rows were left pointing at items that had been taken out and put back.
        auto w = make();
        const QStringList before = names(*w);
        const int c = rowOf(*w, "c");
        w->selectRow(c);
        QVERIFY(w->startRowDrag());
        QVERIFY(!w->finishRowDrag(pointIn(*w, c, 0.2)));
        QCOMPARE(names(*w), before);
        QVERIFY(!w->canUndo());
        w->toggleGroup(0); // reaches the item of the row
        QCOMPARE(names(*w), (QStringList{"Clocks", "c", "div", "d"}));
        w->toggleGroup(0);
        w->selectRow(rowOf(*w, "a"));
        QVERIFY(!w->moveRowsToGroup(w->selectedItemIds(), w->itemIdAtRow(0), 0));
        w->toggleBits(rowOf(*w, "b"));
        QCOMPARE(w->rowCount(), before.size() + 8);
    }

    void aRefusedDropLeavesTheRowsUsable() {
        auto w = make();
        QSignalSpy rejected(w.get(), &WaveWidget::editRejected);
        const ItemId signal = w->itemIdAtRow(rowOf(*w, "c"));
        QCOMPARE(w->dropSignals({"/top/clk"}, signal, 0), std::size_t(0)); // not a group
        QCOMPARE(w->dropSignals({"/top/nothing"}), std::size_t(0));
        QCOMPARE(w->dropSignals({}), std::size_t(0));
        QCOMPARE(rejected.count(), 2);
        QVERIFY(!w->canUndo());
        QCOMPARE(names(*w), (QStringList{"Clocks", "a", "b", "c", "div", "d"}));
        w->toggleGroup(0);
        QCOMPARE(w->rowCount(), 4);
    }

    void dropTargetsOnGroupsAndBits() {
        auto w = make();
        const ItemId clocks = w->itemIdAtRow(0);
        w->selectRow(rowOf(*w, "d"));
        auto t = w->dropTargetAt(pointIn(*w, 0, 0.1)); // above the group
        QCOMPARE(t.parent, ItemId(0));
        QCOMPARE(t.index, std::size_t(0));
        t = w->dropTargetAt(pointIn(*w, 0, 0.9)); // below the name of an open group: its first row
        QCOMPARE(t.parent, clocks);
        QCOMPARE(t.index, std::size_t(0));
        QVERIFY(!t.intoGroup);
        w->toggleGroup(0); // below a closed one: after it
        t = w->dropTargetAt(pointIn(*w, 0, 0.9));
        QCOMPARE(t.parent, ItemId(0));
        QCOMPARE(t.index, std::size_t(1));
        QCOMPARE(t.lineY, w->rowTop(1) - 1);
        w->toggleGroup(0);

        // Bits belong to their signal: the drop goes below all of them, at the depth of the signal.
        const int b = rowOf(*w, "b");
        const int lineX = w->dropTargetAt(pointIn(*w, b, 0.9)).lineX;
        w->toggleBits(b);
        t = w->dropTargetAt(pointIn(*w, b + 3, 0.1));
        QCOMPARE(t.parent, clocks);
        QCOMPARE(t.index, std::size_t(2));
        QCOMPARE(t.lineY, w->rowTop(b + 9) - 1);
        QCOMPARE(t.lineX, lineX);
    }

    void dragsThatAreNotOurs() {
        auto w = make();
        QMimeData text;
        text.setText("/top/clk");
        const std::unique_ptr<QMimeData> signal(makeSignalMime({"/top/clk"}));
        const QPoint at = pointIn(*w, 0, 0.5);
        // Handed to the widget itself: QApplication keeps moves and drops back that no enter came before.
        QObject* const target = w.get();
        const auto move = [&](const QMimeData* mime) {
            QDragMoveEvent e(at, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
            e.setAccepted(true);
            target->event(&e);
            return e.isAccepted();
        };
        const auto enter = [&](const QMimeData* mime) {
            QDragEnterEvent e(at, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
            target->event(&e);
            return e.isAccepted();
        };
        const auto drop = [&](const QMimeData* mime, const QPoint& where) {
            QDropEvent e(QPointF(where), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
            target->event(&e);
            return e.isAccepted();
        };
        QVERIFY(!move(signal.get())); // it did not come in
        QVERIFY(!drop(&text, at));
        QVERIFY(enter(signal.get()));
        QVERIFY(move(signal.get()));
        QVERIFY(w->signalDragActive());
        QCOMPARE(w->autoScrollStep(), 0); // all rows are in view
        QVERIFY(!drop(&text, at));        // what is dropped is something else
        QVERIFY(!w->signalDragActive());
        QCOMPARE(w->autoScrollStep(), 0);
        QVERIFY(enter(signal.get()));
        QVERIFY(!drop(signal.get(), QPoint(60, 5))); // on the ruler
        const std::unique_ptr<QMimeData> none(makeSignalMime({}));
        QVERIFY(enter(none.get()));
        QVERIFY(!drop(none.get(), at));
        QCOMPARE(w->rowCount(), 6);

        // While rows are dragged no signal comes in.
        w->selectRow(1);
        QVERIFY(w->startRowDrag());
        QVERIFY(!enter(signal.get()));
        QVERIFY(w->rowDragActive());
        w->cancelRowDrag();
        w->updateRowDrag(at);
        QVERIFY(!w->rowDropIndicator().valid);
        QVERIFY(!w->finishRowDrag(at));
    }

    void withoutASelectionNothingIsEdited() {
        auto w = make();
        QSignalSpy structure(w.get(), &WaveWidget::structureChanged);
        QVERIFY(!w->moveSelectedRows(1));
        QVERIFY(!w->moveSelectedRowsToEdge(true));
        QVERIFY(!w->groupSelected());
        QVERIFY(!w->ungroupSelected());
        QVERIFY(!w->commitRename());
        w->removeSelection();
        w->setRadixForSelection(Radix::Hex);
        w->toggleAnalogForSelection();
        w->setColorForSelection(QColor(Qt::red));
        QVERIFY(!w->setRowHeightForSelection(40));
        QVERIFY(!w->adjustRowHeightForSelection(2));
        QVERIFY(!w->busFromSelection());
        QVERIFY(!w->showRowHeightDialog());
        QVERIFY(!w->showAnalogSettings());
        for (int row : {-1, 99}) {
            w->selectRow(row);
            w->toggleGroup(row);
            w->toggleBits(row);
            QCOMPARE(w->itemIdAtRow(row), ItemId(0));
            QVERIFY(!w->isRowSelected(row));
            QVERIFY(!w->effectiveAnalogRange(row).has_value());
            QVERIFY(w->rowSignal(row) == nullptr);
            QVERIFY(w->rowError(row).isEmpty());
            QVERIFY(!w->beginRowResize(row, 0));
        }
        w->toggleGroup(rowOf(*w, "c")); // not a group
        w->toggleBits(rowOf(*w, "a"));  // one bit
        QCOMPARE(w->rowCount(), 6);
        QCOMPARE(w->selectedCount(), 0);
        QCOMPARE(structure.count(), 0);
        QVERIFY(!w->canUndo());
        QVERIFY(w->undoText().isEmpty() && w->redoText().isEmpty());
        QVERIFY(!w->effectiveAnalogRange(rowOf(*w, "a")).has_value()); // not an analog trace

        WaveWidget empty;
        empty.selectRange(0, 3);
        QCOMPARE(empty.selectedCount(), 0);
        QCOMPARE(empty.addWaveSignals({}), std::size_t(0));
        QCOMPARE(empty.loadDoScript("add wave /top/clk\n").rowsAdded, std::size_t(0));
        empty.dataChanged();
        QCOMPARE(empty.snapToEdge(12.5), 12.5);
    }

    void coloursGoToTracesOnly() {
        auto w = make();
        w->selectAllRows();
        w->setColorForSelection(QColor(0x12, 0x34, 0x56));
        QVERIFY(!w->rowColor(rowOf(*w, "Clocks")).has_value());
        QVERIFY(!w->rowColor(rowOf(*w, "div")).has_value());
        QCOMPARE(w->rowColor(rowOf(*w, "a")), std::optional<QColor>(QColor(0x12, 0x34, 0x56)));
        w->setColorForSelection(std::nullopt);
        QVERIFY(!w->rowColor(rowOf(*w, "a")).has_value());
        QVERIFY(w->undo());
        QVERIFY(w->rowColor(rowOf(*w, "a")).has_value());
    }

    void aBusOfABusAndOfBits() {
        auto w = make();
        w->selectRow(rowOf(*w, "a"));
        w->selectRow(rowOf(*w, "c"), true);
        QVERIFY(w->busFromSelection("one"));
        w->selectRow(rowOf(*w, "one"));
        w->selectRow(rowOf(*w, "div"), true); // has no bits, is not in the way
        w->selectRow(rowOf(*w, "d"), true);
        QVERIFY(w->busFromSelection("two"));
        const DisplayItem& two = w->displayModel().root().children.back();
        QCOMPARE(two.label, std::string("two"));
        QCOMPARE(two.members, (std::vector<BusMember>{"top.clk", "top.lo", "top.clk"}));
        w->setCursorTime(0, 60.0);
        QCOMPARE(w->rowValueText(rowOf(*w, "two")), std::string("23")); // 1 0001 1

        // Bits of an expression have no name that a bus could keep.
        QVERIFY(w->addExpression("sum", "lo + 1", Radix::Hex));
        w->toggleBits(rowOf(*w, "sum"));
        const int bits = rowOf(*w, "sum") + 1;
        w->selectRange(bits, bits + 1);
        const std::size_t before = w->displayModel().root().children.size();
        QVERIFY(!w->busFromSelection("broken"));
        QCOMPARE(w->displayModel().root().children.size(), before);
    }

    // ---- names ----------------------------------------------------------------------------------
    void leavingTheNameFieldAppliesOrDropsTheName() {
        auto w = make();
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        const auto leave = [&](const QString& text, Qt::FocusReason reason) {
            w->renameEditor()->setText(text);
            QFocusEvent e(QEvent::FocusOut, reason);
            QApplication::sendEvent(w->renameEditor(), &e);
        };
        QVERIFY(w->beginRename(0));
        leave("Trees", Qt::ActiveWindowFocusReason); // another window for a moment: still open
        QVERIFY(w->renaming());
        QCOMPARE(nameAt(*w, 0), QString("Clocks"));
        leave("Trees", Qt::MouseFocusReason);
        QVERIFY(!w->renaming());
        QCOMPARE(nameAt(*w, 0), QString("Trees"));
        QVERIFY(w->beginRename(0));
        leave("  ", Qt::MouseFocusReason); // a group needs a name
        QVERIFY(!w->renaming());
        QCOMPARE(nameAt(*w, 0), QString("Trees"));

        // The name of a row that goes away cannot be edited any longer.
        QVERIFY(w->beginRename(1));
        w->toggleGroup(0);
        QVERIFY(!w->renaming());
        QCOMPARE(w->rowCount(), 4);
    }

    void questionsOfTheWindow() {
        auto w = make();
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        const auto type = [](const QString& text, bool ok) {
            onNextDialog<QInputDialog>([text, ok](QInputDialog* d) {
                d->setTextValue(text);
                ok ? d->accept() : d->reject();
            });
        };
        w->selectRow(rowOf(*w, "c"));
        type("middle", true);
        w->promptInsertDivider();
        QCOMPARE(names(*w), (QStringList{"Clocks", "a", "b", "c", "middle", "div", "d"}));
        type("no", false);
        w->promptInsertDivider();
        QCOMPARE(w->rowCount(), 7);

        const auto newGroup = [&] {
            std::unique_ptr<QMenu> menu(w->createContextMenu(rowOf(*w, "d")));
            actionOf(menu.get(), "moveToNewGroup")->trigger();
        };
        type("Fresh", false);
        newGroup();
        QVERIFY(rowOf(*w, "Fresh") < 0);
        type("Fresh", true);
        newGroup();
        QCOMPARE(names(*w).mid(6), (QStringList{"Fresh", "d"}));
    }

    // ---- menus ----------------------------------------------------------------------------------
    void theContextMenuChangesTheRow() {
        auto w = make();
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        const auto choose = [&](const QString& row, const QString& action) {
            std::unique_ptr<QMenu> menu(w->createContextMenu(rowOf(*w, row)));
            QAction* a = actionOf(menu.get(), action);
            if (a != nullptr)
                a->trigger();
            return a != nullptr;
        };
        w->setCursorTime(0, 400.0);
        QVERIFY(choose("b", QString::fromLatin1(radixName(Radix::Unsigned))));
        QCOMPARE(w->rowValueText(rowOf(*w, "b")), std::string("165"));
        QVERIFY(choose("b", "Show bits"));
        QCOMPARE(w->rowCount(), 14);
        QVERIFY(!choose("b", "Show bits"));
        QVERIFY(choose("b", "Hide bits"));
        QVERIFY(choose("b", "Analog trace"));
        QCOMPARE(w->rowClass(rowOf(*w, "b")), WaveClass::Analog);
        QVERIFY(choose("b", "Yellow"));
        QCOMPARE(w->rowColor(rowOf(*w, "b")), std::optional<QColor>(QColor(0xff, 0xe0, 0x40)));
        QVERIFY(choose("Clocks", "Expand / collapse"));
        QCOMPARE(w->rowCount(), 4);
        QVERIFY(choose("Clocks", "Expand / collapse"));
        QVERIFY(!choose("a", "Expand / collapse"));

        onNextDialog<QColorDialog>([](QColorDialog* d) {
            d->setCurrentColor(QColor(1, 2, 3));
            d->accept();
        });
        QVERIFY(choose("b", "Custom..."));
        QCOMPARE(w->rowColor(rowOf(*w, "b")), std::optional<QColor>(QColor(1, 2, 3)));
        onNextDialog<QColorDialog>([](QColorDialog* d) { d->reject(); });
        QVERIFY(choose("a", "Custom..."));
        QVERIFY(!w->rowColor(rowOf(*w, "a")).has_value());

        // The fraction bits of a fixed point number.
        QSignalSpy rejected(w.get(), &WaveWidget::editRejected);
        for (const char* bad : {"0", "999", "x"}) {
            w->setTextPrompt([bad](const QString&, const QString&, const QString&) { return QString(bad); });
            QVERIFY(choose("b", "radixUfixed"));
        }
        QCOMPARE(rejected.count(), 3);
        QCOMPARE(w->rowRadix(rowOf(*w, "b")), Radix::Unsigned);

        w->selectRow(rowOf(*w, "a"));
        w->selectRow(rowOf(*w, "b"), true);
        QVERIFY(choose("b", "Make virtual bus from selection"));
        QCOMPARE(names(*w).at(3), QString("bus"));
        onNextDialog<QInputDialog>([](QInputDialog* d) {
            d->setTextValue("end");
            d->accept();
        });
        QVERIFY(choose("d", "Add divider..."));
        QCOMPARE(names(*w).last(), QString("end"));
    }

    void theMenuOpensAtTheMouse() {
        auto w = make();
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        w->setDeclarationGate(
            [](const QString& path) { return path == "top.lo" ? QString("it has none") : QString(); });
        QStringList asked;
        w->setMenuExtender(
            [&](QMenu*, const QString& path, int bit) { asked << QString("%1 %2").arg(path).arg(bit); });
        QSignalSpy declaration(w.get(), &WaveWidget::declarationRequested);
        QString tip;
        bool enabled = false;
        const auto open = [&](int row, bool choose) {
            QTimer::singleShot(0, w.get(), [&, choose] {
                auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if (menu == nullptr)
                    return;
                QAction* a = actionOf(menu, "viewDeclaration");
                enabled = a->isEnabled();
                tip = a->toolTip();
                if (choose)
                    a->trigger();
                menu->close();
            });
            const QPoint at = pointIn(*w, row, 0.5);
            QContextMenuEvent e(QContextMenuEvent::Mouse, at, w->mapToGlobal(at));
            QApplication::sendEvent(w.get(), &e);
        };
        open(rowOf(*w, "d"), true);
        QVERIFY(enabled);
        QCOMPARE(declaration.count(), 1);
        QCOMPARE(declaration.at(0).at(0).toString(), QString("top.clk"));
        QCOMPARE(w->selectedItemIds(), std::vector<ItemId>{w->itemIdAtRow(rowOf(*w, "d"))});
        open(rowOf(*w, "c"), false);
        QVERIFY(!enabled);
        QCOMPARE(tip, QString("it has none"));
        open(rowOf(*w, "div"), false);
        QVERIFY(!enabled);
        w->toggleBits(rowOf(*w, "c"));
        open(rowOf(*w, "c") + 1, false);
        QCOMPARE(asked, (QStringList{"top.clk -1", "top.lo -1", " -1", "top.lo 3"}));
    }

    void theCursorMenu() {
        auto w = make();
        w->setView(0.0, 0.1);
        w->addCursor(20.0);
        w->addCursor(900.0);
        w->setCursorName(1, "  end  of it ");
        QCOMPARE(w->cursorName(1), QString("end of it"));
        const auto menu = [&] {
            auto m = std::make_unique<QMenu>();
            w->populateViewMenu(m.get());
            return m;
        };
        auto m = menu();
        QVERIFY(actionOf(m.get(), "end of it at 900 ps")->isChecked());
        QVERIFY(!actionOf(m.get(), "C1 at 20 ps")->isChecked());
        actionOf(m.get(), "C1 at 20 ps")->trigger();
        QCOMPARE(w->activeCursor(), 0);
        actionOf(m.get(), "end of it at 900 ps")->trigger();
        QCOMPARE(w->activeCursor(), 1);
        QVERIFY(w->view().startTime <= 900.0 && w->view().endTime() >= 900.0); // it was not in view

        w->setTextPrompt([](const QString&, const QString&, const QString& now) {
            return std::optional<QString>(now + "!");
        });
        actionOf(m.get(), "nameCursor")->trigger();
        QCOMPARE(w->cursorName(1), QString("end of it!"));
        w->setTextPrompt([](const QString&, const QString&, const QString&) -> std::optional<QString> {
            return std::nullopt;
        });
        actionOf(m.get(), "nameCursor")->trigger();
        QCOMPARE(w->cursorName(1), QString("end of it!"));
        actionOf(m.get(), "zoomCursors")->trigger();
        QVERIFY(w->view().startTime < 20.0 && w->view().endTime() > 900.0);
        actionOf(m.get(), "zoomFull")->trigger();
        QVERIFY(w->autoFit());
        m = menu();
        actionOf(m.get(), "zoomPrevious")->trigger();
        QVERIFY(!w->autoFit());
        m = menu();
        actionOf(m.get(), "zoomNext")->trigger();
        QVERIFY(w->autoFit());
        actionOf(m.get(), "removeCursor")->trigger();
        QCOMPARE(w->cursorCount(), 1);
        QCOMPARE(*w->cursorTime(0), 20.0);
        w->removeCursor(0);
        m = menu();
        for (const char* name : {"nameCursor", "lockCursor", "removeCursor"})
            QVERIFY2(!actionOf(m.get(), name)->isEnabled(), name);
    }

    // ---- commands for the view, cursors ----------------------------------------------------------
    void zoomCommands() {
        auto w = make();
        const auto width = [&] { return w->view().endTime() - w->view().startTime; };
        QCOMPARE(command(*w, {"wave", "zoom", "range", "200ps", "600ps"}), QString());
        QVERIFY(near(width(), 400));
        QCOMPARE(command(*w, {"wave", "zoom", "in"}), QString());
        QVERIFY(near(width(), 200));
        QVERIFY(near(w->view().startTime, 300)); // around the middle
        QCOMPARE(command(*w, {"wave", "zoom", "out", "4"}), QString());
        QVERIFY(near(width(), 800));
        QCOMPARE(command(*w, {"wave", "zoom", "last"}), QString()); // both steps are one gesture
        QVERIFY(near(width(), 400) && near(w->view().startTime, 200));
        QCOMPARE(command(*w, {"wave", "zoom", "next"}), QString());
        QVERIFY(near(width(), 800));
        QVERIFY(!command(*w, {"wave", "zoom", "cursors"}).isEmpty());
        w->addCursor(100.0);
        QVERIFY(!command(*w, {"wave", "zoom", "cursors"}).isEmpty()); // one is not enough
        w->addCursor(300.0);
        QCOMPARE(command(*w, {"wave", "zoom", "cursors"}), QString());
        QVERIFY(near(w->view().startTime, 96, 3) && near(w->view().endTime(), 304, 3));
    }

    void cursorCommands() {
        auto w = make();
        w->setView(0.0, 0.1);
        for (int i = 0; i < WaveWidget::kMaxCursors; ++i)
            QCOMPARE(command(*w, {"wave", "cursor", "add", "-time", std::to_string(100 * i) + "ps"}),
                     QString());
        QVERIFY(command(*w, {"wave", "cursor", "add"}).contains("8 cursors already"));
        QCOMPARE(w->addCursor(5.0), -1);
        QVERIFY(command(*w, {"wave", "cursor", "configure", "1", "-time", "soon"}).contains("'soon'"));
        QCOMPARE(command(*w, {"wave", "cursor", "active", "3"}), QString());
        QCOMPARE(w->activeCursor(), 2);
        const double start = w->view().startTime;
        QCOMPARE(command(*w, {"wave", "cursor", "see", "8"}), QString());
        QVERIFY(w->view().startTime > start && w->view().endTime() >= 700.0);
        QCOMPARE(w->activeCursor(), 2); // only shown
        QVERIFY(command(*w, {"wave", "cursor", "see", "9"}).contains("no cursor 9"));
        QCOMPARE(command(*w, {"wave", "cursor", "delete", "1"}), QString());
        QCOMPARE(w->cursorCount(), 7);
        QCOMPARE(w->activeCursor(), 1); // still the same one
        QCOMPARE(*w->cursorTime(1), 200.0);
    }

    void lockedCursorsAreLeftAlone() {
        auto w = make();
        w->addCursor(100.0);
        w->addCursor(200.0);
        w->setCursorLocked(1, true);
        w->moveActiveCursorTo(300.0); // the active one is locked: the other one goes
        QCOMPARE(*w->cursorTime(0), 300.0);
        QCOMPARE(w->activeCursor(), 0);
        w->setCursorTime(1, 700.0);
        QCOMPARE(*w->cursorTime(1), 200.0);
        for (int i = 2; i < WaveWidget::kMaxCursors; ++i)
            w->addCursor(100.0 * i);
        for (int i = 0; i < WaveWidget::kMaxCursors; ++i)
            w->setCursorLocked(i, true);
        w->moveActiveCursorTo(950.0); // no free one, and no room for another
        for (int i = 0; i < w->cursorCount(); ++i)
            QVERIFY(*w->cursorTime(i) < 900.0);
        // Cursors that are not there.
        QSignalSpy changed(w.get(), &WaveWidget::cursorsChanged);
        for (int which : {-1, WaveWidget::kMaxCursors}) {
            w->setCursorName(which, "x");
            w->setCursorLocked(which, true);
            w->setActiveCursor(which);
            w->removeCursor(which);
            w->setCursorTime(which, 1.0);
            QVERIFY(!w->cursorTime(which).has_value());
            QVERIFY(w->cursorName(which).isEmpty());
        }
        QCOMPARE(changed.count(), 0);
        w->setCursorTime(3, std::nullopt); // as removing it
        QCOMPARE(w->cursorCount(), WaveWidget::kMaxCursors - 1);
        // The time in the band of a report goes to a cursor that may move.
        w->setCursorLocked(0, false);
        w->showTimeFs(410'000);
        QCOMPARE(*w->cursorTime(0), 410.0);
        QCOMPARE(w->activeCursor(), 0);
    }

    void aSavedSetupWithTooManyCursors() {
        auto w = make();
        w->setViewRange(100.0, 200.0);
        ViewSetup s;
        for (int i = 0; i < 12; ++i)
            s.cursors.push_back({i * 10.0 - 5.0, "n" + std::to_string(i), i == 1});
        s.active = 40;
        w->applyViewSetup(s);
        QCOMPARE(w->cursorCount(), WaveWidget::kMaxCursors);
        QCOMPARE(w->activeCursor(), WaveWidget::kMaxCursors - 1);
        QCOMPARE(*w->cursorTime(0), 0.0); // not before the start
        QCOMPARE(w->cursorName(2), QString("n2"));
        QVERIFY(w->cursorLocked(1) && !w->cursorLocked(2));
        QVERIFY(w->autoFit()); // no range in it: the whole run
    }

    void theZoomHistoryIsBounded() {
        auto w = make();
        for (int i = 0; i < 60; ++i)
            w->setViewRange(i, 500 + i);
        int steps = 0;
        while (w->zoomPrevious())
            ++steps;
        QCOMPARE(steps, 50);
        QVERIFY(near(w->view().startTime, 9)); // the oldest that is kept
    }

    void aNewUnitScalesTheHistory() {
        auto w = std::make_unique<WaveWidget>();
        w->resize(900, 300);
        w->setDisplayModel(makeModel());
        w->replaceStore(makeStore()); // nothing to keep
        QVERIFY(w->autoFit());
        w->setViewRange(100, 300);
        w->setViewRange(200, 400);
        w->setViewRange(500, 600);
        QVERIFY(w->zoomPrevious());
        w->addCursor(250.0);
        w->replaceStore(makeStore(-15, 1000));
        QCOMPARE(*w->cursorTime(0), 250000.0);
        QVERIFY(near(w->view().startTime, 200e3, 500) && near(w->view().endTime(), 400e3, 500));
        QVERIFY(w->zoomNext());
        QVERIFY(near(w->view().startTime, 500e3, 500) && near(w->view().endTime(), 600e3, 500));
        QVERIFY(w->zoomPrevious() && w->zoomPrevious());
        QVERIFY(near(w->view().startTime, 100e3, 500) && near(w->view().endTime(), 300e3, 500));
        w->replaceStore(nullptr);
        QCOMPARE(w->cursorCount(), 0);
        QVERIFY(!w->canZoomPrevious());
        QVERIFY(w->viewScript().isEmpty());
    }

    void followKeepsTheEndAtTheEdge() {
        auto st = makeStore();
        WaveWidget w;
        w.resize(900, 300);
        QSignalSpy follow(&w, &WaveWidget::followChanged);
        w.setFollow(true); // before there is any data
        w.setFollow(true);
        QCOMPARE(follow.count(), 1);
        w.setDisplayModel(makeModel());
        w.setStore(st);
        QVERIFY(near(w.view().startTime, 0) && near(w.view().endTime(), 1000));
        const auto grow = [&](Time t) {
            st->mutableSignal(st->findSignal("top.clk")).appendLogic(t, (t / 50) % 2 ? "1" : "0");
            st->extendTimeRange(t);
            w.dataChanged();
        };
        w.zoomBy(4.0);
        const auto width = [&] { return w.view().endTime() - w.view().startTime; };
        const double shown = width();
        QVERIFY(near(w.view().endTime(), 1000));
        grow(1500);
        QVERIFY(near(w.view().endTime(), 1500) && near(width(), shown));
        w.resize(700, 300); // the end stays at the edge
        QVERIFY(near(w.view().endTime(), 1500));
        QCOMPARE(command(w, {"configure", "wave", "-namecolwidth", "150"}), QString());
        QVERIFY(near(w.view().endTime(), 1500));
        QVERIFY(w.follow());

        // The wheel zooms and follows; the bar is moved by hand and ends it.
        const QPointF at(w.waveLeft() + 20, w.rowTop(1) + 5);
        QWheelEvent wheel(at, w.mapToGlobal(at), {}, {0, 120}, Qt::NoButton, Qt::ControlModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(&w, &wheel);
        QVERIFY(w.follow() && width() < shown && near(w.view().endTime(), 1500));
        w.horizontalScrollBar()->setValue(0);
        QVERIFY(!w.follow());
        QCOMPARE(w.view().startTime, 0.0);
        grow(1800);
        QCOMPARE(w.view().startTime, 0.0);
        w.horizontalScrollBar()->setValue(w.horizontalScrollBar()->maximum());
        QVERIFY(near(w.view().endTime(), 1800));
        grow(2000); // the end was in view: it stays in view without follow, too
        QVERIFY(!w.follow() && near(w.view().endTime(), 2000));

        // The whole run is another view than the end of it.
        w.setFollow(true);
        w.zoomFull();
        QVERIFY(!w.follow() && w.autoFit());
        w.setView(1500.0, 0.5);
        w.setFollow(true);
        w.setCursorTime(0, 0.0);
        w.moveActiveCursorTo(100.0);
        QVERIFY(!w.follow());
        QVERIFY(w.view().startTime <= 100.0);
        QCOMPARE(follow.count(), 6);
    }

    // ---- events ---------------------------------------------------------------------------------
    void eventsAreKeptInOrder() {
        auto w = make();
        QCOMPARE(w->visibleEventGroups().size(), std::size_t(0));
        w->addEventMarker({600'000, EventSeverity::Note, "second"}); // femtoseconds
        w->addEventMarker({200'000, EventSeverity::Failure, "first"});
        w->addEventMarker({900'000, EventSeverity::Error, "third"});
        QCOMPARE(w->eventMarkerCount(), std::size_t(3));
        QCOMPARE(w->eventMarker(0).text, QString("first"));
        const auto groups = w->visibleEventGroups();
        QCOMPARE(groups.size(), std::size_t(3));
        QCOMPARE(groups[0].severity, EventSeverity::Failure);
        QCOMPARE(groups[1].severity, EventSeverity::Note);
        QCOMPARE(groups[2].severity, EventSeverity::Error);
        QVERIFY(near(groups[0].x, w->waveLeft() + w->view().xAt(200.0), 1));
        QCOMPARE(w->eventGroupText(groups[1]), QString("Note at 600 ps: second"));
        QCOMPARE(w->eventGroupText(groups[2]), QString("Error at 900 ps: third"));
        EventGroup gone;
        gone.first = 9;
        QVERIFY(w->eventGroupText(gone).isEmpty());
        w->clearEventMarkers();
        QCOMPARE(w->eventMarkerCount(), std::size_t(0));
        QVERIFY(w->visibleEventGroups().empty());
        w->addEventMarker({10, EventSeverity::Warning, "again"});
        QCOMPARE(w->visibleEventGroups().size(), std::size_t(1));
        QCOMPARE(w->visibleEventGroups()[0].severity, EventSeverity::Warning);
    }

    // ---- heights --------------------------------------------------------------------------------
    void heightsAtTheirLimits() {
        auto w = make();
        w->selectRow(0);
        QVERIFY(!w->setRowHeightForSelection(40)); // a group
        QVERIFY(w->lastEditError().contains("No row"));
        const int c = rowOf(*w, "c");
        w->selectRow(c);
        QVERIFY(w->setRowHeightForSelection(5000));
        QCOMPARE(w->rowHeightAt(c), kMaxRowHeightPx);
        QVERIFY(!w->setRowHeightForSelection(6000));
        QVERIFY(w->lastEditError().contains("already"));
        QVERIFY(!w->adjustRowHeightForSelection(2));
        QVERIFY(w->adjustRowHeightForSelection(-100));
        QCOMPARE(w->rowHeightAt(c), kMaxRowHeightPx - 100);
        w->setRowHeightDialogRunner([](QDialog&) { return false; });
        QVERIFY(!w->showRowHeightDialog(c)); // cancelled
        QCOMPARE(w->rowHeightAt(c), kMaxRowHeightPx - 100);
    }

    void resizingARowThatGoesAway() {
        auto w = make();
        const int c = rowOf(*w, "c");
        const int h = w->rowHeightAt(c);
        QVERIFY(!w->finishRowResize());
        w->updateRowResize(500); // nothing is being resized
        w->cancelRowResize();
        QCOMPARE(w->rowHeightAt(c), h);
        QVERIFY(!w->beginRowResize(0, 0)); // a group
        QVERIFY(w->beginRowResize(c, 100));
        QVERIFY(!w->finishRowResize()); // as high as before
        QVERIFY(!w->canUndo());
        QVERIFY(w->beginRowResize(c, 100));
        w->updateRowResize(130);
        QCOMPARE(w->rowHeightAt(c), h + 30);
        w->setDisplayModel(makeModel()); // a layout is loaded meanwhile
        w->updateRowResize(140);
        QVERIFY(!w->rowResizeActive());
        QCOMPARE(w->rowHeightAt(c), h);
        QVERIFY(!w->canUndo());

        QCOMPARE(w->rowBorderAt({w->waveLeft() + 5, w->rowTop(c)}), -1); // in the waves
        QCOMPARE(w->rowBorderAt({60, 5}), -1);
        QCOMPARE(w->rowBorderAt({60, w->rowsBottom() - 2}), -1); // below the rows
        const int b = rowOf(*w, "b");
        w->toggleBits(b);
        QCOMPARE(w->rowBorderAt({60, w->rowTop(b + 1) - 1}), b);
        QCOMPARE(w->rowBorderAt({60, w->rowTop(b + 2) - 1}), -1); // a bit
    }

    // ---- datasets -------------------------------------------------------------------------------
    void rowsFromADatasetThatLacksSignals() {
        auto w = make();
        auto ref = std::make_shared<WaveStore>();
        ref->setTimescaleExponent(-12);
        const ScopeId top = ref->addScope(kRootScope, "top");
        Signal& clk = ref->mutableSignal(ref->addSignal(top, "clk", SignalKind::Logic, 1));
        for (Time t = 0; t <= 1000; t += 100)
            clk.appendLogic(t, (t / 100) % 2 ? "1" : "0");
        Signal& cnt = ref->mutableSignal(ref->addSignal(top, "cnt", SignalKind::Logic, 8));
        cnt.appendLogic(0, "00000000");
        ref->mutableSignal(ref->addSignal(top, "never", SignalKind::Logic, 1)).appendLogic(0, "0");
        ref->mutableSignal(ref->addSignal(top, "extra", SignalKind::Logic, 1)).appendLogic(0, "0");
        ref->extendTimeRange(0);
        ref->extendTimeRange(1000);
        QVERIFY(w->addDataset("ref", ref).isEmpty());
        QSignalSpy said(w.get(), &WaveWidget::navigationMessage),
            rejected(w.get(), &WaveWidget::editRejected);

        QCOMPARE(w->addDatasetRowsForSelection("ref"), std::size_t(0)); // nothing is selected
        w->selectRow(rowOf(*w, "c"));
        QCOMPARE(w->addDatasetRowsForSelection("ref"), std::size_t(0)); // it has no top.lo
        QCOMPARE(w->addDatasetRowsForSelection("nope"), std::size_t(0));
        QVERIFY(!w->canUndo());
        w->selectRow(rowOf(*w, "d"), true);
        {
            std::unique_ptr<QMenu> menu(w->createContextMenu(rowOf(*w, "d")));
            actionOf(menu.get(), "addFromDataset_ref")->trigger();
        }
        QCOMPARE(names(*w).mid(3), (QStringList{"c", "div", "d", "ref:top.clk"}));
        QVERIFY(w->rowHasSource(6) && w->isRowSelected(6) && !w->isRowSelected(5));
        QVERIFY(w->undo());

        // Comparing: what is missing is told, what is there is compared.
        QCOMPARE(w->compareSelectionWith("nope"), std::size_t(0));
        QCOMPARE(w->lastEditError(), QString("No dataset named nope"));
        w->selectRow(rowOf(*w, "c"));
        w->selectRow(rowOf(*w, "b"), true);
        {
            std::unique_ptr<QMenu> menu(w->createContextMenu(rowOf(*w, "b")));
            actionOf(menu.get(), "compareWith_ref")->trigger();
        }
        QCOMPARE(w->lastEditError(), QString("Not in ref: /top/lo"));
        QCOMPARE(w->compareRowCount(), 1);
        QCOMPARE(said.last().at(0).toString(), QString("1 difference(s) in the compared rows"));

        // The menu goes from one difference to the next.
        w->clearSelection();
        w->setCursorTime(0, 0.0);
        std::unique_ptr<QMenu> menu(w->createContextMenu(-1));
        actionOf(menu.get(), "nextDifference")->trigger();
        QCOMPARE(*w->cursorTime(0), 300.0);
        w->setCursorTime(0, 700.0);
        actionOf(menu.get(), "previousDifference")->trigger();
        QCOMPARE(*w->cursorTime(0), 300.0);
        QVERIFY(!w->jumpToDifference(0));
        w->clearWave();
        QVERIFY(!w->jumpToDifference(1));
        QCOMPARE(said.last().at(0).toString(), QString("There are no compare rows"));

        // Whole waveforms: the summary names what could not be compared, and how many rows are left out.
        const int refused = static_cast<int>(rejected.count());
        QVERIFY(w->compareDatasets("nope", "", 0).differing.empty());
        QCOMPARE(w->lastEditError(), QString("No waveform named nope"));
        QVERIFY(w->compareDatasets("ref", "gone", 0).differing.empty());
        QCOMPARE(w->lastEditError(), QString("No waveform named gone"));
        QCOMPARE(rejected.count(), refused + 2);
        const StoreDiff d = w->compareDatasets("ref", {}, 0, {}, 1);
        QCOMPARE(d.differing.size(), std::size_t(2));
        QCOMPARE(w->compareRowCount(), 1);
        const QString text = said.last().at(0).toString();
        QVERIFY2(text.contains("1 only in ref, 2 only in current"), qPrintable(text));
        QVERIFY2(text.contains("1 not recorded in one of them"), qPrintable(text));
        QVERIFY2(text.contains("the first 1 are shown"), qPrintable(text));
        QCOMPARE(nameAt(*w, 0), QString("Compare ref vs current"));
        // A scope without differences adds nothing.
        const int rows = w->rowCount();
        QVERIFY(w->compareDatasets("ref", {}, 0, "top.never").differing.empty());
        QCOMPARE(w->rowCount(), rows);
        QVERIFY(said.last().at(0).toString().contains("0 differ"));
        QVERIFY(!w->removeDataset("nope"));
        w->setCompareDialogRunner([](QDialog&) { return false; });
        QVERIFY(!w->showCompareDialog());
        QCOMPARE(w->rowCount(), rows);
    }

    void expressionsThatAreRefused() {
        auto w = make();
        QVERIFY(w->addExpression("sum", "lo + 1"));
        const ItemId id = w->itemIdAtRow(rowOf(*w, "sum"));
        QSignalSpy rejected(w.get(), &WaveWidget::editRejected),
            structure(w.get(), &WaveWidget::structureChanged);
        QVERIFY(!w->editExpression(w->itemIdAtRow(0), "x", "lo"));
        QCOMPARE(w->lastEditError(), QString("Not an expression row"));
        QVERIFY(!w->editExpression(id, "  ", "lo"));
        QVERIFY(w->lastEditError().contains("needs a name"));
        QVERIFY(!w->editExpression(id, "sum", "lo +"));
        QVERIFY(w->lastEditError().startsWith("Expression: "));
        QCOMPARE(rejected.count(), 3);
        QVERIFY(!w->editExpression(id, " sum ", "lo + 1")); // the same
        QCOMPARE(rejected.count(), 3);
        QCOMPARE(structure.count(), 0);
        bool asked = false;
        w->setExpressionDialogRunner([&](QDialog&) {
            asked = true;
            return false;
        });
        QVERIFY(!w->showExpressionDialog(w->itemIdAtRow(0)));
        QVERIFY(!asked);
        QVERIFY(!w->showExpressionDialog());
        QVERIFY(asked);

        // Edited from the menu and by a double click.
        w->setExpressionDialogRunner([](QDialog& d) {
            auto* name = d.findChild<QLineEdit*>("nameEdit");
            name->setText(name->text() + "'");
            return true;
        });
        std::unique_ptr<QMenu> menu(w->createContextMenu(rowOf(*w, "sum")));
        actionOf(menu.get(), "editExpression")->trigger();
        QTest::mouseDClick(w.get(), Qt::LeftButton, {}, pointIn(*w, rowOf(*w, "sum'"), 0.5));
        QVERIFY(rowOf(*w, "sum''") > 0);
        actionOf(menu.get(), "addExpression")->trigger(); // an empty text: nothing is added
        QCOMPARE(w->rowCount(), 7);
    }

    void toolTipsOfRowsThatAreMade() {
        DisplayModel m = makeModel();
        std::vector<BusMember> members;
        for (int i = 0; i < 20; ++i)
            members.emplace_back("top.cnt", i % 8);
        m.root().children.push_back(DisplayModel::makeBus("wide", members));
        m.root().children.push_back(DisplayModel::makeBus("two", {"top.clk", "top.lo"}));
        m.root().children.push_back(DisplayModel::makeExpression("sum", "lo + 1"));
        m.root().children.push_back(DisplayModel::makeCompare("diff", "ref:top.clk", "top.clk"));
        m.root().children.push_back(DisplayModel::makeSignal("top.gone"));
        auto w = make(std::move(m), 500);
        const QStringList wide = w->rowToolTip(rowOf(*w, "wide")).split('\n');
        QCOMPARE(wide.size(), 17);
        QCOMPARE(wide.at(1), QString("top.cnt[1]"));
        QCOMPARE(wide.last(), QString("... and 4 more"));
        QCOMPARE(w->rowToolTip(rowOf(*w, "two")), QString("top.clk\ntop.lo"));
        QCOMPARE(w->rowToolTip(rowOf(*w, "sum")), QString("lo + 1"));
        QVERIFY(w->rowToolTip(rowOf(*w, "diff")).endsWith("ref:/top/clk is not in the waveforms"));
        QCOMPARE(w->rowToolTip(rowOf(*w, "top.gone")), QString("top.gone\nnot in the waveform"));
        QVERIFY(w->rowToolTip(0).isEmpty()); // a group says it with its name
        QVERIFY(w->rowToolTip(rowOf(*w, "div")).isEmpty());
        w->toggleBits(rowOf(*w, "b"));
        QCOMPARE(w->rowToolTip(rowOf(*w, "b") + 1), QString("top.cnt[7]"));
        QVERIFY(!w->grab().isNull());                       // the reasons are painted in the value column
        QVERIFY(w->rowValueText(rowOf(*w, "sum")).empty()); // no cursor
        QCOMPARE(w->rowSignal(rowOf(*w, "wide")), nullptr);
    }

    void theCompareDialogChecksWhatIsChosen() {
        CompareDialog d({"ref", "old"}, -12);
        QPushButton* ok = d.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(ok->isEnabled()); // a dataset against the current run
        QCOMPARE(d.reference(), QString("ref"));
        QVERIFY(d.test().isEmpty());
        auto* test = d.findChild<QComboBox*>("testBox");
        test->setCurrentIndex(1);
        QVERIFY(!ok->isEnabled());
        QVERIFY(d.findChild<QLabel*>("statusLabel")->text().contains("two different"));
        test->setCurrentIndex(2);
        QCOMPARE(d.test(), QString("old"));
        d.scopeEdit()->setText(" /tb/dut/ ");
        QCOMPARE(d.scope(), QString("tb.dut"));
        d.toleranceEdit()->setText("2 ns");
        QCOMPARE(static_cast<int>(d.tolerance()), 2000);
        ok->click();
        QCOMPARE(d.result(), static_cast<int>(QDialog::Accepted));
        CompareDialog alone({}, -12); // no dataset: nothing to compare with
        QVERIFY(!alone.isValid());
    }

    void theExpressionDialogInsertsSignals() {
        ExpressionDialog d([](const QString& text, QString*) { return text == "bad" ? text : QString(); },
                           {"/top/clk", "/top/en"});
        QPushButton* ok = d.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(!ok->isEnabled());
        auto* insert = d.findChild<QComboBox*>("insertSignal");
        d.exprEdit()->setText("not ");
        insert->setCurrentIndex(2);
        emit insert->activated(2);
        QCOMPARE(d.expression(), QString("not /top/en"));
        QCOMPARE(insert->currentIndex(), 0); // ready for the next one
        emit insert->activated(0);           // the caption is no signal
        QCOMPARE(d.expression(), QString("not /top/en"));
        QCOMPARE(d.name(), QString("not /top/en")); // until the user gives one
        d.nameEdit()->clear();
        QVERIFY(!ok->isEnabled());
        QTest::keyClicks(d.nameEdit(), "idle");
        d.exprEdit()->setText("/top/clk");
        QCOMPARE(d.name(), QString("idle"));
        ok->click();
        QCOMPARE(d.result(), static_cast<int>(QDialog::Accepted));
    }

    // ---- searching ------------------------------------------------------------------------------
    void whatTheSearchSays() {
        auto w = make();
        QSignalSpy said(w.get(), &WaveWidget::navigationMessage);
        const auto last = [&] { return said.last().at(0).toString(); };
        QVERIFY(!w->jumpToEdge(0));
        w->selectRow(rowOf(*w, "a"));
        w->setCursorTime(0, 0.0);
        QVERIFY(w->jumpToEdge(1, EdgeKind::Falling));
        QCOMPARE(last(), QString("Falling edge at 100 ps"));
        w->setCursorTime(0, 20.0);
        QVERIFY(w->jumpToEdge(-1, EdgeKind::Falling)); // the start of the data counts as an edge
        QCOMPARE(last(), QString("Falling edge at 0 fs"));
        w->setCursorTime(0, 20.0);
        QVERIFY(!w->jumpToEdge(-1, EdgeKind::Rising));
        QCOMPARE(last(), QString("No rising edge before 20 ps on the selected rows"));
        w->clearSelection();
        w->setCursorTime(0, 1000.0);
        QVERIFY(!w->jumpToEdge(1, EdgeKind::Falling));
        QCOMPARE(last(), QString("No falling edge after 1 ns on any row"));

        QVERIFY(!w->findValue({SearchCondition::Equals, "1"}, 0).found);
        QCOMPARE(last(), QString("Nothing to search"));

        // Rows that cannot be searched are named.
        DisplayModel m = makeModel();
        m.root().children.push_back(DisplayModel::makeSignal("top.never"));
        m.root().children.push_back(DisplayModel::makeBus("lost", {"top.gone", "top.lost"}));
        w->setDisplayModel(std::move(m));
        w->selectRow(rowOf(*w, "top.never"));
        w->selectRow(rowOf(*w, "lost"), true);
        QVERIFY(!w->findValue({SearchCondition::Equals, "1"}, 1).found);
        QVERIFY2(last().contains("top.never (not recorded)") && last().contains("lost"), qPrintable(last()));
        w->selectRow(rowOf(*w, "b"));
        w->toggleBits(rowOf(*w, "b"));
        w->selectRow(rowOf(*w, "b") + 1);
        QVERIFY(!w->findValue({SearchCondition::CrossRising, "0.5"}, 1).found); // a bit is no number
        QVERIFY(last().contains("(not numeric)"));
        w->setCursorTime(0, 0.0);
        QVERIFY(w->findValue({SearchCondition::Equals, "1"}, 1).found); // but it has a value
        QCOMPARE(*w->cursorTime(0), 300.0);
        // Without a cursor the search starts at an end of the run.
        w->removeCursor(0);
        QVERIFY(w->findValue({SearchCondition::Equals, "1"}, -1).found);
        w->removeCursor(0);
        w->selectRow(rowOf(*w, "c"));
        QVERIFY(!w->findValue({SearchCondition::Equals, "9"}, 1).found);
        QCOMPARE(last(), QString("Not found"));
    }

    void theFindDialogKnowsTheRadix() {
        auto w = make();
        QTest::keyClick(w.get(), Qt::Key_F3); // nothing to repeat: asks what to find
        FindValueDialog* d = w->findDialog();
        QVERIFY(d != nullptr && d->isVisible());
        QVERIFY(d->signalsLabel()->text().contains("none selected"));
        QCOMPARE(d->valueEdit()->placeholderText(), QString("value in the row's radix"));
        w->selectRow(rowOf(*w, "b"));
        const std::pair<Radix, const char*> hints[] = {
            {Radix::Binary, "binary"},     {Radix::Octal, "octal"},   {Radix::Hex, "hex"},
            {Radix::Unsigned, "decimal"},  {Radix::Signed, "signed"}, {Radix::Ascii, "text"},
            {fixedRadix(true, 4), "1.25"}, {Radix::Default, "hex"}};
        for (const auto& [radix, word] : hints) {
            w->setRadixForSelection(radix);
            d->refreshSignals();
            QVERIFY2(d->valueEdit()->placeholderText().contains(word), word);
        }
        w->selectRow(rowOf(*w, "a")); // one bit
        QVERIFY(d->valueEdit()->placeholderText().startsWith("binary"));
        for (int i = 0; i < 4; ++i)
            w->dropSignals({"/top/clk"});
        w->selectAllRows();
        QCOMPARE(d->signalsLabel()->text(), QString("a, b, c, d and 4 more"));
        d->close();
        QVERIFY(!d->isVisible());
    }

    // ---- drawing --------------------------------------------------------------------------------
    void anotherRendererDrawsEveryTile() {
        class Counting : public IRenderer {
        public:
            explicit Counting(int& n)
                : n_(n) {}
            QImage renderTile(const TileRequest& r) const override {
                ++n_;
                return painter_.renderTile(r);
            }
            const char* name() const noexcept override { return "counting"; }

        private:
            int& n_;
            PainterRenderer painter_{Palette{}};
        };
        auto w = make();
        const QImage before = w->grab().toImage();
        int tiles = 0;
        w->setRenderer(std::make_unique<Counting>(tiles));
        QCOMPARE(w->grab().toImage(), before);
        QVERIFY(tiles > 0); // the cached ones were not used
        const int once = tiles;
        w->setRenderer(nullptr); // stays with the one it has
        w->grab();
        QCOMPARE(tiles, once);
        w->clearSelection();
        w->setView(100.0, 0.25);
        w->grab();
        QVERIFY(tiles > once);
    }

    void tilesWithNothingToDraw() {
        TileRequest r;
        QVERIFY(buildTileGeometry(r, Palette{}).prims.empty()); // no source
        r.timePerPixel = 1.0;
        // An analog trace that has no numbers: as a bus when nothing is known, nothing when all is unknown.
        Signal unknown("x", kRootScope, SignalKind::Logic, 4);
        unknown.appendLogic(0, "XXXX");
        const SignalSource asBus(unknown, nullptr, true);
        r.source = &asBus;
        QVERIFY(!buildTileGeometry(r, Palette{}).prims.empty());
        const NumericIndex index = NumericIndex::build(unknown, false);
        const SignalSource asTrace(unknown, &index, true);
        r.source = &asTrace;
        QVERIFY(buildTileGeometry(r, Palette{}).prims.empty());
        r.style.autoRange = false; // a range of the user is there without data
        r.style.max = 15.0;
        const TileGeometry marked = buildTileGeometry(r, Palette{});
        QCOMPARE(marked.width, 256);
    }

    void theMouseOnTheColumns() {
        auto w = make();
        const int names0 = w->waveLeft();
        QVERIFY(names0 > 200);
        const QPoint border(220, w->rowTop(1) + 4);
        // The name field follows the border of its column.
        QVERIFY(w->beginRename(1));
        const int before = w->renameEditor()->width();
        w->setFollow(true);
        const auto endInView = [&] { return near(w->view().endTime(), 1000.0, 3 * w->view().timePerPixel); };
        w->zoomBy(4.0);
        w->setFollow(true);
        QVERIFY(endInView());
        QTest::mousePress(w.get(), Qt::LeftButton, Qt::NoModifier, border);
        moveTo(*w, border - QPoint(80, 0), Qt::LeftButton);
        QTest::mouseRelease(w.get(), Qt::LeftButton, Qt::NoModifier, border - QPoint(80, 0));
        QCOMPARE(w->waveLeft(), names0 - 80);
        QVERIFY(w->follow());
        QVERIFY(endInView());
        if (w->renameEditor() != nullptr) {
            QVERIFY(w->renameEditor()->width() < before);
            w->commitRename();
        }
        // The border between values and waves.
        const QPoint second(names0 - 80, w->rowTop(1) + 4);
        QTest::mousePress(w.get(), Qt::LeftButton, Qt::NoModifier, second);
        moveTo(*w, second + QPoint(30, 0), Qt::LeftButton);
        QTest::mouseRelease(w.get(), Qt::LeftButton, Qt::NoModifier, second + QPoint(30, 0));
        QCOMPARE(w->waveLeft(), names0 - 50);
        QVERIFY(w->follow());
        QVERIFY(endInView());
    }

    void theMouseOnTheRows() {
        auto w = make();
        const QPoint triangle(12, w->rowTop(0) + w->rowHeightAt(0) / 2);
        QTest::mouseClick(w.get(), Qt::LeftButton, Qt::NoModifier, triangle);
        QCOMPARE(names(*w), (QStringList{"Clocks", "c", "div", "d"}));
        QTest::mouseClick(w.get(), Qt::LeftButton, Qt::NoModifier, triangle);
        QCOMPARE(w->rowCount(), 6);
        QCOMPARE(w->selectedCount(), 0); // the triangle selects nothing

        // The pointer shows what can be dragged: a cursor of the waves, nothing beside it.
        w->zoomFull();
        w->setCursorTime(0, 500.0);
        const int x = w->waveLeft() + static_cast<int>(w->view().xAt(500.0));
        const int y = w->rowTop(3) + w->rowHeightAt(3) / 2;
        moveTo(*w, QPoint(x, y));
        QCOMPARE(w->cursor().shape(), Qt::SizeHorCursor);
        moveTo(*w, QPoint(x + 60, y));
        QCOMPARE(w->cursor().shape(), Qt::ArrowCursor);
    }

    void theToolTipOfAGap() {
        DisplayModel m;
        m.root().children.push_back(sig("clk"));
        m.root().children.push_back(sig("never", "top.never"));
        auto w = make(std::move(m));
        const auto ask = [&](int row) {
            const QPoint at(500, w->rowTop(row) + w->rowHeightAt(row) / 2);
            QHelpEvent e(QEvent::ToolTip, at, w->mapToGlobal(at));
            e.setAccepted(true);
            QApplication::sendEvent(w.get(), &e);
            return e.isAccepted();
        };
        QVERIFY(ask(1));
        QCOMPARE(QToolTip::text(), QString("not recorded"));
        QVERIFY(!ask(0));
        QToolTip::hideText();
    }

    void thePictureGoesToTheChosenFile() {
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto w = make();
        QSignalSpy said(w.get(), &WaveWidget::navigationMessage);
        w->setExportDialogRunner([](QDialog&) { return true; }); // no file is named there
        int asked = 0;
        onNextDialog<QFileDialog>([&](QFileDialog* d) {
            ++asked;
            d->reject();
        });
        QVERIFY(!w->showExportDialog());
        QCOMPARE(asked, 1);
        QCOMPARE(said.count(), 0);
        onNextDialog<QFileDialog>([&](QFileDialog* d) {
            ++asked;
            d->selectFile(dir.filePath("picture"));
            static_cast<QDialog*>(d)->accept();
        });
        QVERIFY(w->showExportDialog());
        QCOMPARE(asked, 2);
        QFile pdf(dir.filePath("picture.pdf")); // a name without a suffix is a PDF
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QVERIFY(pdf.read(5) == "%PDF-");
        QVERIFY(said.last().at(0).toString().contains("picture.pdf"));

        // A PDF into a folder that is not there.
        const QString lost = dir.filePath("no/such/p.pdf");
        QVERIFY(w->exportPicture(lost, {}).startsWith("cannot write " + lost));
        QVERIFY(!QFile::exists(lost));
    }

    void aTilePutAgainReplacesTheOldOne() {
        TileCache cache(2);
        const auto image = [](int h) { return QImage(8, h, QImage::Format_ARGB32_Premultiplied); };
        TileKey a, b, c;
        b.tile = 1;
        c.tile = 2;
        cache.put(a, image(10));
        cache.put(b, image(10));
        cache.put(a, image(30));
        QCOMPARE(cache.size(), std::size_t(2));
        QCOMPARE(cache.bytes(), std::size_t(8 * 4 * 40));
        cache.put(c, image(10)); // b is the oldest now
        QVERIFY(cache.find(b) == nullptr);
        QVERIFY(cache.find(a) != nullptr);
        QCOMPARE(cache.find(a)->height(), 30);
    }
};

QTEST_MAIN(TestWaveEdits)
#include "test_wave_edits.moc"
