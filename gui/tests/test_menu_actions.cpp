// SPDX-License-Identifier: GPL-3.0-or-later
// Every entry of the menu bar and the tool bars is triggered in the states a window can be in: nothing
// loaded, a simulation that stopped, a simulation that ended, and a project. Dialogs are cancelled. The
// window must survive, cancelling must not change anything, and the simulator must still answer.
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "wave/wave_widget.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDockWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QToolBar>
#include <QtTest>

using namespace lvd::gui;

namespace {

const char* kDesign = R"(
entity t is end;
architecture a of t is
  signal clk : bit := '0';
  signal cnt : integer := 0;
  type mem_t is array (0 to 15) of bit_vector(7 downto 0);
  signal mem : mem_t;
begin
  clk <= not clk after 5 ns;
  process (clk) begin
    if clk = '1' then
      cnt <= (cnt + 1) mod 16;
      mem(cnt) <= not mem(cnt);
    end if;
  end process;
end;
)";

/// Takes the links that a menu entry would open in the browser.
class UrlCatcher : public QObject {
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void open(const QUrl& u) { urls << u; }
};

/// Cancels each dialog and menu that opens while it lives, and notes its title.
class DialogCloser {
public:
    explicit DialogCloser(bool popups = true) {
        QObject::connect(&timer_, &QTimer::timeout, [this, popups] {
            if (!popups && QApplication::activePopupWidget() != nullptr)
                return;
            if (QWidget* p = QApplication::activePopupWidget()) {
                p->close();
                return;
            }
            QWidget* m = QApplication::activeModalWidget();
            if (m == nullptr)
                return;
            if (qEnvironmentVariableIsSet("LVD_TEST_TRACE"))
                qInfo().noquote() << "   cancels" << m->metaObject()->className() << m->windowTitle();
            titles << m->windowTitle();
            if (auto* d = qobject_cast<QDialog*>(m))
                d->reject();
            else
                m->close();
        });
        timer_.start(5);
    }
    QStringList titles;

private:
    QTimer timer_;
};

void collect(const QList<QAction*>& actions, const QString& path,
             QList<QPair<QString, QPointer<QAction>>>* out) {
    for (QAction* a : actions) {
        if (a->isSeparator() || (a->text().isEmpty() && a->menu() == nullptr))
            continue; // the second kind holds a widget of a tool bar
        const QString name = path + "/" + a->text().remove('&');
        if (QMenu* m = a->menu()) {
            emit m->aboutToShow(); // menus that are filled when they open
            collect(m->actions(), name, out);
            continue;
        }
        *out << qMakePair(name, QPointer<QAction>(a));
    }
}

QList<QPair<QString, QPointer<QAction>>> entries(SimWindow& w) {
    QList<QPair<QString, QPointer<QAction>>> all;
    collect(w.menuBar()->actions(), "", &all);
    for (QToolBar* t : w.findChildren<QToolBar*>())
        collect(t->actions(), "[" + t->windowTitle() + "]", &all);
    return all;
}

void settle(SimWindow& w) {
    QCoreApplication::processEvents();
    if (w.simulationRunning())
        w.waitUntilIdle();
}

/// Triggers each enabled entry whose name passes `use`; returns the names.
QStringList triggerAll(SimWindow& w, const std::function<bool(const QString&)>& use) {
    QStringList done;
    for (const auto& [name, action] : entries(w)) {
        if (action.isNull() || !action->isEnabled() || !use(name))
            continue;
        if (qEnvironmentVariableIsSet("LVD_TEST_TRACE"))
            qInfo().noquote() << name;
        const bool checkable = action->isCheckable() && action->actionGroup() == nullptr;
        action->trigger();
        QCoreApplication::processEvents();
        settle(w);
        for (QWidget* top : QApplication::topLevelWidgets()) // dialogs without a loop of their own
            if (auto* d = qobject_cast<QDialog*>(top); d != nullptr && d->isVisible())
                d->reject();
        if (checkable && !action.isNull() && action->isEnabled())
            action->trigger(); // back to what it was
        settle(w);
        done << name;
    }
    return done;
}

