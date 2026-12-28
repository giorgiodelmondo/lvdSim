// SPDX-License-Identifier: GPL-3.0-or-later
// Times in which a signal was not recorded (lvd::wave::Signal::gaps()): how they are drawn, the same on the
// CPU and the GPU, and what the wave, list and memory windows say about them.
#include "rhi/gpu_wave_renderer.hpp"
#include "wave/list_model.hpp"
#include "wave/memory_model.hpp"
#include "wave/painter_renderer.hpp"
#include "wave/tile_geometry.hpp"
#include "wave/wave_widget.hpp"

#include <QBuffer>
#include <QtTest>

#include <cmath>
#include <random>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

constexpr int kH = 22;

TileRequest request(const RowSource& src, double tpp, long long tile = 0, bool linear = false, int h = kH) {
    TileRequest r;
    r.source = &src;
    r.timePerPixel = tpp;
    r.tileIndex = tile;
    r.heightPx = h;
    r.style.linear = linear;
    return r;
}

QImage gpuTile(GpuOffscreen& gpu, const TileRequest& r, const Palette& pal) {
    gpu.renderer().clearCache();
    GpuFrame f;
    f.size = QSize(r.widthPx, r.heightPx);
    f.background = Qt::transparent;
    f.tileClip = QRect(QPoint(0, 0), f.size);
    GpuTileDraw t;
    t.key.revision = 1;
    t.key.heightPx = r.heightPx;
    t.heightPx = r.heightPx;
    f.tiles.push_back(t);
    f.geometryFor = [&](const GpuTileDraw&) { return buildTileGeometry(r, pal); };
    return gpu.render(f);
}

/// Largest difference of a colour channel (premultiplied, as both are painted).
int maxDifference(const QImage& a, const QImage& b) {
    if (a.size() != b.size() || a.format() != b.format())
        return 255;
    int worst = 0;
    for (int y = 0; y < a.height(); ++y) {
        const uchar *p = a.constScanLine(y), *q = b.constScanLine(y);
        for (int i = 0; i < a.width() * 4; ++i)
            worst = std::max(worst, std::abs(p[i] - q[i]));
    }
    return worst;
}

std::string bitsOf(unsigned v, unsigned width) {
    std::string s(width, '0');
    for (unsigned b = 0; b < width; ++b)
        s[width - 1 - b] = ((v >> b) & 1u) != 0 ? '1' : '0';
    return s;
}

/// A scalar, a vector and a real with the same recorded times: random changes, 40 000 units.
struct Rows {
    static constexpr Time kEnd = 40000;
    std::shared_ptr<WaveStore> st = std::make_shared<WaveStore>();
    SignalId scalar, bus, real;
    std::vector<Gap> gaps;
    std::unique_ptr<NumericIndex> busIndex, realIndex;
    std::vector<std::unique_ptr<SignalSource>> sources;

    explicit Rows(std::uint32_t seed, unsigned longest = 3000) {
        std::mt19937 rng(seed);
        const ScopeId top = st->addScope(kRootScope, "top");
        scalar = st->addSignal(top, "a", SignalKind::Logic, 1);
        bus = st->addSignal(top, "v", SignalKind::Logic, 8);
        real = st->addSignal(top, "r", SignalKind::Real, 64);
        const std::vector<Signal*> all{&st->mutableSignal(scalar), &st->mutableSignal(bus),
                                       &st->mutableSignal(real)};
        const auto put = [&](Time t) {
            all[0]->appendLogic(t, std::string(1, rng() % 12 == 0 ? "XZU"[rng() % 3] : "01"[rng() % 2]));
            all[1]->appendLogic(t, rng() % 15 == 0 ? "0000XX00" : bitsOf(rng() & 255u, 8));
            all[2]->appendReal(t, static_cast<double>(rng() % 100));
        };
        Time t = 0;
        put(0);
        while (true) {
            for (unsigned n = rng() % 12; n > 0; --n)
                put(t += 1 + rng() % (rng() % 4 == 0 ? 2000 : 60));
            const Time from = t + 1 + rng() % 200;
            const Time to = from + 1 + rng() % (rng() % 2 == 0 ? 20 : longest);
            for (Signal* s : all)
                s->stopRecording(from);
            if (to >= kEnd) {
                gaps.push_back({from, Gap::kOpen, 0});
                break;
            }
            gaps.push_back({from, to, 0});
            for (Signal* s : all)
                s->startRecording(to);
            put(t = to);
        }
        st->extendTimeRange(0);
        st->extendTimeRange(kEnd);
        busIndex = std::make_unique<NumericIndex>(NumericIndex::build(st->signal(bus)));
        realIndex = std::make_unique<NumericIndex>(NumericIndex::build(st->signal(real)));
        sources.push_back(std::make_unique<SignalSource>(st->signal(scalar), nullptr, false));
        sources.push_back(std::make_unique<SignalSource>(st->signal(bus), nullptr, false));
        sources.push_back(std::make_unique<SignalSource>(st->signal(bus), busIndex.get(), true));
        sources.push_back(std::make_unique<SignalSource>(st->signal(real), realIndex.get(), true));
    }
};

