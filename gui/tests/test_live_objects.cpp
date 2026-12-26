// SPDX-License-Identifier: GPL-3.0-or-later
// The parts behind the values, forces and conditions, without a simulator: quiet commands and their
// filtering, reply readers (texts printed by the kernel), radix conversion, command building, the lists and
// the panes.
#include "app/breakpoint_dialogs.hpp"
#include "app/breakpoint_pane.hpp"
#include "app/condition_list.hpp"
#include "app/declaration_locator.hpp"
#include "app/force_commands.hpp"
#include "app/force_dialogs.hpp"
#include "app/forces_pane.hpp"
#include "app/line_breakpoints.hpp"
#include "app/objects_pane.hpp"
#include "app/source_names.hpp"
#include "app/source_pane.hpp"
#include "app/watch_pane.hpp"
#include "object_reply_fixtures.hpp"
#include "sim/debug_commands.hpp"
#include "sim/output_filter.hpp"
#include "sim/parsers/object_replies.hpp"
#include "sim/shell_queries.hpp"
#include "sim/value_text.hpp"

#include <QAction>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTreeWidget>
#include <QtTest>

#include <memory>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

const QByteArray kPrompt("\x01\x02%\x01\x02 ", 6);

SimObject object(const char* path, SimObject::Kind kind, const char* type, const char* value) {
    SimObject o;
    o.path = QLatin1String(path);
    o.name = o.path.section(QLatin1Char('/'), -1);
    o.kind = kind;
    o.type = QLatin1String(type);
    if (value != nullptr)
        o.value = QLatin1String(value);
    return o;
}

std::shared_ptr<WaveStore> makeStore() {
    auto st = std::make_shared<WaveStore>();
    const ScopeId top = st->addScope(kRootScope, "t");
    st->addSignal(top, "clk", SignalKind::Logic, 1);
    const ScopeId dut = st->addScope(top, "dut");
    st->addSignal(dut, "b", SignalKind::Logic, 8);
    st->addSignal(dut, "a", SignalKind::Logic, 1);
    return st;
}

QAction* entry(QMenu* menu, const char* name) {
    return menu->findChild<QAction*>(QLatin1String(name));
}

/// The rows below the root, top to bottom.
QStringList names(const ObjectsPane& pane) {
    QStringList l;
    for (int i = 0; i < pane.tree()->topLevelItemCount(); ++i)
        if (!pane.tree()->topLevelItem(i)->isHidden())
            l << pane.tree()->topLevelItem(i)->text(0);
    return l;
}

} // namespace

class TestLiveObjects : public QObject {
    Q_OBJECT
private slots:
    // ---- quiet commands ---------------------------------------------------------------------------------
    void aQuietCommandLeavesNoTrace() {
        const QByteArray quiet = quietCommand("examine -json /a").toUtf8();
        const QByteArray all = "x\r\n" + kPrompt + quiet + "\r\n{\"v\":1,\"values\":[]}\r\n" + kPrompt +
                               "run 1 ns\r\n" + kPrompt;
        OutputFilter whole;
        const auto o = whole.feed(all);
        QCOMPARE(o.text, QString("x\n% run 1 ns\n% "));
        QCOMPARE(o.prompts, 3);
        QCOMPARE(int(o.replies.size()), 1);
        for (qsizetype cut = 1; cut < all.size(); ++cut) { // wherever the pipe cuts
            OutputFilter f;
            const auto a = f.feed(all.left(cut)), b = f.feed(all.mid(cut));
            QCOMPARE(a.text + b.text, QString("x\n% run 1 ns\n% "));
            QCOMPARE(a.prompts + b.prompts, 3);
        }
    }

    void aQuietCommandAfterAnUnfinishedLineOfTheDesign() {
        const QByteArray quiet = quietCommand("examine -json /a").toUtf8();
        const QByteArray reply = "{\"v\":1,\"value\":1}\r\n";
        const QByteArray all = kPrompt + "run 1 ns\r\nabc" + kPrompt + quiet + "\r\n" + reply + kPrompt +
                               quiet + "\r\n" + reply + kPrompt + "puts x\r\nx\r\n" + kPrompt;
        for (qsizetype cut = 0; cut <= all.size(); ++cut) {
            OutputFilter f;
            const auto a = f.feed(all.left(cut)), b = f.feed(all.mid(cut));
            QCOMPARE(a.text + b.text, QString("% run 1 ns\nabc% puts x\nx\n% "));
            QCOMPARE(a.prompts + b.prompts, 5);
            QCOMPARE(int(a.replies.size() + b.replies.size()), 2);
            QCOMPARE((a.replies.empty() ? b.replies[0] : a.replies[0]).prompt, 2);
        }
        OutputFilter f; // byte by byte
        QString text;
        for (const char c : all)
            text += f.feed(QByteArray(1, c)).text;
        QCOMPARE(text, QString("% run 1 ns\nabc% puts x\nx\n% "));
    }

