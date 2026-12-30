// SPDX-License-Identifier: GPL-3.0-or-later
// The tables next to the wave window: the rules of Qt for their models, texts, tips and units, columns that
// come and go, exports that fail, the context menus, and what the simulator does not answer.
#include "wave/list_window.hpp"
#include "wave/memory_model.hpp"
#include "wave/memory_window.hpp"
#include "wave/signal_mime.hpp"

#include <QAbstractItemModelTester>
#include <QAction>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

// top.clk toggles every 10 up to 100, top.en rises at 30, top.dut.cnt has 4 values. Times count `exponent`.
std::shared_ptr<WaveStore> listStore(int exponent = -9) {
    auto st = std::make_shared<WaveStore>();
    st->setTimescaleExponent(exponent);
    const ScopeId top = st->addScope(kRootScope, "top");
    const ScopeId dut = st->addScope(top, "dut");
    const SignalId clk = st->addSignal(top, "clk", SignalKind::Logic, 1);
    const SignalId en = st->addSignal(top, "en", SignalKind::Logic, 1);
    const SignalId cnt = st->addSignal(dut, "cnt", SignalKind::Logic, 8);
    for (Time t = 0; t <= 100; t += 10)
        st->mutableSignal(clk).appendLogic(t, (t / 10) % 2 ? "1" : "0");
    st->mutableSignal(en).appendLogic(0, "0");
    st->mutableSignal(en).appendLogic(30, "1");
    st->mutableSignal(cnt).appendLogic(0, "00000000");
    st->mutableSignal(cnt).appendLogic(35, "00001111");
    st->extendTimeRange(0);
    st->extendTimeRange(100);
    return st;
}

std::string bitsOf(unsigned v, unsigned width) {
    std::string s(width, '0');
    for (unsigned b = 0; b < width; ++b)
        s[width - 1 - b] = ((v >> b) & 1u) ? '1' : '0';
    return s;
}

// t.mem: 10 words of 8 bits, word a holds a from the start; word 2 is written at 20, word 5 at 50.
std::shared_ptr<WaveStore> memoryStore() {
    auto st = std::make_shared<WaveStore>();
    const ScopeId top = st->addScope(kRootScope, "t");
    for (unsigned i = 0; i < 10; ++i) {
        const SignalId id = st->addSignal(top, "mem[" + std::to_string(i) + "][7:0]", SignalKind::Logic, 8);
        st->mutableSignal(id).appendLogic(0, bitsOf(i, 8));
        if (i == 2 || i == 5)
            st->mutableSignal(id).appendLogic(10 * i, bitsOf(0xA0 + i, 8));
    }
    st->extendTimeRange(0);
    st->extendTimeRange(100);
    return st;
}

AddWaveRequest patterns(std::initializer_list<const char*> list) {
    AddWaveRequest r;
    for (const char* p : list)
        r.patterns.emplace_back(p);
    return r;
}

/// A device that takes so many writes and then fails, as a full disk.
class FullDisk : public QIODevice {
public:
    explicit FullDisk(int writes)
        : left_(writes) {
        open(QIODevice::WriteOnly | QIODevice::Unbuffered);
    }

protected:
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char*, qint64 n) override {
        if (left_-- > 0)
            return n;
        setErrorString("no space left");
        return -1;
    }

private:
    int left_;
};

/// Runs `choose` on the menu that opens next, then closes it.
template <typename Fn>
void onNextMenu(Fn choose) {
    QTimer::singleShot(0, qApp, [choose] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        choose(menu);
        if (menu != nullptr)
            menu->close();
    });
}

QAction* actionNamed(QMenu* menu, const QString& text) {
    if (menu != nullptr)
        for (QAction* a : menu->actions())
            if (a->text() == text)
                return a;
    return nullptr;
}

} // namespace

