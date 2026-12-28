// SPDX-License-Identifier: GPL-3.0-or-later
// Bit rows and virtual buses in the wave window: they follow a live run step by step and look as if they had
// been built at once, a long first build does not block the window, and pictures and searches wait for its
// end.
#include "wave/wave_widget.hpp"

#include <QElapsedTimer>
#include <QTimer>
#include <QtTest>

#include <random>

using namespace lvd::gui;
using namespace lvd::wave;

namespace {

/// top.v (8 bits), top.w (70 bits), top.a and top.b (1 bit)
struct Run {
    std::shared_ptr<WaveStore> store = std::make_shared<WaveStore>();
    std::mt19937_64 rng;
    std::vector<SignalId> ids;
    Time now = 0;

    explicit Run(std::uint64_t seed)
        : rng(seed) {
        const ScopeId top = store->addScope(kRootScope, "top");
        for (const auto& [name, width] :
             std::vector<std::pair<const char*, std::uint32_t>>{{"v", 8}, {"w", 70}, {"a", 1}, {"b", 1}})
            ids.push_back(store->addSignal(top, name, SignalKind::Logic, width));
        store->extendTimeRange(0);
    }
    void grow(int changes) {
        for (int i = 0; i < changes; ++i) {
            now += rng() % 2 ? 0 : 1 + rng() % 9;
            Signal& s = store->mutableSignal(ids[rng() % ids.size()]);
            std::string v;
            for (std::uint32_t b = 0; b < s.width(); ++b)
                v += rng() % 60 ? "01"[rng() % 2] : "XZUWLH-"[rng() % 7];
            s.appendLogic(now, v);
        }
        store->extendTimeRange(now);
    }
    void restart() {
        store->clearValues();
        store->extendTimeRange(0);
        now = 0;
    }
};

DisplayModel modelOf(bool dataset) {
    DisplayModel m;
    auto& rows = m.root().children;
    rows.push_back(DisplayModel::makeSignal("top.v", Radix::Hex));
    rows.back().showBits = true;
    rows.push_back(DisplayModel::makeBus("two", {"top.a", "top.b"}, Radix::Binary));
    rows.push_back(DisplayModel::makeBus(
        "mixed", {BusMember("top.v", 7), "top.gone", BusMember("top.w", 69), "top.a", BusMember("top.v", 0)},
        Radix::Binary));
    rows.push_back(DisplayModel::makeBus("wide", {"top.w", "top.v"}, Radix::Hex));
    rows.push_back(DisplayModel::makeBus("one", {"top.a"}, Radix::Default));
    for (const Radix r : {Radix::Unsigned, Radix::Signed}) {
        rows.push_back(DisplayModel::makeBus("trace", {"top.a", "top.v"}, r));
        rows.back().analog.enabled = true;
        rows.back().analog.interpolation = r == Radix::Signed ? Interpolation::Linear : Interpolation::Step;
    }
    if (dataset) {
        rows.push_back(DisplayModel::makeBus("both", {"top.v", "ref:top.v", "ref:top.a"}, Radix::Hex));
        rows.push_back(DisplayModel::makeSignal("ref:top.v", Radix::Hex));
        rows.back().showBits = true;
    }
    return m;
}

std::unique_ptr<WaveWidget> widgetFor(const std::shared_ptr<WaveStore>& store,
                                      const std::shared_ptr<WaveStore>& dataset = nullptr) {
    auto w = std::make_unique<WaveWidget>();
    w->resize(1000, 900);
    w->setStore(store);
    if (dataset)
        w->addDataset("ref", dataset);
    w->setDisplayModel(modelOf(dataset != nullptr));
    return w;
}

/// A signal with `n` changes at the times 0, 10, 20, ...
std::shared_ptr<WaveStore> longRun(std::size_t n) {
    auto st = std::make_shared<WaveStore>();
    const ScopeId top = st->addScope(kRootScope, "top");
    Signal& v = st->mutableSignal(st->addSignal(top, "v", SignalKind::Logic, 8));
    for (std::size_t i = 0; i < n; ++i) {
        char bits[8];
        for (std::size_t b = 0; b < 8; ++b)
            bits[7 - b] = (i >> b) & 1 ? '1' : '0';
        v.appendLogic(i * 10, {bits, 8});
    }
    st->extendTimeRange(0);
    st->extendTimeRange(n * 10);
    return st;
}

DisplayModel longModel() {
    DisplayModel m;
    auto& rows = m.root().children;
    rows.push_back(DisplayModel::makeSignal("top.v", Radix::Hex));
    rows.back().showBits = true;
    rows.push_back(DisplayModel::makeBus("bus", {"top.gone", "top.v"}, Radix::Hex));
    rows.push_back(DisplayModel::makeBus("trace", {"top.v", BusMember("top.v", 0)}, Radix::Unsigned));
    rows.back().analog.enabled = true;
    return m;
}

constexpr std::size_t kLong = 800000;

} // namespace