    void aQuietPrefixInOtherTextStays() {
        OutputFilter f;
        QCOMPARE(f.feed(kPrompt + "puts {set ::lvdsim_quiet 1;}\r\nabc set ::lvdsim_quiet 1;\r\n").text,
                 QString("% puts {set ::lvdsim_quiet 1;}\nabc set ::lvdsim_quiet 1;\n"));
    }

    void quietQuoting() {
        QVERIFY(!quietCommand("examine {/a}").contains(QLatin1Char('\n')));
        QCOMPARE(tclWord("a b"), QString("{a b}"));
        QVERIFY(!tclWord("puts 1\nstop").contains(QLatin1Char('\n'))); // the shell reads one line per command
        QCOMPARE(objectOfElement("/dut/mem(3)"), QString("/dut/mem"));
        QCOMPARE(objectOfElement("/dut/r.a"), QString("/dut/r"));
        QCOMPARE(objectOfElement("/g(1)/x"), QString("/g(1)/x"));
        QCOMPARE(whenCommand("/a == 1", {}), QString("when -json {/a == 1}"));
        QCOMPARE(whenCommand("/a", "stop", "l"), QString("when -json -label l /a stop"));
    }

    // ---- replies ----------------------------------------------------------------------------------------
    void repliesOfTheKernel() {
        const auto o = parseObjectsReply(fixtures::kObjects);
        QVERIFY(o.ok());
        QCOMPARE(int(o.value().size()), 3);
        QCOMPARE(o.value()[0].mode, PortMode::Out);
        QCOMPARE(o.value()[0].ranges, QStringList{"7 downto 0"});
        QCOMPARE(o.value()[1].process, QString("reg"));
        QVERIFY(o.value()[2].shared && !o.value()[2].value);
        QVERIFY(!parseObjectsReply("{\"v\":1}").ok());
        QVERIFY(!parseObjectsReply("nonsense").ok());

        const auto v = parseValuesReply("{\"v\":1,\"values\":[\"1\",null]}");
        QVERIFY(v.ok() && v.value().size() == 2 && !v.value()[1]);
        QVERIFY(!parseExamineReply("{\"v\":1,\"values\":[]}").ok());
        QCOMPARE(parseExamineReply("{\"v\":1,\"values\":[{\"name\":\"/a\",\"value\":\"5\"}]}").value().value,
                 QString("5"));
        QCOMPARE(quietError("{\"v\":1,\"error\":\"no \\\"x\\\"\"}").value(), QString("no \"x\""));
        QVERIFY(!quietError("{\"v\":1,\"ok\":true}"));

        const auto f = parseForcesReply(fixtures::kForces);
        QVERIFY(f.ok());
        QCOMPARE(ForcesPane::scheduleText(f.value()[0]), QString("'0' at 42 ns, until 47 ns"));

        const auto w = parseWhenList(fixtures::kWhens);
        QVERIFY(w.ok());
        QCOMPARE(w.value()[0].hits, 1);
        QVERIFY(parseWhenList("{\"v\":1,\"breakpoints\":[]}").value().isEmpty()); // an older kernel
        QVERIFY(parseWhenAdded("{\"v\":1,\"id\":4,\"condition\":\"/a\",\"true\":true}").value().alreadyTrue);
    }

