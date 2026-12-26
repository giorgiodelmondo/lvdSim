// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/compile_job.hpp"

#include "sim/tool_text.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <diagnostics.hpp>
#include <plan_files.hpp>
#include <text_util.hpp>

namespace lvd::gui {

namespace diag = lvd::tools::diag;
using lvd::tools::Plan;

CompileJob::CompileJob(QObject* parent)
    : QObject(parent) {}

CompileJob::~CompileJob() {
    if (process_) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(2000);
    }
}

bool CompileJob::start(const lvd::tools::Environment& env, const lvd::tools::CompileChoices& c,
                       QString* why) {
    const auto refuse = [why](const std::string& text) {
        if (why != nullptr)
            *why = QString::fromStdString(text);
        return false;
    };
    if (running_)
        return refuse(tr("a compilation is running").toStdString());
    if (const std::string p = compileProblem(c); !p.empty())
        return refuse(p);
    env_ = env;
    dir_ = QDir::currentPath();
    env_.iniPath = path(env.iniPath).toStdString();
    std::string created;
    if (!lvd::tools::resolveLibrary(c.library, env_.ctx.libs, env_.ctx.dirExists)) {
        const Plan plan = lvd::tools::planVlib({c.library}, env_.ctx);
        const std::string problem = lvd::tools::applyPlanFiles(
            plan, env_.iniPath, [&created](const std::string& t) { created += t; });
        if (!problem.empty())
            return refuse(problem);
        created = "> " + lvd::tools::text::tclCommand("vlib", {c.library}) + "\n" + created;
    }
    std::deque<Step> steps;
    for (const lvd::tools::ToolCommand& cmd : compileCommands(c)) {
        Plan plan = lvd::tools::plannerFor(cmd.tool)(cmd.words, env_.ctx);
        if (!plan.ok()) // nothing starts when one of them is wrong
            return refuse(plan.error);
        for (std::string& d : plan.directories)
            d = path(d).toStdString();
        for (lvd::tools::TempFile& f : plan.keepFiles)
            f.path = path(f.path).toStdString();
        steps.push_back({cmd, std::move(plan)});
    }
    steps_ = std::move(steps);
    problems_.clear();
    running_ = true;
    ok_ = false;
    if (!created.empty())
        emit output(QString::fromStdString(created));
    nextCommand();
    return true;
}

QString CompileJob::path(const std::string& file) const {
    return QDir::cleanPath(QDir(dir_).absoluteFilePath(QString::fromStdString(file)));
}

void CompileJob::nextCommand() {
    if (steps_.empty())
        return end(true);
    const auto [cmd, plan] = std::move(steps_.front());
    steps_.pop_front();
    emit output("> " + QString::fromStdString(lvd::tools::text::tclCommand(cmd.tool, cmd.words)) + "\n");
    for (const std::string& w : plan.warnings)
        emit output("** Warning: " + QString::fromStdString(w) + "\n");
    const std::string problem = lvd::tools::applyPlanFiles(
        plan, env_.iniPath, [this](const std::string& t) { emit output(QString::fromStdString(t)); });
    if (!problem.empty()) {
        emit output("** Error: " + QString::fromStdString(problem) + "\n");
        return end(false);
    }
    calls_.assign(plan.calls.begin(), plan.calls.end());
    logFile_ = plan.logFile.empty() ? QString() : path(plan.logFile);
    log_.clear();
    nextCall();
}

void CompileJob::nextCall() {
    if (calls_.empty()) {
        if (!logFile_.isEmpty()) {
            QFile f(logFile_);
            if (!f.open(QIODevice::WriteOnly) || f.write(log_) != log_.size())
                emit output(tr("** Warning: cannot write %1\n").arg(QDir::toNativeSeparators(logFile_)));
        }
        return nextCommand();
    }
    const lvd::tools::NvcCall call = calls_.front();
    calls_.pop_front();
    QStringList args;
    for (const std::string& a : call.args)
        args << QString::fromStdString(a);
    auto* p = new QProcess(this);
    process_ = p;
    p->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
    if (!env_.nvcDllDir.empty())
        e.insert(QStringLiteral("PATH"), QString::fromStdString(env_.nvcDllDir) + QDir::listSeparator() +
                                             e.value(QStringLiteral("PATH")));
    p->setProcessEnvironment(e);
    p->setWorkingDirectory(dir_);
    text_.clear();
    pending_.clear();
    connect(p, &QProcess::readyRead, this, [this] { read(false); });
    const auto done = [this, p](bool ok) {
        if (process_ != p)
            return;
        read(true);
        process_ = nullptr;
        p->deleteLater();
        for (const diag::Diagnostic& d : diag::parse(text_.toStdString())) {
            if (d.severity == diag::Severity::Note)
                continue;
            Problem pr;
            pr.severity = d.severity;
            pr.message = QString::fromStdString(d.message);
            if (!d.file.empty())
                pr.file = path(d.file);
            pr.line = d.line;
            pr.column = d.column;
            pr.detail = QString::fromStdString(d.detail);
            pr.source = pr.file;
            problems_.push_back(pr);
        }
        if (ok)
            nextCall();
        else
            end(false);
    };
    connect(p, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
        done(code == 0 && status == QProcess::NormalExit);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, done](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            emit output(tr("** Error: cannot run nvc (%1)\n").arg(p->errorString()));
            done(false);
        }
    });
    p->start(QString::fromStdString(env_.nvc), args);
}

void CompileJob::read(bool atEnd) {
    if (!process_)
        return;
    const QByteArray bytes = process_->readAll();
    log_ += bytes;
    pending_ += bytes;
    const qsizetype cut = atEnd ? pending_.size() : pending_.lastIndexOf('\n') + 1;
    if (cut == 0)
        return;
    const QString text = decodeToolText(pending_.left(cut));
    pending_.remove(0, cut);
    text_ += text;
    emit output(text);
}

void CompileJob::end(bool ok) {
    steps_.clear();
    calls_.clear();
    running_ = false;
    ok_ = ok;
    emit finished(ok);
}

void CompileJob::cancel() {
    if (!running_)
        return;
    if (process_) {
        process_->disconnect(this);
        process_->kill();
        process_->deleteLater();
        process_ = nullptr;
    }
    emit output(tr("** Compilation stopped\n"));
    end(false);
}

bool CompileJob::wait(int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (running_ && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return !running_;
}

} // namespace lvd::gui
