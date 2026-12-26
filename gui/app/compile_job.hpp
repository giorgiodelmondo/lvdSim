// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/project_session.hpp"

#include <QByteArray>
#include <QObject>
#include <QPointer>

#include <deque>
#include <environment.hpp>
#include <run_choices.hpp>
#include <translate.hpp>

class QProcess;

namespace lvd::gui {

/// Carries out the vcom and vlog commands of a set of choices, one after the other, through the planners of
/// the command line tools. The library is created first when it does not exist. Stops at the first command
/// that fails. Everything is relative to the folder that was current at start(), whatever happens to the
/// current folder while it runs. The commands and all output come out of output(), the messages of nvc also
/// as problems().
class CompileJob : public QObject {
    Q_OBJECT
public:
    explicit CompileJob(QObject* parent = nullptr);
    ~CompileJob() override;

    /// False with the reason in `why` when nothing can start. `env.ctx` holds the library mappings.
    bool start(const lvd::tools::Environment& env, const lvd::tools::CompileChoices& c, QString* why);
    bool running() const noexcept { return running_; }
    void cancel();
    bool wait(int timeoutMs = 120000);
    bool succeeded() const noexcept { return ok_; }
    const QVector<Problem>& problems() const noexcept { return problems_; }

signals:
    void output(const QString& text); ///< whole lines
    void finished(bool ok);

private:
    void nextCommand();
    void nextCall();
    void read(bool atEnd);
    void end(bool ok);

    lvd::tools::Environment env_;
    struct Step {
        lvd::tools::ToolCommand command;
        lvd::tools::Plan plan;
    };
    QString path(const std::string& file) const; ///< absolute, in the folder of the job

    QString dir_;
    std::deque<Step> steps_;
    std::deque<lvd::tools::NvcCall> calls_;
    QPointer<QProcess> process_;
    QByteArray pending_; ///< the start of a line
    QByteArray log_;     ///< what the command printed, for its -l file
    QString text_;       ///< the same decoded, for the problems
    QString logFile_;    ///< absolute
    QVector<Problem> problems_;
    bool running_ = false, ok_ = false;
};

} // namespace lvd::gui
