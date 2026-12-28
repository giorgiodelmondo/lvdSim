// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sim/parsers/json_replies.hpp"
#include "sim/parsers/object_replies.hpp"

#include <lvdwave/radix.hpp>
#include <lvdwave/store.hpp>

#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QWidget>

#include <functional>

class QDrag;
class QLineEdit;
class QMenu;
class QMimeData;
class QRegularExpression;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace lvd::gui {

/// Browser of the design hierarchy and its signals, built from the waveform store. Double-click on a signal
/// shows its declaration in the Source pane (viewDeclarationRequested(); the simulator says where it is,
/// see SimWindow). Return, the context menu (Add to Wave) or a drag adds the selected signals (or everything
/// in the selected scopes) to the wave window. The context menu also has View Declaration, Add to List,
/// Add to Memory (memories only) and Copy Path. The filter box hides signals whose name does not match (*
/// and ? wildcards, no case).
///
/// Signals (and scopes, which stand for their signals) can be dragged onto the wave window: the drag carries
/// the full `add wave` paths in a custom mime type and as plain text, and shows the names and their count.
/// Each signal has an icon for its kind (input, output, inout, buffer, internal; a neutral ring when the
/// simulator did not report it). The modes come from the store (the kernel writes them into the live stream,
/// FST files carry them too); whoever learns more (see docs/protocol.md, `describe -json` member "mode")
/// hands them over with setPortModes(), which wins over the store.
///
/// The elements of a memory (an array of words, dumped as `mem[0][7:0]`, `mem[1][7:0]`, ...; see
/// lvd::wave::findMemories) are grouped under one collapsed item of type "memory"; its context menu opens it
/// in the Memory window (openMemory()). Adding the item to the wave adds every element.
///
/// With a simulator that lists objects (setLiveObjects(), protocol.md "Objects of an instance") the pane also
/// shows generics, constants, parameters and variables, signals that are not in the waveform, and a Value
/// column. It never talks to the simulator: regionWanted() asks for the objects of an instance,
/// valuesWanted() for new values, each only for the selected instance and instances with a row on view; the
/// answers come back through setRegionObjects() and setRegionValues(). Rows can be filtered by kind, sorted
/// by a click on a column title (a third click brings the order of the source back) and columns chosen in the
/// title's context menu.
class ObjectsPane : public QWidget {
    Q_OBJECT
public:
    explicit ObjectsPane(QWidget* parent = nullptr);
    ~ObjectsPane() override;

    /// Rebuilds the tree. Signal definitions must be complete; pass nullptr to clear.
    void setStore(const lvd::wave::WaveStore* store);

    /// Show only the signals of one scope (dotted path, with its sub-scopes below). An empty or unknown path
    /// shows the whole hierarchy.
    void setScope(const QString& dottedPath);
    QString scope() const { return scope_; }

    int scopeCount() const noexcept { return scopes_; }
    int signalCount() const noexcept { return signals_; }
    /// Paths (dotted, as in the store) of the signals that would be added for the current selection.
    QStringList selectedSignalPaths() const;
    void setFilter(const QString& text);
    int visibleSignalCount() const;

    QTreeWidget* tree() const noexcept { return tree_; }

    /// Port modes by dotted store path ("t.dut.clk"). Merged into what is known, the icons of the rows shown
    /// change at once; other signals show the direction recorded in the store (PortMode::Unknown if none).
    /// Cleared by setStore().
    void setPortModes(const QHash<QString, PortMode>& modes);
    PortMode portModeOf(const QString& dottedPath) const;

    /// What a drag of the current selection carries: the `add wave` paths ("/t/dut/clk") in the custom mime
    /// type (lvd::gui::kSignalPathsMime) and as text/plain. The caller owns it; null if no signal is
    /// selected.
    QMimeData* mimeDataForSelection() const;
    /// The picture that follows the pointer: a few names and the count.
    static QPixmap dragPixmap(const QStringList& names, qreal devicePixelRatio = 1.0);
    /// Runs the drag; replaced by tests, which cannot enter the platform's modal drag loop.
    using DragRunner = std::function<Qt::DropAction(QDrag*)>;
    void setDragRunner(DragRunner runner) { dragRunner_ = std::move(runner); }
    /// Starts dragging the selected signals. Called by the tree when the pointer has moved far enough; false
    /// if nothing is selected that could be dropped.
    bool startSignalDrag();

