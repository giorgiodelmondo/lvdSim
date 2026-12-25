// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/startup_actions.hpp"

#include "app/gui_options.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "wave/wave_widget.hpp"

#include <QTimer>

namespace lvd::gui {

StartupActions::StartupActions(SimWindow* window, const GuiOptions& o, bool simulationFailed)
    : QObject(window)
    , window_(window) {
    if (!o.withoutEffect.isEmpty())
        window_->transcript()->appendNote(
            tr("** Warning: (lvdsim) no effect without --screenshot: %1").arg(o.withoutEffect.join(", ")));
    for (const QString& d : o.datasets)
        steps_.emplace_back(
            [this, spec = splitDatasetSpec(d)] { window_->openDataset(spec.file, spec.name); });
    for (const QString& b : o.lineBreakpoints)
        steps_.emplace_back([this, b] {
            const auto at = splitLineSpec(b);
            if (!at)
                window_->transcript()->appendNote(
                    tr("** Warning: (lvdsim) --breakpoint takes FILE:LINE, not %1").arg(b));
            else if (window_->lineBreakpoints().indexOf(at->file, at->line) < 0)
                window_->toggleLineBreakpoint(at->file, at->line);
        });
    if (simulationFailed)
        return;
    for (const QString& s : o.sends)
        steps_.emplace_back([this, s] { window_->sendCommand(s); });
    if (!o.loadFormat.isEmpty())
        steps_.emplace_back([this, f = o.loadFormat] { window_->loadWaveFormat(f); });
    if (!o.cursors.isEmpty())
        steps_.emplace_back([this, cursors = o.cursors] {
            for (const double t : cursors)
                window_->wave()->addCursor(t);
        });
}

void StartupActions::start() {
    connect(&window_->session(), &NvcSession::busyChanged, this, &StartupActions::later);
    connect(&window_->session(), &NvcSession::finished, this, &StartupActions::later);
    later();
}

void StartupActions::later() {
    // Not from inside the session's signal: the window may still react to it with commands of its own.
    if (done_ || scheduled_)
        return;
    scheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        scheduled_ = false;
        next();
    });
}

void StartupActions::next() {
    if (done_ || (window_->session().running() && window_->session().busy()))
        return; // busyChanged comes back here
    if (steps_.empty()) {
        done_ = true;
        disconnect(&window_->session(), nullptr, this, nullptr);
        emit finished();
        return;
    }
    window_->pollNow(); // the signals the simulator wrote before its prompt
    const std::function<void()> step = std::move(steps_.front());
    steps_.pop_front();
    step();
    later();
}

} // namespace lvd::gui
