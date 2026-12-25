// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sim/nvc_tool.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <hdl_generics.hpp>
#include <libraries.hpp>
#include <optional>
#include <run_choices.hpp>
#include <vector>

namespace lvd::gui {

class ProjectSession;

/// Where the source of a design unit was found, and with that how it can be compiled again.
struct UnitSource {
    QString file;                 ///< absolute; empty: not known
    int library = -1, index = -1; ///< the file in the open project, -1 when it is not one of its files
    std::optional<lvd::tools::CompileChoices> choices; ///< the compile options it was last compiled with
    bool known() const { return !file.isEmpty(); }
};

/// The generics of a unit for the Start Simulation dialog.
struct UnitGenerics {
    std::vector<lvd::tools::scan::GenericDecl> generics;
    bool editable = true; ///< false: Verilog parameters, which nvc does not set from outside
    QString file;         ///< where they were read; empty: the source is not known
};

/// Finds units: what kind each unit of a library is (`nvc --list`) and which file declares it: a file of the
/// open project, a file compiled from the Compile dialog, or the name nvc keeps for VHDL units
/// (`nvc --print-deps`). Questions to nvc are answered from the event loop, one after the other.
class UnitFinder : public QObject {
    Q_OBJECT
public:
    explicit UnitFinder(QObject* parent = nullptr);

    void setTool(const NvcTool::Setup& s) { tool_.setSetup(s); }
    void setProject(const ProjectSession* project) { project_ = project; }
    void setLibraries(const std::vector<lvd::tools::LibraryInfo>& libraries) { libraries_ = libraries; }
    /// Earlier compilations, the newest first, with absolute file names.
    void setCompiled(const std::vector<lvd::tools::CompileChoices>& sets) { compiled_ = sets; }

    using Kinds = std::function<void(const std::vector<lvd::tools::UnitKindEntry>&)>;
    void unitKinds(const QString& library, Kinds done);
    /// `unit` without library; an unknown source gives an empty UnitSource.
    void findSource(const QString& library, const QString& unit, std::function<void(const UnitSource&)> done);
    /// The generics of an entity or module, or of the entity a configuration is for.
    void findGenerics(const QString& library, const QString& unit,
                      std::function<void(const UnitGenerics&)> done);

    bool waitForIdle(int timeoutMs = 30000);

private:
    struct Question {
        QStringList args;
        std::function<void(int, const QString&)> done;
    };
    void ask(const QStringList& args, std::function<void(int, const QString&)> done);
    void next();
    QString pathOf(const QString& library) const;
    std::optional<UnitSource> withoutNvc(const QString& library, const QString& unit) const;

    NvcTool tool_;
    const ProjectSession* project_ = nullptr;
    std::vector<lvd::tools::LibraryInfo> libraries_;
    std::vector<lvd::tools::CompileChoices> compiled_;
    QVector<Question> waiting_;
};

} // namespace lvd::gui