    // ---- values -----------------------------------------------------------------------------------------
    void objectsOfAComponentInstance() {
        const QString json = QStringLiteral(
            "{\"v\":1,\"region\":\"/u5/inner/u/\",\"block\":\"/u5/inner/u/cell/\",\"objects\":["
            "{\"name\":\"a\",\"path\":\"/u5/inner/u/a\",\"kind\":\"signal\"},"
            "{\"name\":\"x\",\"path\":\"/u5/inner/u/cell/r/x\",\"kind\":\"signal\"}]}");
        const auto o = parseObjectsReply(json);
        QVERIFY(o.ok());
        QCOMPARE(o.value()[0].inside, QString("a"));
        QCOMPARE(o.value()[1].inside, QString("r/x"));
        QVERIFY(otherRegionOf(json).isEmpty());
        QVERIFY(otherRegionOf("nonsense").isEmpty());
        QCOMPARE(otherRegionOf("{\"v\":1,\"child\":\"/a/b/b/\",\"objects\":[]}"), QString("/a/b/b/"));

        // rows of the waveform take the objects of the block, however often they are asked for
        ObjectsPane pane;
        pane.setLiveObjects(true);
        const auto store = makeStore();
        pane.setStore(store.get());
        pane.setScope("t.dut");
        QVector<SimObject> objects{object("/dut/m/b", SimObject::Kind::Signal, "wire", "1"),
                                   object("/dut/m/k", SimObject::Kind::Parameter, "integer", "7")};
        objects[0].inside = "b";
        objects[1].inside = "k";
        for (int again = 0; again < 3; ++again) {
            pane.setRegionObjects("/dut/", objects);
            QCOMPARE(pane.valueOf("/dut/b"), QString("1"));
            QCOMPARE(pane.valueOf("/dut/m/b"), QString("1"));
            QCOMPARE(pane.valueOf("/dut/m/k"), QString("7"));
            QCOMPARE(names(pane).count("b"), 1);
            QCOMPARE(names(pane).count("k"), 1);
        }
    }

    void radixOfValues_data() {
        QTest::addColumn<QString>("value");
        QTest::addColumn<QString>("type");
        QTest::addColumn<int>("radix");
        QTest::addColumn<QString>("shown");
        const int hex = int(Radix::Hex), uns = int(Radix::Unsigned), sig = int(Radix::Signed),
                  def = int(Radix::Default);
        QTest::newRow("printed") << "\"1010\""
                                 << "UNSIGNED" << def << "\"1010\"";
        QTest::newRow("hex") << "\"00101010\""
                             << "UNSIGNED" << hex << "2A";
        QTest::newRow("unsigned") << "\"11111111\""
                                  << "UNSIGNED" << uns << "255";
        QTest::newRow("signed") << "\"11111111\""
                                << "SIGNED" << sig << "-1";
        QTest::newRow("verilog") << "00101010"
                                 << "logic [7:0]" << hex << "2A";
        QTest::newRow("integer") << "42"
                                 << "INTEGER" << hex << "0x2A";
        QTest::newRow("an integer of 0 and 1") << "10"
                                               << "INTEGER" << uns << "10";
        QTest::newRow("enumeration") << "IDLE"
                                     << "STATE_T" << hex << "IDLE";
        QTest::newRow("text") << "\"1010\""
                              << "STRING" << hex << "\"1010\"";
        QTest::newRow("record") << "(a => 7, b => \"1111\")"
                                << "REC_T" << hex << "(a => 7, b => F)";
    }
    void radixOfValues() {
        QFETCH(QString, value);
        QFETCH(QString, type);
        QFETCH(int, radix);
        QFETCH(QString, shown);
        QCOMPARE(valueInRadix(value, type, static_cast<Radix>(radix)), shown);
    }

    // ---- commands of the dialogs --------------------------------------------------------------------------
    void forceAndClockCommands() {
        ForceSpec f{"/dut/en", "1", false, {}, {}};
        QCOMPARE(forceCommand(f).command, QString("force -freeze /dut/en 1"));
        f.delay = "5 ns";
        f.cancel = "0.02 us";
        QCOMPARE(forceCommand(f).command, QString("force -freeze /dut/en 1 5ns -cancel 20ns"));
        f.cancel = "3 ns";
        QVERIFY(!forceCommand(f).ok()); // over before it starts
        f.delay = "5 apples";
        QVERIFY(!forceCommand(f).ok());
        f = {"/dut/en", "0", true, {}, {}};
        QCOMPARE(forceCommand(f).command, QString("force -deposit /dut/en 0"));
        f.value.clear();
        QVERIFY(!forceCommand(f).ok());

        ClockSpec c;
        c.signal = "/clk";
        QCOMPARE(clockCommand(c).command, QString("force -freeze /clk 0 0, 1 5ns -repeat 10ns"));
        c.startHigh = true;
        c.dutyPercent = 25;
        c.offset = "3 ns";
        c.cancel = "1 us";
        QCOMPARE(clockCommand(c).command,
                 QString("force -freeze /clk 1 3ns, 0 5500ps -repeat 10ns -cancel 1us"));
        for (const char* bad : {"", "0 ns", "10", "-3 ns", "1 fs"}) {
            c.period = QLatin1String(bad);
            QVERIFY2(!clockCommand(c).ok(), bad);
        }
    }

