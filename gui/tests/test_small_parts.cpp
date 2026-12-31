// SPDX-License-Identifier: GPL-3.0-or-later
// The parts below the panes at their limits: replies that are cut or lack a member, a simulator session that
// is asked at the wrong moment, wrong times and values of forces, values in other radices, files that are
// replaced where that is hard, and panes without data.
#include "app/breakpoint_pane.hpp"
#include "app/coverage_pane.hpp"
#include "app/declaration_locator.hpp"
#include "app/file_writer.hpp"
#include "app/force_commands.hpp"
#include "app/force_dialogs.hpp"
#include "app/unit_finder.hpp"
#include "app/vhdl_highlighter.hpp"
#include "app/watch_pane.hpp"
#include "nvc_test_design.hpp"
#include "sim/nvc_session.hpp"
#include "sim/parsers/json_replies.hpp"
#include "sim/parsers/memory_replies.hpp"
#include "sim/parsers/object_replies.hpp"
#include "sim/value_text.hpp"

#include <QComboBox>
#include <QFile>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolTip>
#include <QTreeWidget>
#include <QtTest>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using lvd::wave::Radix;
namespace cov = lvd::tools::cov;

namespace {

QByteArray contents(const QString& name) {
    QFile f(name);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(cannot be read)");
}

void put(const QString& name, const QByteArray& text) {
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}

} // namespace

class TestSmallParts : public QObject {
    Q_OBJECT
private slots:
    void repliesThatAreCut() {
        const QString cut = "{\"v\":1,\"breakpoints\":[{\"id\":";
        QVERIFY(!parseBreakpointList(cut).ok());
        QVERIFY(!parseLineBreakpointList(cut).ok());
        QVERIFY(!parseLineBreakpointAdded(cut).ok());
        QVERIFY(!parseBreakpointAdded(cut).ok());
        QVERIFY(!parseDescribeReply(cut).ok());
        QVERIFY(!parseDeleted(cut).ok());
        QVERIFY(!parseStopReply(cut).ok());
        QVERIFY(!parseStackReply(cut).ok());
        QVERIFY(!parseLocalsReply(cut).ok());
        QVERIFY(!parseShellFeatures(cut).ok());
        QVERIFY(!parseNamedValues(cut).ok());
        QVERIFY(!parseForcesReply(cut).ok());
        QVERIFY(!parseWhenList(cut).ok());
        QVERIFY(!parseWhenAdded(cut).ok());
        QVERIFY(!quietError(cut).has_value()); // no reply at all is not the error of a command
        QVERIFY(!parseMemoryList("[]", {}).ok());
        QVERIFY(!parseMemoryWords("{\"v\":1}", 8).ok());
    }

    void repliesWithoutAMember() {
        const auto why = [](const auto& r) {
            return QString::fromStdString(r.ok() ? "accepted" : r.error());
        };
        QCOMPARE(why(parseProcessesReply(R"({"v":1,"processes":[{"path":"/t/p"}]})")),
                 QString("process without \"name\""));
        QCOMPARE(why(parseObjectsReply(R"({"v":1,"objects":[{"name":"a"}]})")),
                 QString("object without \"path\""));
        QCOMPARE(why(parseForcesReply(R"({"v":1,"forces":[{"value":"1"}]})")),
                 QString("force without \"name\""));
        QCOMPARE(why(parseWhenList(R"({"v":1,"whens":[{"id":1}]})")),
                 QString("condition without \"id\" or \"condition\""));
        // a kind of object that is not known yet
        const auto r = parseObjectsReply(R"({"v":1,"objects":[{"name":"a","path":"/t/a","kind":"event"}]})");
        QVERIFY(r.ok());
        QCOMPARE(r.value().first().kind, SimObject::Kind::Other);
        QCOMPARE(simObjectKindName(SimObject::Kind::Other), QString("object"));
    }