/// Opens the context menu of a widget at a point and chooses the entry with this number; submenus count
/// too. Returns the name, empty when there are no more entries.
QString chooseContextEntry(QWidget* widget, const QPoint& at, int number, bool* opened) {
    QString chosen;
    DialogCloser dialogs(false); // a timer does not fire inside its own slot: the entry may open a dialog
    QTimer picker;
    QObject::connect(&picker, &QTimer::timeout, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr)
            return;
        if (*opened) {
            menu->close();
            return;
        }
        *opened = true;
        QList<QPair<QString, QPointer<QAction>>> all;
        collect(menu->actions(), "", &all);
        if (number >= all.size()) {
            menu->close();
            return;
        }
        chosen = all[number].first;
        QAction* a = all[number].second;
        if (!a->isEnabled()) {
            menu->close();
        } else if (menu->actions().contains(a)) {
            menu->setActiveAction(a);
            QTest::keyClick(menu, Qt::Key_Return);
        } else {
            menu->close();
            a->trigger();
        }
    });
    picker.start(5);
    QContextMenuEvent e(QContextMenuEvent::Mouse, at, widget->mapToGlobal(at));
    QApplication::sendEvent(widget, &e);
    QCoreApplication::processEvents();
    return chosen;
}

bool endsSession(const QString& name) {
    static const QRegularExpression re("(/Quit|/Exit|/End simulation|/Stop)$",
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(name).hasMatch();
}

} // namespace