/// Is the picture of column x the one of a gap: nothing but the band and the dashes?
bool gapColumn(const QImage& img, int x, const Palette& pal) {
    for (int y = 0; y < img.height(); ++y) {
        const QColor c = img.pixelColor(x, y);
        const bool inBand = y >= 3 && y < img.height() - 3;
        if (inBand != (c.alpha() != 0))
            return false;
        if (inBand && (std::abs(c.red() - pal.notRecorded.red()) > 6 ||
                       std::abs(c.green() - pal.notRecorded.green()) > 6 ||
                       std::abs(c.blue() - pal.notRecorded.blue()) > 6))
            return false;
    }
    return true;
}

std::unique_ptr<WaveWidget> widget(const std::shared_ptr<WaveStore>& st, DisplayModel model) {
    auto w = std::make_unique<WaveWidget>();
    w->resize(900, 400);
    w->setStore(st);
    w->setDisplayModel(std::move(model));
    return w;
}

} // namespace

class TestWaveGaps : public QObject {
    Q_OBJECT

    std::unique_ptr<GpuOffscreen> gpu_;
    const std::vector<Palette> palettes_{Palette{}, Palette::light()};

private slots:
    void initTestCase() {
        QString err;
        gpu_ = GpuOffscreen::create(&err);
        if (!gpu_)
            qInfo() << "no GPU context:" << err;
    }

    // A gap looks like none of the values and unlike the time after the end
    void aGapHasItsOwnLook() {
        for (const Palette& pal : palettes_) {
            WaveStore st;
            const char* values[] = {"0", "1", "X", "Z", "U", "W", "L", "H", "-"};
            const PainterRenderer painter(pal);
            for (const char* v : values) {
                Signal& s = st.mutableSignal(st.addSignal(kRootScope, v, SignalKind::Logic, 1));
                s.appendLogic(0, v);
                s.stopRecording(100);
                const SignalSource line(s, nullptr, false), box(s, nullptr, false, true);
                for (const SignalSource* src : {&line, &box}) {
                    TileRequest r = request(*src, 1.0);
                    r.validEnd = 199;
                    const QImage img = painter.renderTile(r);
                    for (int x = 0; x < 256; ++x) {
                        const bool gap = x >= 100 && x < 200;
                        // The last column of a box is where its ends meet
                        if (x != 100)
                            QVERIFY2(gapColumn(img, x, pal) == gap,
                                     qPrintable(QString("%1 at %2").arg(v).arg(x)));
                    }
                    for (int y = 0; y < kH; ++y) // after the end of the data there is nothing
                        QCOMPARE(img.pixelColor(230, y).alpha(), 0);
                }
            }
        }
    }