    void theForceDialogChecksBeforeItSends() {
        ForceDialog d("/dut/en");
        QSignalSpy sent(&d, &ForceDialogBase::submitted);
        QVERIFY(!d.okButton()->isEnabled()); // no value yet
        d.valueEdit()->setText("1");
        QVERIFY(d.okButton()->isEnabled());
        QCOMPARE(d.commandText(), QString("force -freeze /dut/en 1"));
        d.delayEdit()->setText("abc");
        QVERIFY(!d.okButton()->isEnabled());
        QVERIFY(!d.messageText().isEmpty());
        d.delayEdit()->clear();
        d.setBlocked("a run is going");
        QVERIFY(!d.okButton()->isEnabled());
        d.setBlocked({});
        d.okButton()->click();
        QCOMPARE(sent.count(), 1);
        d.finish("no such signal");
        QCOMPARE(d.messageText(), QString("no such signal"));
        QCOMPARE(d.result(), int(QDialog::Rejected));
        d.okButton()->click(); // a second try
        QCOMPARE(sent.count(), 2);
        d.finish({});
        QCOMPARE(d.result(), int(QDialog::Accepted));
    }

    void breakpointAndConditionDialogs() {
        LineBreakpointDialog b("t.vhd:3", "total > 5", 0, {});
        QCOMPARE(b.stopHits(), 0);
        QCOMPARE(b.condition(), QString("total > 5"));
        ConditionDialog plain("/a", {});
        QVERIFY(plain.stopBox()->isChecked());
        QCOMPARE(plain.script(), QString());
        plain.stopBox()->setChecked(false);
        QVERIFY(!plain.okButton()->isEnabled()); // it would do nothing
        ConditionDialog both("/a", "puts x\nstop");
        QVERIFY(both.stopBox()->isChecked());
        QCOMPARE(both.commandEdit()->toPlainText(), QString("puts x"));
        QCOMPARE(both.script(), QString("puts x\nstop"));
        ConditionDialog goesOn("/a", "puts x");
        QVERIFY(!goesOn.stopBox()->isChecked());
        QCOMPARE(goesOn.script(), QString("puts x"));
    }

    // ---- lists -------------------------------------------------------------------------------------------
    void conditionsSurviveTheSettingsAndTheKernel() {
        ConditionList l;
        l.add("/a == \"0|1\"", "puts x\nstop", "lab");
        const int off = l.add("/b", {}, {}, false);
        ConditionList r = ConditionList::deserialize(l.serialize());
        QCOMPARE(r.size(), 2);
        QCOMPARE(r[0].script, QString("puts x\nstop"));
        QCOMPARE(r[0].label, QString("lab"));
        QVERIFY(!r[1].enabled);
        QCOMPARE(ConditionList::deserialize({"rubbish", "{}"}).size(), 0);

        WhenCondition* c = l.find(l[0].key);
        c->id = 3;
        c->state = LineBreakpoint::State::Verified;
        l.mergeKernelList({{3, "lab", "/a", "", 4}, {9, "", "/typed", "", 0}, {7, "", "/deleted", "", 0}},
                          {7});
        QCOMPARE(l.size(), 3);
        QCOMPARE(l[0].hits, 4);
        QCOMPARE(l[2].condition, QString("/typed"));
        l.mergeKernelList({}, {}); // deleted in the shell; the disabled one is only the GUI's
        QCOMPARE(l.size(), 1);
        QCOMPARE(l[0].key, off);
    }

    void whatScriptsSetIsNotStored() {
        ConditionList l;
        l.add("/a", {});
        l.mergeKernelList({{1, "", "/typed", "", 0}}, {}, false);
        l.mergeKernelList({{1, "", "/typed", "", 0}, {2, "mine", "/script", "", 0}}, {}, true);
        QCOMPARE(l.size(), 3);
        QCOMPARE(l.serialize().size(), 2);
        ConditionList other;
        other.add("/a", {});
        other.add("/b", {});
        l.addMissing(other);
        QCOMPARE(l.size(), 4);
        l.removeMadeByScript();
        QCOMPARE(l.size(), 3);

        LineBreakpointList b;
        const auto same = [](const QString& f) { return absoluteSourcePath(f); };
        b.mergeKernelList({{1, "t.vhd", 3, 0, "a > 1", 0}}, same, true);
        b.mergeKernelList({{1, "t.vhd", 3, 0, "a > 1", 0}, {2, "t.vhd", 5, 0, {}, 2}}, same, false, "puts x");
        QCOMPARE(b.size(), 2);
        QCOMPARE(b.serialize().size(), 1);
        QCOMPARE(b[1].command, QString("puts x"));
        QCOMPARE(b[1].stopHits, 2);
        b.removeMadeByScript();
        QCOMPARE(b.size(), 1);
        QCOMPARE(b[0].line, 5);
    }

