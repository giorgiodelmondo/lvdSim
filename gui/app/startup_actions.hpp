// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

#include <deque>
#include <functional>

namespace lvd::gui {

class SimWindow;
struct GuiOptions;

/// Does what the command line asks of a window that stays open (no --screenshot): --dataset, --breakpoint,
/// --send, --load-format and --cursor, in that order as in a headless run. Each one waits until the
/// simulator is idle, without blocking the window. Nothing that needs the simulation is done when it did not
/// start.
class StartupActions : public QObject {
    Q_OBJECT
public:
    /// `simulationFailed`: a simulation was asked for and did not start.
    StartupActions(SimWindow* window, const GuiOptions& options, bool simulationFailed);

    void start();
    bool done() const noexcept { return done_; }

signals:
    void finished();

private:
    void later();
    void next();

    SimWindow* window_;
    std::deque<std::function<void()>> steps_;
    bool scheduled_ = false;
    bool done_ = false;
};

} // namespace lvd::gui