    void theSameOnTheGpu() {
        if (!gpu_)
            QSKIP("no GPU context");
        for (std::uint32_t seed = 1; seed <= 4; ++seed) {
            const Rows rows(seed);
            for (const Palette& pal : palettes_) {
                const PainterRenderer painter(pal);
                for (const double tpp : {0.25, 1.0, 7.3, 64.0, 170.0})
                    for (const auto& src : rows.sources)
                        for (const bool linear : {false, true}) {
                            if (linear && src->waveClass() != WaveClass::Analog)
                                continue;
                            for (const long long tile : {0LL, 1LL, 3LL}) {
                                TileRequest r = request(*src, tpp, tile, linear, 31);
                                r.validEnd = Rows::kEnd;
                                const QImage cpu = painter.renderTile(r), gpu = gpuTile(*gpu_, r, pal);
                                const QString what = QString("%1 per pixel, tile %2, row kind %3")
                                                         .arg(tpp)
                                                         .arg(tile)
                                                         .arg(static_cast<int>(src->waveClass()));
                                if (src->waveClass() != WaveClass::Bus) {
                                    QVERIFY2(maxDifference(cpu, gpu) <= 2, qPrintable(what));
                                    continue;
                                }
                                // The filled slants of boxes are rasterised a little differently, with and
                                // without gaps; the gaps are not
                                int different = 0, drawn = 0;
                                for (int x = 0; x < 256; ++x) {
                                    if (gapColumn(cpu, x, pal)) {
                                        const QRect column(x, 0, 1, cpu.height());
                                        QVERIFY2(maxDifference(cpu.copy(column), gpu.copy(column)) <= 2,
                                                 qPrintable(what));
                                    }
                                    for (int y = 0; y < cpu.height(); ++y) {
                                        drawn += cpu.pixelColor(x, y).alpha() != 0 ? 1 : 0;
                                        different += cpu.pixel(x, y) != gpu.pixel(x, y) ? 1 : 0;
                                    }
                                }
                                QVERIFY2(different <= drawn / 12,
                                         qPrintable(what + QString(": %1 of %2").arg(different).arg(drawn)));
                            }
                        }
            }
        }
    }

    // Every gap that is at least a pixel wide is seen, where it is, in every kind of row, and nothing is
    // drawn over it; recorded times never look like a gap
    void gapsAreSeenAtEveryZoom() {
        const Palette pal;
        const PainterRenderer painter(pal);
        for (std::uint32_t seed = 10; seed < 16; ++seed) {
            const Rows rows(seed);
            for (const double tpp : {0.5, 1.0, 3.7, 20.0, 64.0, 300.0}) {
                const int tiles = static_cast<int>(std::ceil(Rows::kEnd / tpp / 256.0));
                for (std::size_t k = 0; k < rows.sources.size(); ++k) {
                    std::vector<bool> seen;
                    for (int tile = 0; tile < std::min(tiles, 12); ++tile) {
                        TileRequest r = request(*rows.sources[k], tpp, tile);
                        r.validEnd = Rows::kEnd;
                        const QImage img = painter.renderTile(r);
                        for (int x = 0; x < 256; ++x)
                            seen.push_back(gapColumn(img, x, pal));
                    }
                    const auto n = static_cast<double>(seen.size());
                    for (const Gap& g : rows.gaps) {
                        const double x0 = static_cast<double>(g.from) / tpp;
                        const double x1 =
                            std::min<double>(static_cast<double>(g.open() ? Rows::kEnd : g.to), Rows::kEnd) /
                            tpp;
                        if (x1 >= n || x1 - x0 < 1.0)
                            continue;
                        // An outline ends on the pixel that holds its last time, and a value shorter than
                        // two pixels is a mark of one: in a row of boxes they may take a pixel of a gap
                        if (k == 1 && x1 - x0 < 3.0)
                            continue;
                        int columns = 0;
                        for (int x = static_cast<int>(x0); x <= static_cast<int>(x1); ++x)
                            columns += seen[static_cast<std::size_t>(x)] ? 1 : 0;
                        const double miss = k == 1 ? 2.6 : 1.0;
                        QVERIFY2(columns >= std::max(1.0, std::floor(x1 - x0 - miss)),
                                 qPrintable(QString("row %1, %2 per pixel, gap %3 to %4: %5 columns")
                                                .arg(k)
                                                .arg(tpp)
                                                .arg(g.from)
                                                .arg(g.to)
                                                .arg(columns)));
                    }
                    for (std::size_t x = 0; x + 1 < seen.size(); ++x) {
                        const Time a = static_cast<Time>(static_cast<double>(x) * tpp);
                        const Time b = static_cast<Time>(static_cast<double>(x + 1) * tpp) + 1;
                        const bool any = std::any_of(rows.gaps.begin(), rows.gaps.end(), [&](const Gap& g) {
                            return g.from < b && (g.open() || g.to > a);
                        });
                        QVERIFY(any || !seen[x]);
                    }
                }
            }
        }
    }