    // ---- live objects and values ------------------------------------------------------------------------
    /// Columns in the order they are created in; Name, Value, Kind, Type, Width is the order on screen.
    enum Column { kNameColumn, kTypeColumn, kWidthColumn, kValueColumn, kKindColumn, kColumnCount };
    enum KindFilter : unsigned {
        kPorts = 1,
        kSignals = 2,
        kGenerics = 4,  ///< and Verilog parameters
        kConstants = 8, ///< and localparams
        kVariables = 16,
        kAllKinds = 31,
    };
    /// The simulator lists objects (or not: the pane then shows what the waveform has). Forgets everything
    /// known about the regions.
    void setLiveObjects(bool available);
    bool liveObjects() const noexcept { return live_; }
    /// The values may have changed (a run, a force): they are asked for again as they are needed.
    void valuesOutdated();
    /// No commands now (a run is going): nothing is asked for until it is false again.
    void setPaused(bool paused);
    void setRegionObjects(const QString& region, const QVector<SimObject>& objects);
    /// False when the number of values does not fit: the objects are asked for again.
    bool setRegionValues(const QString& region, const QVector<std::optional<QString>>& values);
    /// The question had no answer; it is not asked again before the values are outdated.
    void setRegionFailed(const QString& region);
    /// Asks for what the rows on view need now, instead of a moment later.
    void askNow();

    void setRadix(lvd::wave::Radix radix);
    lvd::wave::Radix radix() const noexcept { return radix_; }
    void setKindFilter(unsigned kinds);
    unsigned kindFilter() const noexcept { return kinds_; }
    void setColumnShown(Column column, bool shown);
    bool columnShown(Column column) const;
    void sortBy(int column, Qt::SortOrder order); ///< -1: the order of the source
    /// Columns, sorting, kinds and radix, for the settings.
    QVariantMap viewSettings() const;
    void applyViewSettings(const QVariantMap& settings);

    /// The row of an object by its path in the simulator ("/dut/reg/total"), nullptr if it is not shown.
    QTreeWidgetItem* itemOfObject(const QString& shellPath) const;
    QString valueOf(const QString& shellPath) const; ///< as shown
    QStringList changedObjects() const;              ///< paths of the marked values
    /// The path in the simulator of a row; empty for scopes.
    QString shellPathOf(const QTreeWidgetItem* item) const;
    /// Paths in the simulator of the selected rows; with signalsOnly just the signals.
    QStringList selectedShellPaths(bool signalsOnly) const;
    /// Why a signal cannot be forced now (empty: it can); used by Force, Clock and Release.
    void setForceGate(std::function<QString()> gate) { forceGate_ = std::move(gate); }

    /// Why nothing can be logged now (empty: it can). Without a gate the menu has no Log entries.
    void setLogGate(std::function<QString()> gate) { logGate_ = std::move(gate); }
    /// Recording of some signals was switched on or off: the marks follow. A red dot at the icon tells which
    /// signals are recorded, as long as not all of them are.
    void recordingChanged();

    /// Tells whether View Declaration can be used now: the function returns why not (shown as tool tip of the
    /// disabled entry), or an empty text when it can. Without a gate the entry is enabled.
    void setDeclarationGate(std::function<QString()> gate) { declarationGate_ = std::move(gate); }
    /// The dotted store path whose declaration an item stands for: a signal or a memory; empty for scopes.
    QString declarationPathOf(const QTreeWidgetItem* item) const;
    /// Return or Enter in the tree: adds the selection to the wave window.
    void activateSelection() { activate(selectedSignalPaths()); }
    /// Double-click on an item: View Declaration for a signal or a memory (scopes only expand).
    void itemDoubleClicked(QTreeWidgetItem* item);
    /// The context menu for the current item and selection; caller owns it (parented to the pane).
    QMenu* createContextMenu();

signals:
    /// Paths of signals to show in the wave window, in display order.
    void addToWave(const QStringList& paths);
    /// Start (on) or stop recording these signals (dotted store paths).
    void logRequested(const QStringList& paths, bool on);
    /// Show this memory (dotted store path, "top.mem") in the Memory window.
    void openMemory(const QString& path);
    /// Add these signals (dotted store paths) to the List window.
    void addToList(const QStringList& paths);
    /// Show where the signal or memory (dotted store path) is declared.
    void viewDeclarationRequested(const QString& path);
    /// The same for an object that is not in the waveform, by its path in the simulator.
    void viewObjectDeclarationRequested(const QString& shellPath);
    void regionWanted(const QString& region);
    void valuesWanted(const QString& region);
    void viewSettingsChanged();
    void addToWatch(const QStringList& shellPaths);
    void forceRequested(const QString& shellPath);
    void clockRequested(const QString& shellPath);
    void releaseRequested(const QStringList& shellPaths);

protected:
    void contextMenuEvent(QContextMenuEvent*) override;
    void showEvent(QShowEvent*) override;

private:
    /// What is known about a region. It outlives the rows, so that going back to an instance is quick.
    struct Region {
        QVector<SimObject> objects;
        QSet<int> changed; ///< values that differ from the refresh before
        int serial = -1;   ///< valuesSerial_ the values belong to
        bool asked = false;
    };
    void buildLiveUi();
    void scheduleAsking();
    /// Regions with a row on view, the selected one first.
    QStringList regionsOnView() const;
    void attachRegion(const QString& region); ///< rows for the objects, then their values
    void showValues(const QString& region);
    void showValue(QTreeWidgetItem* item, const SimObject& object, bool changed);
    bool kindShown(const QTreeWidgetItem* item) const;
    void updateFilterButtons();
    void resort();