class TestDerivedRows : public QObject {
    Q_OBJECT

    std::shared_ptr<WaveStore> long_ = longRun(kLong);

    std::unique_ptr<WaveWidget> longWidget() {
        auto w = std::make_unique<WaveWidget>();
        w->resize(1000, 500);
        w->setStore(long_);
        w->setDisplayModel(longModel());
        return w;
    }

private slots:
    void liveRowsLookLikeRowsBuiltAtOnce_data() {
        QTest::addColumn<bool>("dataset");
        QTest::newRow("one waveform") << false;
        QTest::newRow("with a longer dataset") << true;
    }
    void liveRowsLookLikeRowsBuiltAtOnce() {
        QFETCH(bool, dataset);
        std::shared_ptr<WaveStore> ref;
        if (dataset) {
            Run r(99);
            r.grow(9000);
            ref = r.store;
        }
        Run run(3);
        auto live = widgetFor(run.store, ref);
        const auto check = [&](const QString& what) {
            auto fresh = widgetFor(run.store, ref);
            fresh->finishDerivedRows();
            QVERIFY(live->derivedRowsComplete());
            // the whole run, and its end, where the last time step may be cut
            for (const double tpp : {0.0, 0.05, 1.0}) {
                for (WaveWidget* w : {live.get(), fresh.get()}) {
                    if (tpp == 0.0)
                        w->zoomFull();
                    else
                        w->setView(static_cast<double>(run.now) - 300 * tpp, tpp);
                    w->setCursorTime(0, static_cast<double>(run.now));
                }
                QVERIFY2(live->grab().toImage() == fresh->grab().toImage(),
                         qPrintable(QString("%1, tpp %2").arg(what).arg(tpp)));
            }
            for (int i = 0; i < live->rowCount(); ++i)
                QCOMPARE(live->rowValueText(i), fresh->rowValueText(i));
        };
        for (int poll = 0; poll < 40; ++poll) {
            if (poll == 20) { // the new run is longer than the old one at once
                run.restart();
                run.grow(4000);
            } else {
                run.grow(static_cast<int>(run.rng() % (poll % 10 == 0 ? 400 : 6)));
            }
            live->dataChanged();
            check(QString("poll %1").arg(poll));
            if (poll % 7 == 3) { // hide the bits and show them again
                live->toggleBits(0);
                run.grow(20);
                live->dataChanged();
                live->toggleBits(0);
                check(QString("bits shown again after poll %1").arg(poll));
            }
        }
    }