    void commandsOfATypedBreakpoint() {
        QCOMPARE(commandsOfTypedBreakpoint("bp t.vhd 11 {puts HELLO; run -continue} -hits 2"),
                 QString("puts HELLO; run -continue"));
        QCOMPARE(commandsOfTypedBreakpoint("bp -cond {a = 1} t.vhd 11 {puts [now]}"), QString("puts [now]"));
        QCOMPARE(commandsOfTypedBreakpoint("breakpoint add -command {puts a} t.vhd:3"), QString("puts a"));
        for (const char* none : {"bp t.vhd 11", "bp t.vhd 11 $cmds", "bp t.vhd 11 \"puts $x\"", "bp",
                                 "bp a 1 {x}; bp b 2 {y}", "when {/a} {puts x}"})
            QCOMPARE(commandsOfTypedBreakpoint(none), QString());
    }

    void elementsOfWaveRows() {
        const auto path = [](const char* p, int bit = -1) { return shellElementOfStoreSignal(p, bit).path; };
        QCOMPARE(path("t.clk"), QString("/clk"));
        QCOMPARE(path("t.d.bus[7:0]"), QString("/d/bus"));
        QCOMPARE(path("t.d.bus[7:0]", 2), QString("/d/bus(2)"));
        QCOMPARE(path("t.d.bus[11:4]", 0), QString("/d/bus(4)"));
        QCOMPARE(path("t.d.bus[0:7]", 0), QString("/d/bus(7)"));
        QCOMPARE(path("t.mem[1][7:0]"), QString("/mem(1)"));
        QCOMPARE(path("t.mem[1][7:0]", 3), QString("/mem(1)(3)"));
        QCOMPARE(path("t.g(0).mem[2]"), QString("/g(0)/mem(2)"));
        for (const auto& [p, bit] : {std::pair{"t.n", 3}, std::pair{"t.m[1][2][7:0]", -1}}) {
            QCOMPARE(path(p, bit), QString());
            QVERIFY(!shellElementOfStoreSignal(p, bit).why.isEmpty());
        }
    }

    void pathsAreComparedExactlyFirst() {
        const QStringList paths{"/a", "/A", "/ra(0)/x", "/g[1]/s"};
        QCOMPARE(indexOfPath(paths, "/a"), 0);
        QCOMPARE(indexOfPath(paths, "/A"), 1);
        QCOMPARE(indexOfPath(paths, "/ra[0]/x"), 2);
        QCOMPARE(indexOfPath(paths, "/G[1]/S"), 3);
        QCOMPARE(indexOfPath(paths, "/ra(1)/x"), -1);
    }

    void objectsWithOnePathKeepRowsOfTheirOwn() {
        ObjectsPane pane;
        pane.setLiveObjects(true);
        const auto store = makeStore();
        pane.setStore(store.get());
        pane.setScope("t");
        pane.setForceGate([] { return QString(); });
        const QVector<SimObject> twins{object("/clk", SimObject::Kind::Signal, "BIT", "'0'"),
                                       object("/ra/x", SimObject::Kind::Signal, "INTEGER", "11"),
                                       object("/ra/x", SimObject::Kind::Signal, "INTEGER", "22"),
                                       object("/clk", SimObject::Kind::Signal, "BIT", "'1'")};
        const auto values = [&pane] {
            QStringList l;
            for (int i = 0; i < pane.tree()->topLevelItemCount(); ++i)
                if (const QString v = pane.tree()->topLevelItem(i)->text(ObjectsPane::kValueColumn);
                    !v.isEmpty())
                    l << v;
            l.sort();
            return l;
        };
        for (int again = 0; again < 3; ++again) { // asked again: rows go and come, none twice
            pane.setRegionObjects("/", twins);
            QCOMPARE(values(), (QStringList{"'0'", "'1'", "11", "22"}));
        }
        QTreeWidgetItem* row = pane.itemOfObject("/ra/x");
        QVERIFY(row != nullptr);
        pane.tree()->setCurrentItem(row);
        std::unique_ptr<QMenu> menu(pane.createContextMenu());
        for (const char* n : {"force", "release", "addToWatch"}) {
            QVERIFY(!entry(menu.get(), n)->isEnabled());
            QVERIFY(!entry(menu.get(), n)->toolTip().isEmpty());
        }
        QVERIFY(!pane.setRegionValues("/", {})); // another number of values: forgotten until asked again
        pane.setRadix(Radix::Hex);               // with the rows still there
        pane.setRegionObjects("/", twins);
        QCOMPARE(values().size(), 4);
    }