    // The value before a gap and the one after it are not connected
    void noEdgeAcrossAGap() {
        WaveStore st;
        Signal& a = st.mutableSignal(st.addSignal(kRootScope, "a", SignalKind::Logic, 1));
        Signal& r = st.mutableSignal(st.addSignal(kRootScope, "r", SignalKind::Real, 64));
        a.appendLogic(0, "0");
        r.appendReal(0, 0.0);
        for (Signal* s : {&a, &r}) {
            s->stopRecording(100);
            s->startRecording(140);
        }
        a.appendLogic(140, "1");
        r.appendReal(140, 10.0);
        const NumericIndex idx = NumericIndex::build(r);
        const SignalSource scalar(a, nullptr, false), analog(r, &idx, true);
        const Palette pal;
        const PainterRenderer painter(pal);
        // Also where the gap is far below a pixel, which then may vanish but does not make an edge
        for (const double tpp : {1.0, 16.0, 45.0, 90.0, 1000.0})
            for (const auto& [src, linear] :
                 {std::pair<const SignalSource*, bool>{&scalar, false}, {&analog, false}, {&analog, true}}) {
                const QImage img = painter.renderTile(request(*src, tpp, 0, linear));
                for (int x = 0; x < 256; ++x) {
                    if (gapColumn(img, x, pal))
                        continue;
                    int lit = 0;
                    for (int y = 0; y < kH; ++y)
                        lit += img.pixelColor(x, y).alpha() != 0 ? 1 : 0;
                    QVERIFY2(lit == 1,
                             qPrintable(QString("%1 per pixel, column %2: %3").arg(tpp).arg(x).arg(lit)));
                }
            }
    }

    // One quiet row, the same for every kind of signal, seamless over the tiles, a few rectangles each
    void aSignalThatIsNeverRecorded() {
        WaveStore st;
        std::vector<QImage> pictures;
        const PainterRenderer painter{Palette{}};
        for (const auto& [kind, width] : {std::pair{SignalKind::Logic, 1u},
                                          {SignalKind::Logic, 32u},
                                          {SignalKind::Real, 64u},
                                          {SignalKind::String, 0u}}) {
            Signal& s = st.mutableSignal(st.addSignal(kRootScope, "s", kind, width));
            s.stopRecording(0);
            const NumericIndex idx = NumericIndex::build(s);
            for (const bool analog : {false, true}) {
                const SignalSource src(s, &idx, analog);
                const TileRequest a = request(src, 1000.0, 5), b = request(src, 3.0, 123456);
                QVERIFY(buildTileGeometry(a, Palette{}).prims.size() <= 17);
                pictures.push_back(painter.renderTile(a));
                pictures.push_back(painter.renderTile(b));
            }
        }
        for (const QImage& p : pictures)
            QCOMPARE(p, pictures.front());
        for (int x = 0; x < 256; ++x)
            QVERIFY(gapColumn(pictures.front(), x, Palette{}));
    }

