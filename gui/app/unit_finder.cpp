// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/unit_finder.hpp"

#include "app/project_session.hpp"
#include "app/unit_source.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>

#include <hdl_scanner.hpp>

namespace lvd::gui {

namespace proj = lvd::tools::proj;
namespace scan = lvd::tools::scan;

UnitFinder::UnitFinder(QObject* parent)
    : QObject(parent) {
    // Queued: the tool is free again only after busyChanged and the answer have been dealt with.
    connect(
        &tool_, &NvcTool::busyChanged, this, [this](bool) { next(); }, Qt::QueuedConnection);
}

void UnitFinder::ask(const QStringList& args, std::function<void(int, const QString&)> done) {
    waiting_.push_back({args, std::move(done)});
    next();
}

void UnitFinder::next() {
    if (waiting_.isEmpty() || tool_.busy())
        return;
    const Question q = waiting_.takeFirst();
    tool_.start(q.args, q.done);
}

bool UnitFinder::waitForIdle(int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while ((tool_.busy() || !waiting_.isEmpty()) && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return !tool_.busy() && waiting_.isEmpty();
}

QString UnitFinder::pathOf(const QString& library) const {
    for (const lvd::tools::LibraryInfo& l : libraries_)
        if (QString::fromStdString(l.name).compare(library, Qt::CaseInsensitive) == 0)
            return QFileInfo(QString::fromStdString(l.path)).absoluteFilePath();
    return {};
}

void UnitFinder::unitKinds(const QString& library, Kinds done) {
    const QString path = pathOf(library);
    if (path.isEmpty()) {
        done({});
        return;
    }
    ask({QStringLiteral("--work=%1:%2").arg(library, path), QStringLiteral("--list")},
        [done](int code, const QString& out) {
            done(code == 0 ? lvd::tools::parseUnitList(out.toStdString())
                           : std::vector<lvd::tools::UnitKindEntry>{});
        });
}

std::optional<UnitSource> UnitFinder::withoutNvc(const QString& library, const QString& unit) const {
    UnitSource s;
    if (project_ != nullptr && project_->isOpen()) {
        const proj::Project& p = project_->project();
        for (std::size_t l = 0; l < p.libraries.size(); ++l) {
            if (QString::fromStdString(p.libraries[l].name).compare(library, Qt::CaseInsensitive) != 0)
                continue;
            for (std::size_t f = 0; f < p.libraries[l].files.size(); ++f) {
                const QString file = project_->absolute(QString::fromStdString(p.libraries[l].files[f].path));
                if (unitLineInFile(file, unit, {}) > 0) {
                    s.file = file;
                    s.library = static_cast<int>(l);
                    s.index = static_cast<int>(f);
                    return s;
                }
            }
        }
    }
    for (const lvd::tools::CompileChoices& c : compiled_) {
        if (QString::fromStdString(c.library).compare(library, Qt::CaseInsensitive) != 0)
            continue;
        for (const std::string& f : c.files) {
            const QString file = QString::fromStdString(f);
            if (unitLineInFile(file, unit, {}) > 0) {
                s.file = file;
                s.choices = c;
                return s;
            }
        }
    }
    return std::nullopt;
}

void UnitFinder::findSource(const QString& library, const QString& unit,
                            std::function<void(const UnitSource&)> done) {
    if (const auto s = withoutNvc(library, unit)) {
        done(*s);
        return;
    }
    const QString path = pathOf(library);
    if (path.isEmpty()) {
        done({});
        return;
    }
    QStringList args, parents;
    for (const lvd::tools::LibraryInfo& l : libraries_) {
        const QString p =
            QFileInfo(QFileInfo(QString::fromStdString(l.path)).absoluteFilePath()).absolutePath();
        if (!parents.contains(p))
            parents << p;
    }
    for (const QString& p : std::as_const(parents))
        args << QStringLiteral("-L") << p;
    args << QStringLiteral("--work=%1:%2").arg(library, path) << QStringLiteral("--print-deps") << unit;
    ask(args, [library, unit, path, done](int, const QString& out) {
        UnitSource s;
        const QString src = sourceFromPrintDeps(out, library, unit, {});
        // nvc keeps the name as it was given, usually relative to the folder the library is in.
        for (const QString& d : {QFileInfo(path).absolutePath(), QDir::currentPath()}) {
            const QString file = QDir::cleanPath(QDir(d).absoluteFilePath(src));
            if (!src.isEmpty() && s.file.isEmpty() && QFileInfo::exists(file))
                s.file = file;
        }
        done(s);
    });
}

void UnitFinder::findGenerics(const QString& library, const QString& unit,
                              std::function<void(const UnitGenerics&)> done) {
    findSource(library, unit, [this, library, unit, done](const UnitSource& s) {
        UnitGenerics g;
        QFile f(s.file);
        if (!s.known() || !f.open(QIODevice::ReadOnly)) {
            done(g);
            return;
        }
        g.file = s.file;
        const std::string text = f.readAll().toStdString();
        if (proj::languageOf(s.file.toStdString()) != proj::Language::Vhdl) {
            g.generics = scan::verilogParameters(text, unit.toStdString());
            g.editable = false;
            done(g);
            return;
        }
        const std::string name = unit.toLower().toStdString();
        for (const scan::UnitDecl& u : scan::scanVhdl(text).units)
            if (u.kind == scan::UnitKind::Configuration && u.name == name && u.primary != name &&
                !u.primary.empty()) {
                findGenerics(library, QString::fromStdString(u.primary), done);
                return;
            }
        g.generics = scan::vhdlGenerics(text, name);
        done(g);
    });
}

} // namespace lvd::gui