    void whatIsAMemory() {
        SimObject o;
        o.kind = SimObject::Kind::Signal;
        o.type = "STD_LOGIC_VECTOR";
        o.ranges = QStringList{"7 downto 0"};
        QVERIFY(!mayBeMemory(o));
        o.type = "MEM_T";
        QVERIFY(mayBeMemory(o));
        o.type = "logic [7:0] m [0:3]";
        o.ranges = QStringList{"0:3", "7:0"};
        QVERIFY(mayBeMemory(o));
        o.type = "logic [7:0]"; // the type says less than the ranges
        QVERIFY(!mayBeMemory(o));
        o.kind = SimObject::Kind::Constant;
        QVERIFY(!mayBeMemory(o));

        // what cannot be shown as rows of words is left out, the others stay
        const auto entry = [](const char* path, const char* ranges, int width, const char* more) {
            return QStringLiteral(R"({"object":{"path":"%1","ranges":[%2],"width":%3,"type":"T"},%4})")
                .arg(QLatin1String(path), QLatin1String(ranges))
                .arg(width)
                .arg(QLatin1String(more));
        };
        const QStringList entries = {
            entry("/t/good", R"("0 to 3","7 downto 0")", 32, R"("depth":1)"),
            entry("/t/range", R"("red to blue")", 32, R"("depth":1)"),
            entry("/t/far", R"("0 to 99999999999")", 32, R"("depth":1)"),
            entry("/t/bits", R"("0 to 31")", 32, R"("depth":1)"),
            entry("/t/none", "", 32, R"("depth":1)"),
            entry("/t/many", R"("0 to 9999999","0 to 3")", 32, R"("depth":2,"integer":true)"),
        };
        const auto r = parseMemoryList("{\"v\":1,\"memories\":[" + entries.join(',') + "]}", {"t"});
        QVERIFY(r.ok());
        QCOMPARE(r.value().size(), 1);
        QCOMPARE(r.value().first().shellPath, QString("/t/good"));
        QCOMPARE(int(r.value().first().width), 8);
    }

    void forcesThatAreRefused() {
        const auto force = [](ForceSpec s) { return forceCommand(s).error; };
        QVERIFY(force({" ", "1", false, {}, {}}).contains("path of a signal"));
        QVERIFY(force({"/a", " ", false, {}, {}}).contains("Enter a value"));
        QVERIFY(force({"/a", "1", false, {}, "soon"}).contains("cancel after is a time"));
        QVERIFY(force({"/a", "1", false, "5 ns", "3 ns"}).contains("before it starts"));
        ClockSpec c;
        const auto clock = [&] { return clockCommand(c).error; };
        QVERIFY(clock().contains("path of a signal"));
        c.signal = "/clk";
        QCOMPARE(clock(), QString());
        c.dutyPercent = 100;
        QVERIFY(clock().contains("duty cycle is between"));
        c.dutyPercent = 50;
        c.offset = "later";
        QVERIFY(clock().contains("The offset is a time"));
        c.offset = "5 ns";
        c.cancel = "never";
        QVERIFY(clock().contains("cancel after is a time"));
        c.cancel = "4 ns";
        QVERIFY(clock().contains("cancelled before it starts"));
        c.cancel.clear();
        c.period = "2 fs";
        c.dutyPercent = 1;
        QVERIFY(clock().contains("too short"));

        // a deposit has no delay and no end
        ForceDialog d("/a");
        auto* kind = d.findChild<QComboBox*>();
        QVERIFY(kind != nullptr);
        const auto enabled = [&] {
            int n = 0;
            for (QLineEdit* e : d.findChildren<QLineEdit*>())
                n += e->isEnabled() ? 1 : 0;
            return n;
        };
        const int before = enabled();
        kind->setCurrentIndex(1);
        QCOMPARE(enabled(), before - 2);
        kind->setCurrentIndex(0);
        QCOMPARE(enabled(), before);
        // nothing is sent while the entries are not complete
        QSignalSpy submitted(&d, &ForceDialogBase::submitted);
        QVERIFY(!d.okButton()->isEnabled());
        d.okButton()->click();
        QCOMPARE(submitted.count(), 0);
    }