    void breakpointPropertiesSurviveTheSettings() {
        LineBreakpointList l;
        const QString file = absoluteSourcePath("t.vhd");
        l.add(file, 3);
        LineBreakpoint& b = l[l.add(file, 9)];
        b.condition = "a = '1' and b | c";
        b.stopHits = 4;
        b.command = "puts 1\nputs 2";
        const QStringList s = l.serialize();
        QCOMPARE(s[0], QStringLiteral("1|3|%1").arg(file)); // as before
        const LineBreakpointList r = LineBreakpointList::deserialize(s);
        QCOMPARE(r[1].file, l[1].file);
        QCOMPARE(r[1].condition, b.condition);
        QCOMPARE(r[1].stopHits, 4);
        QCOMPARE(r[1].command, b.command);
        QVERIFY(r[0].plain() && !r[1].plain());
    }

    void conditionsInTheBreakpointList() {
        BreakpointPane pane;
        ConditionList l;
        const int key = l.add("/a == 1", {});
        pane.setConditions(l.items());
        const int row = pane.rowOfCondition(key);
        QCOMPARE(row, 0);
        QVERIFY(pane.table()->item(row, 1)->text().contains("/a == 1"));
        QSignalSpy enable(&pane, &BreakpointPane::conditionEnableRequested);
        pane.table()->item(row, 0)->setCheckState(Qt::Unchecked);
        QCOMPARE(enable.count(), 1);
        QCOMPARE(enable.at(0).at(0).toInt(), key);
        QCOMPARE(enable.at(0).at(1).toBool(), false);
        pane.table()->selectRow(row);
        QSignalSpy props(&pane, &BreakpointPane::conditionPropertiesRequested);
        QSignalSpy gone(&pane, &BreakpointPane::conditionDeleteRequested);
        pane.requestPropertiesOfSelected();
        pane.requestDeleteSelected();
        QCOMPARE(props.count(), 1);
        QCOMPARE(gone.count(), 1);
    }

    // ---- source ------------------------------------------------------------------------------------------
    void namesInTheSource() {
        const QString line = "  r.a <= x_1 and \"0101\"; -- r.a";
        QCOMPARE(sourceNameAt(line, 2), QString("r"));
        QCOMPARE(sourceNameAt(line, 4), QString("r.a"));
        QCOMPARE(sourceNameAt(line, 10), QString("x_1"));
        QCOMPARE(sourceNameAt(line, 20), QString()); // in a string
        QCOMPARE(sourceNameAt(line, 30), QString()); // in a comment
        QCOMPARE(sourceNameAt("a'event", 4), QString());
        QCOMPARE(sourceNameAt("12", 1), QString());
        QCOMPARE(sourceNameAt("", 0), QString());
        QCOMPARE(namePlaces("LIMIT", "/dut/reg"),
                 (QVector<NamePlace>{{{}, {"/dut/reg/LIMIT", "/dut/reg/limit"}},
                                     {"/dut/", {"/dut/LIMIT", "/dut/limit"}},
                                     {"/", {"/LIMIT", "/limit"}}}));
        QCOMPARE(namePlaces("x", "/"), (QVector<NamePlace>{{"/", {"/x"}}}));
    }

    void theGutterMenu() {
        SourcePane pane;
        std::unique_ptr<QMenu> menu(pane.createGutterMenu(3));
        QVERIFY(!entry(menu.get(), "gutterEnable")->isEnabled()); // nothing there yet
        QVERIFY(entry(menu.get(), "gutterProperties")->isEnabled());
    }

