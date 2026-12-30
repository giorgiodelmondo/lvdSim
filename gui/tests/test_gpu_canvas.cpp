// SPDX-License-Identifier: GPL-3.0-or-later
// The wave widget with its GPU canvas in a real window. Needs a platform with a GPU API (Mesa's software
// renderer under Xvfb is enough): on the offscreen platform every test is skipped.
#include "rhi/rhi_wave_canvas.hpp"
#include "wave/render_policy.hpp"
#include "wave/wave_widget.hpp"

#include <QtTest>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

std::shared_ptr<WaveStore> makeStore() {
    auto st = std::make_shared<WaveStore>();
    const ScopeId top = st->addScope(kRootScope, "top");
    const SignalId clk = st->addSignal(top, "clk", SignalKind::Logic, 1);
    const SignalId cnt = st->addSignal(top, "cnt", SignalKind::Logic, 8);
    const SignalId volt = st->addSignal(top, "volt", SignalKind::Real, 64);
    for (Time t = 0; t <= 1000; t += 50) {
        st->mutableSignal(clk).appendLogic(t, (t / 50) % 2 ? "1" : "0");
        st->mutableSignal(volt).appendReal(t, static_cast<double>(t) / 100.0);
    }
    st->mutableSignal(cnt).appendLogic(0, "00000000");
    st->mutableSignal(cnt).appendLogic(300, "10100101");
    st->mutableSignal(cnt).appendLogic(700, "1111XXXX");
    st->extendTimeRange(0);
    st->extendTimeRange(1000);
    return st;
}

DisplayModel makeModel(int copies = 1) {
    DisplayModel m;
    for (int i = 0; i < copies; ++i) {
        m.root().children.push_back(DisplayModel::makeSignal("top.clk"));
        m.root().children.push_back(DisplayModel::makeSignal("top.cnt", Radix::Hex));
        m.root().children.push_back(DisplayModel::makeSignal("top.volt"));
    }
    return m;
}

/// Pixels of the wave area whose colours differ clearly between two pictures, in thousandths.
int differencePerMille(const QImage& a, const QImage& b, const QRect& area) {
    long different = 0, total = 0;
    const qreal f = a.devicePixelRatio();
    const QRect r(static_cast<int>(area.x() * f), static_cast<int>(area.y() * f),
                  static_cast<int>(area.width() * f), static_cast<int>(area.height() * f));
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
            ++total;
            if (qAbs(qRed(p) - qRed(q)) > 40 || qAbs(qGreen(p) - qGreen(q)) > 40 ||
                qAbs(qBlue(p) - qBlue(q)) > 40)
                ++different;
        }
    return total == 0 ? 1000 : static_cast<int>(different * 1000 / total);
}

} // namespace

class TestGpuCanvas : public QObject {
    Q_OBJECT

    const bool noApi_ = qgetenv("QT_XCB_GL_INTEGRATION") == "none";

    static std::unique_ptr<WaveWidget> make(int copies = 1) {
        auto w = std::make_unique<WaveWidget>();
        w->resize(900, 320);
        w->setDisplayModel(makeModel(copies));
        w->setStore(makeStore());
        w->setView(0.0, 1.5);
        w->setRenderBackend(WaveWidget::Backend::Gpu);
        w->show();
        return w;
    }
    static bool ready(WaveWidget& w) {
        return QTest::qWaitFor([&] { return w.gpuCanvas() != nullptr && w.gpuCanvas()->isReady(); }, 5000);
    }
    static QRect waveArea(const WaveWidget& w) {
        return {w.waveLeft() + 1, w.rowsTop(), w.waveWidth() - 2, w.rowsBottom() - w.rowsTop()};
    }

public:
    // Tiles are drawn at logical resolution, so the pictures are the same only without screen scaling.
    static void initMain() { qputenv("QT_ENABLE_HIGHDPI_SCALING", "0"); }

private slots:
    // With QT_XCB_GL_INTEGRATION=none there is a window but no GPU API: the widget must draw with QPainter.
    void withoutAnApiTheWidgetFallsBack() {
        if (!noApi_)
            QSKIP("this platform has a GPU API");
        auto w = make();
        QTRY_COMPARE_WITH_TIMEOUT(w->renderBackend(), WaveWidget::Backend::Cpu, 6000);
        QVERIFY(!w->fallbackReason().isEmpty());
        QCOMPARE(w->requestedBackend(), WaveWidget::Backend::Gpu);
        QVERIFY(!w->gpuCanvas()->isVisible());
    }

    void init() {
        if (noApi_ && QTest::currentTestFunction() != QByteArray("withoutAnApiTheWidgetFallsBack"))
            QSKIP("no GPU API");
    }

    void initTestCase() {
        const QString platform = QGuiApplication::platformName();
        if (platformHasNoGpu(platform))
            QSKIP(qPrintable("no GPU API on platform " + platform));
    }

    void theCanvasDrawsTheSamePictureAsQPainter() {
        auto w = make();
        QVERIFY(ready(*w));
        QCOMPARE(w->renderBackend(), WaveWidget::Backend::Gpu);
        QVERIFY(!w->gpuCanvas()->backendName().isEmpty());
        QVERIFY(w->fallbackReason().isEmpty());
        w->addCursor(400);
        const QImage gpu = w->snapshot();
        w->setRenderBackend(WaveWidget::Backend::Cpu);
        QVERIFY(!w->gpuCanvas()->isVisible());
        const QImage cpu = w->snapshot();
        QCOMPARE(gpu.size(), cpu.size());
        const int d = differencePerMille(gpu, cpu, waveArea(*w));
        QVERIFY2(d <= 10, qPrintable(QString("%1 per mille of the pixels differ").arg(d)));
    }

    void switchingBackAndForthKeepsTheCanvas() {
        auto w = make();
        QVERIFY(ready(*w));
        const RhiWaveCanvas* first = w->gpuCanvas();
        QSignalSpy spy(w.get(), &WaveWidget::renderBackendChanged);
        w->setRenderBackend(WaveWidget::Backend::Cpu);
        w->setRenderBackend(WaveWidget::Backend::Gpu);
        QCOMPARE(spy.size(), 2);
        QCOMPARE(w->gpuCanvas(), first);
        QVERIFY(first->isVisible());
    }

    void newDataReachesTheGpu() {
        auto w = make();
        QVERIFY(ready(*w));
        w->setView(0.0, 4.0);
        const QImage before = w->snapshot();
        auto st = const_cast<WaveStore*>(w->store());
        for (Time t = 1010; t <= 1300; t += 10)
            st->mutableSignal(st->findSignal("top.clk")).appendLogic(t, (t / 10) % 2 ? "1" : "0");
        st->extendTimeRange(1300);
        w->dataChanged();
        const QImage after = w->snapshot();
        QVERIFY(differencePerMille(before, after, waveArea(*w)) > 5);
    }

    void aSmallerWindowAndScrollingAreFollowed() {
        auto w = make(8);
        QVERIFY(ready(*w));
        w->resize(600, 200);
        QTRY_COMPARE(w->gpuCanvas()->width(), w->waveWidth());
        w->setView(200.0, 0.7);
        const QImage gpu = w->snapshot();
        w->setRenderBackend(WaveWidget::Backend::Cpu);
        const QImage cpu = w->snapshot();
        const int d = differencePerMille(gpu, cpu, waveArea(*w));
        QVERIFY2(d <= 30, // the edges of text and lines: a small picture has more of them
                 qPrintable(QString("%1 per mille of the pixels differ").arg(d)));
    }
};

QTEST_MAIN(TestGpuCanvas)
#include "test_gpu_canvas.moc"