    void valuesInOtherRadices() {
        QCOMPARE(valueInRadix("10", "INTEGER", Radix::Binary), QString("0b1010"));
        QCOMPARE(valueInRadix("10", "INTEGER", Radix::Octal), QString("0o12"));
        QCOMPARE(valueInRadix("10", "INTEGER", Radix::Hex), QString("0xA"));
        QCOMPARE(valueInRadix("10", "INTEGER", Radix::Unsigned), QString("10"));
        QCOMPARE(valueInRadix("-10", "INTEGER", Radix::Hex), QString("-10"));
        QCOMPARE(valueInRadix("1010", "logic [3:0]", Radix::Binary), QString("1010"));
        QCOMPARE(valueInRadix("1010", "logic [3:0]", Radix::Hex), QString("A"));
        // ten as a decimal number, not two bits: an int has 32 of them
        QCOMPARE(valueInRadix("10", "int", Radix::Hex), QString("0xA"));
        QCOMPARE(valueInRadix("(\"1010\", x)", "T", Radix::Hex), QString("(A, x)"));
        QCOMPARE(valueInRadix("(\"1010\", x)", "T", Radix::Binary), QString("(\"1010\", x)"));
    }

    void namesInTheSource() {
        bool block = false;
        for (const char* line : {"signal \\end if\\ : bit;", "signal \\not ended : bit;"}) {
            const auto spans = tokenizeVhdlLine(line, block);
            int keywords = 0;
            for (const VhdlSpan& s : spans)
                keywords += s.kind == VhdlToken::Keyword ? 1 : 0;
            QCOMPARE(keywords, 1); // "signal"; the words of an extended identifier are none
        }
    }

    void filesInPlacesThatAreHard() {
        QTemporaryDir dir;
        const QString file = dir.filePath("a.txt");
        QCOMPARE(replaceFile(file, "one"), QString());
        QCOMPARE(contents(file), QByteArray("one"));
        QVERIFY(!replaceFile(dir.filePath("no/such/a.txt"), "x").isEmpty());
        QDir(dir.path()).mkdir("folder");
        QVERIFY(!replaceFile(dir.filePath("folder"), "x").isEmpty());
        QVERIFY(QFileInfo(dir.filePath("folder")).isDir());
#ifndef Q_OS_WIN
        if (geteuid() == 0)
            QSKIP("root writes everywhere");
        // no new file can be made in the folder: written where it is
        QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner);
        const QString longer = replaceFile(file, "a longer text"), shorter = replaceFile(file, "b");
        QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QCOMPARE(longer, QString());
        QCOMPARE(shorter, QString());
        QCOMPARE(contents(file), QByteArray("b"));
        // the file itself is read-only: it stays
        QFile::setPermissions(file, QFile::ReadOwner);
        QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner);
        const QString why = replaceFile(file, "c");
        QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(!why.isEmpty());
        QCOMPARE(contents(file), QByteArray("b"));
#endif
    }

    void aSessionAskedAtTheWrongMoment() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare("entity t is end; architecture a of t is signal s : bit; begin\n"
                          "s <= '1' after 1 ns; end;\n"));
        NvcSession s;
        s.kill(); // nothing runs
        s.stop();
        QVERIFY(!s.interrupt().ok());
        QCOMPARE(QString::fromStdString(s.interrupt().error()), QString("no simulator is running"));
        QCOMPARE(s.send("run"), -1);

        NvcSession::Config c;
        c.nvc = d.nvc.exe;
        c.workingDir = d.dir.path();
        c.pathPrepend = QStringList{d.file("tools")};
        if (!d.nvc.dllDir.isEmpty())
            c.pathPrepend << d.nvc.dllDir;
        c.args = QStringList{"-L", d.nvc.libDir, "--work=work:work", "-e", "t", "-i"};
        const QByteArray before = qgetenv("LVDSIM_SHELL_TRACE");
        const QString trace = d.file("trace.txt");
        qputenv("LVDSIM_SHELL_TRACE", QFile::encodeName(trace));
        QDir::setCurrent(d.previousCwd); // the session has a folder of its own
        QString said;
        connect(&s, &NvcSession::output, &s, [&](const QString& t) { said += t; });
        QSignalSpy finished(&s, &NvcSession::finished);
        const bool started = s.start(c);
        before.isNull() ? qunsetenv("LVDSIM_SHELL_TRACE") : qputenv("LVDSIM_SHELL_TRACE", before);
        QVERIFY(started);
        QCOMPARE(QString::fromStdString(s.interrupt().error()), QString("the simulator is still starting"));
        QTRY_VERIFY_WITH_TIMEOUT(!s.busy(), 20000);
        s.send("puts [file tail [pwd]]; puts [string match *tools* $env(PATH)]; puts \"a\\\\b\"");
        QTRY_VERIFY_WITH_TIMEOUT(!s.busy(), 20000);
        QVERIFY2(said.contains(QFileInfo(QDir(d.dir.path()).canonicalPath()).fileName() + "\n1\n"),
                 qPrintable(said));
        // the trace has both directions, one line each, control bytes as numbers
        const QByteArray raw = contents(trace);
        QVERIFY2(raw.contains(" us >> ") && raw.contains(" us << "), raw.constData());
        QVERIFY(raw.contains("\\x0a") && raw.contains("\\x01") && raw.contains("\\\\"));

        // what nvc prints when it crashes is told as a crash; the end is told while a command runs
        QSignalSpy busy(&s, &NvcSession::busyChanged);
        said.clear();
        s.send("puts {*** Caught signal 11 (SEGV)}; flush stdout; while 1 {}");
        QTRY_VERIFY_WITH_TIMEOUT(said.contains("*** Caught"), 20000);
        const QString pid = QString::number(s.processId());
