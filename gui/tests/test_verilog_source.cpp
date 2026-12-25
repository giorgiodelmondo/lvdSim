// SPDX-License-Identifier: GPL-3.0-or-later
// Verilog and SystemVerilog colours of the Source dock.
#include "app/source_pane.hpp"
#include "app/verilog_tokens.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QtTest>

using namespace lvd::gui;

namespace {

/// "K:module T:wire N:8'hFF ..." of one line.
QString spansOf(const QString& line, bool* block = nullptr) {
    static const char* const names[] = {"K", "T", "C", "S", "CH", "N", "A"};
    bool own = false;
    QStringList out;
    for (const VhdlSpan& s : tokenizeVerilogLine(line, block != nullptr ? *block : own))
        out << QString("%1:%2").arg(names[static_cast<int>(s.kind)], line.mid(s.start, s.length));
    return out.join('|');
}

QColor colourAt(const SourcePane& p, int line, const QString& word) {
    const QTextBlock b = p.view()->document()->findBlockByNumber(line - 1);
    const auto at = b.text().indexOf(word);
    for (const auto& r : b.layout()->formats())
        if (r.start == at && r.length == word.size())
            return r.format.foreground().color();
    return {};
}

} // namespace

class TestVerilogSource : public QObject {
    Q_OBJECT
private slots:
    void lines_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("expected");
        auto row = [](const char* name, const char* line, const char* expected) {
            QTest::newRow(name) << QString(line) << QString(expected);
        };
        row("declaration", "module m(input wire [7:0] d);", "K:module|K:input|T:wire|N:7|N:0");
        row("systemverilog", "always_ff @(posedge clk) q <= d;", "K:always_ff|K:posedge");
        row("types", "logic a; int unsigned b;", "T:logic|T:int|T:unsigned");
        row("case matters", "Module BEGIN Wire", "");
        row("vhdl words are names", "signal process entity architecture is", "");
        row("based numbers", "x = 8'hFF + 'd12 + 4'sb1_0z? + 12 'o7;",
            "N:8'hFF|N:'d12|N:4'sb1_0z?|N:12|N:'o7");
        row("unsized fill", "a = '0; b = '1;", "N:'0|N:'1");
        row("cast", "a = 8'(b) + int'(c);", "N:8|T:int");
        row("pattern", "a = '{0, 1};", "N:0|N:1");
        row("real and time", "#1.5e-3 #10ns", "N:1.5e-3|N:10ns");
        row("directive and task", "`timescale 1ns/1ps $display(q)", "A:`timescale|N:1ns|N:1ps|A:$display");
        row("string", "$write(\"a \\\"begin\\\" // b\", c); // end",
            "A:$write|S:\"a \\\"begin\\\" // b\"|C:// end");
        row("open string", "\"abc\\", "S:\"abc\\");
        row("escaped name", "\\begin+x  end", "K:end");
        row("dash dash is no comment", "a = b --c; begin", "K:begin");
        row("comment inside", "a /* begin */ end", "C:/* begin */|K:end");
        row("empty", "", "");
        row("quote at the end", "8'", "N:8");
    }
    void lines() {
        QFETCH(QString, line);
        QFETCH(QString, expected);
        QCOMPARE(spansOf(line), expected);
    }

    void aBlockCommentOverLines() {
        bool block = false;
        QCOMPARE(spansOf("end /* one", &block), QString("K:end|C:/* one"));
        QVERIFY(block);
        QCOMPARE(spansOf("module", &block), QString("C:module"));
        QCOMPARE(spansOf("x */ module", &block), QString("C:x */|K:module"));
        QVERIFY(!block);
    }

    void theLanguageFollowsTheFileName() {
        for (const char* n : {"a.v", "a.vh", "x/a.sv", "A.SVH"})
            QCOMPARE(sourceLanguageOf(n), SourceLanguage::Verilog);
        for (const char* n : {"a.vhd", "a.vhdl", "a.v.vhd", "v", ""})
            QCOMPARE(sourceLanguageOf(n), SourceLanguage::Vhdl);
    }

    void theSourcePaneColoursBothLanguages() {
        QTemporaryDir dir;
        auto write = [&dir](const QString& name, const QByteArray& text) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(text) == text.size();
        };
        QVERIFY(write("a.sv", "module m;\nsignal x; // c\nendmodule\n"));
        QVERIFY(write("b.vhd", "entity e is\nend; -- module\n"));
        SourcePane p;
        QVERIFY(p.openFile(dir.filePath("a.sv"), 1));
        const QColor keyword = colourAt(p, 1, "module");
        QVERIFY(keyword.isValid());
        QCOMPARE(colourAt(p, 3, "endmodule"), keyword);
        QVERIFY(!colourAt(p, 2, "signal").isValid());
        QVERIFY(p.openFile(dir.filePath("b.vhd"), 1)); // and back to VHDL
        QCOMPARE(colourAt(p, 1, "entity"), keyword);
        QVERIFY(colourAt(p, 2, "-- module").isValid());
        QVERIFY(p.openFile(dir.filePath("a.sv"), 1));
        QCOMPARE(colourAt(p, 1, "module"), keyword);
    }
};

QTEST_MAIN(TestVerilogSource)
#include "test_verilog_source.moc"