    // ---- Objects pane
    // --------------------------------------------------------------------------------------
    void objectsAskOnlyForWhatIsOnView() {
        const auto st = makeStore();
        ObjectsPane pane;
        QSignalSpy regions(&pane, &ObjectsPane::regionWanted), values(&pane, &ObjectsPane::valuesWanted);
        pane.setStore(st.get());
        pane.resize(400, 300);
        pane.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pane));
        pane.setScope("t.dut");
        pane.askNow();
        QCOMPARE(regions.count(), 0); // no simulator
        pane.setLiveObjects(true);
        pane.askNow();
        QCOMPARE(regions.count(), 1);
        QCOMPARE(regions.at(0).at(0).toString(), QString("/dut/"));
        pane.askNow();
        QCOMPARE(regions.count(), 1); // not twice
        using K = SimObject::Kind;
        pane.setRegionObjects("/dut/", {object("/dut/b", K::Signal, "UNSIGNED", "\"00000001\""),
                                        object("/dut/a", K::Signal, "BIT", "'0'"),
                                        object("/dut/width", K::Generic, "INTEGER", "10"),
                                        object("/dut/lim", K::Constant, "INTEGER", "9"),
                                        object("/dut/reg/n", K::Variable, "INTEGER", nullptr)});
        QCOMPARE(pane.valueOf("/dut/b"), QString("\"00000001\""));
        QCOMPARE(pane.valueOf("/dut/reg/n"), QString("(not available)"));
        QVERIFY(pane.changedObjects().isEmpty());

        // a run: nothing is asked for before it is over, then only the values
        pane.setPaused(true);
        pane.valuesOutdated();
        pane.askNow();
        QCOMPARE(values.count(), 0);
        pane.setPaused(false);
        pane.askNow();
        QCOMPARE(values.count(), 1);
        QCOMPARE(regions.count(), 1);
        QVERIFY(pane.setRegionValues("/dut/", {"\"00000010\"", "'0'", "10", "9", std::nullopt}));
        QCOMPARE(pane.changedObjects(), QStringList{"/dut/b"});
        QVERIFY(!pane.setRegionValues("/dut/", {"1"})); // does not fit: the objects are asked for again
        pane.askNow();
        QCOMPARE(regions.count(), 2);

        // hidden: nothing is asked for
        pane.hide();
        pane.valuesOutdated();
        QCOMPARE(values.count(), 1);
    }

    void objectsFilterSortAndColumns() {
        const auto st = makeStore();
        ObjectsPane pane;
        pane.setStore(st.get());
        pane.setLiveObjects(true);
        pane.setScope("t.dut");
        pane.resize(400, 300);
        pane.show();
        pane.askNow();
        using K = SimObject::Kind;
        pane.setRegionObjects("/dut/", {object("/dut/b", K::Signal, "UNSIGNED", "\"00000001\""),
                                        object("/dut/a", K::Signal, "BIT", "'0'"),
                                        object("/dut/width", K::Generic, "INTEGER", "10"),
                                        object("/dut/lim", K::Constant, "INTEGER", "9")});
        QCOMPARE(names(pane), (QStringList{"b", "a", "width", "lim"}));
        pane.setKindFilter(ObjectsPane::kGenerics | ObjectsPane::kConstants);
        QCOMPARE(names(pane), (QStringList{"width", "lim"}));
        pane.setFilter("w*");
        QCOMPARE(names(pane), (QStringList{"width"}));
        pane.setFilter({});
        pane.sortBy(ObjectsPane::kValueColumn, Qt::AscendingOrder);
        QCOMPARE(names(pane), (QStringList{"lim", "width"})); // 9 before 10
        pane.setKindFilter(ObjectsPane::kAllKinds);
        pane.sortBy(ObjectsPane::kNameColumn, Qt::DescendingOrder);
        QCOMPARE(names(pane), (QStringList{"width", "lim", "b", "a"}));
        pane.setColumnShown(ObjectsPane::kTypeColumn, false);
        pane.setRadix(Radix::Hex);
        QCOMPARE(pane.valueOf("/dut/b"), QString("01"));

        ObjectsPane other;
        other.setLiveObjects(true);
        other.applyViewSettings(pane.viewSettings());
        QVERIFY(!other.columnShown(ObjectsPane::kTypeColumn));
        QCOMPARE(other.radix(), Radix::Hex);
        QCOMPARE(other.viewSettings(), pane.viewSettings());
        pane.sortBy(-1, Qt::AscendingOrder);
        QCOMPARE(names(pane), (QStringList{"b", "a", "width", "lim"}));
    }

    void namesStayReadableInANarrowPane() {
        ObjectsPane pane;
        pane.setLiveObjects(true);
        const auto store = makeStore();
        pane.setStore(store.get());
        pane.show();
        const auto name = [&] { return pane.tree()->columnWidth(0); };
        const auto others = [&] {
            int w = 0;
            for (int c = 1; c < pane.tree()->columnCount(); ++c)
                w += pane.tree()->columnWidth(c);
            return w;
        };
        // The window can not be made narrow for certain (its least width depends on the font), a column can
        // be made wide.
        pane.resize(500, 300);
        pane.tree()->setColumnWidth(3, 2000);
        QCOMPARE(name(), 160);
        // With room to spare the names take what is left, also after the window changed its size.
        pane.tree()->setColumnWidth(3, 90);
        for (const int width : {1500, 1800}) {
            pane.resize(width, 300);
            QTRY_VERIFY(pane.tree()->viewport()->width() > width - 100);
            QCOMPARE(name() + others(), pane.tree()->viewport()->width());
            QVERIFY(name() > 160);
        }
    }

    void thousandsOfObjects() {
        const auto st = std::make_shared<WaveStore>();
        const ScopeId top = st->addScope(kRootScope, "t");
        QVector<SimObject> objects;
        QVector<std::optional<QString>> values;
        constexpr int kCount = 5000;
        for (int i = 0; i < kCount; ++i) {
            const QByteArray name = "s" + QByteArray::number(i);
            st->addSignal(top, name.toStdString(), SignalKind::Logic, 8);
            objects << object("/" + name, SimObject::Kind::Signal, "UNSIGNED", "\"00000000\"");
            values << QString("\"%1\"").arg(i % 256, 8, 2, QLatin1Char('0'));
        }
        ObjectsPane pane;
        pane.setStore(st.get());
        pane.setLiveObjects(true);
        pane.setScope("t");
        pane.resize(400, 600);
        pane.show();
        pane.askNow();
        QElapsedTimer t;
        t.start();
        pane.setRegionObjects("/", objects);
        const qint64 fill = t.restart();
        pane.valuesOutdated();
        QVERIFY(pane.setRegionValues("/", values));
        const qint64 refresh = t.restart();
        pane.setFilter("s1*");
        const qint64 filter = t.elapsed();
        qInfo("%d objects: fill %lld ms, new values %lld ms, filter %lld ms", kCount, fill, refresh, filter);
        QCOMPARE(pane.valueOf("/s7"), QString("\"00000111\""));
        QVERIFY2(refresh < 1500,
                 "refreshing the values must not be felt as a freeze"); // wide: loaded machines
    }

    // ---- Watch and Forces
    // ------------------------------------------------------------------------------------
    void watchList() {
        WatchPane pane;
        QSignalSpy wanted(&pane, &WatchPane::valuesWanted);
        QCOMPARE(pane.addPaths({"/a", "/b", "/a"}), 2);
        QCOMPARE(wanted.count(), 1);
        pane.pathEdit()->setText("dut/c");
        QVERIFY(pane.submitPath());
        QCOMPARE(pane.paths(), (QStringList{"/a", "/b", "/dut/c"}));
        QCOMPARE(pane.typesWanted(), (QVector<bool>{true, true, true}));
        WatchedValue a{QString("\"1111\""), {}, "UNSIGNED"}, bad{std::nullopt, "no such name", {}};
        pane.setValues({"/a", "/gone", "/b"}, {a, a, bad});
        QCOMPARE(pane.valueOf("/a"), QString("\"1111\""));
        QCOMPARE(pane.valueOf("/b"), QString("(not available)"));
        a.value = "\"0001\"";
        pane.setValues({"/a"}, {a});
        QCOMPARE(pane.changedPaths(), QStringList{"/a"});
        // the dock was shown again or something was added: asked again at the same time
        pane.setValues({"/a"}, {a});
        QCOMPARE(pane.changedPaths(), QStringList{"/a"});
        pane.valuesOutdated(); // the simulation went on, the value stayed
        pane.setValues({"/a"}, {a});
        QCOMPARE(pane.changedPaths(), QStringList());
        pane.tree()->topLevelItem(0)->setSelected(true);
        pane.setRadixOfSelected(Radix::Unsigned);
        QCOMPARE(pane.valueOf("/a"), QString("1"));
        WatchPane again;
        again.load(pane.serialize());
        QCOMPARE(again.serialize(), pane.serialize());
        pane.removeSelected();
        QCOMPARE(pane.count(), 2);
    }

    void forcesList() {
        ForcesPane pane;
        QSignalSpy release(&pane, &ForcesPane::releaseRequested);
        ForceInfo f;
        f.name = "/en";
        f.value = "'1'";
        pane.setForces({f});
        pane.tree()->topLevelItem(0)->setSelected(true);
        pane.setBlocked("a run is going");
        for (const QPushButton* b : pane.findChildren<QPushButton*>())
            QVERIFY(!b->isEnabled());
        pane.setBlocked({});
        pane.releaseSelected();
        QCOMPARE(release.count(), 1);
        QCOMPARE(release.at(0).at(0).toStringList(), QStringList{"/en"});
    }
};

QTEST_MAIN(TestLiveObjects)
#include "test_live_objects.moc"