#ifdef Q_OS_WIN
        QCOMPARE(QProcess::execute("taskkill", {"/F", "/PID", pid}), 0);
#else
        QCOMPARE(QProcess::execute("kill", {"-9", pid}), 0);
#endif
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 20000);
        QVERIFY(!s.running());
        QCOMPARE(s.lastEnd().kind, SimulatorEnd::Kind::Unexpected);
        QVERIFY2(s.lastEnd().text.contains("crashed"), qPrintable(s.lastEnd().text));
        QCOMPARE(busy.last().at(0).toBool(), false);
    }

    void declarationsOfASessionThatIsOver() {
        DeclarationLocator l;
        QString error;
        const auto done = [&](const lvd::Result<DescribedObject>& r) {
            error = QString::fromStdString(r.ok() ? "found" : r.error());
        };
        l.probe(); // nobody to ask
        QCOMPARE(l.requestsSent(), 0);
        l.describe("/t/a", done);
        QCOMPARE(error, QString("no simulation"));

        struct Asked {
            std::function<void(const QString&)> ok, failed;
        };
        QVector<Asked> asked;
        l.setRequest([&](const QString&, std::function<void(const QString&)> ok,
                         std::function<void(const QString&)> failed) {
            asked.push_back({std::move(ok), std::move(failed)});
        });
        const QString good =
            R"({"v":1,"objects":[{"name":"a","path":"/t/a","kind":"signal","file":"t.vhd","line":3}]})";
        l.probe();
        l.probe(); // once is enough
        QCOMPARE(asked.size(), 1);
        l.reset(); // another session: the answer of the old one says nothing about it
        asked[0].ok(good);
        asked[0].failed("late");
        QCOMPARE(l.support(), DeclarationLocator::Support::Unknown);
        l.probe();
        asked[1].ok("nonsense");
        QCOMPARE(l.support(), DeclarationLocator::Support::No);

        l.reset();
        error.clear();
        l.describe("/t/a", done);
        asked.last().ok("{\"v\":1,\"other\":0}");
        QVERIFY2(!error.isEmpty() && error != "found", qPrintable(error));
        QVERIFY(!l.isCached("/t/a"));
        l.describe("/t/a", done);
        asked.last().ok(good);
        QCOMPARE(error, QString("found"));
        // the answer to a question of before the reset is not kept
        l.describe("/t/b", done);
        l.reset();
        asked.last().failed("gone");
        asked.last().ok(good);
        QCOMPARE(l.cachedCount(), 0);
    }

    void unitsOfUnknownLibraries() {
        UnitFinder f;
        int answers = 0;
        f.unitKinds("nowhere", [&](const auto& kinds) { answers += kinds.empty() ? 1 : 100; });
        f.findSource("nowhere", "u", [&](const UnitSource& s) { answers += s.known() ? 100 : 1; });
        f.findGenerics("nowhere", "u", [&](const UnitGenerics& g) { answers += g.file.isEmpty() ? 1 : 100; });
        QVERIFY(f.waitForIdle());
        QCOMPARE(answers, 3);
        // compiled into another library: not the unit that is asked for
        QTemporaryDir dir;
        put(dir.filePath("u.vhd"), "entity u is end;\n");
        lvd::tools::CompileChoices c;
        c.library = "other";
        c.files = {dir.filePath("u.vhd").toStdString()};
        f.setCompiled({c});
        f.findSource("nowhere", "u", [&](const UnitSource& s) { answers += s.known() ? 100 : 1; });
        f.findSource("OTHER", "u", [&](const UnitSource& s) { answers += s.known() ? 10 : 1000; });
        QVERIFY(f.waitForIdle());
        QCOMPARE(answers, 14);
    }

    void theWatchList() {
        WatchPane w;
        w.show();
        w.removeSelected(); // nothing is selected
        auto* path = w.findChild<QLineEdit*>();
        QVERIFY(!w.submitPath());
        path->setText("t/clk");
        QVERIFY(w.submitPath());
        QCOMPARE(w.paths(), QStringList{"/t/clk"});
        path->setText("/t/clk");
        QVERIFY(!w.submitPath());
        QCOMPARE(QToolTip::text(), QString("/t/clk is in the list"));
        QCOMPARE(path->text(), QString("/t/clk")); // to be corrected
        // entries of a settings file that somebody edited
        w.load({"hex|/t/a", "/t/no radix", "colour|/t/b", "hex|", "hex|/t/a"});
        QCOMPARE(w.paths(), QStringList{"/t/a"});
    }

    void breakpointsInTheList() {
        BreakpointPane p;
        p.show();
        p.requestPropertiesOfSelected(); // nothing is selected
        QCOMPARE(p.selectedId(), 0);
    }

    void coverageWithoutADatabase() {
        CoveragePane p;
        p.setFilter("x");
        QVERIFY(!p.selectInstance("/t"));
        QVERIFY(p.visibleInstancePaths().isEmpty());
        QVERIFY(p.lineMarks().isEmpty());
        QVERIFY(!CoveragePane::kindName(cov::Kind::Functional, 1).isEmpty());
        QVERIFY(CoveragePane::kindName(cov::Kind::Functional, 1) !=
                CoveragePane::kindName(cov::Kind::Functional, 2));
        cov::ParseResult r =
            cov::parseExport(R"({"v":1,"mask":4,"files":["a.vhd"],"scopes":[{"name":"WORK","parent":-1},)"
                             R"({"name":"TOP","parent":0,"block":"TOP-A","file":0,"line":1},)"
                             R"({"name":"V","parent":1,"file":0,"line":2}],"bins":[)"
                             R"({"scope":2,"kind":"toggle","hier":"WORK.TOP.V(0).BIN_0_TO_1","hits":1},)"
                             R"({"scope":2,"kind":"toggle","hier":"WORK.TOP.V(0).BIN_1_TO_0","hits":1},)"
                             R"({"scope":2,"kind":"toggle","hier":"WORK.TOP.V(1).BIN_0_TO_1","hits":1},)"
                             R"({"scope":2,"kind":"toggle","hier":"WORK.TOP.V(1).BIN_1_TO_0","hits":0}]})");
        QVERIFY(r.ok());
        p.resize(700, 400);
        p.show();
        p.setDatabase(std::make_shared<const cov::Database>(std::move(r.db)), "r.ncdb");
        QVERIFY(!p.selectInstance("/nobody"));
        p.setFilter({}); // set before there was a database, it hides what does not have it
        QVERIFY(p.selectInstance("/top"));
        const auto rows = [&] {
            int n = 0;
            for (QTreeWidgetItemIterator it(p.details()); *it; ++it)
                ++n;
            return n;
        };
        const int all = rows();
        p.setUncoveredOnly(true);
        QVERIFY(rows() < all); // bit 0 went both ways
        QVERIFY(!p.grab().isNull());
        p.setDatabase(nullptr, {});
        QVERIFY(p.database() == nullptr);
        QCOMPARE(p.hierarchy()->topLevelItemCount(), 0);
        QCOMPARE(p.details()->topLevelItemCount(), 0);
    }
};

QTEST_MAIN(TestSmallParts)
#include "test_small_parts.moc"
