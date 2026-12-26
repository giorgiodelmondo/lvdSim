// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/file_writer.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QThread>

#include <memory>

namespace lvd::gui {

namespace {

constexpr int kTries = 8;
constexpr unsigned long kPauseMs = 40;

QString tr(const char* text) {
    return QCoreApplication::translate("FileWriter", text);
}

bool writeAll(QFileDevice& f, const QByteArray& bytes) {
    return f.write(bytes) == bytes.size() && f.flush();
}

/// A copy of the old bytes, next to the file when the folder allows it.
std::unique_ptr<QTemporaryFile> backupOf(const QString& path, const QByteArray& old) {
    const QString name = QFileInfo(path).fileName() + QStringLiteral(".XXXXXX.bak");
    for (const QString& dir : {QFileInfo(path).absolutePath(), QDir::tempPath()}) {
        auto f = std::make_unique<QTemporaryFile>(dir + QLatin1Char('/') + name);
        if (f->open() && writeAll(*f, old)) {
            f->close();
            return f;
        }
    }
    return nullptr;
}

QString writeInPlace(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    // Does not truncate. Unbuffered: what could not be written must not be in the way of the old content.
    if (!f.open(QIODevice::ReadWrite | QIODevice::Unbuffered))
        return f.errorString();
    const QByteArray old = f.readAll();
    if (f.error() != QFileDevice::NoError)
        return f.errorString();
    const std::unique_ptr<QTemporaryFile> backup = backupOf(path, old);
    if (!backup)
        return tr("there is no room for a copy of the old file");
    if (f.seek(0) && writeAll(f, bytes) && f.resize(bytes.size()))
        return {};
    const QString why = f.errorString();
    f.unsetError();
    if (f.seek(0) && writeAll(f, old) && f.resize(old.size()))
        return why;
    backup->setAutoRemove(false);
    return tr("%1; the file is damaged, its old content is in %2")
        .arg(why, QDir::toNativeSeparators(backup->fileName()));
}

} // namespace

QString replaceFile(const QString& path, const QByteArray& bytes) {
    const QFileInfo info(path);
    for (int i = 0;; ++i) {
        QSaveFile f(path);
        const bool opened = f.open(QIODevice::WriteOnly);
        if (opened && !writeAll(f, bytes)) // a full disk: the file itself must not be touched
            return f.errorString();
        if (opened && f.commit())
            return {};
        if (!info.exists() || !info.isWritable())
            return f.errorString();
        if (!opened || i + 1 == kTries) // no new file can be made in this folder, or the old one is in use
            return writeInPlace(path, bytes);
        QThread::msleep(kPauseMs);
    }
}

} // namespace lvd::gui
