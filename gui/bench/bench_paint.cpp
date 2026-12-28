// SPDX-License-Identifier: GPL-3.0-or-later
// Paint benchmark for the wave widget on a large synthetic in-memory trace.
// Usage: bench_paint [signals] [changes_total] [width] [height] [varied | gaps | none]
//        bench_paint live [changes]
// "varied" gives the rows many different heights (14 .. 103 px, analog rows too) to compare with the uniform
// default. "gaps" records every signal with 4000 interruptions, "none" records no signal at all.
#include "rhi/gpu_wave_renderer.hpp"
#include "wave/painter_renderer.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/derived_signals.hpp>

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

double msSince(const QElapsedTimer& t) { return static_cast<double>(t.nsecsElapsed()) / 1e6; }

}  // namespace

// A run that goes on with bit rows and virtual buses in the window: what one poll costs after `n` changes of
// a clock and a 32 bit vector, and how long the window is blocked when the rows are added late.
static int benchLive(std::size_t n) {
    auto store = std::make_shared<WaveStore>();
    const ScopeId top = store->addScope(kRootScope, "top");
    Signal& clk = store->mutableSignal(store->addSignal(top, "clk", SignalKind::Logic, 1));
    Signal& v = store->mutableSignal(store->addSignal(top, "v", SignalKind::Logic, 32));
    std::mt19937_64 rng(1);
    std::uint64_t at = 0;
    const auto grow = [&](std::size_t changes) {
        char bits[33] = {};
        for (std::size_t k = 0; k < changes; ++k, ++at) {
            const std::uint64_t x = rng();
            for (int b = 0; b < 32; ++b)
                bits[31 - b] = ((x >> b) & 1) ? '1' : '0';
            v.appendLogic(at * 10000, bits);
            clk.appendLogic(at * 10000, at & 1 ? "1" : "0");
        }
        store->extendTimeRange(0);
        store->extendTimeRange(at * 10000);
    };
    grow(n);
    std::printf("live run, %zu changes per signal, 1920 x 1080\n", n);
    std::printf("%-26s %12s %12s %14s %12s %10s\n", "row", "add: block", "complete", "poll +20000",
                "its paint", "memory");
    std::vector<BusMember> bits;
    for (int b = 31; b >= 0; --b)
        bits.emplace_back("top.v", b);
    for (int what = 0; what < 4; ++what) {
        DisplayModel m;
        const char* name = "";
        if (what == 0) {
            name = "vector (for comparison)";
            m.root().children.push_back(DisplayModel::makeSignal("top.v", Radix::Hex));
        } else if (what == 1) {
            name = "vector with 32 bit rows";
            m.root().children.push_back(DisplayModel::makeSignal("top.v", Radix::Hex));
            m.root().children.back().showBits = true;
        } else {
            name = what == 2 ? "bus of the 32 bits" : "analog bus, clock + vector";
            m.root().children.push_back(DisplayModel::makeBus(
                "bus", what == 2 ? bits : std::vector<BusMember>{"top.clk", "top.v"}, Radix::Hex));
            m.root().children.back().analog.enabled = what == 3;
        }
        WaveWidget w;
        w.resize(1920, 1080);
        w.setStore(store);
        QElapsedTimer t;
        t.start();
        w.setDisplayModel(std::move(m));
        const double block = msSince(t);
        if (!w.derivedRowsComplete()) {
            QEventLoop loop;
            QTimer check;
            QObject::connect(&check, &QTimer::timeout, &loop, [&] {
                if (w.derivedRowsComplete())
                    loop.quit();
            });
            check.start(5);
            loop.exec();
        }
        const double complete = msSince(t);
        w.grab();
        double poll = 0, paint = 0;
        constexpr int kPolls = 5;
        for (int i = 0; i < kPolls; ++i) {
            grow(20000);
            t.restart();
            w.dataChanged();
            poll += msSince(t) / kPolls;
            t.restart();
            w.grab();
            paint += msSince(t) / kPolls;
        }
        std::printf("%-26s %9.1f ms %9.1f ms %11.1f ms %9.1f ms %7.1f MB\n", name, block, complete, poll,
                    paint, static_cast<double>(w.derivedRowsBytes()) / 1e6);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    if (argc > 1 && std::string(argv[1]) == "live")
        return benchLive(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 10000000ull);
    const int nsig = argc > 1 ? std::atoi(argv[1]) : 300;
    const std::uint64_t total = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 10000000ull;
    const int width = argc > 3 ? std::atoi(argv[3]) : 1920;
    const int height = argc > 4 ? std::atoi(argv[4]) : 1080;
    const std::string mode = argc > 5 ? argv[5] : "";
    const bool varied = mode == "varied", gaps = mode == "gaps", none = mode == "none";

    QElapsedTimer t;
    t.start();
    auto store = std::make_shared<WaveStore>();
    const ScopeId top = store->addScope(kRootScope, "top");
    std::vector<SignalId> ids;
    std::vector<int> kind, period;
    for (int i = 0; i < nsig; ++i) {
        const int k = i % 10 < 5 ? 0 : (i % 10 < 8 ? 1 : 2);  // clock, 32-bit bus, real
        ids.push_back(store->addSignal(top, "s" + std::to_string(i), k == 2 ? SignalKind::Real : SignalKind::Logic,
                                       k == 0 ? 1 : 32));
        kind.push_back(k);
        period.push_back(1 + (i * 7) % 61);
    }
    double rate = 0;
    for (int p : period) rate += 1.0 / p;
    const std::uint64_t steps = static_cast<std::uint64_t>(static_cast<double>(total) / rate) + 1;
    std::mt19937_64 rng(5);
    char buf[33];
    if (none)
        for (SignalId id : ids)
            store->mutableSignal(id).stopRecording(0);
    const std::uint64_t part = std::max<std::uint64_t>(steps / 8000, 1); // recorded and not in turn
    for (std::uint64_t step = 0; step < steps && !none; ++step) {
        for (int i = 0; i < nsig; ++i) {
            if (gaps) {
                Signal& s = store->mutableSignal(ids[static_cast<std::size_t>(i)]);
                if ((step / part + static_cast<std::uint64_t>(i)) % 2 != 0) {
                    s.stopRecording(step * 10 - 9);
                    continue;
                }
                s.startRecording(step * 10);
            }
            if (step % static_cast<std::uint64_t>(period[static_cast<std::size_t>(i)]) != 0) continue;
            Signal& s = store->mutableSignal(ids[static_cast<std::size_t>(i)]);
            const Time time = step * 10;
            if (kind[static_cast<std::size_t>(i)] == 0) {
                s.appendLogic(time, (step / static_cast<std::uint64_t>(period[static_cast<std::size_t>(i)])) & 1 ? "1" : "0");
            } else if (kind[static_cast<std::size_t>(i)] == 1) {
                const std::uint64_t v = rng();
                for (int b = 0; b < 32; ++b) buf[31 - b] = ((v >> b) & 1) ? '1' : '0';
                buf[32] = 0;
                s.appendLogic(time, buf);
            } else {
                s.appendReal(time, static_cast<double>(rng() % 1000) / 10.0);
            }
        }
    }
    store->extendTimeRange(0);
    store->extendTimeRange(steps * 10);
    std::printf("built store: %.0f ms, %llu changes, %.0f MB\n", msSince(t),
                static_cast<unsigned long long>(store->totalChanges()), static_cast<double>(store->memoryBytes()) / 1e6);

    DisplayModel model;
    for (int i = 0; i < nsig; ++i) {
        DisplayItem it = DisplayModel::makeSignal("top.s" + std::to_string(i), Radix::Hex);
        if (kind[static_cast<std::size_t>(i)] == 2) it.analog.enabled = true;
        if (varied) it.heightPx = 14 + (i * 13) % 90;
        model.root().children.push_back(std::move(it));
    }

    WaveWidget w;
    w.resize(width, height);
    w.setDisplayModel(std::move(model));
    t.restart();
    w.setStore(store);
    std::printf("set store + rows: %.0f ms (%d rows%s)\n", msSince(t), w.rowCount(), varied ? ", varied heights" : "");

    auto frame = [&] {
        QElapsedTimer ft;
        ft.start();
        const QImage img = w.grab().toImage();
        return img.isNull() ? -1.0 : msSince(ft);
    };

    const double full = frame();
    const double warm = frame();
    std::printf("full zoom, cold: %7.1f ms   warm: %5.1f ms   tiles cached: %zu\n", full, warm, w.tileCache().size());

    // Zoom in on the middle by powers of 4: every step is a cold frame at a new scale.
    double worst = 0, sum = 0;
    const int zoomSteps = 8;
    for (int i = 0; i < zoomSteps; ++i) {
        w.zoomBy(4.0);
        const double ms = frame();
        worst = std::max(worst, ms);
        sum += ms;
    }
    std::printf("zoom steps (cold at each scale): avg %6.1f ms   worst %6.1f ms\n", sum / zoomSteps, worst);

    // Pan at the current scale: new tiles only at the edges.
    w.zoomFull();
    w.zoomBy(8.0);
    frame();
    double pan = 0;
    const int panSteps = 30;
    for (int i = 0; i < panSteps; ++i) {
        w.setView(w.view().startTime + 40.0 * w.view().timePerPixel, w.view().timePerPixel);
        pan += frame();
    }
    std::printf("pan 40 px per frame:  avg %6.1f ms\n", pan / panSteps);

    // ---- virtual bus as an analog trace: the extra cost of composing values into a min/max index -----------
    {
        WaveSpace space;
        space.setCurrent(store);
        std::vector<BusMember> members; // low bytes of two busy 32-bit buses and two clocks: 18 bits
        for (int i = 0; i < nsig && members.size() < 18; ++i) {
            const std::string path = "top.s" + std::to_string(i);
            if (kind[static_cast<std::size_t>(i)] == 1)
                for (int b = 7; b >= 0 && members.size() < 16; --b)
                    members.emplace_back(path, b);
        }
        members.emplace_back("top.s0");
        members.emplace_back("top.s1");
        QElapsedTimer bt;
        bt.start();
        BusSignal bus(space, members);
        bus.update();
        const double plainMs = msSince(bt);
        const NumericIndex index = NumericIndex::build(bus.signal());
        const double analogMs = msSince(bt);
        const SignalSource analog(bus.signal(), &index, true, true);
        PainterRenderer pr;
        TileRequest q;
        q.source = &analog;
        q.widthPx = IRenderer::kTileWidth;
        q.heightPx = 88;
        q.timePerPixel = static_cast<double>(store->endTime()) / width;
        bt.restart();
        const int tiles = (width + IRenderer::kTileWidth - 1) / IRenderer::kTileWidth;
        for (int i = 0; i < tiles; ++i) {
            q.tileIndex = i;
            pr.renderTile(q);
        }
        std::printf("virtual bus (%zu members, %zu changes): build %.1f ms, as analog %.1f ms; full-zoom analog row "
                    "%.1f ms\n",
                    members.size(), analog.count(), plainMs, analogMs, msSince(bt));
    }
    // ---- GPU renderer (headless device), same store, same view sequence -----------------------
    QString err;
    auto gpu = GpuOffscreen::create(&err);
    if (!gpu) {
        std::printf("GPU: unavailable (%s)\n", qPrintable(err));
        return 0;
    }
    std::printf("GPU backend: %s\n", qPrintable(gpu->backendName()));
    const QSize waveSize(w.width() - w.waveLeft(), w.rowsBottom() - 40);
    auto gframe = [&] {
        QElapsedTimer ft;
        ft.start();
        const GpuFrame f = w.buildGpuFrame(waveSize);
        const double build = msSince(ft);
        gpu->renderAndWait(f);
        const bool ok = true;
        return std::pair<double, double>{ok ? msSince(ft) : -1.0, build};
    };
    w.zoomFull();
    gpu->renderer().clearCache();
    const auto gfull = gframe();
    const auto gwarm = gframe();
    std::printf("GPU full zoom, cold: %7.1f ms (frame build %.1f)   warm: %5.1f ms   tiles on GPU: %zu\n", gfull.first,
                gfull.second, gwarm.first, gpu->renderer().cachedTiles());
    double gworst = 0, gsum = 0;
    for (int i = 0; i < zoomSteps; ++i) {
        w.zoomBy(4.0);
        const double ms = gframe().first;
        gworst = std::max(gworst, ms);
        gsum += ms;
    }
    std::printf("GPU zoom steps (cold at each scale): avg %6.1f ms   worst %6.1f ms\n", gsum / zoomSteps, gworst);
    w.zoomFull();
    w.zoomBy(8.0);
    gframe();
    double gpan = 0;
    for (int i = 0; i < panSteps; ++i) {
        w.setView(w.view().startTime + 40.0 * w.view().timePerPixel, w.view().timePerPixel);
        gpan += gframe().first;
    }
    std::printf("GPU pan 40 px per frame:  avg %6.1f ms   (CPU %6.1f ms, speed-up %.1fx)\n", gpan / panSteps,
                pan / panSteps, pan / gpan);
    std::printf("speed-up: cold full %.1fx, zoom steps %.1fx\n", full / gfull.first, sum / gsum);
    std::printf("GPU atlases: %zu for %zu row heights, %.0f MB\n", gpu->renderer().atlasCount(),
                gpu->renderer().atlasHeights(), static_cast<double>(gpu->renderer().atlasBytes()) / 1048576.0);
    return 0;
}