    // Thousands of such rows share one picture on the CPU and on the GPU; only the tile with the end is
    // another
    void rowsThatAreNeverRecordedCostNothing() {
        auto st = std::make_shared<WaveStore>();
        const ScopeId top = st->addScope(kRootScope, "top");
        DisplayModel m;
        for (int i = 0; i < 3000; ++i) {
            const std::string name = "s" + std::to_string(i);
            st->mutableSignal(st->addSignal(top, name, SignalKind::Logic, 1 + i % 40)).stopRecording(0);
            m.root().children.push_back(DisplayModel::makeSignal("top." + name, Radix::Hex));
        }
        st->extendTimeRange(0);
        st->extendTimeRange(1000000);
        const auto w = widget(st, std::move(m));
        w->resize(1500, 900);
        w->zoomFull();
        const QImage picture = w->snapshot();
        const std::size_t whole = w->tileCache().size();
        const std::size_t rows = 900 / 22;
        QVERIFY2(whole <= rows + 1, qPrintable(QString::number(whole)));
        w->setView(100.0, 7.0); // another zoom, away from the end
        w->snapshot();
        QCOMPARE(w->tileCache().size(), whole);
        // The rows look alike, over the edges of the tiles too
        const int y = w->rowTop(3), left = w->waveLeft() + 1;
        const QRect one(left, y, 800, 22), other(left, y + 22 * 5, 800, 22);
        QCOMPARE(picture.copy(one), picture.copy(other));
        if (!gpu_)
            return;
        const GpuFrame f = w->buildGpuFrame(QSize(1000, 800));
        gpu_->renderer().clearCache();
        gpu_->render(f);
        QCOMPARE(gpu_->renderer().lastFrame().tilesRasterised, std::size_t{1});
    }

    // Gaps outside of a tile change nothing in it
    void tilesWithoutAGapAreAsBefore() {
        for (const double tpp : {1.0, 9.0, 40.0}) {
            WaveStore st;
            std::mt19937 rng(5);
            Signal& with = st.mutableSignal(st.addSignal(kRootScope, "with", SignalKind::Logic, 4));
            Signal& without = st.mutableSignal(st.addSignal(kRootScope, "without", SignalKind::Logic, 4));
            with.stopRecording(0);
            with.startRecording(1);
            for (Time t = 1; t < static_cast<Time>(256 * tpp * 2); t += 1 + rng() % 50) {
                const std::string v = bitsOf(rng() & 15u, 4);
                with.appendLogic(t, v);
                without.appendLogic(t, v);
            }
            const NumericIndex a = NumericIndex::build(with), b = NumericIndex::build(without);
            const PainterRenderer painter{Palette{}};
            for (const bool analog : {false, true})
                for (const bool linear : {false, true}) {
                    const SignalSource x(with, &a, analog), y(without, &b, analog);
                    QCOMPARE(painter.renderTile(request(x, tpp, 1, linear)),
                             painter.renderTile(request(y, tpp, 1, linear)));
                }
        }
    }