class TestWaveTables : public QObject {
    Q_OBJECT
private slots:
    // ---- List -----------------------------------------------------------------------------------
    void theListKeepsTheRulesOfQt() {
        ListModel m;
        QAbstractItemModelTester rules(&m, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(!m.data(QModelIndex(), Qt::DisplayRole).isValid());
        m.refresh(); // nothing to follow yet
        QCOMPARE(m.addSignals({"top.clk"}), 1);
        m.setRadix(0, Radix::Hex); // no rows yet
        QCOMPARE(m.rowCount(), 0);
        auto st = listStore();
        m.setStore(st);
        QCOMPARE(m.rowCount(), 11);
        m.setRadix(0, Radix::Binary);
        st->mutableSignal(st->findSignal("top.clk")).appendLogic(110, "1");
        st->extendTimeRange(110);
        m.refresh();
        QCOMPARE(m.rowCount(), 12);
        QCOMPARE(m.rowCount(m.index(0, 0)), 0); // a table has no children
        QCOMPARE(m.columnCount(m.index(0, 0)), 0);
        const auto side = [&](int column) {
            return m.data(m.index(0, column), Qt::TextAlignmentRole).value<Qt::Alignment>();
        };
        QCOMPARE(side(0), Qt::AlignRight | Qt::AlignVCenter);
        QCOMPARE(side(1), Qt::AlignLeft | Qt::AlignVCenter);
        QVERIFY(!m.data(m.index(0, 1), Qt::DecorationRole).isValid());
        m.clearColumns();
        m.setStore(nullptr);
        QCOMPARE(m.rowCount(), 0);
    }

    void timesInEveryUnit() {
        ListModel m;
        m.setStore(listStore(0)); // seconds
        QCOMPARE(m.timeUnitExp(), 0);
        QCOMPARE(m.timeHeader(), QString("Time (s)"));
        QCOMPARE(m.timeValue(7), QString("7"));
        QSignalSpy header(&m, &QAbstractItemModel::headerDataChanged);
        const std::pair<int, const char*> units[] = {
            {-3, "ms"}, {-6, "us"}, {-9, "ns"}, {-12, "ps"}, {-15, "fs"}};
        for (const auto& [exp, name] : units) {
            m.setTimeUnitExp(exp);
            QCOMPARE(m.timeHeader(), QString("Time (%1)").arg(name));
            QCOMPARE(m.timeValue(7), "7" + QString(-exp, '0')); // 7 s, exact
        }
        QCOMPARE(header.count(), 5);
        m.setTimeUnitExp(-15); // as it is
        QCOMPARE(header.count(), 5);
        // A chosen unit stays when another waveform comes.
        m.setStore(listStore(-9));
        QCOMPARE(m.timeHeader(), QString("Time (fs)"));
    }

    void cellsAndHeadersWithoutData() {
        ListModel m;
        m.setStore(listStore());
        m.addSignals({"top.clk", "top.gone", "=top.clk and top.en", "=nonsense and"});
        QCOMPARE(m.cellText(3, 1), QString("1"));
        QCOMPARE(m.cellText(3, 2), QString("?")); // the signal is not there
        QCOMPARE(m.cellText(3, 3), QString("1"));
        QCOMPARE(m.cellText(3, 4), QString("?"));
        QVERIFY(m.cellText(-1, 1).isEmpty());
        QVERIFY(m.cellText(m.rowCount(), 1).isEmpty());
        QVERIFY(!m.data(m.index(3, 2), Qt::FontRole).isValid());

        const auto tip = [&](int column) {
            return m.headerData(column, Qt::Horizontal, Qt::ToolTipRole).toString();
        };
        QVERIFY(tip(0).isEmpty());
        QCOMPARE(tip(1), QString("/top/clk (%1)").arg(radixName(Radix::Default)));
        QVERIFY(tip(2).startsWith("/top/gone (") && tip(2).endsWith("not in the waveform"));
        QVERIFY(tip(3).startsWith("top.clk and top.en ("));
        QCOMPARE(m.headerData(3, Qt::Horizontal, Qt::DisplayRole).toString(), QString("top.clk and top.en"));
        QVERIFY(!m.headerData(99, Qt::Horizontal, Qt::DisplayRole).toString().contains("top"));
        QCOMPARE(m.headerData(0, Qt::Vertical, Qt::DisplayRole).toInt(), 1);
    }

    void aColumnWaitsForItsSignal() {
        auto st = listStore();
        ListModel m;
        m.setStore(st);
        m.addSignals({"top.clk", "top.late"});
        QSignalSpy reset(&m, &QAbstractItemModel::modelReset);
        m.refresh();
        QCOMPARE(reset.count(), 0);
        QCOMPARE(m.cellText(0, 2), QString("?"));
        const SignalId late = st->addSignal(st->findScope("top"), "late", SignalKind::Logic, 1);
        st->mutableSignal(late).appendLogic(0, "1");
        m.refresh();
        QCOMPARE(reset.count(), 1);
        QCOMPARE(m.cellText(0, 2), QString("1"));
    }

    void removingTheTriggerPrintsEveryChangeAgain() {
        ListModel m;
        m.setStore(listStore());
        const ListRowMode onEnable{ListTrigger::Signal, "top.en", 0, 0};
        m.addSignals({"top.clk", "top.en"});
        m.setRowMode(onEnable);
        QCOMPARE(m.rowCount(), 2); // 0 and 30
        m.removeSignalColumn(0);   // another column: the trigger stays
        QCOMPARE(m.rowMode(), onEnable);
        m.addSignals({"top.clk"});
        m.removeSignalColumn(0);
        QCOMPARE(m.rowMode(), ListRowMode{});
        QCOMPARE(m.rowCount(), 11);
        m.addSignals({"top.en"});
        m.setRowMode(onEnable);
        const auto isEnable = [](const std::string& p) { return p == "top.en"; };
        QCOMPARE(m.removeSignals(isEnable), 1);
        QCOMPARE(m.rowMode(), ListRowMode{});
        QCOMPARE(m.removeSignals(isEnable), 0); // no such column any more

        // Columns that do not exist change nothing.
        QSignalSpy changed(&m, &ListModel::columnsChanged);
        m.removeSignalColumn(-1);
        m.removeSignalColumn(5);
        m.setRadix(5, Radix::Hex);
        QVERIFY(!m.moveSignalColumn(0, 0));
        QVERIFY(!m.moveSignalColumn(0, 3));
        m.setRowMode(m.rowMode());
        QCOMPARE(changed.count(), 0);
        QCOMPARE(m.signalColumns().size(), std::size_t(1));
    }

    void aFullDiskIsReported() {
        auto st = std::make_shared<WaveStore>();
        const SignalId s = st->addSignal(st->addScope(kRootScope, "t"), "a", SignalKind::Logic, 32);
        for (unsigned i = 0; i < 40000; ++i) // more than one piece of the file (1 MB)
            st->mutableSignal(s).appendLogic(i, bitsOf(i, 32));
        st->extendTimeRange(0);
        st->extendTimeRange(39999);
        ListModel m;
        m.setStore(st);
        m.addSignals({"t.a"}, Radix::Binary);
        for (int writes : {0, 1}) { // the first piece, the last one
            FullDisk disk(writes);
            QString error;
            QVERIFY(!m.writeCsv(disk, &error));
            QCOMPARE(error, QString("no space left"));
        }
        QBuffer all;
        QVERIFY(all.open(QIODevice::WriteOnly));
        QVERIFY(m.writeCsv(all));
        QCOMPARE(all.data().count('\n'), 40001);
        QVERIFY(all.data().endsWith(("," + bitsOf(39999, 32) + "\r\n").c_str()));
    }

    void theListWindowWithoutAWaveform() {
        ListWindow w;
        QString error;
        QCOMPARE(w.addList(patterns({"/top/clk"}), &error), 0);
        QVERIFY(w.copySelection().isEmpty());
        w.showTime(50.0); // no rows: nothing is selected
        QVERIFY(w.table()->selectionModel()->selectedRows().isEmpty());
    }

    void datasetsOfTheWaveWindowAreKnown() {
        // The wave window may show another waveform; its datasets count, its current one does not.
        WaveSpace space;
        space.setCurrent(listStore());
        QVERIFY(space.addDataset("ref", listStore()).empty());
        ListWindow w;
        w.setSpace(&space);
        w.setStore(listStore());
        AddWaveRequest r = patterns({"ref:/top/clk", "/top/clk"});
        QCOMPARE(w.addList(r), 2);
        QCOMPARE(w.model()->headerText(1), QString("ref:clk"));
        r = patterns({});
        r.expr = "top.clk and top.en";
        QCOMPARE(w.addList(r), 1);

        // The box for the trigger tells them apart as the headers do.
        auto* box = w.findChild<QComboBox*>("triggerBox");
        QStringList shown;
        for (int i = 0; i < box->count(); ++i)
            shown << box->itemText(i);
        QCOMPARE(shown, (QStringList{"ref:clk", "clk", "top.clk and top.en"}));
        w.setSpace(nullptr);
    }

    void aTriggerIsChosenAndTheListCanBeFixed() {
        ListWindow w;
        w.resize(700, 300);
        w.setStore(listStore());
        w.addList(patterns({"/top/clk", "/top/en"}));
        auto* mode = w.findChild<QComboBox*>("rowModeBox");
        auto* trigger = w.findChild<QComboBox*>("triggerBox");
        mode->setCurrentIndex(mode->findData(static_cast<int>(ListTrigger::Signal)));
        QCOMPARE(w.model()->rowMode().triggerPath, std::string("top.clk")); // the first one to begin with
        QCOMPARE(w.model()->rowCount(), 11);
        trigger->setCurrentIndex(1);
        QCOMPARE(w.model()->rowMode().triggerPath, std::string("top.en"));
        QCOMPARE(w.model()->rowCount(), 2);

        // Removing the trigger puts the box back.
        std::unique_ptr<QMenu> menu(w.createHeaderMenu(2));
        menu->findChild<QAction*>("removeColumn")->trigger();
        QCOMPARE(mode->currentData().toInt(), static_cast<int>(ListTrigger::AnyChange));
        QVERIFY(trigger->isHidden());
        QCOMPARE(w.findChild<QLabel*>("rowCountLabel")->text(), QString("11 rows"));

        menu.reset(w.createHeaderMenu(7)); // no such column
        QVERIFY(menu->actions().isEmpty());
        menu.reset(w.createHeaderMenu(0));
        menu->findChild<QAction*>("unit_ps")->trigger();
        QCOMPARE(w.model()->headerText(0), QString("Time (ps)"));
        menu.reset(w.createHeaderMenu(0));
        QVERIFY(menu->findChild<QAction*>("unit_ps")->isChecked());
    }

    void theDeclarationOfAColumn() {
        ListWindow w;
        w.setStore(listStore());
        AddWaveRequest r = patterns({"/top/clk", "/top/en"});
        r.expr = "top.clk and top.en"; // comes first
        QCOMPARE(w.addList(r), 3);
        w.setDeclarationGate(
            [](const QString& path) { return path == "top.en" ? QString("no source") : QString(); });
        QSignalSpy asked(&w, &ListWindow::declarationRequested);
        const auto entry = [&](int column) {
            std::unique_ptr<QMenu> menu(w.createHeaderMenu(column));
            QAction* a = menu->findChild<QAction*>("viewDeclaration");
            const QString tip = a->isEnabled() ? QString() : a->toolTip();
            a->trigger(); // does nothing when it is disabled
            return tip;
        };
        QVERIFY(entry(1).contains("expression"));
        QVERIFY(entry(2).isEmpty());
        QCOMPARE(entry(3), QString("no source"));
        QCOMPARE(asked.count(), 1);
        QCOMPARE(asked.at(0).at(0).toString(), QString("top.clk"));
    }

    void theHeaderMenuOpensUnderTheMouse() {
        ListWindow w;
        w.resize(700, 300);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.setStore(listStore());
        w.addList(patterns({"/top/clk", "/top/en"}));
        QHeaderView* header = w.table()->horizontalHeader();
        bool opened = false;
        onNextMenu([&](QMenu* menu) {
            opened = menu != nullptr;
            if (opened)
                menu->findChild<QAction*>("moveLeft")->trigger();
        });
        emit header->customContextMenuRequested(QPoint(header->sectionViewportPosition(2) + 5, 5));
        QVERIFY(opened);
        QCOMPARE(w.model()->headerText(1), QString("en"));
        // Right of the last column there is nothing to open: this returns at once.
        emit header->customContextMenuRequested(QPoint(header->length() + 20, 5));
        QVERIFY(QApplication::activePopupWidget() == nullptr);
    }

    void keysAndDropsOnTheTable() {
        ListWindow w;
        w.resize(700, 300);
        w.setStore(listStore());
        w.addList(patterns({"/top/clk"}));
        w.table()->selectRow(1);
        QGuiApplication::clipboard()->clear();
        QTest::keyClick(w.table(), Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("Time (ns)\tclk\n10\t1\n"));
        w.table()->setCurrentIndex(w.model()->index(0, 0));
        QTest::keyClick(w.table(), Qt::Key_Delete); // the time cannot go
        QCOMPARE(w.model()->columnCount(), 2);

        QWidget* viewport = w.table()->viewport();
        const std::unique_ptr<QMimeData> signal(makeSignalMime({"/top/en"}));
        const auto offer = [&](const QMimeData* mime, bool drop) {
            // QApplication passes moves and drops on only after an accepted enter.
            QDragEnterEvent in(QPoint(9, 9), Qt::CopyAction, signal.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(viewport, &in);
            if (!in.isAccepted()) {
                return false;
            }
            if (drop) {
                QDropEvent e(QPointF(9, 9), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
                e.setAccepted(false);
                QApplication::sendEvent(viewport, &e);
                return e.isAccepted();
            }
            QDragMoveEvent e(QPoint(9, 9), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
            e.setAccepted(false);
            QApplication::sendEvent(viewport, &e);
            return e.isAccepted();
        };
        QMimeData text;
        text.setText("/top/en");
        QVERIFY(offer(signal.get(), false));
        QVERIFY(!offer(&text, false));
        QVERIFY(!offer(&text, true));
        QCOMPARE(w.model()->columnCount(), 2);
        QVERIFY(offer(signal.get(), true));
        QCOMPARE(w.model()->columnCount(), 3);
    }

    void whatIsDraggedMayBeBroken() {
        QMimeData mime;
        const auto paths = [&](const char* json) {
            mime.setData(kSignalPathsMime, json);
            return signalPathsFromMime(&mime);
        };
        QVERIFY(paths("not json").isEmpty());
        QVERIFY(paths("[1]").isEmpty());
        QCOMPARE(paths(R"({"signals":["/a", 3, "", "/b"]})"), (QStringList{"/a", "/b"}));
    }

    void aListThatCannotBeWritten() {
        ListWindow w;
        w.setStore(listStore());
        w.addList(patterns({"/top/clk"}));
        QTemporaryDir dir;
        w.setFilePrompt([&] { return dir.filePath("no/such/dir/list.csv"); });
        w.findChild<QToolButton*>("exportCsv")->click();
        QVERIFY(w.findChild<QLabel*>("rowCountLabel")->text().startsWith("Export failed: "));
        QString error;
        QVERIFY(!w.exportCsv(dir.path(), &error)); // a directory
        QVERIFY(!error.isEmpty());
    }

    void deletingFromTheList() {
        ListWindow w;
        w.setStore(listStore());
        w.addList(patterns({"/top/clk", "/top/en", "/top/dut/cnt"}));
        DeleteRowsRequest r;
        r.patterns = {"/top/e*"};
        QCOMPARE(w.deleteList(r), 1);
        QCOMPARE(w.model()->headerText(2), QString("dut/cnt"));
        r.all = true;
        QCOMPARE(w.deleteList(r), 2);
        QCOMPARE(w.model()->columnCount(), 1);
    }

    // ---- Memory ---------------------------------------------------------------------------------
    void theMemoryKeepsTheRulesOfQt() {
        MemoryModel m;
        QAbstractItemModelTester rules(&m, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QCOMPARE(m.rowCount(), 0);
        QVERIFY(m.addressText(0).isEmpty());
        QVERIFY(m.valueText(0).isEmpty());
        QVERIFY(!m.indexOfWord(0).isValid());
        QVERIFY(!m.headerData(0, Qt::Vertical, Qt::DisplayRole).isValid());
        QVERIFY(m.memoryPath().isEmpty());
        QCOMPARE(m.depth(), std::size_t(0));
        m.refresh();
        auto st = memoryStore();
        m.setStore(st);
        m.setMemory(findMemories(*st).at(0));
        QCOMPARE(m.rowCount(), 2);
        QCOMPARE(m.rowCount(m.index(0, 0)), 0);
        m.setTime(60);
        m.setWordsPerLine(4);
        QCOMPARE(m.rowCount(), 3);
        m.setLiveMemory({"t.ram", "/ram", 0, 9, 8});
        m.setLiveWords(0, std::vector<std::string>(10, "00000001"));
        m.liveOutdated();
        m.setMemory(std::nullopt);
        QCOMPARE(m.rowCount(), 0);
    }

    void cellsOfARecordedMemory() {
        auto st = memoryStore();
        MemoryModel m;
        m.setStore(st);
        m.setMemory(findMemories(*st).at(0));
        m.setTime(30);
        const auto at = [&](std::size_t word, int role) { return m.data(m.indexOfWord(word), role); };
        QCOMPARE(at(2, Qt::DisplayRole).toString(), QString("A2"));
        QVERIFY(at(2, Qt::BackgroundRole).isValid()); // written last
        QVERIFY(!at(1, Qt::BackgroundRole).isValid());
        QVERIFY(at(5, Qt::ForegroundRole).isValid()); // still the initial value: grey
        QVERIFY(at(2, Qt::ForegroundRole) != at(5, Qt::ForegroundRole));
        QCOMPARE(at(2, MemoryModel::kWordRole).toInt(), 2);
        QCOMPARE(at(2, Qt::TextAlignmentRole).value<Qt::Alignment>(), Qt::AlignRight | Qt::AlignVCenter);
        QVERIFY(!at(2, Qt::DecorationRole).isValid());
        QVERIFY(at(2, Qt::ToolTipRole).toString().contains("last written at 20"));
        QVERIFY(at(5, Qt::ToolTipRole).toString().contains("not written up to 30"));
        m.setTime(60); // word 5 was written since then: only its value counts for word 2
        QVERIFY(!at(2, Qt::BackgroundRole).isValid());
        QVERIFY(!at(2, Qt::ForegroundRole).isValid());

        // The last line has six cells after the last word.
        const QModelIndex past = m.index(1, 5);
        QVERIFY(past.isValid());
        QCOMPARE(m.data(past, MemoryModel::kWordRole).toInt(), -1);
        QVERIFY(!m.data(past, Qt::DisplayRole).isValid());
        QCOMPARE(m.wordAt(past), -1);
        QVERIFY(!m.indexOfWord(10).isValid());
        QVERIFY(m.valueText(10).isEmpty());
        QCOMPARE(m.headerData(0, Qt::Vertical, Qt::FontRole), at(0, Qt::FontRole));
        QVERIFY(!m.headerData(0, Qt::Vertical, Qt::ToolTipRole).isValid());

        // The same settings again say nothing.
        QSignalSpy data(&m, &QAbstractItemModel::dataChanged),
            header(&m, &QAbstractItemModel::headerDataChanged), reset(&m, &QAbstractItemModel::modelReset);
        m.setTime(m.time());
        m.setDataRadix(m.dataRadix());
        m.setAddressRadix(m.addressRadix());
        m.setWordsPerLine(m.wordsPerLine());
        QCOMPARE(data.count() + header.count() + reset.count(), 0);
        m.setAddressRadix(Radix::Signed);
        QCOMPARE(header.count(), 2);
        QCOMPARE(m.headerData(3, Qt::Horizontal, Qt::DisplayRole).toString(), QString("+3"));
    }

    void cellsOfALiveMemory() {
        MemoryModel m;
        m.setLiveMemory({"t.ram", "/ram", 13, 4, 8}); // words 4 to 13
        QSignalSpy wanted(&m, &MemoryModel::wordsWanted);
        const auto at = [&](std::size_t word, int role) { return m.data(m.indexOfWord(word), role); };
        QCOMPARE(at(0, Qt::DisplayRole).toString(), QString("..")); // as wide as a word
        QTRY_COMPARE(wanted.count(), 1);
        QCOMPARE(wanted.at(0).at(1).toULongLong(), 10ULL);
        std::vector<std::string> words(10, "00000101");
        words[1].clear(); // the simulator cannot read it
        m.setLiveWords(0, words);
        QCOMPARE(at(0, Qt::DisplayRole).toString(), QString("05"));
        QCOMPARE(at(1, Qt::DisplayRole).toString(), QString("-"));
        QCOMPARE(at(0, Qt::ToolTipRole).toString(), QString("/ram(4) = 05"));
        QCOMPARE(at(3, MemoryModel::kWordRole).toInt(), 3);
        QCOMPARE(m.addressText(0), QString("4"));

        // The next pause: a word that differs is marked.
        m.liveOutdated();
        words[3] = "11111111";
        m.setLiveWords(0, words);
        QVERIFY(at(3, MemoryModel::kWrittenRole).toBool());
        QVERIFY(at(3, Qt::BackgroundRole).isValid() && at(3, Qt::ForegroundRole).isValid());
        QVERIFY(at(3, Qt::ToolTipRole).toString().endsWith("changed since the pause before"));
        QVERIFY(!at(2, MemoryModel::kWrittenRole).toBool());
        QVERIFY(!at(2, Qt::BackgroundRole).isValid() && !at(2, Qt::ForegroundRole).isValid());
        QVERIFY(!at(2, Qt::DecorationRole).isValid());
        QVERIFY(m.valueText(10).isEmpty());
        QVERIFY(!m.liveBits(10).has_value());
        m.setTime(70); // it has no history
        QCOMPARE(m.highlightedWords(), std::vector<std::size_t>{3});

        // Words that do not start a block, or nothing at all, are not taken.
        m.setLiveWords(1, {"00000000"});
        m.setLiveWords(0, {});
        QCOMPARE(at(1, Qt::DisplayRole).toString(), QString("-"));

        // Asked for, but the memory is gone before the question is sent.
        m.liveOutdated();
        at(0, Qt::DisplayRole);
        const auto before = wanted.count();
        m.setMemory(std::nullopt);
        m.setLiveWords(0, words);
        m.liveOutdated();
        QCoreApplication::processEvents();
        QCOMPARE(wanted.count(), before);
        QVERIFY(!m.hasMemory());
        QVERIFY(!m.liveBits(0).has_value());
    }

    void theGridMenuCopiesAndAddsToTheWaveWindow() {
        MemoryWindow w;
        w.resize(700, 400);
        w.show();
        w.setStore(memoryStore());
        w.table()->selectionModel()->select(w.model()->indexOfWord(2), QItemSelectionModel::ClearAndSelect);
        w.table()->selectionModel()->select(w.model()->indexOfWord(5), QItemSelectionModel::Select);
        QSignalSpy add(&w, &MemoryWindow::addToWave);
        QStringList texts;
        const auto open = [&](auto choose) {
            onNextMenu(choose);
            emit w.table()->customContextMenuRequested(QPoint(5, 5));
        };
        open([&](QMenu* menu) {
            QVERIFY(menu != nullptr);
            for (QAction* a : menu->actions())
                texts << a->text();
            actionNamed(menu, "Add words to wave")->trigger();
        });
        QCOMPARE(texts, (QStringList{"Add words to wave", "Copy", "", "Save..."}));
        QCOMPARE(add.count(), 1);
        QCOMPARE(add.at(0).at(0).toStringList(), (QStringList{"/t/mem[2]", "/t/mem[5]"}));
        open([](QMenu* menu) { actionNamed(menu, "Copy")->trigger(); });
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("2\tA2\n5\tA5\n"));

        // One word, and none.
        w.table()->selectionModel()->select(w.model()->indexOfWord(2), QItemSelectionModel::ClearAndSelect);
        open([&](QMenu* menu) { QVERIFY(actionNamed(menu, "Add word to wave") != nullptr); });
        w.table()->clearSelection();
        open([&](QMenu* menu) {
            QVERIFY(!actionNamed(menu, "Add words to wave")->isEnabled());
            QVERIFY(!actionNamed(menu, "Copy")->isEnabled());
        });

        // A live memory has no rows for the wave window.
        w.setLiveMemories({{"t.ram", "/ram", 0, 3, 8}});
        QVERIFY(w.showMemory("t.ram"));
        w.table()->selectAll();
        open([&](QMenu* menu) {
            QAction* a = actionNamed(menu, "Add words to wave");
            QVERIFY(a != nullptr && !a->isEnabled() && a->toolTip().contains("not in the waveform"));
        });
        QCOMPARE(add.count(), 1);
        // Without a memory there is no menu.
        w.setStore(nullptr);
        w.clearLiveMemories(MemoryWindow::LiveState::None);
        emit w.table()->customContextMenuRequested(QPoint(5, 5));
        QVERIFY(QApplication::activePopupWidget() == nullptr);
    }

    void theButtonsOfTheMemoryWindow() {
        MemoryWindow w;
        w.setStore(memoryStore());
        MemoryModel* m = w.model();
        const auto click = [&](const char* name) { w.findChild<QToolButton*>(name)->click(); };
        click("prevWrite");
        QCOMPARE(w.shownTime(), Time{50});
        click("prevWrite");
        QCOMPARE(w.shownTime(), Time{20});
        click("nextWrite");
        QCOMPARE(w.shownTime(), Time{50});
        click("nextWrite");
        QVERIFY(w.statusText().contains("No later write"));

        auto* find = w.findChild<QLineEdit*>("findEdit");
        find->setText("  ");
        click("findNext"); // nothing to look for
        find->setText("0?");
        w.goToAddress("0");
        click("findNext");
        QCOMPARE(w.selectedWords(), std::vector<std::size_t>{1});
        click("findPrev");
        QCOMPARE(w.selectedWords(), std::vector<std::size_t>{0});
        QTest::keyClick(find, Qt::Key_Return);
        QCOMPARE(w.selectedWords(), std::vector<std::size_t>{1});

        // The word that is current stays in view when the lines get another length.
        w.goToAddress("7");
        w.setWordsPerLine(2);
        QCOMPARE(m->wordAt(w.table()->currentIndex()), 7);
        w.setDataRadix(Radix::Default); // hex is what a memory shows by itself
        QCOMPARE(m->dataRadix(), Radix::Hex);

        AddMemRequest r;
        r.paths = {"/t/mem"};
        r.addressRadix = Radix::Octal;
        QVERIFY(w.applyRequest(r));
        QCOMPARE(w.findChild<QComboBox*>("addressRadixBox")->currentData().toInt(),
                 static_cast<int>(Radix::Octal));
        QCOMPARE(m->addressText(9), QString("11"));
    }

    void whatCannotBeShownOrSaved() {
        MemoryWindow w;
        w.refresh();
        QVERIFY(!w.showMemory("/t/mem"));
        QVERIFY(!w.findValue("0", 1));
        QVERIFY(w.memoryFileText(Radix::Hex).isEmpty());
        QString error;
        QVERIFY(!w.saveMemoryFile("x.mem", &error));
        QCOMPARE(error, QString("no memory is shown"));
        QVERIFY(!w.saveDialog());
        w.liveValuesOutdated();

        w.setStore(listStore()); // a waveform without memories
        AddMemRequest r;
        r.paths = {"/top/ram", "/top/rom"};
        QVERIFY(!w.applyRequest(r, &error));
        QVERIFY2(error.startsWith("no memory /top/ram, /top/rom (") && error.contains("-lvdarrays"),
                 qPrintable(error));

        QTemporaryDir dir;
        w.setStore(memoryStore());
        w.setFilePrompt([] { return QString(); });
        QVERIFY(!w.saveDialog()); // cancelled
        w.setFilePrompt([&] { return dir.filePath("no/such/dir/m.mem"); });
        QVERIFY(!w.saveDialog());
        QVERIFY(w.statusText().contains("cannot write"));
    }

    void aSimulatorThatDoesNotAnswer() {
        MemoryWindow w;
        w.setStore(memoryStore());
        QSignalSpy failed(&w, &MemoryWindow::requestFailed);
        w.goToAddress("7");

        // A request that waited for the list and is not in it; the recorded memory keeps its selection.
        w.clearLiveMemories(MemoryWindow::LiveState::Waiting);
        AddMemRequest r;
        r.paths = {"/none"};
        QVERIFY(w.applyRequest(r));
        QCOMPARE(failed.count(), 0);
        w.setLiveMemories({{"t.ram", "/ram", 0, 9999, 8}});
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), QString("no memory /none"));
        QCOMPARE(w.currentMemory(), QString("t.mem"));
        QCOMPARE(w.selectedWords(), std::vector<std::size_t>{7});

        // Without a reader, and with one that refuses.
        QVERIFY(w.showMemory("/ram"));
        QVERIFY(!w.findValue("1", 1));
        QVERIFY(w.statusText().contains("Not while the simulation runs"));
        QTemporaryDir dir;
        QString error;
        const QString file = dir.filePath("ram.mem");
        QVERIFY(!w.saveMemoryFile(file, &error));
        QCOMPARE(error, QString("Not while the simulation runs"));
        QVERIFY(!QFile::exists(file)); // nothing half written
        QVERIFY(!w.saveMemoryFile(dir.filePath("no/such/dir/ram.mem"), &error));
        QVERIFY(error.startsWith("cannot write"));

        // An answer that has not all words, or none, ends the search.
        std::function<void(const LiveWords&)> answer;
        w.setLiveReader(
            [&](const LiveMemory&, std::size_t, std::size_t, std::function<void(const LiveWords&)> done) {
                answer = std::move(done);
                return true;
            });
        for (const LiveWords& reply : {LiveWords(), LiveWords(std::vector<std::string>(3, "0"))}) {
            QVERIFY(w.findValue("1", 1));
            QVERIFY(w.scanning());
            answer(reply);
            QVERIFY(!w.scanning());
            QVERIFY(w.statusText().contains("the simulator did not answer"));
        }

        // Words that arrive for a memory that is not shown any more are dropped.
        w.liveValuesOutdated();
        answer = nullptr;
        w.model()->valueText(0);
        QTRY_VERIFY(answer != nullptr);
        QVERIFY(w.showMemory("t.mem"));
        answer(std::vector<std::string>(256, "11111111"));
        QCOMPARE(w.model()->valueText(0), QString("00"));
        // The window itself may be gone.
        auto* other = new MemoryWindow;
        other->setStore(memoryStore());
        other->setLiveReader(
            [&](const LiveMemory&, std::size_t, std::size_t, std::function<void(const LiveWords&)> done) {
                answer = std::move(done);
                return true;
            });
        other->setLiveMemories({{"t.ram", "/ram", 0, 9999, 8}});
        QVERIFY(other->showMemory("t.ram"));
        QVERIFY(other->findValue("1", 1));
        delete other;
        answer(LiveWords());
    }
};

QTEST_MAIN(TestWaveTables)
#include "test_wave_tables.moc"
