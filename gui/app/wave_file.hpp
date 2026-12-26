// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>

class QThread;

namespace lvd::wave {
class WaveStore;
}

namespace lvd::gui {

/// What reading a waveform file gave: the store, or the reason there is none.
struct WaveFileContents {
    std::shared_ptr<lvd::wave::WaveStore> store;
    QString error;
    QStringList warnings;
};
/// Reads an FST or VCD file (told apart by their contents).
WaveFileContents readWaveFile(const QString& path, const std::atomic<bool>* cancel = nullptr);
/// True for a name that ends in .fst or .vcd.
bool looksLikeWaveFile(const QString& path);
/// The filter of the file dialogs that open waveforms.
QString waveFileFilter();

/// The waveform file that is shown without a simulation. It looks at the file twice a second (a poll works on
/// network drives too, unlike change notifications) and, once a changed file has stopped changing, reads it
/// again in the background. The old data stays when the new file cannot be read, for example because its
/// writer has not finished.
class WaveFile : public QObject {
    Q_OBJECT
public:
    explicit WaveFile(QObject* parent = nullptr);
    ~WaveFile() override;

    bool isOpen() const noexcept { return !path_.isEmpty(); }
    QString path() const { return path_; } ///< absolute

    /// Reads the file now; on success it is the open file.
    WaveFileContents open(const QString& path);
    void close();

    /// Reads the open file again in the background: reloaded() or reloadFailed() follows.
    void reload();
    bool loading() const noexcept { return thread_ != nullptr; }
    /// Waits for a reload in progress (tests, headless runs). False on timeout.
    bool waitForReload(int timeoutMs = 30000);

    /// Off: a changed file is only told about, with changedOnDisk().
    void setAutoReload(bool on) noexcept { autoReload_ = on; }
    bool autoReload() const noexcept { return autoReload_; }
    void setPollInterval(int ms) { timer_.setInterval(ms); }

signals:
    void reloaded(std::shared_ptr<lvd::wave::WaveStore> store, const QStringList& warnings);
    void reloadFailed(const QString& why);
    void changedOnDisk();

private:
    struct Stamp {
        qint64 size = -1;
        QDateTime modified;
        bool operator==(const Stamp&) const = default;
    };
    static Stamp stampOf(const QString& path);
    void look();
    void cancelLoad(); ///< nobody waits for the reload any more

    QString path_;
    Stamp read_; ///< the file as it was when it was last read (or tried)
    Stamp seen_; ///< at the last look
    QTimer timer_;
    QThread* thread_ = nullptr;
    std::shared_ptr<std::atomic<bool>> cancel_; ///< of the reload in progress
    int serial_ = 0; ///< a result that belongs to a file closed since is dropped
    bool autoReload_ = true;
};

/// Lets a window (and everything in it that does not take the drop itself) accept dropped waveform files.
class WaveFileDrop : public QObject {
public:
    WaveFileDrop(QWidget* window, std::function<void(const QStringList&)> dropped);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    std::function<void(const QStringList&)> dropped_;
};

} // namespace lvd::gui