    void aLongBuildLeavesTheWindowUsable() {
        QElapsedTimer clock;
        clock.start();
        auto w = longWidget();
        QVERIFY(!w->derivedRowsComplete());
        const qint64 first = clock.elapsed();
        auto whole = longWidget();
        clock.restart();
        whole->finishDerivedRows();
        const qint64 atOnce = clock.elapsed();
        QVERIFY2(first < std::max<qint64>(150, atOnce / 2),
                 qPrintable(QString("%1 ms of %2 ms").arg(first).arg(atOnce)));

        // As far as it is known the picture is the final one; after that there is nothing, and no value.
        const double end = static_cast<double>(kLong * 10);
        for (WaveWidget* x : {w.get(), whole.get()}) {
            x->zoomFull();
            x->setCursorTime(0, end - 15);
        }
        QVERIFY(!w->derivedRowsComplete());
        const QImage part = w->grab().toImage(), all = whole->grab().toImage();
        for (int row = 1; row < w->rowCount(); ++row) {
            QCOMPARE(w->rowValueText(row), std::string("-"));
            QVERIFY(whole->rowValueText(row) != "-");
            const int right = w->waveLeft() + w->waveWidth() - 20; // before the cursor
            const int top = w->rowTop(row);
            const int bottom = row + 1 < w->rowCount() ? w->rowTop(row + 1) : top + w->rowHeight();
            const auto same = [&](int x) {
                for (int y = top; y < bottom; ++y)
                    if (part.pixel(x, y) != all.pixel(x, y))
                        return false;
                return true;
            };
            QVERIFY2(!same(right), qPrintable(QString("row %1").arg(row)));
            if (row + 1 < w->rowCount()) // the trace has another automatic range yet
                QVERIFY2(same(w->waveLeft() + 1), qPrintable(QString("row %1").arg(row)));
        }
        // The value column works where the row is known
        w->setCursorTime(0, 25);
        QCOMPARE(w->rowValueText(9), std::string("U02"));

        // It goes on without new data, and the events of the window are served meanwhile
        int served = 0;
        QTimer events;
        connect(&events, &QTimer::timeout, this, [&] { ++served; });
        events.start(5);
        QTRY_VERIFY_WITH_TIMEOUT(w->derivedRowsComplete(), 60000);
        QVERIFY(served > 5);
        QTest::qWait(1);
        for (WaveWidget* x : {w.get(), whole.get()})
            x->setCursorTime(0, end - 15);
        QVERIFY(w->grab().toImage() == whole->grab().toImage());
        QCOMPARE(w->effectiveAnalogRange(10)->max, whole->effectiveAnalogRange(10)->max);
    }

    void picturesAndSearchesWaitForTheEnd() {
        auto whole = longWidget();
        whole->finishDerivedRows();
        whole->zoomFull();
        {
            auto w = longWidget();
            QVERIFY(!w->derivedRowsComplete());
            QCOMPARE(w->snapshot(), whole->snapshot());
            QVERIFY(w->derivedRowsComplete());
        }
        {
            auto w = longWidget();
            QCOMPARE(w->exportImage({}), whole->exportImage({}));
        }
        const double end = static_cast<double>((kLong - 1) * 10);
        for (const int row : {1, 9}) { // a bit (from its vector while it is not built) and the bus
            auto w = longWidget();
            w->selectRow(row);
            w->setCursorTime(0, end + 5);
            QVERIFY(w->jumpToEdge(-1));
            whole->selectRow(row);
            whole->setCursorTime(0, end + 5);
            QVERIFY(whole->jumpToEdge(-1));
            QCOMPARE(*w->cursorTime(0), *whole->cursorTime(0));
        }
        auto w = longWidget();
        w->selectRow(9);
        w->setCursorTime(0, end + 5);
        const auto hit = w->findValue({SearchCondition::Equals, "?05"}, -1);
        QVERIFY(hit.found);
        QCOMPARE(hit.time, static_cast<double>(((kLong - 6) / 256 * 256 + 5) * 10));
    }

    void rowsThatGoAwayFreeTheirMemory() {
        Run run(5);
        run.grow(30000);
        auto w = widgetFor(run.store);
        w->finishDerivedRows();
        const std::size_t all = w->derivedRowsBytes();
        w->toggleBits(0);
        const std::size_t buses = w->derivedRowsBytes();
        QVERIFY(buses < all && buses > 0);
        w->selectRange(0, w->rowCount() - 1);
        w->removeSelection();
        QCOMPARE(w->derivedRowsBytes(), std::size_t{0});
        QVERIFY(w->undo());
        w->finishDerivedRows();
        QCOMPARE(w->derivedRowsBytes(), buses);
        // a row whose analog trace or sign changes keeps what it has
        w->selectRow(5);
        w->toggleAnalogForSelection();
        QVERIFY(w->derivedRowsComplete());
        QCOMPARE(w->rowClass(5), WaveClass::Bus);
        w->toggleAnalogForSelection();
        w->setRadixForSelection(Radix::Signed);
        QVERIFY(w->derivedRowsComplete());
        QVERIFY(w->effectiveAnalogRange(5)->min < 0.0);
        QCOMPARE(w->derivedRowsBytes(), buses);
    }
};

QTEST_MAIN(TestDerivedRows)
#include "test_derived_rows.moc"