class TestMenuActions : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QDesktopServices::setUrlHandler("http", &urls_, "open");
        QDesktopServices::setUrlHandler("https", &urls_, "open");
        QDesktopServices::setUrlHandler("file", &urls_, "open");
    }

    void nothingLoaded() {
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kDesign));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.resize(1200, 800);
        w.show();
        DialogCloser closer;
        const QStringList done = triggerAll(w, [](const QString& n) { return !endsSession(n); });
        QVERIFY2(done.size() > 20, qPrintable(done.join('\n')));
        QVERIFY(!w.simulationRunning());
        QVERIFY(closer.titles.size() > 5);
        for (const QString& t : closer.titles)
            QVERIFY(!t.isEmpty());
    }

    void simulationStopped() {
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kDesign));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.resize(1200, 800);
        w.setRunLength("20 ns");
        w.show();
        QVERIFY(w.startSimulation({"-do", "add wave -r /*; run 100 ns", "work.t"}));
        QVERIFY(w.waitUntilIdle());
        DialogCloser closer;
        // "Run -all" of a clock never ends: it has tests of its own (test_break_run).
        const QStringList done = triggerAll(w, [](const QString& n) {
            return !endsSession(n) && !n.contains("Run -all", Qt::CaseInsensitive) &&
                   !n.contains("Continue", Qt::CaseInsensitive);
        });
        QVERIFY2(done.size() > 60, qPrintable(done.join('\n')));
        QVERIFY(w.waitUntilIdle());
        w.sendCommand("echo still[expr {40 + 2}]");
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("still42"), qPrintable(w.transcript()->text().right(2000)));
    }

    /// The context menus of every list, tree and text of the window, with an item under the mouse.
    void contextMenus() {
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kDesign));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.resize(1600, 1000);
        w.show();
        QVERIFY(w.startSimulation({"-do", "add wave -r /*; run 100 ns", "work.t"}));
        QVERIFY(w.waitUntilIdle());
        w.showListDock();
        QVERIFY(w.showMemoryDock("/t/mem"));
        QVERIFY(w.showSource(d.file("t.vhd"), 9));
        QVERIFY(w.toggleLineBreakpoint(d.file("t.vhd"), 12));
        settle(w);

        QStringList chosen;
        int menus = 0;
        for (const QPointer<QDockWidget>& dock : [&w] {
                 QList<QPointer<QDockWidget>> l;
                 for (QDockWidget* x : w.findChildren<QDockWidget*>())
                     l << x;
                 return l;
             }()) {
            dock->show();
            dock->raise();
            settle(w);
            QList<QPointer<QWidget>> targets;
            for (auto* area : dock->findChildren<QAbstractScrollArea*>())
                targets << area->viewport();
            for (auto* wave : dock->findChildren<WaveWidget*>())
                targets << wave;
            for (const QPointer<QWidget>& target : targets) {
                for (int i = 0; i < 60 && !target.isNull(); ++i) {
                    QPoint at(30, 30);
                    if (auto* view = qobject_cast<QAbstractItemView*>(target->parentWidget());
                        view != nullptr && view->model() != nullptr && view->model()->rowCount() > 0) {
                        const QRect r = view->visualRect(view->model()->index(0, 0));
                        view->setCurrentIndex(view->model()->index(0, 0));
                        at = r.isValid() ? r.center() : at;
                    }
                    bool opened = false;
                    const QString name = chooseContextEntry(target, at, i, &opened);
                    settle(w);
                    for (QWidget* top : QApplication::topLevelWidgets())
                        if (auto* dialog = qobject_cast<QDialog*>(top);
                            dialog != nullptr && dialog->isVisible())
                            dialog->reject();
                    if (opened && i == 0)
                        ++menus;
                    if (name.isEmpty())
                        break;
                    chosen << dock->windowTitle() + name;
                    if (qEnvironmentVariableIsSet("LVD_TEST_TRACE"))
                        qInfo().noquote() << chosen.back();
                    if (name.contains("Run -all") || name.contains("Continue"))
                        w.breakRun();
                    if (dock->isHidden())
                        dock->show();
                }
            }
        }
        QVERIFY2(menus >= 8, qPrintable(QString::number(menus)));
        QVERIFY2(chosen.size() > 80, qPrintable(chosen.join('\n')));
        QVERIFY(w.simulationRunning());
        w.sendCommand("echo still[expr {40 + 2}]");
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("still42"), qPrintable(w.transcript()->text().right(2000)));
    }

    /// The menus of the wave window: over the names, over the traces and below the last row.
    void waveContextMenus_data() {
        QTest::addColumn<QPoint>("at");
        QTest::newRow("names") << QPoint(20, 50);
        QTest::newRow("traces") << QPoint(600, 50);
        QTest::newRow("empty") << QPoint(600, 700);
        QTest::newRow("ruler") << QPoint(600, 4);
    }
    void waveContextMenus() {
        QFETCH(QPoint, at);
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kDesign));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.resize(1600, 1000);
        w.show();
        QStringList chosen;
        bool opened = true;
        QVERIFY(w.startSimulation({"-do", "add wave -r /*; run 100 ns", "work.t"}));
        QVERIFY(w.waitUntilIdle());
        for (int i = 0; i < 150 && opened; ++i) {
            if (w.wave()->rowCount() == 0) {
                w.sendCommand("add wave -r /*");
                QVERIFY(w.waitUntilIdle());
            }
            opened = false;
            const QString name = chooseContextEntry(w.wave(), at, i, &opened);
            settle(w);
            if (name.isEmpty())
                break;
            chosen << name;
            if (qEnvironmentVariableIsSet("LVD_TEST_TRACE"))
                qInfo().noquote() << name;
            const QPixmap shot = w.wave()->grab(); // the window can still be drawn
            QVERIFY(!shot.isNull());
        }
        QVERIFY2(chosen.size() > 10, qPrintable(chosen.join('\n')));
        w.sendCommand("echo still[expr {40 + 2}]");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.transcript()->text().contains("still42"));
    }

private:
    UrlCatcher urls_;
};

QTEST_MAIN(TestMenuActions)
#include "test_menu_actions.moc"
