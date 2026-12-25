// SPDX-License-Identifier: GPL-3.0-or-later
// The wave window as a picture: the same as the window, light colours, PDF, ranges and rows, the dialog.
#include "wave/wave_export.hpp"
#include "wave/wave_widget.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QtTest>

using namespace lvd::gui;
using namespace lvd::wave;
using Range = WaveExportOptions::Range;

namespace {

std::shared_ptr<WaveStore> makeStore() {
    auto st = std::make_shared<WaveStore>();
    const ScopeId tb = st->addScope(kRootScope, "tb");
    const SignalId clk = st->addSignal(tb, "clk", SignalKind::Logic, 1);
    const SignalId cnt = st->addSignal(tb, "cnt", SignalKind::Logic, 8);
    const SignalId v = st->addSignal(tb, "v", SignalKind::Real, 64);
    for (Time t = 0; t <= 2000; t += 50) {
        st->mutableSignal(clk).appendLogic(t, (t / 50) % 2 ? "1" : "0");
        st->mutableSignal(v).appendReal(t, std::sin(static_cast<double>(t) / 200.0));
    }
    st->mutableSignal(cnt).appendLogic(0, "UUUUUUUU");
    st->mutableSignal(cnt).appendLogic(300, "10100101");
    st->mutableSignal(cnt).appendLogic(1200, "00001111");
    st->extendTimeRange(0);
    st->extendTimeRange(2000);
    return st;
}

std::unique_ptr<WaveWidget> make(int copies = 1) {
    auto w = std::make_unique<WaveWidget>();
    w->resize(1000, 400);
    DisplayModel m;
    for (int i = 0; i < copies; ++i) {
        m.root().children.push_back(DisplayModel::makeSignal("tb.clk"));
        m.root().children.push_back(DisplayModel::makeSignal("tb.cnt", Radix::Hex));
        DisplayItem v = DisplayModel::makeSignal("tb.v");
        v.analog.enabled = true;
        v.analog.interpolation = Interpolation::Linear;
        v.color = 0xffff40; // bright yellow
        m.root().children.push_back(v);
    }
    w->setDisplayModel(std::move(m));
    w->setStore(makeStore());
    w->addExpression("odd", "tb.cnt(0)");
    w->clearSelection();
    w->addCursor(300.0);
    w->addCursor(1200.0);
    return w;
}

WaveExportOptions asWindow(const WaveWidget& w) {
    WaveExportOptions o;
    o.light = false;
    o.scale = 1;
    o.width = w.waveLeft() + w.waveWidth();
    return o;
}

QByteArray contents(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

class TestWaveExport : public QObject {
    Q_OBJECT
private slots:
    void theDarkPictureIsTheWindow() {
        auto w = make();
        w->setView(130.0, 1.7);
        const WaveExportOptions o = asWindow(*w);
        const QImage window = w->grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QImage picture = w->exportImage(o);
        QCOMPARE(picture.width(), o.width);
        const int rows = w->rowTop(w->rowCount() - 1) + 22;
        QCOMPARE(picture.height(), rows);
        int different = 0;
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < o.width; ++x)
                different += window.pixel(x, y) != picture.pixel(x, y);
        QCOMPARE(different, 0);
    }

    void noGapBetweenTiles() {
        // A signal that never changes, at offsets where every tile starts on half a pixel.
        auto st = std::make_shared<WaveStore>();
        const SignalId hi = st->addSignal(st->addScope(kRootScope, "tb"), "hi", SignalKind::Logic, 1);
        st->mutableSignal(hi).appendLogic(0, "1");
        st->extendTimeRange(0);
        st->extendTimeRange(100000000);
        WaveWidget w;
        w.resize(1700, 200);
        DisplayModel m;
        m.root().children.push_back(DisplayModel::makeSignal("tb.hi"));
        w.setDisplayModel(std::move(m));
        w.setStore(st);
        const QRgb high = Palette().high.rgb();
        for (int i = 1; i < 60; ++i) {
            const double tpp = 747.0 + i / 7.0;
            w.setView((267.5 + 100 * i) * tpp, tpp);
            const QImage img = w.grab().toImage();
            for (int x = w.waveLeft() + 1; x < w.waveLeft() + w.waveWidth(); ++x) {
                bool drawn = false;
                for (int y = w.rowTop(0); y < w.rowTop(0) + 22; ++y)
                    drawn = drawn || img.pixel(x, y) == high;
                QVERIFY2(drawn, qPrintable(QString("column %1, zoom %2").arg(x).arg(i)));
            }
            const GpuFrame f = w.buildGpuFrame(QSize(w.waveWidth(), 100));
            for (std::size_t t = 1; t < f.tiles.size(); ++t)
                QCOMPARE(f.tiles[t].x - f.tiles[t - 1].x, 256.0f);
        }
    }

    void lightColoursAreReadable() {
        auto w = make();
        WaveExportOptions o;
        const QImage img = w->exportImage(o);
        QCOMPARE(img.width(), 2 * o.width);
        // Mostly white, and nothing in the wave area that is coloured and bright.
        qint64 white = 0, bright = 0;
        for (int y = img.height() / 2; y < img.height(); ++y)
            for (int x = 2 * w->waveLeft() + 4; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                white += c == QColor(Qt::white);
                bright += c.saturation() > 150 && c.lightness() > 150;
            }
        QVERIFY(white > img.width() * img.height() / 8);
        QCOMPARE(bright, 0);
        QCOMPARE(Palette().readable(Qt::yellow), QColor(Qt::yellow));
        QVERIFY(Palette::light().readable(Qt::yellow).lightness() < 110);
        QCOMPARE(Palette::light().readable(QColor(0x00, 0x20, 0x60)), QColor(0x00, 0x20, 0x60));
    }

    void rowsAndRanges() {
        auto w = make(30);
        WaveExportOptions o = asWindow(*w);
        const int visible = w->exportImage(o).height();
        QVERIFY(visible < 500);
        o.allRows = true;
        QCOMPARE(w->exportImage(o).height(), w->rowsTop() + w->contentHeight());
        // Scrolled: the picture starts with the first row in view, whole.
        o.allRows = false;
        w->verticalScrollBar()->setValue(30); // in the second row
        const QImage scrolled = w->exportImage(o);
        w->verticalScrollBar()->setValue(22);
        QCOMPARE(w->grab().toImage().convertToFormat(QImage::Format_RGB32).copy(0, 0, o.width, 300),
                 scrolled.copy(0, 0, o.width, 300));

        QString error;
        o.range = Range::FromTo;
        o.from = o.to = 5;
        QVERIFY(w->exportImage(o, &error).isNull());
        QVERIFY(!error.isEmpty());
        for (const Range r : {Range::Whole, Range::Cursors})
            for (const bool zoomed : {false, true}) { // the zoom of the window does not matter
                w->zoomFull();
                o.range = r;
                const QImage before = w->exportImage(o);
                if (zoomed)
                    w->setViewRange(700, 710);
                QVERIFY(!before.isNull());
                QCOMPARE(w->exportImage(o), before);
            }
    }

    void whatCannotBeDone() {
        QString error;
        WaveWidget empty;
        QVERIFY(empty.exportImage({}, &error).isNull());
        QVERIFY(!error.isEmpty());
        empty.setStore(makeStore());
        QVERIFY(!empty.exportPicture("x.png", {}).isEmpty()); // no rows
        auto w = make(300);
        WaveExportOptions o;
        o.allRows = true;
        o.width = 10000;
        o.scale = 8;
        QVERIFY(w->exportImage(o, &error).isNull());
        QVERIFY(error.contains("too large"));
        QVERIFY(w->exportPicture("x.svg", {}).contains(".pdf"));
        QTemporaryDir dir;
        QVERIFY(!w->exportPicture(dir.filePath("no/such/folder/x.pdf"), {}).isEmpty());
        QVERIFY(!w->exportPicture(dir.filePath("no/such/folder/x.png"), {}).isEmpty());
        o.range = Range::Cursors;
        w->removeCursor(0);
        w->removeCursor(0);
        QVERIFY(w->exportImage(o, &error).isNull());
        QVERIFY(error.contains("cursors"));
    }

    void pdfAndPngFiles() {
        QTemporaryDir dir;
        auto w = make();
        QCOMPARE(w->exportPicture(dir.filePath("a.png"), {}), QString());
        QVERIFY(!QImage(dir.filePath("a.png")).isNull());
        QCOMPARE(w->exportPicture(dir.filePath("a.PDF"), {}), QString());
        const QByteArray pdf = contents(dir.filePath("a.PDF"));
        QVERIFY(pdf.startsWith("%PDF"));
        QVERIFY(!pdf.contains("/Subtype /Image")); // shapes and text only
        WaveExportOptions all;
        all.allRows = true;
        auto tall = make(300); // higher than a page can be
        QCOMPARE(tall->exportPicture(dir.filePath("tall.pdf"), all), QString());
    }

    void theDialog() {
        QTemporaryDir dir;
        auto w = make();
        w->setExportDialogRunner([&](QDialog& d) {
            auto& e = static_cast<WaveExportDialog&>(d);
            auto* range = d.findChild<QComboBox*>("rangeCombo");
            auto* from = d.findChild<QLineEdit*>("fromEdit");
            auto* ok = d.findChild<QDialogButtonBox*>("buttonBox")->button(QDialogButtonBox::Ok);
            if (range->count() != 4 || from->isEnabled() || !ok->isEnabled())
                return false;
            range->setCurrentIndex(3);
            from->setText("nonsense");
            if (ok->isEnabled() || e.isValid())
                return false;
            from->setText("100 ps");
            d.findChild<QLineEdit*>("toEdit")->setText("1 ns");
            if (!ok->isEnabled() || e.options().from != 100.0 || e.options().to != 1000.0)
                return false;
            e.setFile(dir.filePath("chosen.png"));
            return true;
        });
        w->replaceStore([] {
            auto st = makeStore();
            st->setTimescaleExponent(-12);
            return st;
        }());
        w->addCursor(300.0);
        QVERIFY(w->showExportDialog());
        QVERIFY(!QImage(dir.filePath("chosen.png")).isNull());
        w->clearWave();
        QVERIFY(!w->showExportDialog());
        QVERIFY(!w->lastEditError().isEmpty());
    }
};

QTEST_MAIN(TestWaveExport)
#include "test_wave_export.moc"