    void valuesAndToolTips() {
        auto st = std::make_shared<WaveStore>();
        const ScopeId top = st->addScope(kRootScope, "top");
        Signal& a = st->mutableSignal(st->addSignal(top, "a", SignalKind::Logic, 4));
        Signal& b = st->mutableSignal(st->addSignal(top, "b", SignalKind::Logic, 4));
        st->mutableSignal(st->addSignal(top, "never", SignalKind::Logic, 4)).stopRecording(0);
        a.appendLogic(0, "0001");
        b.appendLogic(0, "0010");
        a.stopRecording(1001);
        a.startRecording(3000);
        a.appendLogic(3000, "0001");
        a.appendLogic(4000, "0111");
        st->extendTimeRange(0);
        st->extendTimeRange(5000);
        DisplayModel m;
        m.root().children.push_back(DisplayModel::makeSignal("top.a", Radix::Hex));
        m.root().children.back().showBits = true;
        m.root().children.push_back(DisplayModel::makeBus("bus", {"top.b", "top.a"}, Radix::Hex));
        m.root().children.push_back(DisplayModel::makeExpression("sum", "a + b", Radix::Hex));
        m.root().children.push_back(DisplayModel::makeSignal("top.never", Radix::Hex));
        m.root().children.push_back(DisplayModel::makeSignal("top.b", Radix::Hex));
        const auto w = widget(st, std::move(m));
        w->finishDerivedRows();
        QCOMPARE(w->rowCount(), 9);
        const auto values = [&](double t) {
            w->setCursorTime(0, t);
            QStringList v;
            for (int i = 0; i < w->rowCount(); ++i)
                v << QString::fromStdString(w->rowValueText(i));
            return v.join(' ');
        };
        QCOMPARE(values(1000), QString("1 0 0 0 1 21 3 - 2"));
        QCOMPARE(values(2000), QString("- - - - - - - - 2"));
        QCOMPARE(w->gapText(0, 1000), QString());
        QCOMPARE(w->gapText(0, 2000), QString("not recorded from 1 ps to 3 ps"));
        QVERIFY(w->rowToolTip(0).endsWith("\nnot recorded from 1 ps to 3 ps"));
        QVERIFY(w->rowToolTip(6).contains("a signal of this row was not"));
        QVERIFY(w->rowToolTip(7).endsWith("\nnot recorded"));
        QCOMPARE(w->rowToolTip(8), QString("top.b"));
        QCOMPARE(w->gapText(0, 6000), QString()); // after the end
        QCOMPARE(values(3000), QString("1 0 0 0 1 21 3 - 2"));

        // Edges: the value after the gap is none
        w->setCursorTime(0, 0.0);
        w->selectRow(0);
        QVERIFY(w->jumpToEdge(+1, EdgeKind::Any));
        QCOMPARE(*w->cursorTime(0), 4000.0);
        QVERIFY(w->jumpToEdge(-1, EdgeKind::Any));
        QCOMPARE(*w->cursorTime(0), 0.0);
        // but a search for a value finds the time from which on it is known
        w->selectRow(0);
        w->selectRow(7, true);
        WaveWidget::FindSpec spec;
        spec.value = "1";
        const auto hit = w->findValue(spec, +1, false);
        QVERIFY(hit.found);
        QCOMPARE(hit.time, 3000.0);
        QVERIFY2(hit.message.contains("not recorded"), qPrintable(hit.message));

        // A row that is recorded from now on
        Signal& never = st->mutableSignal(st->findSignal("top.never"));
        never.startRecording(5000);
        never.appendLogic(5000, "1111");
        st->extendTimeRange(6000);
        w->dataChanged();
        QCOMPARE(values(5500), QString("7 0 1 1 1 27 9 F 2"));
        QCOMPARE(w->gapText(7, 100), QString("not recorded before 5 ps"));
    }

    // Following a run in steps looks the same as loading it at once, also while a gap is open
    void liveRowsLookAsLoaded() {
        std::mt19937 rng(3);
        auto st = std::make_shared<WaveStore>();
        const ScopeId top = st->addScope(kRootScope, "top");
        std::vector<Signal*> s;
        for (const char* name : {"a", "b"})
            s.push_back(&st->mutableSignal(st->addSignal(top, name, SignalKind::Logic, 4)));
        const auto model = [] {
            DisplayModel m;
            auto& rows = m.root().children;
            rows.push_back(DisplayModel::makeSignal("top.a", Radix::Hex));
            rows.back().showBits = true;
            rows.push_back(DisplayModel::makeSignal("top.a", Radix::Hex));
            rows.back().analog.enabled = true;
            rows.push_back(DisplayModel::makeBus("bus", {"top.b", "top.a"}, Radix::Hex));
            rows.push_back(DisplayModel::makeExpression("less", "a < b", Radix::Binary));
            rows.push_back(DisplayModel::makeCompare("diff", "top.a", "top.b"));
            return m;
        };
        for (Signal* x : s)
            x->appendLogic(0, "0000");
        st->extendTimeRange(0);
        const auto live = widget(st, model());
        Time t = 0;
        for (int step = 0; step < 60; ++step) {
            for (int n = 0; n < 6; ++n) {
                t += 1 + rng() % 40;
                for (Signal* x : s) {
                    if (rng() % 12 == 0) {
                        if (x->recording()) {
                            x->stopRecording(t);
                            continue;
                        }
                        x->startRecording(t);
                        x->appendLogic(t, bitsOf(rng() & 15u, 4));
                    } else if (x->recording() && rng() % 2 == 0) {
                        x->appendLogic(t, bitsOf(rng() & 15u, 4));
                    }
                }
            }
            st->extendTimeRange(t);
            if (step == 40) {
                st->clearValues();
                t = 0;
                for (Signal* x : s)
                    if (x->recording())
                        x->appendLogic(0, "0001");
                st->extendTimeRange(0);
                live->setStore(st);
                continue;
            }
            live->dataChanged();
            live->finishDerivedRows();
            if (step % 5 != 0)
                continue;
            const auto fresh = widget(st, model());
            fresh->finishDerivedRows();
            for (WaveWidget* w : {live.get(), fresh.get()}) {
                w->clearSelection();
                w->zoomFull();
            }
            QCOMPARE(live->snapshot(), fresh->snapshot());
        }
    }