    void rebuild();
    void populate(QTreeWidgetItem* parent, lvd::wave::ScopeId scope, bool ownSignals);
    void collect(const QTreeWidgetItem* item, QStringList& out, bool shellPaths = false) const;
    bool applyFilter(QTreeWidgetItem* item, const QRegularExpression* pattern);
    void filterAll();
    void activate(const QStringList& paths);
    /// The memory a tree item stands for (the memory item or one of its elements), or empty.
    QString memoryPathOf(const QTreeWidgetItem* item) const;

public:
    /// Gives the Name column the room the other columns leave (called when the tree changes its size).
    void fitNameColumn();
    /// Dotted path of the memory under the current item, empty if it is no memory (for the context menu).
    QString currentMemoryPath() const;
    /// The tree item of a memory, or nullptr.
    QTreeWidgetItem* memoryItem(const QString& dottedPath) const;

private:
    void applyMode(QTreeWidgetItem* item, PortMode mode) const;
    bool someUnrecorded() const;

    const lvd::wave::WaveStore* store_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QString scope_;
    int scopes_ = 0;
    int signals_ = 0;
    QHash<QString, PortMode> modes_;
    QHash<lvd::wave::SignalId, QString> memoryOf_; ///< element entry -> dotted path of its memory
    QHash<QString, QTreeWidgetItem*> memoryItems_;
    DragRunner dragRunner_;
    std::function<QString()> declarationGate_;
    std::function<QString()> forceGate_;
    std::function<QString()> logGate_;
    bool markRecorded_ = false; ///< some signals are not recorded

    bool live_ = false;
    bool paused_ = false;
    int valuesSerial_ = 0;
    int nextOrder_ = 0; ///< creation order of the rows
    lvd::wave::Radix radix_ = lvd::wave::Radix::Default;
    unsigned kinds_ = kAllKinds;
    int sortColumn_ = -1;
    Qt::SortOrder sortOrder_ = Qt::AscendingOrder;
    QSet<int> hiddenColumns_ = {kKindColumn};
    QHash<QString, Region> regions_;               ///< by region path, "/dut/"
    QHash<QString, QTreeWidgetItem*> regionItems_; ///< rows of the scopes shown; nullptr for the selected one
    QHash<QString, QVector<QTreeWidgetItem*>> regionRows_; ///< one per object of the region
    /// Remembers the first row of a path, and finds it: with this spelling, else without regard to case.
    void insertRow(const QString& shellPath, QTreeWidgetItem* item);
    QTreeWidgetItem* rowOf(const QString& shellPath) const;
    QHash<QString, QTreeWidgetItem*> byShellPath_;  ///< the first row of each path (comparablePath)
    QHash<QString, QTreeWidgetItem*> byFoldedPath_; ///< the same by the path in lower case
    QHash<QString, QTreeWidgetItem*> byObjectPath_; ///< rows by the path the simulator gave
    QSet<QString> ambiguous_;                       ///< paths of several objects of one region
    QToolButton* kindButton_ = nullptr;
    QToolButton* radixButton_ = nullptr;
    QTimer askTimer_;
};

} // namespace lvd::gui
