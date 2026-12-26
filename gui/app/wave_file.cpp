// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/wave_file.hpp"

#include <lvdwave/store.hpp>
#include <lvdwave/vcd_loader.hpp>

#include <QCoreApplication>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMimeData>
#include <QThread>
#include <QUrl>
#include <QWidget>

namespace lvd::gui {

using lvd::wave::WaveStore;

WaveFileContents readWaveFile(const QString& path, const std::atomic<bool>* cancel) {
    WaveFileContents c;
    if (!QFileInfo(path).isFile()) {
        c.error = QCoreApplication::translate("WaveFile", "%1 is not a file").arg(path);
        return c;
    }
    lvd::wave::LoadReport report;
    auto r = lvd::wave::loadWaveFile(path.toStdString(), &report, cancel);
    if (!r.ok()) {
        c.error = QString::fromStdString(r.error());
        return c;
    }
    c.store = std::make_shared<WaveStore>(std::move(r).value());
    for (const std::string& w : report.warnings)
        c.warnings << QString::fromStdString(w);
    return c;
}

bool looksLikeWaveFile(const QString& path) {
    return path.endsWith(QLatin1String(".fst"), Qt::CaseInsensitive) ||
           path.endsWith(QLatin1String(".vcd"), Qt::CaseInsensitive);
}

QString waveFileFilter() {
    return QCoreApplication::translate("WaveFile", "Waveforms (*.fst *.vcd);;All files (*)");
}

WaveFile::WaveFile(QObject* parent)
    : QObject(parent) {
    timer_.setInterval(500);
    connect(&timer_, &QTimer::timeout, this, &WaveFile::look);
}

WaveFile::~WaveFile() {
    cancelLoad();
    if (thread_ != nullptr)
        thread_->wait(); // it only reads; the result is dropped
}

void WaveFile::cancelLoad() {
    if (cancel_)
        *cancel_ = true;
}

WaveFile::Stamp WaveFile::stampOf(const QString& path) {
    QFileInfo fi(path);
    return fi.isFile() ? Stamp{fi.size(), fi.lastModified()} : Stamp{};
}

WaveFileContents WaveFile::open(const QString& path) {
    const Stamp before = stampOf(path); // a change while it is read is seen as one
    WaveFileContents c = readWaveFile(path);
    if (!c.store)
        return c;
    ++serial_;
    cancelLoad();
    path_ = QFileInfo(path).absoluteFilePath();
    read_ = seen_ = before;
    timer_.start();
    return c;
}

void WaveFile::close() {
    ++serial_;
    cancelLoad();
    path_.clear();
    timer_.stop();
}

void WaveFile::look() {
    if (path_.isEmpty() || loading())
        return;
    const Stamp now = stampOf(path_);
    const bool quiet = now == seen_;
    seen_ = now;
    if (now.size < 0 || now == read_ || !quiet)
        return; // gone for the moment, not changed, or still growing
    if (autoReload_) {
        reload();
    } else {
        read_ = now; // told once per change
        emit changedOnDisk();
    }
}

void WaveFile::reload() {
    if (path_.isEmpty() || loading())
        return;
    read_ = seen_ = stampOf(path_);
    auto contents = std::make_shared<WaveFileContents>();
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    thread_ = QThread::create(
        [contents, path = path_, cancel = cancel_] { *contents = readWaveFile(path, cancel.get()); });
    thread_->setParent(this);
    connect(thread_, &QThread::finished, this, [this, contents, serial = serial_] {
        thread_->deleteLater();
        thread_ = nullptr;
        if (serial != serial_)
            return;
        if (contents->store)
            emit reloaded(contents->store, contents->warnings);
        else
            emit reloadFailed(contents->error);
    });
    thread_->start();
}

bool WaveFile::waitForReload(int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (loading() && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
    return !loading();
}

// ---------------------------------------------------------------------------------------------

WaveFileDrop::WaveFileDrop(QWidget* window, std::function<void(const QStringList&)> dropped)
    : QObject(window)
    , dropped_(std::move(dropped)) {
    window->setAcceptDrops(true);
    window->installEventFilter(this);
}

bool WaveFileDrop::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove &&
        event->type() != QEvent::Drop)
        return QObject::eventFilter(watched, event);
    auto* e = static_cast<QDropEvent*>(event); // the drag events derive from it
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile() && looksLikeWaveFile(u.toLocalFile()))
            files << u.toLocalFile();
    if (files.isEmpty())
        return QObject::eventFilter(watched, event);
    e->setDropAction(Qt::CopyAction);
    e->accept();
    if (event->type() == QEvent::Drop) // not from inside the drop: a question may open, the source waits
        QMetaObject::invokeMethod(
            this, [this, files] { dropped_(files); }, Qt::QueuedConnection);
    return true;
}

} // namespace lvd::gui