    void theListWindow() {
        auto st = std::make_shared<WaveStore>();
        const SignalId a = st->addSignal(kRootScope, "a", SignalKind::Logic, 1);
        const SignalId b = st->addSignal(kRootScope, "b", SignalKind::Logic, 1);
        Signal& s = st->mutableSignal(a);
        st->mutableSignal(b).appendLogic(0, "0");
        st->mutableSignal(b).appendLogic(20, "1");
        s.appendLogic(0, "0");
        s.stopRecording(11);
        s.startRecording(30);
        s.appendLogic(30, "1");
        s.appendLogic(40, "0");
        st->extendTimeRange(0);
        st->extendTimeRange(50);
        ListModel m;
        m.setStore(st);
        m.addSignals({"a", "b"});
        const auto text = [&](int row, int column) { return m.cellText(row, column); };
        QCOMPARE(m.rowCount(), 4); // 0, 20, 30 (a is known again), 40
        QCOMPARE(text(1, 1), QString("-"));
        QCOMPARE(text(1, 2), QString("1"));
        QCOMPARE(text(2, 1), QString("1"));
        QVERIFY(m.data(m.index(1, 1), Qt::ToolTipRole).toString().contains("not recorded"));
        QVERIFY(!m.data(m.index(2, 1), Qt::ToolTipRole).isValid());
        QVERIFY(!m.data(m.index(2, 1), Qt::FontRole).isValid()); // no change, so not bold
        QVERIFY(m.data(m.index(3, 1), Qt::FontRole).isValid());
        QByteArray csv;
        QBuffer out(&csv);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QVERIFY(m.writeCsv(out, nullptr));
        QVERIFY(csv.contains(",-,1\r\n"));
    }

    void theMemoryWindow() {
        auto st = std::make_shared<WaveStore>();
        for (int i = 0; i < 3; ++i) {
            Signal& s = st->mutableSignal(
                st->addSignal(kRootScope, "m[" + std::to_string(i) + "]", SignalKind::Logic, 4));
            if (i == 2)
                s.stopRecording(0);
            else
                s.appendLogic(0, "0001");
        }
        Signal& first = st->mutableSignal(0);
        first.appendLogic(5, "0010");
        first.stopRecording(10);
        first.startRecording(20);
        first.appendLogic(20, "0011");
        st->extendTimeRange(0);
        st->extendTimeRange(30);
        MemoryModel m;
        m.setStore(st);
        m.setMemory(findMemory(*st, "m"));
        m.setWordsPerLine(4);
        const auto tip = [&](int word) { return m.data(m.index(0, word), Qt::ToolTipRole).toString(); };
        m.setTime(15);
        QCOMPARE(m.valueText(0), QString("-"));
        QCOMPARE(m.valueText(1), QString("1"));
        QVERIFY(tip(0).contains("not recorded at"));
        QVERIFY(tip(1).contains("not written up to"));
        m.setTime(25);
        QCOMPARE(m.valueText(0), QString("3"));
        QVERIFY(tip(0).contains("not recorded all the time"));
        QVERIFY(tip(2).contains("not recorded at"));
        QVERIFY(!m.data(m.index(0, 0), MemoryModel::kWrittenRole)
                     .toBool()); // it was written, but perhaps again since
    }
};

QTEST_MAIN(TestWaveGaps)
#include "test_wave_gaps.moc"
